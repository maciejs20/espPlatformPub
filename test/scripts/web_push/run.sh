#!/bin/bash
# Runs the tests of the shared status push of the page (test/web/push_test.js) with node.
# Usage: test/scripts/web_push/run.sh
# Log: none, the test prints one line per test and a total.
# Exit codes: 0 passed; 1 a test failed; 2 node missing.
set -u

command -v node > /dev/null || { echo "web_push: node not found" >&2; exit 2; }
exec node "$(dirname "$0")/../../web/push_test.js"
