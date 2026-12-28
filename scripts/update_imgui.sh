#!/bin/bash
# Copies Dear ImGui from a checkout of the fork (default ../imgui) to src/imgui/. imconfig.h is erhe's own and stays.

set -e
cd "$(dirname "$0")/.."
source="${1:-../imgui}"

git ls-files src/imgui/imgui | sed 's|^src/imgui/imgui/||' | grep -v -e '^imconfig.h$' -e '\.gitignore$' | while read -r file; do
    cp "${source}/${file}" "src/imgui/imgui/${file}"
done
cp "${source}/LICENSE.txt" src/imgui/LICENSE.txt
