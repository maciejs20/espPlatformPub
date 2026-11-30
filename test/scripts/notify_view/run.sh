#!/bin/bash
# Runs the tests of the pure notifier page view (test/web/notify_view_test.js) with node, in UTC.
# Usage: test/scripts/notify_view/run.sh
# Log: none, the test prints one line per test and a total.
# Exit codes: 0 passed; 1 a test failed; 2 node missing.
set -u

command -v node > /dev/null || { echo "notify_view: node not found" >&2; exit 2; }
TZ=UTC exec node "$(dirname "$0")/../../web/notify_view_test.js"
