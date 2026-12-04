#!/bin/bash
# Builds the own Arduino SDK package esp32-3.3.8-h-panel (op. 2026-10-31; Z-877, Z-921): the Arduino 3.3.8 libraries
# package (ESP-IDF 5.5.4) rebuilt with Espressif's esp32-arduino-lib-builder, the tool that made it, at its pins, with
# the SDK overrides of platform/sdk/panel-sdkconfig.<chip> and platform/sdk/panel-sdkconfig.opi_ram added. Espressif
# publishes no
# high_perf (-h) package after esp32-3.2.0-h, so the overrides also reproduce what that package changed on its
# plain builder: XIP from PSRAM on the octal PSRAM variants, -O2 and the cache setup on esp32s3.
# Builder pins (base versions.txt): lib-builder master 14a0af9, ESP-IDF 735507283d (v5.5.4), Arduino c6428be92,
# TinyUSB eae25b531. The builder itself follows branch heads, so the script prepares those sources at the pins in the
# container and runs "./build.sh -s -t <chip>" (-s: no source update; full build: ESP-IDF libs, bootloaders, memory
# variants); the built versions.txt must name the same commits. The container comes from the builder's own
# tools/docker/Dockerfile with the base image pinned by digest (kBaseImage replaces its "FROM ubuntu:latest").
# -O2 turns two warnings in code the firmware does not link (Matter) into errors; the script adds the same two
# -Wno-error options to the builder's CMakeLists.txt as the high_perf builder has.
# Overrides: the builder reads configs/defconfig.<chip> for every build of that chip and configs/defconfig.opi_ram
# for the octal PSRAM builds, after defconfig.common which sets CONFIG_LWIP_MAX_SOCKETS=16; the script restores those
# tracked files from git, appends the override lines and restores them again at exit. Managed components: the base
# <chip>/dependencies.lock is copied to the builder root before each chip, so the component manager uses the same
# versions; the produced lock must equal the base.
# ESP-IDF patches (0.15.1): every kIdfPatchDir/NNNN-*.patch (git format-patch of upstream commits, pinned to the ESP-IDF
# version built) is applied in name order to the builder's esp-idf tree right after its forced checkout of kIdfCommit
# in the container. The checkout resets every tracked file, so a rerun starts from the clean tag and applies the
# series again (idempotent; the patches only modify tracked files). Each patch is checked first (git apply --check);
# a patch that does not apply stops the build (exit 1, "FAIL ESP-IDF patch <name>" in the log, no package).
# Fatal checks (exit 1, no package): builder or Docker failure, an ESP-IDF patch that does not apply, a result file
# missing, a built commit other than the pins, an override missing in the built sdkconfig or in sdkconfig.h
# of the kept memory variant.
# Comparison with the base (op. 2026-10-29: reported, never blocks the package; the operator accepts or rejects it):
# per chip sdkconfig (keys beyond the overrides and kDerivedKeys), <chip>/lib file names, dependencies.lock,
# pioarduino-build.py, and versions.txt except the lib-builder line. Report <out>/<package>.compare.txt: one SUMMARY
# line per check (equal / N differences), then every difference (DIFF <chip> <check> <item>: base=... new=...).
# Package: base package with esp32/ and esp32s3/ replaced, pruned (other chips, unused memory variants), package.json
# version kPackageVersion, zipped. Platform and base libraries URL come from platformio_common.ini of this tree
# ([platform_common]); a line "; sdk-base: <url>" there names the base once platform_packages points to an own package,
# and "; sdk-base-sha256: <sha256>" pins its archive (checked after the download; a mismatch stops the build).
# Work dir ~/pio-build/sdk (builder clone, ESP-IDF, tools, base download); ~/.platformio is never touched.
# Usage (from the project root):
#   platform/scripts/build/build_sdk.sh               build the package into $PLAT_SDK_OUT_DIR (default
# ~/pio-build/sdk)
#   platform/scripts/build/build_sdk.sh --parse <log> print the summary of an existing log without building
# Environment: PLAT_SDK_OUT_DIR output dir, PLAT_SDK_LOG log file (self-test); a name of before 0.9.31 (the old
# product prefix kOldEnvPrefix instead of PLAT) set without the new one stops the script with exit 2.
# Output: <out>/esp32-3.3.8-h-panel.<n>.zip + .zip.sha256 + .compare.txt. Full log: /tmp/plat-build-sdk.log.
# Exit codes: 0 package built, equal to the base apart from the overrides; 1 package built with differences in the
# comparison report, or a fatal failure (no package); 2 usage error, wrong directory, missing tool, lock busy or base
# URL missing.
set -u
# Byte-order collation: sort and comm must agree (a locale such as pl_PL collates differently in each).
export LC_ALL=C

readonly kLog="${PLAT_SDK_LOG:-/tmp/plat-build-sdk.log}"
readonly kLock=/tmp/plat-build-sdk.lock
# Prefix of the environment names before 0.9.31 (old_env_check); kept apart so the product name is not written here.
readonly kOldEnvPrefix=PANEL
readonly kPackageName=esp32-3.3.8-h-panel.10
# package.json version: ESP-IDF version of the base package (5.5.4) + own build number.
readonly kPackageVersion=5.5.4+panel.10
readonly kOutDir="${PLAT_SDK_OUT_DIR:-$HOME/pio-build/sdk}"
readonly kWorkDir="$HOME/pio-build/sdk"
readonly kBuilderDir="$kWorkDir/lib-builder"
readonly kLibsPackage=framework-arduinoespressif32-libs
# Pins from the base package versions.txt (lib-builder, esp-idf, arduino, tinyusb lines).
readonly kBuilderUrl=https://github.com/espressif/esp32-arduino-lib-builder
readonly kBuilderBranch=master
readonly kBuilderCommit=14a0af99059169a14049e4f72a0785586b2f85be
readonly kIdfUrl=https://github.com/espressif/esp-idf.git
readonly kIdfCommit=735507283d5b2f9fb363a1901172dbd9e847945d
readonly kArduinoUrl=https://github.com/espressif/arduino-esp32.git
readonly kArduinoBranch=idf-v5.5.4
readonly kArduinoCommit=c6428be92c5eccb279511adf88c60f27cb2c338d
readonly kTinyusbUrl=https://github.com/hathach/tinyusb.git
readonly kTinyusbBranch=master
readonly kTinyusbCommit=eae25b531dff32636aecb21ca4a8a3ac8e391fc3
# Base image of the builder Dockerfile, pinned: Ubuntu 24.04 (Python 3.12, supported by ESP-IDF 5.5) instead of the
# floating ubuntu:latest (26.04 on 2026-10-29).
readonly kBaseImage=ubuntu:24.04@sha256:fe81560990fae86dc4743202b2cb4d3df98d0bcf949173cecef15ce1127ef852
readonly kImage=panel-lib-builder:14a0af9-ubuntu24.04
# The shared tree and its SDK overrides, wherever the tree sits: inside a product (platform/) or alone.
kSharedRoot="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
readonly kSharedRoot
readonly kSdkDir="$kSharedRoot/sdk"
# ESP-IDF patches for kIdfCommit (v5.5.4): heap task tracking fixes of release/v5.5 (0.15.1); kept, but without effect
# since panel.6 builds with CONFIG_HEAP_TASK_TRACKING off.
readonly kIdfPatchDir="$kSharedRoot/scripts/build/sdk_patches/esp-idf-v5.5.4"
# Chips of our envs and the memory variant each uses: esp32s3 qio_opi ([esp32s3_base] memory_type), esp32 qio_qspi
# ([env:kc868a8-n4] flash_mode qio, no PSRAM). Order as in the builder's configs/builds.json (esp32s3 last), so the
# versions.txt of the last chip is comparable with the base one.
readonly kChips=(esp32 esp32s3)
readonly kVariants=(qio_qspi qio_opi)
# Where the product's envs set those variants: "<ini file>|<section>|<key>|<value>", checked before building. Product
# data (project_config.SDK_VARIANT_SOURCES), read from the project root; the shared tree alone reads its fixture's.
if [ -f scripts/build/project_config.py ]; then
  mapfile -t kVariantSources < <(python3 -I scripts/build/project_config.py 2>/dev/null </dev/null)
else
  readonly kFixtureConfig="$kSharedRoot/fixture/scripts/build/project_config.py"
  mapfile -t kVariantSources < <(python3 -I "$kFixtureConfig" 2>/dev/null </dev/null)
fi
readonly kVariantSources
# Overrides of the octal PSRAM builds only: what high_perf set in the builder's configs/defconfig.opi_ram. The
# esp32s3 kept variant needs them on top of the chip overrides; the plain sdkconfig of a chip is a quad build.
readonly kOpiOverrides=$kSdkDir/panel-sdkconfig.opi_ram
# Memory variant directory names in a libraries package (<flash mode>_<psram mode>).
readonly kVariantPattern='^(qio|dio|qout|dout|opi)_(qspi|opi)$'
# Keys the SDK configuration derives from the overrides (the other options of the same choices and the sizes they set),
# from the comparison reports of esp32-3.3.8-h-panel.1, for the options CONFIG_PM_ENABLE opens panel.2, and panel.4
# (CONFIG_HEAP_TRACK_DELETED_TASKS; no longer derived since panel.6 dropped heap task tracking, kept as history), and the
# options CONFIG_FREERTOS_USE_TICKLESS_IDLE opens and the old name of CONFIG_ESP_WIFI_11R_SUPPORT (panel.8), and the
# Wi-Fi buffer and lwIP defaults CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP changes on esp32, with their old names (panel.9), and the core dump and PSRAM stack keys the panel.10 esp32 options set.
readonly kDerivedKeys=(
  CONFIG_COMPILER_OPTIMIZATION_LEVEL_RELEASE CONFIG_COMPILER_OPTIMIZATION_SIZE CONFIG_OPTIMIZATION_LEVEL_RELEASE
  CONFIG_ESP32S3_DATA_CACHE_64KB CONFIG_ESP32S3_DATA_CACHE_LINE_16B CONFIG_ESP32S3_DATA_CACHE_SIZE
  CONFIG_ESP32S3_INSTRUCTION_CACHE_32KB CONFIG_ESP32S3_INSTRUCTION_CACHE_LINE_16B CONFIG_ESP32S3_INSTRUCTION_CACHE_SIZE
  CONFIG_FREERTOS_USE_TICKLESS_IDLE CONFIG_PM_DFS_INIT_AUTO CONFIG_PM_LIGHTSLEEP_RTC_OSC_CAL_INTERVAL
  CONFIG_PM_PROFILING CONFIG_PM_TRACE CONFIG_PM_UPDATE_CCOMPARE_HLI_WORKAROUND CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION
  CONFIG_LWIP_IPV4_NAPT CONFIG_LWIP_IPV4_NAPT_PORTMAP CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC CONFIG_ESP_ALLOW_BSS_SEG_EXTERNAL_MEMORY
  CONFIG_HEAP_TRACK_DELETED_TASKS CONFIG_TCP_SND_BUF_DEFAULT CONFIG_TCP_WND_DEFAULT
  CONFIG_ESP_SLEEP_EVENT_CALLBACKS CONFIG_FREERTOS_IDLE_TIME_BEFORE_SLEEP CONFIG_PM_LIGHT_SLEEP_CALLBACKS
  CONFIG_PM_RTOS_IDLE_OPT CONFIG_PM_SLP_DISABLE_GPIO CONFIG_ESP32_PHY_MAC_BB_PD CONFIG_ESP_PHY_MAC_BB_PD
  CONFIG_MAC_BB_PD CONFIG_WPA_11R_SUPPORT
  CONFIG_ESP_WIFI_AMSDU_TX_ENABLED CONFIG_ESP_WIFI_CACHE_TX_BUFFER_NUM CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER
  CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM CONFIG_ESP_WIFI_RX_BA_WIN CONFIG_ESP_WIFI_STATIC_TX_BUFFER
  CONFIG_ESP_WIFI_STATIC_TX_BUFFER_NUM CONFIG_ESP_WIFI_TX_BUFFER_TYPE CONFIG_ESP32_WIFI_AMSDU_TX_ENABLED
  CONFIG_ESP32_WIFI_CACHE_TX_BUFFER_NUM CONFIG_ESP32_WIFI_DYNAMIC_TX_BUFFER CONFIG_ESP32_WIFI_DYNAMIC_TX_BUFFER_NUM
  CONFIG_ESP32_WIFI_RX_BA_WIN CONFIG_ESP32_WIFI_STATIC_TX_BUFFER CONFIG_ESP32_WIFI_STATIC_TX_BUFFER_NUM
  CONFIG_ESP32_WIFI_TX_BUFFER_TYPE CONFIG_LWIP_TCP_OOSEQ_MAX_PBUFS CONFIG_LWIP_WND_SCALE
  CONFIG_WIFI_LWIP_ALLOCATION_FROM_SPIRAM_FIRST
  CONFIG_ESP32_CORE_DUMP_STACK_SIZE CONFIG_ESP_COREDUMP_USE_STACK_SIZE CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY
)
readonly kUsage="usage: platform/scripts/build/build_sdk.sh [--parse <log>]"

# Prints the usage line to stderr and exits 2.
usage_exit()
{
  echo "$kUsage" >&2
  exit 2
}

# Prints a summary line to stdout and appends it to the log.
say()
{
  echo "$*"
  echo "$*" >> "$kLog"
}

# Prints the CONFIG_ entries of sdkconfig file $1 as sorted KEY=VALUE lines; "# CONFIG_X is not set" -> CONFIG_X=n.
sdk_values()
{
  sed -n -E -e 's/^(CONFIG_[A-Za-z0-9_]+)=(.*)$/\1=\2/p' \
    -e 's/^# (CONFIG_[A-Za-z0-9_]+) is not set$/\1=n/p' "$1" | sort
}

# Prints the override lines (CONFIG_X=V) of overrides file $1, comments and blank lines dropped.
override_lines()
{
  grep -E '^CONFIG_[A-Za-z0-9_]+=' "$1"
}

# Prints the keys whose value differs between sdkconfig files $1 (original) and $2 (new), sorted, one per line.
changed_keys()
{
  comm -3 <(sdk_values "$1") <(sdk_values "$2") | tr -d '\t' | cut -d= -f1 | sort -u
}

# Prints the value of key $2 in sdkconfig file $1 (n for "is not set"), "absent" when the key is missing.
sdk_value()
{
  local v
  v="$(sdk_values "$1" | sed -n "s/^$2=//p" | head -1)"
  echo "${v:-absent}"
}

# Fatal check: every override line of file $3 is in the built sdkconfig $2 of chip $1 (=n also as "is not set"). Prints
# a FAIL line per missing override; returns 1 on any.
check_overrides_applied()
{
  local chip="$1" new="$2" overrides="$3" rc=0 line values
  values="$(sdk_values "$new")"
  while IFS= read -r line; do
    if ! grep -qxF -- "$line" <<< "$values"; then
      echo "FAIL $chip: override not applied: $line"
      rc=1
    fi
  done < <(override_lines "$overrides")
  return "$rc"
}

# Compares sdkconfig $2 (base) with $3 (built) of chip $1, overrides file $4. Prints one DIFF line per changed key
# (base and new value, tagged override/derived when expected) and a SUMMARY line. Returns 1 when keys other than the
# overrides and kDerivedKeys changed.
compare_sdkconfig()
{
  local chip="$1" base="$2" new="$3" overrides="$4" key tag n=0
  local allowed
  allowed="$( { override_lines "$overrides" | cut -d= -f1; printf '%s\n' "${kDerivedKeys[@]}"; } | sort -u)"
  for key in $(changed_keys "$base" "$new"); do
    tag=""
    if grep -qxF -- "$key" <<< "$allowed"; then tag=" (override/derived)"; else n=$((n + 1)); fi
    echo "DIFF $chip sdkconfig $key: base=$(sdk_value "$base" "$key") new=$(sdk_value "$new" "$key")$tag"
  done
  summary_line "$chip" "sdkconfig beyond overrides" "$n"
}

# Prints "SUMMARY <chip> <check>: equal" or "...: <n> differences" for chip $1, check $2, count $3; returns 1 when
# $3 > 0.
summary_line()
{
  if [ "$3" = 0 ]; then echo "SUMMARY $1 $2: equal"; return 0; fi
  echo "SUMMARY $1 $2: $3 differences"
  return 1
}

# Compares versions.txt $1 (base) with $2 (built) by component name, ignoring the lib-builder line. Prints one DIFF
# line per component whose version differs or exists on one side only, and a SUMMARY line. Returns 1 on differences.
compare_versions()
{
  local name n=0 b v
  for name in $( { cut -d: -f1 "$1"; cut -d: -f1 "$2"; } | grep -v '^lib-builder$' | sort -u); do
    b="$(sed -n "s/^$name: *//p" "$1" | head -1)"; grep -q "^$name:" "$1" || b=absent
    v="$(sed -n "s/^$name: *//p" "$2" | head -1)"; grep -q "^$name:" "$2" || v=absent
    [ "$b" = "$v" ] && continue
    echo "DIFF all versions.txt $name: base=$b new=$v"
    n=$((n + 1))
  done
  summary_line all versions.txt "$n"
}

# Compares the file names in lib dirs $2 (base) and $3 (built) of chip $1. Prints one DIFF line per file present on
# one side only and a SUMMARY line. Returns 1 on differences.
compare_lib_list()
{
  local chip="$1" n=0 line
  while IFS= read -r line; do
    [ -n "$line" ] || continue
    if [[ "$line" == $'\t'* ]]; then echo "DIFF $chip lib ${line#$'\t'}: base=absent new=present"
    else echo "DIFF $chip lib $line: base=present new=absent"; fi
    n=$((n + 1))
  done < <(comm -3 <(ls "$2" | sort) <(ls "$3" | sort))
  summary_line "$chip" "lib file list" "$n"
}

# Compares text file $3 (base) with $4 (built) of chip $1 line by line, check name $2. Prints one DIFF line per
# differing line (base or new side) and a SUMMARY line. Returns 1 on differences.
compare_text()
{
  local chip="$1" what="$2" n=0 line
  while IFS= read -r line; do
    case "$line" in
      '<'*) echo "DIFF $chip $what: base=${line:2}" ;;
      '>'*) echo "DIFF $chip $what: new=${line:2}" ;;
      *) continue ;;
    esac
    n=$((n + 1))
  done < <(diff "$3" "$4")
  summary_line "$chip" "$what" "$n"
}

# Checks that sdkconfig.h $2 holds every override of file $3 (y -> defined as 1, n -> not defined); $1 = chip name.
# Returns 0 when all match.
check_header()
{
  local chip="$1" header="$2" overrides="$3" rc=0 key value
  while IFS='=' read -r key value; do
    if [ "$value" = n ]; then
      if grep -qE "^#define $key( |\$)" "$header"; then
        echo "FAIL $chip: $header defines $key"
        rc=1
      fi
      continue
    fi
    [ "$value" = y ] && value=1
    if ! grep -qxF -- "#define $key $value" "$header"; then
      echo "FAIL $chip: $header lacks #define $key $value"
      rc=1
    fi
  done < <(override_lines "$overrides")
  return "$rc"
}

# Removes from package dir $1 everything our envs do not use: root sdkconfig, chips other than the "<chip>:<variant>"
# pairs in $2..., each kept chip's sdkconfig.orig and its other memory variants. Returns 1 when a kept chip or
# variant directory is missing.
prune_package()
{
  local pkg="$1"; shift
  local -A keep=()
  local pair dir name rc=0
  for pair in "$@"; do keep["${pair%%:*}"]="${pair#*:}"; done
  rm -f "$pkg/sdkconfig"
  for dir in "$pkg"/*/; do
    name="$(basename "$dir")"
    [ -n "${keep[$name]+x}" ] || rm -rf "$dir"
  done
  for name in "${!keep[@]}"; do
    if [ ! -d "$pkg/$name/${keep[$name]}" ]; then
      echo "FAIL $name: memory variant ${keep[$name]} missing"
      rc=1
      continue
    fi
    rm -f "$pkg/$name/sdkconfig.orig"
    for dir in "$pkg/$name"/*/; do
      dir="${dir%/}"
      [[ "$(basename "$dir")" =~ $kVariantPattern ]] && [ "$(basename "$dir")" != "${keep[$name]}" ] && rm -rf "$dir"
    done
  done
  return "$rc"
}

# Sets the "version" field of package.json $1 to $2 (temp file + rename). Returns 1 when the field is missing.
set_package_version()
{
  local file="$1" version="$2"
  grep -qE '^\s*"version":' "$file" || return 1
  sed -E "s/^(\s*\"version\": *)\"[^\"]*\"/\1\"$version\"/" "$file" > "$file.tmp" && mv "$file.tmp" "$file"
}

# Prints the value of key $2 in section [$3] of ini file $1 (single-line values), empty when missing.
ini_value()
{
  awk -v key="$2" -v sec="[$3]" '
    /^\[/ { in_sec = ($0 == sec) }
    in_sec && $1 == key && $2 == "=" { sub(/^[^=]*= */, ""); print; exit }' "$1"
}

# Prints the base libraries URL: the "; sdk-base: <url>" line of ini file $1, else the libs entry of
# platform_packages. Returns 1 when none is found or the result is an own package (no base to build on).
base_libs_url()
{
  local url
  url="$(sed -n -E 's/^; *sdk-base: *(\S+).*$/\1/p' "$1" | head -1)"
  [ -n "$url" ] || url="$(grep -oE "${kLibsPackage}@\S+" "$1" | head -1)"
  url="${url#"${kLibsPackage}@"}"
  [ -n "$url" ] && [[ "$url" != *-panel* ]] && echo "$url"
}

# Prints the pinned sha256 of the base libraries archive: the "; sdk-base-sha256: <hex>" line of ini file $1. Returns
# 1 when it is missing or not a full lower-case sha256.
base_libs_sha256()
{
  local sum
  sum="$(sed -n -E 's/^; *sdk-base-sha256: *(\S+).*$/\1/p' "$1" | head -1)"
  [[ "$sum" =~ ^[0-9a-f]{64}$ ]] && echo "$sum"
}

# Checks the sha256 of file $1 against $2; prints a FAIL line and returns 1 on a mismatch.
check_archive_sha256()
{
  local got
  got="$(sha256sum "$1" | cut -d' ' -f1)"
  [ "$got" = "$2" ] && return 0
  echo "FAIL $(basename "$1"): sha256 $got, pinned $2"
  return 1
}

# Checks that the memory variants of kVariants are still the ones our envs use (kVariantSources, paths relative to
# dir $1). Prints a FAIL line per mismatch; returns 1 on any.
check_variant_sources()
{
  local entry file section key want got rc=0
  if [ "${#kVariantSources[@]}" -eq 0 ]; then
    echo "FAIL no memory variant sources (scripts/build/project_config.py)"
    return 1
  fi
  for entry in "${kVariantSources[@]}"; do
    IFS='|' read -r file section key want <<< "$entry"
    got="$(ini_value "$1/$file" "$key" "$section" 2>/dev/null)"
    if [ "$got" != "$want" ]; then
      echo "FAIL $file [$section] $key = '$got', build_sdk.sh expects $want"
      rc=1
    fi
  done
  return "$rc"
}


# Checks that built versions.txt $1 names the pinned ESP-IDF, Arduino and TinyUSB commits (the last field of each line
# is a prefix of the pin). Prints a FAIL line per mismatch; returns 1 on any.
check_builder_pins()
{
  local pair name want got rc=0
  for pair in "esp-idf=$kIdfCommit" "arduino=$kArduinoCommit" "tinyusb=$kTinyusbCommit"; do
    name="${pair%%=*}"; want="${pair#*=}"
    got="$(sed -n -E "s/^$name: .*\b([0-9a-f]{7,})$/\1/p" "$1" | head -1)"
    if [ -z "$got" ] || [[ "$want" != "$got"* ]]; then
      echo "FAIL builder $name = '$got', expected $want"
      rc=1
    fi
  done
  return "$rc"
}

# Downloads the base package from URL $1 (once, kept in the work dir), checks it against the pinned sha256 $2 (also
# a kept copy; a mismatch removes it) and unpacks it fresh: top-level files and the chips of kChips only (the other
# chips would be pruned anyway and take gigabytes). Prints the unpacked package dir (the one with package.json);
# returns 1 on failure.
fetch_base()
{
  local url="$1" sum="$2" archive dir chip patterns=()
  archive="$kWorkDir/base/$(basename "$url")"
  mkdir -p "$kWorkDir/base"
  if [ ! -f "$archive" ]; then
    curl -fsSL --retry 3 --max-time 1800 -o "$archive.tmp" "$url" >> "$kLog" 2>&1 && mv "$archive.tmp" "$archive" \
      || return 1
  fi
  if ! check_archive_sha256 "$archive" "$sum" >> "$kLog"; then
    rm -f "$archive"
    return 1
  fi
  rm -rf "$kWorkDir/base/pkg"
  mkdir -p "$kWorkDir/base/pkg"
  tar -xf "$archive" -C "$kWorkDir/base/pkg" --exclude='*/*/*' >> "$kLog" 2>&1 || return 1
  for chip in "${kChips[@]}"; do patterns+=("*/$chip/*"); done
  tar -xf "$archive" -C "$kWorkDir/base/pkg" --wildcards "${patterns[@]}" >> "$kLog" 2>&1 || return 1
  dir="$(dirname "$(find "$kWorkDir/base/pkg" -maxdepth 2 -name package.json | head -1)")"
  [ -f "$dir/package.json" ] && echo "$dir"
}

# Restores the builder's changed files from git (undoes the appended overrides and the CMake options).
restore_defconfigs()
{
  local chip
  git -C "$kBuilderDir" checkout -q -- CMakeLists.txt 2>/dev/null
  for chip in "${kChips[@]}" opi_ram; do
    git -C "$kBuilderDir" checkout -q -- "configs/defconfig.$chip" 2>/dev/null
  done
}

# Adds the high_perf builder's two -Wno-error compile options after the project() line of CMake file $1 (temp file +
# rename). Returns 1 when the line is missing.
add_cmake_options()
{
  grep -q '^project(arduino-lib-builder)$' "$1" || return 1
  local anchor='/^project(arduino-lib-builder)$/a' prop='idf_build_set_property(COMPILE_OPTIONS'
  sed -e "$anchor $prop -Wno-error=maybe-uninitialized APPEND)" \
    -e "$anchor $prop -Wno-error=stringop-truncation APPEND)" "$1" > "$1.tmp" && mv "$1.tmp" "$1"
}

# Clones the builder if missing, checks out kBuilderCommit as branch kBuilderBranch (versions.txt names it like the
# base), adds the high_perf -Wno-error options to CMakeLists.txt and appends the overrides to configs/defconfig.<chip>
# and configs/defconfig.opi_ram. Returns 1 on failure.
prepare_builder()
{
  local chip
  [ -d "$kBuilderDir/.git" ] || git clone -q "$kBuilderUrl" "$kBuilderDir" >> "$kLog" 2>&1 || return 1
  if ! git -C "$kBuilderDir" cat-file -e "$kBuilderCommit^{commit}" 2>/dev/null; then
    git -C "$kBuilderDir" fetch -q origin "$kBuilderCommit" >> "$kLog" 2>&1 || return 1
  fi
  restore_defconfigs
  git -C "$kBuilderDir" checkout -q -B "$kBuilderBranch" "$kBuilderCommit" >> "$kLog" 2>&1 || return 1
  add_cmake_options "$kBuilderDir/CMakeLists.txt" || return 1
  for chip in "${kChips[@]}"; do
    { printf '\n# Own SDK overrides (platform/sdk/panel-sdkconfig.%s)\n' "$chip"
      override_lines "$kSdkDir/panel-sdkconfig.$chip"; } >> "$kBuilderDir/configs/defconfig.$chip"
  done
  { printf '\n# Own SDK overrides (%s)\n' "$kOpiOverrides"
    override_lines "$kOpiOverrides"; } >> "$kBuilderDir/configs/defconfig.opi_ram"
}

# Builds the Docker image kImage from the builder's Dockerfile with the base image pinned (copy in the work dir,
# FROM replaced) unless it exists. Prints the image line; returns 1 on failure.
prepare_image()
{
  local dir="$kWorkDir/docker"
  if ! docker image inspect "$kImage" > /dev/null 2>&1; then
    rm -rf "$dir"; mkdir -p "$dir"
    sed "s|^FROM ubuntu:latest$|FROM $kBaseImage|" "$kBuilderDir/tools/docker/Dockerfile" > "$dir/Dockerfile"
    grep -qxF "FROM $kBaseImage" "$dir/Dockerfile" || { echo "FAIL Dockerfile has no FROM ubuntu:latest"; return 1; }
    cp "$kBuilderDir/tools/docker/entrypoint.sh" "$dir/"
    docker build -t "$kImage" --build-arg LIBBUILDER_CLONE_BRANCH_OR_TAG= \
      --build-arg "LIBBUILDER_CHECKOUT_REF=$kBuilderCommit" --build-arg LIBBUILDER_CLONE_SHALLOW=1 \
      "$dir" >> "$kLog" 2>&1 || { echo "FAIL docker build, see $kLog"; return 1; }
  fi
  echo "IMAGE $kImage $(docker image inspect "$kImage" --format '{{.Id}}'), base $kBaseImage"
}

# Applies every *.patch of dir $2 in name order to the git tree $1 (clean checkout expected); each is checked before
# it is applied. Prints "OK   ESP-IDF patch <name>" per patch, "FAIL ESP-IDF patch <name>" and returns 1 on the
# first that does not apply. Also runs inside the container (copied into its script by declare -f).
apply_idf_patches()
{
  local tree="$1" patch name
  for patch in "$2"/*.patch; do
    [ -f "$patch" ] || continue
    name="$(basename "$patch")"
    if git -C "$tree" apply --check "$patch" && git -C "$tree" apply "$patch"; then
      echo "OK   ESP-IDF patch $name"
    else
      echo "FAIL ESP-IDF patch $name: does not apply to $tree"
      return 1
    fi
  done
}

# Runs in the container: ESP-IDF, Arduino and TinyUSB at the pins (clone if missing), ESP-IDF tools for kChips only
# (each toolchain takes gigabytes), the ESP-IDF patches (kIdfPatchDir mounted at /patches), then for every chip: base
# lock in place, fresh managed components, "./build.sh -s -t <chip>", result copied to <work>/result/<chip> and
# versions.<chip>.txt. Base package dir $1 (inside kWorkDir).
run_builder()
{
  local base="/work/${1#"$kWorkDir"/}" chips_csv
  chips_csv="$(IFS=,; echo "${kChips[*]}")"
  rm -rf "$kWorkDir/result"; mkdir -p "$kWorkDir/result" "$kWorkDir/home"
  local inner
  # shellcheck disable=SC2016
  inner="$(declare -f apply_idf_patches)"'
set -u
pin_repo()
{
  [ -d "$2/.git" ] || git clone -q "$1" "$2" || return 1
  git -C "$2" fetch -q origin "$4" || return 1
  git -C "$2" checkout -q -f -B "$3" "$4"
}
[ -d esp-idf/.git ] || git clone -q "$IDF_URL" esp-idf || exit 1
# No submodule recursion: newer upstream commits may name submodule commits their remote does not serve yet (seen
# 2026-11-16, esp_wifi/lib), which fails the fetch; the update below fetches the pinned ones.
git -C esp-idf fetch -q --no-recurse-submodules --tags origin || exit 1
git -C esp-idf checkout -q -f "$IDF_REF" || exit 1
git -C esp-idf submodule sync -q --recursive || exit 1
git -C esp-idf submodule update -q --init --recursive --force || exit 1
apply_idf_patches esp-idf /patches || exit 1
export IDF_PATH="$PWD/esp-idf"
esp-idf/install.sh "$CHIPS_CSV" > /dev/null || exit 1
pin_repo "$AR_URL" components/arduino "$AR_BRANCH" "$AR_REF" || exit 1
pin_repo "$TUSB_URL" components/arduino_tinyusb/tinyusb "$TUSB_BRANCH" "$TUSB_REF" || exit 1
source esp-idf/export.sh > /dev/null || exit 1
for chip in $CHIPS; do
  echo "=== lib-builder $chip ==="
  rm -rf managed_components
  cp "$BASE/$chip/dependencies.lock" dependencies.lock || exit 1
  ./build.sh -s -t "$chip" || exit 1
  cp -a "out/tools/esp32-arduino-libs/$chip" "/work/result/$chip" || exit 1
  cp out/tools/esp32-arduino-libs/versions.txt "/work/result/versions.$chip.txt" || exit 1
done'
  docker run --rm -u "$(id -u):$(id -g)" -e HOME=/work/home -e IDF_TOOLS_PATH=/work/idf-tools \
    -e "LIBBUILDER_GIT_SAFE_DIR=*" -e "CHIPS=${kChips[*]}" -e "CHIPS_CSV=$chips_csv" -e "BASE=$base" \
    -e "IDF_URL=$kIdfUrl" -e "IDF_REF=$kIdfCommit" -e "AR_URL=$kArduinoUrl" -e "AR_BRANCH=$kArduinoBranch" \
    -e "AR_REF=$kArduinoCommit" -e "TUSB_URL=$kTinyusbUrl" -e "TUSB_BRANCH=$kTinyusbBranch" \
    -e "TUSB_REF=$kTinyusbCommit" -v "$kWorkDir:/work" -v "$kIdfPatchDir:/patches:ro" -w /work/lib-builder \
    "$kImage" bash -c "$inner" >> "$kLog" 2>&1
}

# Fatal checks of the built chips in result dir $1: every needed file exists, the overrides are in sdkconfig and in
# sdkconfig.h of the kept memory variant. Prints FAIL lines; returns 1 on any (no package then).
check_result_fatal()
{
  local res="$1" i chip f rc=0 variant_h
  for i in "${!kChips[@]}"; do
    chip="${kChips[$i]}"
    for f in sdkconfig dependencies.lock pioarduino-build.py lib "${kVariants[$i]}/include/sdkconfig.h"; do
      [ -e "$res/$chip/$f" ] || { echo "FAIL $chip: $f missing in the build result"; rc=1; }
    done
    [ "$rc" = 0 ] || continue
    check_overrides_applied "$chip" "$res/$chip/sdkconfig" "$kSdkDir/panel-sdkconfig.$chip" || rc=1
    variant_h="$res/$chip/${kVariants[$i]}/include/sdkconfig.h"
    check_header "$chip" "$variant_h" "$kSdkDir/panel-sdkconfig.$chip" || rc=1
    [ "${kVariants[$i]}" != qio_opi ] || check_header "$chip" "$variant_h" "$kOpiOverrides" || rc=1
  done
  if [ -f "$res/versions.${kChips[-1]}.txt" ]; then check_builder_pins "$res/versions.${kChips[-1]}.txt" || rc=1
  else echo "FAIL versions.${kChips[-1]}.txt missing"; rc=1; fi
  return "$rc"
}

# Compares the built chips in result dir $2 with base package dir $1: sdkconfig, lib file list, dependencies.lock,
# pioarduino-build.py per chip and versions.txt (of the last chip, built last like in the base). Prints DIFF and
# SUMMARY lines; returns 1 when anything differs. Differences never stop packaging: the operator judges them.
compare_result()
{
  local base="$1" res="$2" chip rc=0 last="${kChips[-1]}"
  for chip in "${kChips[@]}"; do
    compare_sdkconfig "$chip" "$base/$chip/sdkconfig" "$res/$chip/sdkconfig" \
      "$kSdkDir/panel-sdkconfig.$chip" || rc=1
    compare_lib_list "$chip" "$base/$chip/lib" "$res/$chip/lib" || rc=1
    compare_text "$chip" dependencies.lock "$base/$chip/dependencies.lock" "$res/$chip/dependencies.lock" || rc=1
    compare_text "$chip" pioarduino-build.py "$base/$chip/pioarduino-build.py" "$res/$chip/pioarduino-build.py" \
      || rc=1
  done
  compare_versions "$base/versions.txt" "$res/versions.$last.txt" || rc=1
  echo "INFO built $(grep '^lib-builder:' "$res/versions.$last.txt")"
  return "$rc"
}

# Writes comparison report $3 for base package dir $1 and result dir $2: header, SUMMARY lines, then every DIFF line
# (temp file + rename). Prints the SUMMARY lines; returns compare_result's code.
write_compare_report()
{
  local all rc
  all="$(compare_result "$1" "$2")"; rc=$?
  {
    echo "Comparison of $kPackageName with the base package $(basename "$1") ($(date -I))."
    echo "Expected differences: the override keys of platform/sdk/panel-sdkconfig.<chip> (tagged override/derived)."
    echo
    grep -E '^(SUMMARY|INFO)' <<< "$all"
    echo
    grep '^DIFF' <<< "$all"
  } > "$3.tmp" && mv "$3.tmp" "$3"
  grep -E '^(SUMMARY|INFO)' <<< "$all"
  return "$rc"
}

# Zips stage dir $1 (renamed to the package name inside work dir $2) into the output dir, writes the sha256 file and
# prints the summary. Returns 1 when zipping fails.
write_package()
{
  local stage="$1" work="$2" zip="$kOutDir/$kPackageName.zip"
  mv "$stage" "$work/$kPackageName"
  mkdir -p "$kOutDir"
  rm -f "$zip.tmp"
  (cd "$work" && zip -qrXy "$zip.tmp" "$kPackageName") >> "$kLog" 2>&1 || { say "FAIL zip failed"; return 1; }
  mv "$zip.tmp" "$zip"
  (cd "$kOutDir" && sha256sum "$kPackageName.zip" > "$kPackageName.zip.sha256")
  say "PACKAGE $zip"
  say "SHA256 $(cut -d' ' -f1 "$zip.sha256")"
  say "SIZE zip $(du -h "$zip" | cut -f1), unpacked $(du -sh "$work/$kPackageName" | cut -f1)"
}

# Prints the summary lines of log $1; exits 0 when it ends with DONE and holds no FAIL and no differences.
parse_log()
{
  grep -E '^(OK|WARN|FAIL|SUMMARY|INFO|IMAGE|PACKAGE|SHA256|SIZE|REPORT|TIME|DONE)' "$1"
  grep -q '^DONE' "$1" && ! grep -qE '^FAIL|^SUMMARY .*differences' "$1"
}

# Builds the package after the environment checks: base download, builder and image, container build, checks,
# assembly. Exits with the documented codes.
build()
{
  local tool libs base work i pairs=()
  for tool in docker git curl tar xz zip sha256sum flock; do
    command -v "$tool" > /dev/null || { echo "build_sdk.sh: $tool not found" >&2; exit 2; }
  done
  check_variant_sources . >&2 || exit 2
  exec 9> "$kLock"
  flock -n 9 || { echo "build_sdk.sh: another build_sdk.sh is running" >&2; exit 2; }
  libs="$(base_libs_url "$kSharedRoot/platformio_common.ini")"
  [ -n "$libs" ] || { echo "build_sdk.sh: base libs URL missing in platformio_common.ini" >&2; exit 2; }
  libs_sum="$(base_libs_sha256 "$kSharedRoot/platformio_common.ini")" \
    || { echo "build_sdk.sh: \"; sdk-base-sha256: <sha256>\" missing in platformio_common.ini" >&2; exit 2; }
  : > "$kLog"
  say "build_sdk: base $libs, builder $kBuilderCommit, work dir $kWorkDir"
  base="$(fetch_base "$libs" "$libs_sum")" || { say "FAIL base package download, sha256 or unpack, see $kLog"; exit 1; }
  trap restore_defconfigs EXIT
  prepare_builder | tee -a "$kLog"
  [ "${PIPESTATUS[0]}" = 0 ] || { say "FAIL builder preparation, see $kLog"; exit 1; }
  prepare_image | tee -a "$kLog"
  [ "${PIPESTATUS[0]}" = 0 ] || exit 1
  run_builder "$base" || { say "FAIL lib-builder, see $kLog"; grep -E 'error:|ERROR' "$kLog" | tail -5; exit 1; }
  restore_defconfigs
  say "OK   lib-builder: ${kChips[*]} built in $((SECONDS / 60)) min"
  check_result_fatal "$kWorkDir/result" | tee -a "$kLog"
  [ "${PIPESTATUS[0]}" = 0 ] || exit 1
  work="$(mktemp -d -p "$kWorkDir")"
  trap 'restore_defconfigs; rm -rf "$work"' EXIT
  cp -a "$base" "$work/stage"
  for i in "${!kChips[@]}"; do
    rm -rf "${work:?}/stage/${kChips[$i]}"
    cp -a "$kWorkDir/result/${kChips[$i]}" "$work/stage/"
    pairs+=("${kChips[$i]}:${kVariants[$i]}")
  done
  prune_package "$work/stage" "${pairs[@]}" | tee -a "$kLog"
  [ "${PIPESTATUS[0]}" = 0 ] || exit 1
  set_package_version "$work/stage/package.json" "$kPackageVersion" || { say "FAIL package.json version"; exit 1; }
  write_package "$work/stage" "$work" || exit 1
  local report="$kOutDir/$kPackageName.compare.txt" cmp_rc
  write_compare_report "$base" "$kWorkDir/result" "$report" | tee -a "$kLog"
  cmp_rc="${PIPESTATUS[0]}"
  say "REPORT $report"
  say "TIME total $((SECONDS / 60)) min"
  say "DONE $kPackageName ($kPackageVersion); not checked: firmware build with the package (build_all.sh)"
  exit "$cmp_rc"
}

# Refuses an environment name renamed in 0.9.31 that is set without its new name (the value would be ignored
# silently); prints the new name. Returns 0 when nothing old is set alone, else 2.
old_env_check()
{
  local old new suffix
  for suffix in SDK_OUT_DIR SDK_LOG; do
    old="${kOldEnvPrefix}_$suffix"
    new="PLAT_$suffix"
    if [ -n "${!old:-}" ] && [ -z "${!new:-}" ]; then
      echo "build_sdk.sh: $old was renamed to $new (0.9.31); set $new" >&2
      return 2
    fi
  done
  return 0
}

# Entry: argument check, then --parse or the build. Exits with the documented codes.
main()
{
  old_env_check || exit 2
  case "$#:${1:-}" in
    0:) ;;
    2:--parse) [ -f "$2" ] || usage_exit; parse_log "$2"; exit $? ;;
    *) usage_exit ;;
  esac
  [ -f platformio.ini ] && [ -d "$kSdkDir" ] || { echo "build_sdk.sh: run from the project root" >&2; exit 2; }
  build
}

if [ "${BASH_SOURCE[0]}" = "$0" ]; then
  main "$@"
fi
