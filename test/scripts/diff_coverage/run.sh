#!/bin/bash
# Self-test of platform/scripts/test/diff_coverage.py on a fake gcovr JSON and fake diffs.
# Expected: fixture.diff -> foo.cpp 3 lines (13 non-code ignored, vendor excluded), 2/3 hit, branches 2/2
# (duplicate records of line 10 merged) -> FAIL on lines; changing only line 12 -> PASS; a lib/ file
# without coverage data -> FAIL. Usage: platform/test/scripts/diff_coverage/run.sh (from the project root). Exit 0 = ok.
set -u
dir="$(dirname "$0")"
py="$dir/../../../scripts/test/diff_coverage.py"
fail=0
check() { # name, expected exit code, expected text, args...
  local name="$1" want="$2" text="$3"; shift 3
  out="$(python3 "$py" --json "$dir/fixture.json" "$@")"; rc=$?
  if [ "$rc" != "$want" ] || ! grep -qF -- "$text" <<< "$out"; then
    echo "FAIL $name (rc $rc)"; echo "$out"; fail=1
  else echo "ok   $name"; fi
}
check "mixed lines fail" 1 "TOTAL                                                          3   66.7     2  100.0" --diff-file "$dir/fixture.diff"
sed 's/@@ -9,0 +10,4 @@/@@ -11,0 +12 @@/' "$dir/fixture.diff" > "${TMPDIR:-/tmp}/dc_pass.diff"
check "covered line passes" 0 "diff coverage PASS" --diff-file "${TMPDIR:-/tmp}/dc_pass.diff"
check "no data fails" 1 "no data" --diff-file "$dir/fixture_nodata.diff"
exit "$fail"
