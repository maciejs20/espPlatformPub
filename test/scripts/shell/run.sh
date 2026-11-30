#!/bin/bash
# Runs the tests of the page shell (test/web/shell_test.js) with node.
# Usage: test/scripts/shell/run.sh
# Log: none, the test prints its failures and a total.
# Exit codes: 0 passed; 1 a test failed; 2 node missing.
set -u

command -v node > /dev/null || { echo "shell: node not found" >&2; exit 2; }
exec node "$(dirname "$0")/../../web/shell_test.js"
