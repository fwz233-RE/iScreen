#!/bin/bash
# macOS 13+, Xcode Command Line Tools and Python 3.9+. Run: bash source/host/desktop/macos/build.sh
# Builds the AppKit menu bar app and stages the Python dependency inside the bundle.
set -euo pipefail

if [[ "$(uname -s)" != "Darwin" ]]; then
    printf '%s\n' 'This app must be built on macOS with Xcode Command Line Tools.' >&2
    exit 1
fi

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
HOST_DIR="$(cd -- "$SCRIPT_DIR/../.." && pwd)"
if [[ "${1:-}" == --run ]]; then
    LAUNCH=1
    shift
else
    LAUNCH=0
fi
if (( $# > 1 )); then
    printf '%s\n' "Usage: $0 [--run] [output-directory]" >&2
    exit 2
fi
OUTPUT_DIR="${1:-$SCRIPT_DIR/build}"
mkdir -p -- "$OUTPUT_DIR"
OUTPUT_DIR="$(cd -- "$OUTPUT_DIR" && pwd)"
APP="$OUTPUT_DIR/iScreen.app"
PYTHON="${ISCREEN_PYTHON:-python3}"
CODESIGN_IDENTITY="${ISCREEN_CODESIGN_IDENTITY:--}"
if [[ "$CODESIGN_IDENTITY" == - ]]; then
    printf '%s\n' \
        'Warning: ad-hoc signing does not provide a stable signing identity across rebuilds.' \
        'Accessibility/TCC and Keychain approvals may need to be granted again. Set ISCREEN_CODESIGN_IDENTITY to a real signing identity and keep /Applications/iScreen.app as the fixed install location.' >&2
fi
if ! "$PYTHON" -I -c 'import sys, pip; raise SystemExit(sys.version_info < (3, 9))'; then
    printf '%s\n' 'Install Python 3.9+ with pip or set ISCREEN_PYTHON to its executable.' >&2
    exit 1
fi

BRIDGE_BUNDLE="${ISCREEN_BRIDGE_BUNDLE:-$SCRIPT_DIR/build/bridge}"
if [[ ! -x "$BRIDGE_BUNDLE/bin/iscreen_bao_bridge" || ! -f "$BRIDGE_BUNDLE/lib/libbao_iroh.dylib" ]]; then
    printf '%s\n' 'Missing standalone BaoCode bridge. Run build-bridge.py first, or set ISCREEN_BRIDGE_BUNDLE to its output.' >&2
    exit 1
fi
"$BRIDGE_BUNDLE/bin/iscreen_bao_bridge" --self-check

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
mkdir -p "$BUNDLE/Contents/MacOS" "$BUNDLE/Contents/Resources/python"
"$PYTHON" -I -m pip --isolated --disable-pip-version-check install \
    --no-deps --only-binary=:all: --require-hashes --no-compile \
    --target "$BUNDLE/Contents/Resources/python" -r "$SCRIPT_DIR/requirements.txt"
/usr/bin/plutil -lint "$SCRIPT_DIR/Info.plist"
xcrun swiftc -swift-version 5 -parse-as-library -O \
    -sdk "$SDK_PATH" -target "${ARCH}-apple-macosx13.0" \
    -framework AppKit -framework Security -framework WebKit -framework ApplicationServices -framework ServiceManagement -framework CoreAudio \
    "$SCRIPT_DIR/App.swift" "$SCRIPT_DIR/AppLifecycle.swift" "$SCRIPT_DIR/SharedWebView.swift" "$SCRIPT_DIR/WorkerController.swift" \
    "$SCRIPT_DIR/BalanceController.swift" "$SCRIPT_DIR/LoginItem.swift" "$SCRIPT_DIR/NotificationCenterReader.swift" \
    "$SCRIPT_DIR/CoreAudioDevices.swift" "$SCRIPT_DIR/AppIconHalftone.swift" "$SCRIPT_DIR/MicDriverManager.swift" \
    -o "$BUNDLE/Contents/MacOS/iScreen"
cp "$SCRIPT_DIR/Info.plist" "$BUNDLE/Contents/Info.plist"
RESOURCES="$BUNDLE/Contents/Resources"
cp -R "$BRIDGE_BUNDLE" "$RESOURCES/bridge"
# Sign inside-out, modifying only the staged copy of the standalone bridge.
for library in "$RESOURCES/bridge/lib/"*.dylib; do
    [[ -f "$library" ]] || continue
    /usr/bin/codesign --force --sign "$CODESIGN_IDENTITY" "$library"
    /usr/bin/codesign --verify --strict "$library"
done
# Keep Dart's existing executable entitlements/signing flags when changing identity.
/usr/bin/codesign --force --sign "$CODESIGN_IDENTITY" \
    --preserve-metadata=entitlements,flags "$RESOURCES/bridge/bin/iscreen_bao_bridge"
/usr/bin/codesign --verify --strict "$RESOURCES/bridge/bin/iscreen_bao_bridge"
"$RESOURCES/bridge/bin/iscreen_bao_bridge" --self-check
mkdir -p "$RESOURCES/host" "$RESOURCES/embedded/include" "$RESOURCES/ui" "$RESOURCES/mic"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -target "${ARCH}-apple-macosx13.0" -isysroot "$SDK_PATH" \
    -framework CoreAudio -framework CoreFoundation -framework CoreGraphics \
    "$SCRIPT_DIR/MicOutput.c" -o "$RESOURCES/mic/iscreen-mic-output"
/usr/bin/codesign --force --sign "$CODESIGN_IDENTITY" "$RESOURCES/mic/iscreen-mic-output"
/usr/bin/codesign --verify --strict "$RESOURCES/mic/iscreen-mic-output"
# The standalone driver builder signs ad hoc; re-sign its bundled output with the
# app identity without changing that script or installing the driver.
bash "$SCRIPT_DIR/VirtualMicDriver/build-driver.sh" "$RESOURCES/mic/iScreenVirtualMic.driver"
/usr/bin/codesign --force --sign "$CODESIGN_IDENTITY" "$RESOURCES/mic/iScreenVirtualMic.driver"
/usr/bin/codesign --verify --strict "$RESOURCES/mic/iScreenVirtualMic.driver"
cp "$SCRIPT_DIR/VirtualMicDriver/install-driver.sh" "$RESOURCES/mic/install-driver.sh"
chmod +x "$RESOURCES/mic/install-driver.sh"
UI_DIR="$HOST_DIR/../shared/ui"
cp "$UI_DIR/index.html" "$UI_DIR/styles.css" "$UI_DIR/app.js" "$UI_DIR/m3-tokens.json" "$RESOURCES/ui/"
for module in desktop_worker device_usb icon_morph macos_mic macos_usb notification_scanner rule_engine virtual_mic voice_api voice_desktop; do
    cp "$HOST_DIR/$module.py" "$RESOURCES/host/"
done
cp "$HOST_DIR/../embedded/include/iscreen_card_assets.h" "$RESOURCES/embedded/include/"
find "$RESOURCES/python" -type d -name __pycache__ -prune -exec rm -rf -- {} +
/usr/bin/codesign --force --sign "$CODESIGN_IDENTITY" "$BUNDLE"
/usr/bin/codesign --verify --strict "$BUNDLE"
# Leave the previous bundle alone until compilation and signing are complete.
if [[ -e "$APP" || -L "$APP" ]]; then
    if [[ -L "$APP" || ! -d "$APP" ]] ||
        [[ "$(/usr/libexec/PlistBuddy -c 'Print CFBundleIdentifier' "$APP/Contents/Info.plist" 2>/dev/null)" != dev.iscreen.desktop ]]; then
        printf 'Refusing to replace a non-iScreen bundle: %s\n' "$APP" >&2
        exit 1
    fi
    mv "$APP" "$STAGING/previous.app"
fi
if ! mv "$BUNDLE" "$APP"; then
    if [[ -d "$STAGING/previous.app" ]]; then
        mv "$STAGING/previous.app" "$APP"
    fi
    exit 1
fi
printf '%s\n' "Built: $APP" "Launch: open \"$APP\""
if (( LAUNCH )); then
    /usr/bin/open -a "$APP" --args --settings
fi
