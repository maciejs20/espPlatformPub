#!/bin/sh
# Self-test of platform/scripts/build/check_status_codes.py against the fixtures beside this file: a clean tree passes,
# a tree with codes missing from the table fails naming each one with its line, a missing directory is a usage error.
# Usage: test/scripts/check_status_codes/run.sh (any directory). Log: none.
# Exit codes: 0 all passed; 1 a case failed; 2 python3 missing.
set -u

command -v python3 > /dev/null || { echo "check_status_codes: python3 not found" >&2; exit 2; }
cd "$(dirname "$0")" || exit 2
readonly kCheck=../../../scripts/build/check_status_codes.py
fails=0

# Compares the output and exit code of one run with the expected ones; prints OK or FAIL.
expect()
{
  name=$1 want_rc=$2 want_out=$3
  shift 3
  out=$(python3 "$kCheck" --table table.cpp "$@" 2>&1)
  rc=$?
  if [ "$rc" = "$want_rc" ] && [ "$out" = "$want_out" ]; then
    echo "OK $name"
  else
    echo "FAIL $name: rc $rc, output:"
    echo "$out"
    fails=$((fails + 1))
  fi
}

expect clean 0 "3 status codes sent, 0 without a status line" ok
expect missing 1 "FAIL 201: sent at bad/handler.cpp:5 without a status line in web_http_status
FAIL 418: sent at bad/handler.cpp:7 without a status line in web_http_status
3 status codes sent, 2 without a status line" bad
expect no_dir 2 "check_status_codes: not a directory: nowhere" nowhere
echo "3 cases, $fails failed"
[ "$fails" = 0 ]
