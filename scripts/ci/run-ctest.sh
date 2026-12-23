#!/usr/bin/env bash
# Run the named CTest tests, and fail if any is not registered or is skipped: ctest itself exits 0 in both cases.
# usage: run-ctest.sh TEST_DIR TEST_NAME...
set -eo pipefail

dir=$1
shift
re="^($(IFS='|'; echo "$*"))$"
n=$(ctest --test-dir "$dir" -N -R "$re" | sed -n 's/^Total Tests: //p')
[ "$n" = "$#" ] || { echo "expected $# tests registered ($*), found $n"; exit 1; }
log=$(mktemp)
trap 'rm -f "$log"' EXIT
ctest --test-dir "$dir" -R "$re" --output-on-failure --no-tests=error | tee "$log"
if grep -Eq 'Skipped|Not Run' "$log"; then
  echo "a test was skipped or did not run"; exit 1
fi
