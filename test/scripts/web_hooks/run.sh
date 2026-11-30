#!/bin/bash
# Runs the tests of the product hooks of the shared page scripts (test/web/web_hooks_test.js) with node.
# Usage: test/scripts/web_hooks/run.sh
# Log: none, the test prints its failures and a total.
# Exit codes: 0 passed; 1 a test failed; 2 node missing.
set -u

command -v node > /dev/null || { echo "web_hooks: node not found" >&2; exit 2; }
exec node "$(dirname "$0")/../../web/web_hooks_test.js"
