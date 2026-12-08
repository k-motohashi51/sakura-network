#!/bin/bash
set -euo pipefail

project_dir="$(cd "$(dirname "$0")/.." && pwd)"
launcher="${E2STUDIO:-/Applications/e2studio.app/Contents/MacOS/e2studio}"
if [[ ! -x "$launcher" ]]; then
    echo "Set E2STUDIO to the e2 studio executable." >&2
    exit 1
fi

python3 "$project_dir/tools/prepare_board.py"
python3 "$project_dir/tools/prepare_tls.py"

# A separate workspace lets the GUI keep its own workspace open.
workspace="$(mktemp -d "${TMPDIR:-/tmp}/sakura-network.XXXXXXXX")"
trap 'rm -rf "$workspace"' EXIT
touch "$workspace/build-start"

build_action=-build
if [[ -f "$project_dir/ReleaseBin/makefile" ]]; then
    build_action=-cleanBuild
fi

release="$project_dir/ReleaseBin/sakura-network"
log="$workspace/build.log"
echo "Building sakura-network/ReleaseBin..."
if ! "$launcher" -nosplash --launcher.suppressErrors -consolelog \
    -application org.eclipse.cdt.managedbuilder.core.headlessbuild \
    -data "$workspace" -import "$project_dir" "$build_action" sakura-network/ReleaseBin \
    >"$log" 2>&1 ||
    ! awk '/Build (Finished|Failed)\./ { ok = /Build Finished\.[[:space:]]+0 errors([,[:space:]]|$)/ }
           END { exit !ok }' "$log"; then
    # The generated makefile may echo environment assignments during clean.
    awk '!/^[[:space:]]*[[:alpha:]_][[:alnum:]_]*=/' "$log" >&2
    exit 1
fi
for ext in bin elf map; do
    artifact="$release.$ext"
    if [[ ! -s "$artifact" || ! "$artifact" -nt "$workspace/build-start" ]]; then
        echo "ReleaseBin did not produce a new $artifact" >&2
        exit 1
    fi
done
awk '/[*][*][*][*] Build of configuration / { building = 1 }
     building && (/warning:/ || /Build Finished\./) { print }' "$log"
echo "Firmware: $release.bin"
