#!/bin/bash
# Builds every target env of the multi-board build one after another and prints one summary line per env.
#
#   bash platform/scripts/build/build_all.sh [--tier <1|2|3>] [--list]
#
# --tier N   builds only the envs whose tier is <= N. The tier of an env is its option custom_build_tier = 1|2|3 in
#            board.ini (also inherited through extends); an env without the option is tier 1. Each skipped env prints
#            one line "SKIP <env> tier <t> > <N>". A value other than 1, 2, 3 in the option or after --tier is an
#            error (exit 2, the env is named). Without --tier every env builds.
# --list     prints the envs that would build (one name per line, a SKIP line in the place of a skipped env) and exits 0 without building or
#            taking the lock.
#
# Target envs: every [env:...] of the board.ini files except the -ota (upload only) and -test (Unity tests)
# envs. Never two pio at once (project rules): the builds run sequentially under the lock of the product's isolated
# PlatformIO environment (scripts/lib/pio_env.sh: own core and pio, never ~/.platformio of the IDE). Full log per env: $TMPDIR/pio-<env>.log (default /tmp).
# After each build the httpd stack frames are checked (platform/scripts/build/check_stack_frames.py) and an env without
# the feature wifi must not link the Wi-Fi driver (platform/scripts/build/check_wifi_link.py).
# After all builds the complexity check runs once (platform/scripts/build/check_complexity.py, lizard, CCN <= 18, C++
# and page JavaScript).
# With ccache (platform/scripts/build/ccache_setup.py) every env line ends with its cache hits and misses, and a total
# line
# follows the builds; without ccache these parts are left out.
# A successful build with warnings in project code (vendor and framework paths filtered out, like the skill build.sh)
# is reported as WARN; a successful build without firmware.elf in its set bin/<lite|full|tfbus>/<env>/<version>/
# (version of the first CHANGELOG.md header, platform/scripts/build/bin_layout.py) as FAIL (frame check not run).
# Exit code: 2 usage error or bad tier value; 0 only when every build succeeds without project warnings and every frame and complexity check passes.

set -u
# Directory of this script and its siblings; the data of the build comes from the project directory (project_paths.py).
kTools="$(cd "$(dirname "$0")" && pwd)"
kProject="$(python3 "$kTools/project_paths.py")" || exit 2
cd "$kProject" || exit 2

# Prints the usage text on stderr and exits 2.
usage()
{
  echo "usage: build_all.sh [--tier <1|2|3>] [--list]" >&2
  exit 2
}

kTier=""
kListOnly=0
while [ $# -gt 0 ]; do
  case "$1" in
    --tier)
      [ $# -ge 2 ] || usage
      case "$2" in 1|2|3) kTier="$2" ;; *) usage ;; esac
      shift 2
      ;;
    --list)
      kListOnly=1
      shift
      ;;
    *) usage ;;
  esac
done

# Env names of every board.ini of the project (project_config.BOARDS_DIR), without the upload and test envs, limited
# to tier <= kTier when --tier is given (custom_build_tier, board_features.py --list-tiers). A skipped env prints its
# SKIP line instead of its name; a bad tier value makes the caller exit with 2.
list_envs()
{
  local tiers env tier
  tiers="$(python3 "$kTools/board_features.py" --list-tiers)" || return 2
  while read -r env tier; do
    case "$env" in *-ota | *-test | "") continue ;; esac
    if [ -n "$kTier" ] && [ "$tier" -gt "$kTier" ]; then
      echo "SKIP $env tier $tier > $kTier"
    else
      echo "$env"
    fi
  done <<< "$tiers"
}

# Selected envs and SKIP lines, computed once.
kSelection="$(list_envs)" || exit 2
if [ "$kListOnly" = 1 ]; then
  [ -z "$kSelection" ] || echo "$kSelection"
  exit 0
fi
printf '%s\n' "$kSelection" | grep '^SKIP ' || true
kEnvs="$(printf '%s\n' "$kSelection" | grep -v '^SKIP ' || true)"

# Isolated PlatformIO environment of the product (own core, pinned pio, lock; scripts/lib/pio_env.sh). The caller's
# PIO_PRODUCT wins over project_config.PIO_PRODUCT.
PIO_PRODUCT="${PIO_PRODUCT:-$(python3 "$kTools/project_paths.py" --pio-product)}" || exit 2
# shellcheck source=SCRIPTDIR/../lib/pio_env.sh
source "$kTools/../lib/pio_env.sh"
take_lock

# Warning lines outside project code (framework, vendored Lua, PlatformIO packages); same filter as the skill build.sh.
kWarnSkip='framework-arduino|/lib/vendor/lua/|/lib[0-9a-f]{3}/lua/|\.platformio/packages'

# Prints "<hits> <misses>" of the compiler cache, empty when ccache is not used.
cache_stats()
{
  python3 "$kTools/ccache_setup.py" stats 2>/dev/null
}

# Prints " ccache <hits> hit <misses> miss" between the counters "$1" (before) and "$2" (after), empty without them.
cache_delta()
{
  [ -n "$1" ] && [ -n "$2" ] || return 0
  local h0 m0 h1 m1
  read -r h0 m0 <<< "$1"
  read -r h1 m1 <<< "$2"
  echo "  ccache $((h1 - h0)) hit $((m1 - m0)) miss"
}

# Firmware version of this build (first CHANGELOG.md header): every env writes its set under this version.
version="$(python3 "$kTools/bin_layout.py" version)" || exit 2
status=0
first_stats="$(cache_stats)"
for env in $kEnvs; do
  log="${TMPDIR:-/tmp}/pio-${env}.log"
  before="$(cache_stats)"
  if "$kPio" run -e "$env" >"$log" 2>&1; then
    cache="$(cache_delta "$before" "$(cache_stats)")"
    # RAM/Flash lines of the PlatformIO size report.
    ram="$(grep -m1 '^RAM:' "$log" | sed 's/.*used \([0-9]*\) bytes.*/\1/')"
    flash="$(grep -m1 '^Flash:' "$log" | sed 's/.*used \([0-9]*\) bytes.*/\1/')"
    # Project warnings: the filter of the skill build.sh (vendor Lua, framework and package paths excluded).
    warns="$(grep -E 'warning:' "$log" | grep -vE "$kWarnSkip")"
    if [ -n "$warns" ]; then
      echo "WARN  $env  $(printf '%s\n' "$warns" | wc -l) warnings in project code ($log)$cache"
      printf '%s\n' "$warns" | head -5
      status=1
    else
      echo "OK    $env  RAM ${ram:-?} B  Flash ${flash:-?} B  ($log)$cache"
    fi
    # httpd stack: no web:: function frame above 2 KB (Z-540); every env writes bin/<variant>/<env>/<version>/
    # (copy_bins.py).
    set_dir="$(python3 "$kTools/bin_layout.py" path "$env" "$version")"
    if [ -z "$set_dir" ] || [ ! -f "$set_dir/firmware.elf" ]; then
      echo "FAIL  $env  no ${set_dir:-bin/<variant>/$env/$version}/firmware.elf (frame check not run)"
      status=1
    else
      if ! python3 "$kTools/check_stack_frames.py" "$set_dir/firmware.elf"; then
        status=1
      fi
      # A board without Wi-Fi links no Wi-Fi driver (0.37.2, check_wifi_link.py).
      if ! python3 "$kTools/check_wifi_link.py" "$env" "$set_dir/firmware.elf"; then
        status=1
      fi
    fi
  else
    echo "FAIL  $env  ($log)"
    status=1
  fi
done
total="$(cache_delta "$first_stats" "$(cache_stats)")"
[ -z "$total" ] || echo "TOTAL$total"
# Complexity gate of the sources (independent of the env); skipped with a note when lizard is missing.
if ! python3 "$kTools/check_complexity.py"; then
  status=1
fi
exit $status
