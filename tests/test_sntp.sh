#!/bin/bash
set -euo pipefail

project_dir="$(cd "$(dirname "$0")/.." && pwd)"
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -I"$project_dir/src" \
    "$project_dir/tests/sntp_test.cpp" "$project_dir/src/sntp.cpp" "$project_dir/src/utc.cpp" \
    -o "$build/test"
"$build/test"
