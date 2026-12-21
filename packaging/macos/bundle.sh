#!/bin/bash
set -euo pipefail
project=$(cd "$(dirname "$0")/../.." && pwd)
cd "$project"
qt=$(brew --prefix qtbase)
svg=$(brew --prefix qtsvg)
qsci=$(brew --prefix qscintilla2)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qt;$qsci;$svg"
cmake --build build --parallel 4
mkdir -p dist
stage=$(mktemp -d "$project/build/deploy.XXXXXX")
app="$stage/Simple IDE.app"
ditto "build/Simple IDE.app" "$app"
resources="$app/Contents/Resources"
mkdir -p "$resources/licenses"
cp LICENSE "$resources/licenses/SimpleIDE-GPL-3.0.txt"
cp third_party/libvterm/LICENSE "$resources/licenses/libvterm-MIT.txt"
cp "$qsci/LICENSE" "$resources/licenses/QScintilla-GPL-3.0.txt"
cp "$qt/sbom.spdx.json" "$resources/licenses/qtbase-sbom.spdx.json"
cp "$svg/sbom.spdx.json" "$resources/licenses/qtsvg-sbom.spdx.json"
ditto examples "$resources/examples"
ditto build/debug "$resources/debug"
"$qt/bin/macdeployqt" "$app" -always-overwrite -verbose=1 > "$stage/deploy.log" 2>&1
if grep -q '^ERROR:' "$stage/deploy.log"; then cat "$stage/deploy.log"; exit 1; fi
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"

if [[ -d "dist/Simple IDE.app" ]]; then mv "dist/Simple IDE.app" "$stage/previous.app"; fi
mv "$app" "dist/Simple IDE.app"
