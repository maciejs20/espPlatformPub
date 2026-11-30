#!/bin/sh
# Self-test of the flash set (platform/scripts/build/flash_set.py): a generated upload.sh run with
# platform/scripts/flash/flash.py against a fake esptool (test_upload.py beside this file).
# Usage: test/scripts/flash_set/run.sh (any directory). Log: none, unittest output on stderr.
# Exit codes: 0 all passed; 1 a case failed; 2 python3 missing.
set -u

command -v python3 > /dev/null || { echo "flash_set: python3 not found" >&2; exit 2; }
cd "$(dirname "$0")" || exit 2
python3 test_upload.py || exit 1
