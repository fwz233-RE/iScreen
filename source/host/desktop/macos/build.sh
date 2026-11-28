#!/bin/bash
# macOS 13+, Xcode Command Line Tools. Run: bash source/host/desktop/macos/build.sh
# Builds ultra-low-memory native Material Design You menu bar app (AppKit + Security + ApplicationServices, zero WKWebView).
set -euo pipefail

if [[ "$(uname -s)" != "Darwin" ]]; then
    printf '%s\n' 'This app must be built on macOS with Xcode Command Line Tools.' >&2
    exit 1
fi

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
HOST_DIR="$(cd -- "$SCRIPT_DIR/../.." && pwd)"
OUTPUT_DIR="${1:-$SCRIPT_DIR/build}"
mkdir -p -- "$OUTPUT_DIR"
OUTPUT_DIR="$(cd -- "$OUTPUT_DIR" && pwd)"
APP="$OUTPUT_DIR/iScreen.app"
rm -rf -- "$APP"

xcrun --find swiftc >/dev/null
SDK_PATH="$(xcrun --sdk macosx --show-sdk-path)"
ARCH="$(uname -m)"
case "$ARCH" in
    arm64|x86_64) ;;
    *) printf '%s\n' "Unsupported build architecture: $ARCH" >&2; exit 1 ;;
esac

STAGING="$(mktemp -d "$OUTPUT_DIR/.iscreen-build.XXXXXX")"
trap 'rm -rf -- "$STAGING"' EXIT
BUNDLE="$STAGING/iScreen.app"
mkdir -p "$BUNDLE/Contents/MacOS" "$BUNDLE/Contents/Resources"
/usr/bin/plutil -lint "$SCRIPT_DIR/Info.plist"
xcrun swiftc -swift-version 5 -parse-as-library -O \
    -sdk "$SDK_PATH" -target "${ARCH}-apple-macosx13.0" \
    -framework AppKit -framework Security -framework ApplicationServices \
    "$SCRIPT_DIR/App.swift" "$SCRIPT_DIR/WorkerController.swift" \
    -o "$BUNDLE/Contents/MacOS/iScreen"
cp "$SCRIPT_DIR/Info.plist" "$BUNDLE/Contents/Info.plist"
ln -s "$HOST_DIR" "$BUNDLE/Contents/Resources/host"
/usr/bin/codesign --force --sign - "$BUNDLE"
mv "$BUNDLE" "$APP"
printf '%s\n' "Built: $APP" "Launch: open \"$APP\""
