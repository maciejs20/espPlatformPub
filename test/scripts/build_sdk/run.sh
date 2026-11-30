#!/bin/bash
# Self-test of platform/scripts/build/build_sdk.sh without an SDK build: the sdkconfig diff check, the sdkconfig.h
# check, the
# package pruning, the package.json version, the base URL lookup, the memory variant sources, the builder pins, the
# fatal result checks, the comparison with the base (sdkconfig, versions.txt, lib list, text files) and its report
# file (differences reported, package still written) and the argument handling, on fixtures in a temp dir.
# Usage: platform/test/scripts/build_sdk/run.sh (from the project root). Exit 0 = ok.
set -u
dir="$(cd "$(dirname "$0")" && pwd)"
readonly kScript="$dir/../../../scripts/build/build_sdk.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0
export PLAT_SDK_OUT_DIR="$tmp/out" PLAT_SDK_LOG="$tmp/sdk.log"
# shellcheck source=../../../scripts/build/build_sdk.sh
source "$kScript"

# Reports one case: name, expected exit code $2, actual $3, expected fixed text $4 in $out (empty = no text check).
check()
{
  local name="$1" want="$2" got="$3" text="$4"
  if [ "$got" != "$want" ] || { [ -n "$text" ] && ! grep -qxF -- "$text" <<< "$out"; }; then
    echo "FAIL $name (rc $got)"; echo "$out"; fail=1
  else echo "ok   $name"; fi
}

# Reports a path that must exist ($2 = yes) or not ($2 = no).
check_path()
{
  local path="$1" want="$2"
  if { [ "$want" = yes ] && [ -e "$path" ]; } || { [ "$want" = no ] && [ ! -e "$path" ]; }; then
    echo "ok   exists=$want ${path#"$tmp"/}"
  else echo "FAIL exists=$want ${path#"$tmp"/}"; fail=1; fi
}

# Fixtures: overrides, original sdkconfig, new sdkconfig variants.
printf '# why\nCONFIG_LWIP_MAX_SOCKETS=48\n\n# why\nCONFIG_LWIP_MAX_ACTIVE_TCP=48\n' > "$tmp/over"
printf 'CONFIG_A=1\nCONFIG_LWIP_MAX_SOCKETS=16\nCONFIG_LWIP_MAX_ACTIVE_TCP=16\n# CONFIG_B is not set\n' > "$tmp/orig"
printf 'CONFIG_A=1\nCONFIG_LWIP_MAX_SOCKETS=48\nCONFIG_LWIP_MAX_ACTIVE_TCP=48\n# CONFIG_B is not set\n' > "$tmp/good"
printf 'CONFIG_A=1\nCONFIG_LWIP_MAX_SOCKETS=48\nCONFIG_LWIP_MAX_ACTIVE_TCP=48\nCONFIG_B=y\n' > "$tmp/extra"
printf 'CONFIG_A=1\nCONFIG_LWIP_MAX_SOCKETS=48\nCONFIG_LWIP_MAX_ACTIVE_TCP=16\n# CONFIG_B is not set\n' > "$tmp/partial"
printf 'CONFIG_LWIP_MAX_SOCKETS=48\nCONFIG_LWIP_MAX_ACTIVE_TCP=48\n# CONFIG_B is not set\n' > "$tmp/removed"

out="$(compare_sdkconfig esp32 "$tmp/orig" "$tmp/good" "$tmp/over")"
check "sdkconfig: only overrides" 0 $? "SUMMARY esp32 sdkconfig beyond overrides: equal"
check "sdkconfig: override listed as fact" 0 0 \
  "DIFF esp32 sdkconfig CONFIG_LWIP_MAX_SOCKETS: base=16 new=48 (override/derived)"
out="$(compare_sdkconfig esp32 "$tmp/orig" "$tmp/extra" "$tmp/over")"
check "sdkconfig: not-set -> y reported" 1 $? "DIFF esp32 sdkconfig CONFIG_B: base=n new=y"
check "sdkconfig: summary counts it" 1 1 "SUMMARY esp32 sdkconfig beyond overrides: 1 differences"
out="$(compare_sdkconfig esp32 "$tmp/orig" "$tmp/removed" "$tmp/over")"
check "sdkconfig: removed key reported" 1 $? "DIFF esp32 sdkconfig CONFIG_A: base=1 new=absent"
out="$(check_overrides_applied esp32 "$tmp/good" "$tmp/over")"; check "overrides applied" 0 $? ""
out="$(check_overrides_applied esp32 "$tmp/partial" "$tmp/over")"
check "override not applied is fatal" 1 $? "FAIL esp32: override not applied: CONFIG_LWIP_MAX_ACTIVE_TCP=48"

printf '#define CONFIG_LWIP_MAX_SOCKETS 48\n#define CONFIG_LWIP_MAX_ACTIVE_TCP 48\n' > "$tmp/h_good"
printf '#define CONFIG_LWIP_MAX_SOCKETS 48\n#define CONFIG_LWIP_MAX_ACTIVE_TCP 16\n' > "$tmp/h_bad"
out="$(check_header esp32s3 "$tmp/h_good" "$tmp/over")"
check "header: values present" 0 $? ""
out="$(check_header esp32s3 "$tmp/h_bad" "$tmp/over")"
check "header: wrong value" 1 $? "FAIL esp32s3: $tmp/h_bad lacks #define CONFIG_LWIP_MAX_ACTIVE_TCP 48"
printf 'CONFIG_X=y\n' > "$tmp/over_y"; printf '#define CONFIG_X 1\n' > "$tmp/h_y"
out="$(check_header esp32 "$tmp/h_y" "$tmp/over_y")"
check "header: y maps to 1" 0 $? ""

# Overrides turning an option off: sdkconfig "is not set" and =n count, sdkconfig.h must not define it.
printf 'CONFIG_OFF=n\n' > "$tmp/over_n"
printf '# CONFIG_OFF is not set\n' > "$tmp/s_off"; printf 'CONFIG_OFF=n\n' > "$tmp/s_off2"
printf 'CONFIG_OFF=y\n' > "$tmp/s_on"
out="$(check_overrides_applied esp32s3 "$tmp/s_off" "$tmp/over_n")"; check "override n: is not set" 0 $? ""
out="$(check_overrides_applied esp32s3 "$tmp/s_off2" "$tmp/over_n")"; check "override n: =n" 0 $? ""
out="$(check_overrides_applied esp32s3 "$tmp/s_on" "$tmp/over_n")"
check "override n: still on" 1 $? "FAIL esp32s3: override not applied: CONFIG_OFF=n"
printf '#define CONFIG_OFFSET 1\n' > "$tmp/h_off"; printf '#define CONFIG_OFF 1\n' > "$tmp/h_on"
out="$(check_header esp32s3 "$tmp/h_off" "$tmp/over_n")"; check "header n: absent, longer name ignored" 0 $? ""
out="$(check_header esp32s3 "$tmp/h_on" "$tmp/over_n")"
check "header n: defined" 1 $? "FAIL esp32s3: $tmp/h_on defines CONFIG_OFF"

# Package fixture: two kept chips, two dropped, memory variants, root sdkconfig, sdkconfig.orig, esp_sr.
pkg="$tmp/pkg"
for c in esp32 esp32s3 esp32c3 esp32p4; do
  mkdir -p "$pkg/$c/include" "$pkg/$c/lib" "$pkg/$c/qio_qspi/include" "$pkg/$c/dio_qspi"
  touch "$pkg/$c/sdkconfig" "$pkg/$c/sdkconfig.orig"
done
mkdir -p "$pkg/esp32s3/qio_opi" "$pkg/esp32s3/opi_opi" "$pkg/esp32s3/dio_opi" "$pkg/esp32s3/esp_sr"
touch "$pkg/sdkconfig" "$pkg/tools.json"
printf '{\n  "name": "framework-arduinoespressif32-libs",\n  "version": "5.4.1+sha.2f7dcd862a"\n}\n' \
  > "$pkg/package.json"
out="$(prune_package "$pkg" esp32:qio_qspi esp32s3:qio_opi)"
check "prune: rc 0" 0 $? ""
for p in sdkconfig esp32c3 esp32p4 esp32/sdkconfig.orig esp32s3/sdkconfig.orig esp32/dio_qspi esp32s3/qio_qspi \
  esp32s3/opi_opi esp32s3/dio_opi esp32s3/dio_qspi; do check_path "$pkg/$p" no; done
for p in tools.json package.json esp32/sdkconfig esp32/qio_qspi/include esp32/include esp32/lib esp32s3/qio_opi \
  esp32s3/esp_sr esp32s3/sdkconfig; do check_path "$pkg/$p" yes; done
out="$(prune_package "$pkg" esp32:qio_qspi esp32s3:opi_opi)"
check "prune: kept variant missing" 1 $? "FAIL esp32s3: memory variant opi_opi missing"

set_package_version "$pkg/package.json" 5.4.1+panel.1; rc=$?
out="$(cat "$pkg/package.json")"
check "package.json version set" 0 "$rc" '  "version": "5.4.1+panel.1"'
check "package.json name kept" 0 "$rc" '  "name": "framework-arduinoespressif32-libs",'
printf '{}\n' > "$tmp/nover.json"
set_package_version "$tmp/nover.json" 1; rc=$?
out=""; check "package.json without version" 1 "$rc" ""

# Base URL: platform_packages entry, sdk-base line wins, own package refused.
libs_line='	platformio/framework-arduinoespressif32-libs@https://x/esp32-3.2.0-h.zip'
printf '[chip_common]\nplatform = https://p/platform.zip\nplatform_packages =\n%s\n' "$libs_line" > "$tmp/a.ini"
out="$(base_libs_url "$tmp/a.ini")"; check "base url from platform_packages" 0 $? "https://x/esp32-3.2.0-h.zip"
out="$(ini_value "$tmp/a.ini" platform chip_common)"; check "platform url" 0 $? "https://p/platform.zip"
printf '[chip_common]\n; sdk-base: https://x/base.zip\nplatform_packages =\n\tplatformio/%s\n' \
  "framework-arduinoespressif32-libs@https://y/esp32-3.2.0-h-panel.1.zip" > "$tmp/b.ini"
out="$(base_libs_url "$tmp/b.ini")"; check "sdk-base line wins" 0 $? "https://x/base.zip"
sed -i '/sdk-base/d' "$tmp/b.ini"
out="$(base_libs_url "$tmp/b.ini")"; check "own package is no base" 1 $? ""

# Base archive pin: the sdk-base-sha256 line, a missing or short pin, a matching and a changed archive.
sum="$(printf 'base' | sha256sum | cut -d' ' -f1)"
printf '[c]\n; sdk-base-sha256: %s\n' "$sum" > "$tmp/c.ini"
out="$(base_libs_sha256 "$tmp/c.ini")"; check "base sha256 pin read" 0 $? "$sum"
printf '[c]\n; sdk-base-sha256: %s\n' "${sum:0:63}" > "$tmp/c.ini"
out="$(base_libs_sha256 "$tmp/c.ini")"; check "short base pin refused" 1 $? ""
out="$(base_libs_sha256 "$tmp/a.ini")"; check "missing base pin refused" 1 $? ""
printf 'base' > "$tmp/base.tar.xz"
out="$(check_archive_sha256 "$tmp/base.tar.xz" "$sum")"; check "base archive matches pin" 0 $? ""
printf 'changed' > "$tmp/base.tar.xz"
out="$(check_archive_sha256 "$tmp/base.tar.xz" "$sum")"
check "changed base archive refused" 1 $? \
  "FAIL base.tar.xz: sha256 $(printf 'changed' | sha256sum | cut -d' ' -f1), pinned $sum"

# Memory variant sources: matching and changed ini files.
mkdir -p "$tmp/root/src/bsp/boards/kc868_a8"
printf '[esp32s3_base]\nboard_build.arduino.memory_type = qio_opi\n' > "$tmp/root/platformio.ini"
printf '[env:kc868a8-n4]\nboard_build.flash_mode = qio\n' > "$tmp/root/src/bsp/boards/kc868_a8/board.ini"
out="$(check_variant_sources "$tmp/root")"; check "variant sources match" 0 $? ""
printf '[esp32s3_base]\nboard_build.arduino.memory_type = dio_opi\n' > "$tmp/root/platformio.ini"
out="$(check_variant_sources "$tmp/root")"
check "variant source changed" 1 $? \
  "FAIL platformio.ini [esp32s3_base] board_build.arduino.memory_type = 'dio_opi', build_sdk.sh expects qio_opi"

# Builder pins in the built versions.txt: matching, wrong commit, missing line.
printf 'lib-builder: master 14a0af9\nesp-idf: v5.5.4 735507283d5\narduino: idf-v5.5.4 c6428be92\n' > "$tmp/pins.txt"
printf 'tinyusb: master eae25b531\nespressif__mdns: 1.8.2\n' >> "$tmp/pins.txt"
out="$(check_builder_pins "$tmp/pins.txt")"; check "builder pins match" 0 $? ""
sed 's/735507283d5/1111111111/' "$tmp/pins.txt" > "$tmp/pins_bad.txt"
out="$(check_builder_pins "$tmp/pins_bad.txt")"
check "builder pin differs" 1 $? \
  "FAIL builder esp-idf = '1111111111', expected 735507283d5b2f9fb363a1901172dbd9e847945d"
sed '/tinyusb/d' "$tmp/pins.txt" > "$tmp/pins_bad.txt"
out="$(check_builder_pins "$tmp/pins_bad.txt")"
check "builder pin missing" 1 $? "FAIL builder tinyusb = '', expected eae25b531dff32636aecb21ca4a8a3ac8e391fc3"

# CMake options: added right after project(), and refused without that line.
printf 'x()\nproject(arduino-lib-builder)\ny()\n' > "$tmp/cm"
add_cmake_options "$tmp/cm"; rc=$?; out="$(sed -n 3p "$tmp/cm")"
check "cmake: first option after project" 0 "$rc" \
  'idf_build_set_property(COMPILE_OPTIONS -Wno-error=maybe-uninitialized APPEND)'
printf 'x()\n' > "$tmp/cm2"; add_cmake_options "$tmp/cm2"; rc=$?; out=""
check "cmake: no project line" 1 "$rc" ""

# versions.txt: equal, only the lib-builder line differs, a component differs or is missing.
printf 'lib-builder: high_perf/v3.2.0 a3c4d2c\nesp-idf: 2f7dcd862a\nespressif__mdns: 1.8.2\n' > "$tmp/v_base"
cp "$tmp/v_base" "$tmp/v_same"
out="$(compare_versions "$tmp/v_base" "$tmp/v_same")"; check "versions equal" 0 $? "SUMMARY all versions.txt: equal"
printf 'lib-builder:  a3c4d2c\nesp-idf: 2f7dcd862a\nespressif__mdns: 1.8.2\n' > "$tmp/v_lb"
out="$(compare_versions "$tmp/v_base" "$tmp/v_lb")"; check "versions: lib-builder line ignored" 0 $? ""
printf 'lib-builder: high_perf/v3.2.0 a3c4d2c\nespressif__mdns: 1.9.0\n' > "$tmp/v_diff"
out="$(compare_versions "$tmp/v_base" "$tmp/v_diff")"
check "versions: component differs" 1 $? "DIFF all versions.txt espressif__mdns: base=1.8.2 new=1.9.0"
check "versions: component missing" 1 1 "DIFF all versions.txt esp-idf: base=2f7dcd862a new=absent"
check "versions: summary" 1 1 "SUMMARY all versions.txt: 2 differences"

# lib file list: equal, missing, extra.
mkdir -p "$tmp/lb" "$tmp/ln"
touch "$tmp/lb/liba.a" "$tmp/lb/libb.a" "$tmp/ln/liba.a" "$tmp/ln/libb.a"
out="$(compare_lib_list esp32 "$tmp/lb" "$tmp/ln")"
check "lib list equal" 0 $? "SUMMARY esp32 lib file list: equal"
rm "$tmp/ln/libb.a"
out="$(compare_lib_list esp32 "$tmp/lb" "$tmp/ln")"
check "lib missing" 1 $? "DIFF esp32 lib libb.a: base=present new=absent"
touch "$tmp/ln/libb.a" "$tmp/ln/libc.a"
out="$(compare_lib_list esp32 "$tmp/lb" "$tmp/ln")"
check "lib extra" 1 $? "DIFF esp32 lib libc.a: base=absent new=present"

# Text files (dependencies.lock, pioarduino-build.py): equal and different lines.
printf 'target: esp32\nversion: 2.0.0\n' > "$tmp/lock_a"; cp "$tmp/lock_a" "$tmp/lock_b"
out="$(compare_text esp32 dependencies.lock "$tmp/lock_a" "$tmp/lock_b")"
check "text equal" 0 $? "SUMMARY esp32 dependencies.lock: equal"
printf 'target: esp32\nversion: 2.0.1\n' > "$tmp/lock_b"
out="$(compare_text esp32 dependencies.lock "$tmp/lock_a" "$tmp/lock_b")"
check "text: base line" 1 $? "DIFF esp32 dependencies.lock: base=version: 2.0.0"
check "text: new line" 1 1 "DIFF esp32 dependencies.lock: new=version: 2.0.1"
check "text: summary" 1 1 "SUMMARY esp32 dependencies.lock: 2 differences"

# Whole result: fatal checks and the report file with differences; the package is still written.
for c in esp32 esp32s3; do
  for d in "$tmp/base/$c" "$tmp/res/$c"; do
    mkdir -p "$d/lib" "$d/qio_qspi/include" "$d/qio_opi/include"
    touch "$d/lib/liba.a"; cp "$tmp/lock_a" "$d/dependencies.lock"; printf 'x = 1\n' > "$d/pioarduino-build.py"
  done
  printf 'CONFIG_LWIP_MAX_SOCKETS=16\nCONFIG_LWIP_MAX_ACTIVE_TCP=16\n' > "$tmp/base/$c/sdkconfig"
  printf 'CONFIG_LWIP_MAX_SOCKETS=48\nCONFIG_LWIP_MAX_ACTIVE_TCP=48\n' > "$tmp/res/$c/sdkconfig"
  cp "$tmp/h_good" "$tmp/res/$c/qio_qspi/include/sdkconfig.h"
  cp "$tmp/h_good" "$tmp/res/$c/qio_opi/include/sdkconfig.h"
done
# The fatal checks read the project's override files: the built fixture holds what they set.
override_lines "$kSdkDir/panel-sdkconfig.esp32s3" >> "$tmp/res/esp32s3/sdkconfig"
{ override_lines "$kSdkDir/panel-sdkconfig.esp32s3"; override_lines "$kOpiOverrides"; } | grep -v '=n$' \
  | sed 's/^/#define /; s/=y$/ 1/; s/=/ /' >> "$tmp/res/esp32s3/qio_opi/include/sdkconfig.h"
override_lines "$kSdkDir/panel-sdkconfig.esp32" >> "$tmp/res/esp32/sdkconfig"
override_lines "$kSdkDir/panel-sdkconfig.esp32" | grep -v '=n$' \
  | sed 's/^/#define /; s/=y$/ 1/; s/=/ /' >> "$tmp/res/esp32/qio_qspi/include/sdkconfig.h"
cp "$tmp/pins.txt" "$tmp/base/versions.txt"; cp "$tmp/pins.txt" "$tmp/res/versions.esp32s3.txt"
out="$(check_result_fatal "$tmp/res")"; check "fatal checks pass" 0 $? ""
out="$(write_compare_report "$tmp/base" "$tmp/res" "$tmp/report.txt")"
check "report: all equal" 0 $? "SUMMARY all versions.txt: equal"
touch "$tmp/res/esp32/lib/libnew.a"
out="$(write_compare_report "$tmp/base" "$tmp/res" "$tmp/report.txt")"
check "report: difference -> rc 1" 1 $? "SUMMARY esp32 lib file list: 1 differences"
out="$(cat "$tmp/report.txt")"
check "report file lists the difference" 0 0 "DIFF esp32 lib libnew.a: base=absent new=present"
check "report file has the summary" 0 0 "SUMMARY esp32 lib file list: 1 differences"
mkdir -p "$tmp/w/stage"; printf '{}\n' > "$tmp/w/stage/package.json"
out="$(write_package "$tmp/w/stage" "$tmp/w")"; check "package written" 0 $? "PACKAGE $tmp/out/$kPackageName.zip"
check_path "$tmp/out/$kPackageName.zip" yes
check_path "$tmp/out/$kPackageName.zip.sha256" yes
rm "$tmp/res/esp32s3/dependencies.lock"
out="$(check_result_fatal "$tmp/res")"
check "missing result file is fatal" 1 $? "FAIL esp32s3: dependencies.lock missing in the build result"

# ESP-IDF patches: a series applies in name order to a clean tree; a rerun after the forced checkout gives the same
# tree; a patch that does not apply stops with a FAIL line; the pinned series is present and named NNNN-*.patch.
git init -q "$tmp/idf"
printf 'a\n' > "$tmp/idf/f.c"
git -C "$tmp/idf" add f.c && git -C "$tmp/idf" -c user.name=t -c user.email=t@example.com commit -qm base
mkdir -p "$tmp/pat"
printf 'b\n' > "$tmp/idf/f.c"; git -C "$tmp/idf" diff > "$tmp/pat/0001-one.patch"
printf 'c\n' > "$tmp/idf/f.c"; git -C "$tmp/idf" diff > "$tmp/pat/0002-two.patch"
sed -i 's/^-a$/-b/' "$tmp/pat/0002-two.patch"
git -C "$tmp/idf" checkout -q -f HEAD
out="$(apply_idf_patches "$tmp/idf" "$tmp/pat")"
check "patches apply in order" 0 $? "OK   ESP-IDF patch 0002-two.patch"
out="$(cat "$tmp/idf/f.c")"; check "patched content" 0 0 c
out="$(apply_idf_patches "$tmp/idf" "$tmp/pat" 2>&1)"
check "patched tree refuses a second apply" 1 $? "FAIL ESP-IDF patch 0001-one.patch: does not apply to $tmp/idf"
git -C "$tmp/idf" checkout -q -f HEAD
out="$(apply_idf_patches "$tmp/idf" "$tmp/pat")"; check "rerun after checkout applies again" 0 $? \
  "OK   ESP-IDF patch 0001-one.patch"
out="$(cat "$tmp/idf/f.c")"; check "rerun content" 0 0 c
git -C "$tmp/idf" checkout -q -f HEAD
sed -i 's/^+b$/+x/' "$tmp/pat/0001-one.patch"
out="$(apply_idf_patches "$tmp/idf" "$tmp/pat" 2>&1)"
check "broken series stops" 1 $? "FAIL ESP-IDF patch 0002-two.patch: does not apply to $tmp/idf"
mkdir -p "$tmp/empty"; out="$(apply_idf_patches "$tmp/idf" "$tmp/empty")"; check "no patches is ok" 0 $? ""
out="$(find "$kIdfPatchDir" -name '[0-9][0-9][0-9][0-9]-*.patch' | wc -l)"; check "pinned series has 4 patches" 0 0 4

# Arguments: unknown option and --parse.
out="$(bash "$kScript" --bogus 2>&1)"; check "unknown option exits 2" 2 $? "$kUsage"
out="$(bash "$kScript" --parse 2>&1)"; check "--parse without log exits 2" 2 $? "$kUsage"
printf 'noise\nOK   esp32: built\nSUMMARY esp32 lib file list: equal\nDONE x\n' > "$tmp/log"
out="$(bash "$kScript" --parse "$tmp/log")"; check "--parse clean log" 0 $? "SUMMARY esp32 lib file list: equal"
printf 'SUMMARY esp32 lib file list: 1 differences\nDONE x\n' > "$tmp/log3"
out="$(bash "$kScript" --parse "$tmp/log3")"; check "--parse log with differences" 1 $? "DONE x"
printf 'FAIL esp32: pio run failed\n' > "$tmp/log2"
out="$(bash "$kScript" --parse "$tmp/log2")"; check "--parse failed log" 1 $? "FAIL esp32: pio run failed"

# Environment names of before 0.9.31 (prefix kOldEnvPrefix of the script): an old name set alone exits 2 naming the
# new one; with the new one set it is ignored.
old_log="${kOldEnvPrefix}_SDK_LOG"; old_out="${kOldEnvPrefix}_SDK_OUT_DIR"
out="$(env -u PLAT_SDK_LOG "$old_log=x" bash "$kScript" 2>&1)"
check "old log name alone exits 2" 2 $? "build_sdk.sh: $old_log was renamed to PLAT_SDK_LOG (0.9.31); set PLAT_SDK_LOG"
out="$(env -u PLAT_SDK_OUT_DIR "$old_out=x" bash "$kScript" --bogus 2>&1)"
check "old output dir name alone exits 2" 2 $? \
  "build_sdk.sh: $old_out was renamed to PLAT_SDK_OUT_DIR (0.9.31); set PLAT_SDK_OUT_DIR"
out="$(env "$old_log=x" bash "$kScript" --bogus 2>&1)"; check "old name with the new one set is ignored" 2 $? "$kUsage"

[ "$fail" = 0 ] && echo "build_sdk self-test: all ok" || echo "build_sdk self-test: FAILED"
exit "$fail"
