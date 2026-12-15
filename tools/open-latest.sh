#!/bin/bash
set -euo pipefail
project=$(cd "$(dirname "$0")/.." && pwd)
app="$project/dist/Simple IDE.app"
if [[ ! -d "$app" ]]; then
  "$project/packaging/macos/bundle.sh"
fi
CLANG_MODULE_CACHE_PATH=/tmp/simple-ide-swift-modules swift "$project/tools/close-old-instances.swift"
if [[ $# -gt 0 ]]; then
  open -a "$app" --args "$1"
else
  open -a "$app"
fi
