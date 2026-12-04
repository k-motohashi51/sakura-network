#!/bin/bash
set -euo pipefail

project_dir="$(cd "$(dirname "$0")/.." && pwd)"
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -I"$project_dir/src" \
    "$project_dir/tests/http_response_test.cpp" "$project_dir/src/http_response.cpp" -o "$build/test"
"$build/test"
c++ -std=c++17 -Wall -Wextra -Werror -I"$project_dir/src" \
    "$project_dir/tests/portal_login_test.cpp" "$project_dir/src/portal_login.cpp" \
    "$project_dir/src/http_response.cpp" -o "$build/portal-login"
"$build/portal-login"
