#!/bin/bash
# Build the optional CoreAudio HAL virtual microphone bundle on macOS.
set -euo pipefail
if [[ "$(uname -s)" != "Darwin" ]]; then
    printf '%s\n' 'CoreAudio HAL driver builds only on macOS.' >&2
    exit 1
fi
DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
OUT="${1:-$DIR/build/iScreenVirtualMic.driver}"
mkdir -p "$OUT/Contents/MacOS"
clang -std=c11 -O2 -bundle -framework CoreAudio -framework CoreFoundation \
    "$DIR/IScreenAudioPlugIn.c" -o "$OUT/Contents/MacOS/iScreenVirtualMic"
printf '%s\n' "Built CoreAudio plug-in binary at $OUT/Contents/MacOS/iScreenVirtualMic"
