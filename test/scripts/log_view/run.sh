#!/bin/bash
# Runs the tests of the log view's time column (test/web/log_test.js) with node.
# Usage: test/scripts/log_view/run.sh
# Log: none, the test prints its failures and a total.
# Exit codes: 0 passed; 1 a test failed; 2 node missing.
set -u

command -v node > /dev/null || { echo "log_view: node not found" >&2; exit 2; }
exec node "$(dirname "$0")/../../web/log_test.js"
