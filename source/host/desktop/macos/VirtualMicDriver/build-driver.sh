#!/bin/bash
# Build the optional CoreAudio HAL virtual microphone bundle on macOS.
set -euo pipefail
if [[ "$(uname -s)" != "Darwin" ]]; then
    printf '%s\n' 'CoreAudio HAL driver builds only on macOS.' >&2
    exit 1
fi
DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if (( $# > 1 )); then
    printf '%s\n' "Usage: $0 [new-output-path.driver]" >&2
    exit 2
fi
OUT="${1:-$DIR/../build/iScreenVirtualMic.driver}"
if [[ "$OUT" != *.driver || -e "$OUT" || -L "$OUT" ]]; then
    printf '%s\n' 'Supply a new .driver output path; existing bundles are not overwritten.' >&2
    exit 2
fi
PARENT="$(dirname -- "$OUT")"
mkdir -p -- "$PARENT"
PARENT="$(cd -- "$PARENT" && pwd)"
STAGING="$(mktemp -d "$PARENT/.iscreen-hal.XXXXXX")"
trap 'rm -rf -- "$STAGING"' EXIT
BUNDLE="$STAGING/$(basename -- "$OUT")"
mkdir -p "$BUNDLE/Contents/MacOS"
/usr/bin/plutil -lint "$DIR/Info.plist"
cp "$DIR/Info.plist" "$BUNDLE/Contents/Info.plist"
# A content-derived version lets the app detect a stale installed driver without
# depending on the ad-hoc signature, which changes on every build.
DRIVER_VERSION="$(/bin/cat "$DIR/IScreenAudioPlugIn.c" "$DIR/Info.plist" |
    /usr/bin/shasum -a 256 | /usr/bin/cut -c1-16)"
/usr/bin/plutil -replace CFBundleVersion -string "$DRIVER_VERSION" "$BUNDLE/Contents/Info.plist"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -bundle -mmacosx-version-min=13.0 \
    -framework CoreAudio -framework CoreFoundation \
    "$DIR/IScreenAudioPlugIn.c" -o "$BUNDLE/Contents/MacOS/iScreenVirtualMic"
/usr/bin/codesign --force --sign - "$BUNDLE"
/usr/bin/codesign --verify --strict "$BUNDLE"
# Never descend into an existing bundle if another build wins the race.
/bin/mv -hn "$BUNDLE" "$OUT"
[[ ! -e "$BUNDLE" ]] || { printf '%s\n' "Output already exists: $OUT" >&2; exit 1; }
printf '%s\n' "Built (not installed): $OUT"
