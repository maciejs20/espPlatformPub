#!/bin/bash
# Runs the tests of the page text hook of the shared page scripts (test/web/page_texts_test.js) with node.
# Usage: test/scripts/page_texts/run.sh
# Log: none, the test prints its failures and a total.
# Exit codes: 0 passed; 1 a test failed; 2 node missing.
set -u

command -v node > /dev/null || { echo "page_texts: node not found" >&2; exit 2; }
exec node "$(dirname "$0")/../../web/page_texts_test.js"
