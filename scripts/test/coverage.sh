#!/bin/bash
# Native test coverage: runs the native unit tests in the gcov-instrumented env `native_cov`
# (platformio.ini; the plain `native` env used by test.sh is unchanged) and prints line and branch
# coverage per library in lib/<area>/<lib>, sorted ascending, plus the total. HTML report in
# build/coverage/index.html (gitignored). Excludes lib/vendor, a shared tree in platform/ (its own project and gate),
# */gen/* and test/.
# Usage (from the project root):  platform/scripts/test/coverage.sh [--diff [<base>]] [--ratchet | --ratchet-update]
#   --diff: afterwards checks the lib/ lines changed since <base> (default: merge-base with origin/main)
#   against 90 % line / 80 % branch coverage (platform/scripts/test/diff_coverage.py, project rules).
#   --ratchet: fails when a library's line or branch coverage is below the product's baseline file
#   (COVERAGE_BASELINE in project_config.py; platform/scripts/test/coverage_libs.py). --ratchet-update raises the
#   baseline to the current values (never lowers them).
# Merging: PlatformIO builds every suite in the one build dir <build_dir>/native_cov (build_dir from the
# project config, by default <workspace_dir>/build, e.g. .pio/build) and reuses the
# library objects between suites (same flags), so each suite's run adds its counters to the same .gcda
# files; old .gcda files are deleted first, and gcovr reads them all at the end.
# Runs in the product's isolated PlatformIO environment (scripts/lib/pio_env.sh: own core, pinned pio in its venv,
# lock; PIO_PRODUCT from the caller or project_config.PIO_PRODUCT). Needs gcovr: the venv's, installed into it once. Full test log: /tmp/pio-coverage.log.
# Exit code: 0 tests green and report written (and diff coverage PASS), 1 test failures, gcovr error or
# diff coverage FAIL or a ratchet drop, 2 usage/tool error or missing baseline.
set -u

# Options: --diff [<base>] (an argument after --diff that is not an option is the base revision), --ratchet or
# --ratchet-update.
readonly kUsage="usage: platform/scripts/test/coverage.sh [--diff [<base>]] [--ratchet | --ratchet-update]"
diff_mode=0
diff_base=()
ratchet_arg=()
rc_ratchet=0
while [ $# -gt 0 ]; do
  case "$1" in
    --diff)
      diff_mode=1
      if [ -n "${2:-}" ] && [ "${2#--}" = "$2" ]; then
        diff_base=(--base "$2")
        shift
      fi
      ;;
    --ratchet | --ratchet-update)
      if [ ${#ratchet_arg[@]} != 0 ]; then
        echo "$kUsage" >&2
        exit 2
      fi
      [ "$1" = --ratchet ] && ratchet_arg=(--ratchet) || ratchet_arg=(--update)
      ;;
    *)
      echo "$kUsage" >&2
      exit 2
      ;;
  esac
  shift
done

readonly kEnv=native_cov
readonly kOut=build/coverage
readonly kLog=/tmp/pio-coverage.log
kTools="$(cd "$(dirname "$0")/.." && pwd)"
readonly kTools

if [ ! -f platformio.ini ]; then
  echo "coverage.sh: run from the project root (no platformio.ini)" >&2
  exit 2
fi
PIO_PRODUCT="${PIO_PRODUCT:-$(python3 "$kTools/build/project_paths.py" --pio-product)}" || exit 2
# shellcheck source=SCRIPTDIR/../lib/pio_env.sh
source "$kTools/lib/pio_env.sh"
take_lock
readonly kPenv="$kPioVenv/bin"
# Build directory of the env: build_dir, else <workspace_dir>/build, as PlatformIO resolves them (a local
# platformio_local.ini moves workspace_dir out of the project, so .pio/build is not always the place).
kBuildRoot="$("$kPio" project config --json-output 2>/dev/null | python3 -c '
import json, os, sys
opts = dict(next((o for s, o in json.load(sys.stdin) if s == "platformio"), []))
ws = os.path.expanduser(opts.get("workspace_dir", ".pio"))
print(os.path.expanduser(opts.get("build_dir", os.path.join(ws, "build"))))
' 2>/dev/null)"
if [ -z "$kBuildRoot" ]; then
  echo "coverage.sh: cannot read the PlatformIO project config" >&2
  exit 2
fi
readonly kBuild="$kBuildRoot/$kEnv"
# gcovr of the venv; installed into it once when absent.
kGcovr="$kPenv/gcovr"
[ -x "$kGcovr" ] || "$kPenv/pip" install -q gcovr > /dev/null 2>&1
if [ ! -x "$kGcovr" ]; then
  echo "coverage.sh: gcovr not found and could not be installed" >&2
  exit 2
fi

# Stale counters from an earlier run would add up with this one.
[ -d "$kBuild" ] && find "$kBuild" -name '*.gcda' -delete
start=$SECONDS
"$kPio" test -e "$kEnv" > "$kLog" 2>&1
rc=$?
grep -E '\[(FAILED|ERRORED)\]|: (fatal )?error: ' "$kLog" | head -n 20
grep -E 'test cases:' "$kLog" | tail -n 1

mkdir -p "$kOut"
# Only project libraries count; vendor code, generated headers and tests are excluded.  Exception edges are not
# branches (op. 2026-11-02): the firmware builds without exceptions, so only the native build has them and no test
# can reach them.
if ! "$kGcovr" --root . --object-directory "$kBuild" \
    --filter 'lib/' --exclude 'lib/vendor/' --exclude 'platform/' --exclude '.*/gen/.*' --exclude 'test/' \
    --gcov-ignore-errors=no_working_dir_found --gcov-ignore-parse-errors=all --merge-mode-functions=separate \
    --exclude-throw-branches \
    --json "$kOut/coverage.json" --html-details "$kOut/index.html" > "$kOut/gcovr.log" 2>&1; then
  echo "coverage.sh: gcovr failed – see $kOut/gcovr.log" >&2
  exit 1
fi

# Per-library table (with --ratchet / --ratchet-update also the per-library baseline step) from the gcovr JSON.
python3 "$(dirname "$0")/coverage_libs.py" --json "$kOut/coverage.json" "${ratchet_arg[@]}"
lrc=$?
[ "$lrc" = 2 ] && exit 2
[ "$lrc" != 0 ] && rc_ratchet=1
echo "HTML: $kOut/index.html  time: $((SECONDS - start)) s"
# Diff coverage runs even after test failures so the numbers are visible; any failure gives exit 1.
if [ "$diff_mode" = 1 ]; then
  python3 "$(dirname "$0")/diff_coverage.py" --json "$kOut/coverage.json" "${diff_base[@]}"
  drc=$?
  [ "$drc" = 2 ] && exit 2
  [ "$drc" != 0 ] && rc=1
fi
[ "$rc_ratchet" = 1 ] && rc=1
exit "$rc"
