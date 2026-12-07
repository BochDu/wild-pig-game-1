#!/usr/bin/env bash
set -eu
root=$(cd -- "$(dirname -- "$0")" && pwd)
build="$root/build/game"
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" --config Release --target pig
if [[ -x "$build/Release/pig" ]]; then
    exec "$build/Release/pig"
fi
exec "$build/pig"
