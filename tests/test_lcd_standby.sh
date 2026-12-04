#!/bin/bash
set -euo pipefail

project_dir="$(cd "$(dirname "$0")/.." && pwd)"
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -I"$project_dir/tests/lcd_stubs" -I"$project_dir/src" \
    "$project_dir/tests/lcd_standby_test.cpp" "$project_dir/src/lcd_status.cpp" \
    "$project_dir/src/board_controls.cpp" -o "$build/test"
"$build/test"
