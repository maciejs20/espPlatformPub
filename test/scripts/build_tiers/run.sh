#!/bin/bash
# Self-test of build_all.sh --tier and --list (env selection by custom_build_tier) on a temporary project built from the
# fixture product: key missing, 1, 2, 3 (also inherited through extends), bad value, no option, bad --tier values.
# Usage: test/scripts/build_tiers/run.sh (any directory). Log: none, one line per failed case and a total.
# Exit codes: 0 all passed; 1 a case failed.
set -u

root="$(cd "$(dirname "$0")/../../.." && pwd)"
script="$root/scripts/build/build_all.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0
total=0

# Project with the fixture's product data (project_config runs the fixture file) and the board.ini of the case in $1.
make_project()
{
  local dir="$tmp/$1"
  mkdir -p "$dir/scripts/build" "$dir/fixture/src/bsp/boards/b"
  printf 'import runpy\nglobals().update(runpy.run_path("%s"))\n' \
    "$root/fixture/scripts/build/project_config.py" > "$dir/scripts/build/project_config.py"
  : > "$dir/platformio.ini"
  cat > "$dir/fixture/src/bsp/boards/b/board.ini"
  echo "$dir"
}

# Runs build_all.sh with the arguments after $1 (a project dir); prints stdout+stderr, then "rc=<code>".
run_case()
{
  local dir="$1"; shift
  local out rc
  out="$(PROJECT_DIR="$dir" bash "$script" "$@" 2>&1)"; rc=$?
  printf '%s\nrc=%s' "$out" "$rc"
}

# Compares the output of one case with the expected text.
check()
{
  local name="$1" want="$2" got="$3"
  total=$((total + 1))
  if [ "$got" != "$want" ]; then
    echo "FAIL $name: got [$got] want [$want]"
    fail=$((fail + 1))
  fi
}

good="$(make_project good << 'INI'
[env:a-none]
[env:a-one]
custom_build_tier = 1
[env:a-two]
custom_build_tier = 2
[env:a-three]
custom_build_tier = 3
[env:a-three-ota]
custom_build_tier = 3
[env:a-two-test]
[env:a-child]
extends = env:a-three
INI
)"
bad="$(make_project bad << 'INI'
[env:ok]
[env:broken]
custom_build_tier = 4
INI
)"

check "no option lists all but ota and test" \
  $'a-none\na-one\na-two\na-three\na-child\nrc=0' "$(run_case "$good" --list)"
check "tier 1" \
  $'a-none\na-one\nSKIP a-two tier 2 > 1\nSKIP a-three tier 3 > 1\nSKIP a-child tier 3 > 1\nrc=0' \
  "$(run_case "$good" --tier 1 --list)"
check "tier 2" \
  $'a-none\na-one\na-two\nSKIP a-three tier 3 > 2\nSKIP a-child tier 3 > 2\nrc=0' \
  "$(run_case "$good" --list --tier 2)"
check "tier 3" $'a-none\na-one\na-two\na-three\na-child\nrc=0' "$(run_case "$good" --tier 3 --list)"
check "bad key names the env" \
  $'board_features: env:broken: custom_build_tier \'4\' is not 1, 2 or 3\nrc=2' "$(run_case "$bad" --list)"
check "bad key also with --tier" \
  $'board_features: env:broken: custom_build_tier \'4\' is not 1, 2 or 3\nrc=2' "$(run_case "$bad" --tier 1 --list)"
usage_text='usage: build_all.sh [--tier <1|2|3>] [--list]'
check "tier 4" "$usage_text"$'\nrc=2' "$(run_case "$good" --tier 4)"
check "tier 0" "$usage_text"$'\nrc=2' "$(run_case "$good" --tier 0)"
check "tier text" "$usage_text"$'\nrc=2' "$(run_case "$good" --tier x)"
check "tier without value" "$usage_text"$'\nrc=2' "$(run_case "$good" --tier)"
check "unknown option" "$usage_text"$'\nrc=2' "$(run_case "$good" --bogus)"

echo "build_tiers: $total cases, $fail failed"
[ "$fail" = 0 ]
