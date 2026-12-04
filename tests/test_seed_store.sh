#!/bin/bash
set -euo pipefail

project_dir="$(cd "$(dirname "$0")/.." && pwd)"
python3 "$project_dir/tools/prepare_tls.py"
lib="$project_dir/vendor/mbedtls-3.6.8"
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT
for module in md sha256 sha512 platform platform_util; do
    cc -std=c99 -O1 -I"$project_dir" -I"$lib/include" -c "$lib/library/$module.c" -o "$build/$module.o"
done
c++ -std=c++17 -I"$project_dir" -I"$project_dir/src" -I"$lib/include" \
    "$project_dir/tests/seed_store_test.cpp" "$project_dir/src/seed_store.cpp" "$build"/*.o -o "$build/test"
"$build/test"
c++ -std=c++17 -I"$project_dir" -I"$project_dir/src" -I"$lib/include" \
    "$project_dir/tests/credential_store_test.cpp" "$project_dir/src/credential_store.cpp" \
    "$project_dir/src/site_config.cpp" "$project_dir/src/portal_login.cpp" "$build"/*.o -o "$build/test-credentials"
"$build/test-credentials"
