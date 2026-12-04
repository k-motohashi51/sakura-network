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

firmware="$project_dir/ReleaseBin/sakura-network.bin"
log="$workspace/build.log"
echo "Building sakura-network/ReleaseBin..."
if ! "$launcher" -nosplash --launcher.suppressErrors -consolelog \
    -application org.eclipse.cdt.managedbuilder.core.headlessbuild \
    -data "$workspace" -import "$project_dir" "$build_action" sakura-network/ReleaseBin \
    >"$log" 2>&1 || [[ ! -s "$firmware" || ! "$firmware" -nt "$workspace/build-start" ]]; then
    # The generated makefile may echo environment assignments during clean.
    awk '!/^[[:space:]]*[[:alpha:]_][[:alnum:]_]*=/' "$log" >&2
    echo "ReleaseBin failed to produce a new firmware image." >&2
    exit 1
fi
awk '/[*][*][*][*] Build of configuration / { building = 1 }
     building && (/warning:/ || /Build Finished\./) { print }' "$log"
echo "Firmware: $firmware"
