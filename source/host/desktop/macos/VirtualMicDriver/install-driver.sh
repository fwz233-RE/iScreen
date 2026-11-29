#!/bin/bash
# Install or update the bundled HAL virtual microphone. Run as root: sudo bash install-driver.sh
# --check compares the installed copy without installing. Never touches audio defaults.
set -euo pipefail
if [[ "$(uname -s)" != "Darwin" ]]; then
    printf '%s\n' 'CoreAudio HAL drivers install only on macOS.' >&2
    exit 1
fi
DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BUNDLE_ID="dev.iscreen.virtual-mic"
INSTALLED="/Library/Audio/Plug-Ins/HAL/iScreenVirtualMic.driver"
CHECK=0
if [[ "${1:-}" == --check ]]; then
    CHECK=1
    shift
fi
if (( $# > 1 )); then
    printf '%s\n' "Usage: $0 [--check] [/path/to/iScreenVirtualMic.driver]" >&2
    exit 2
fi
DEFAULT_SOURCE="$DIR/iScreenVirtualMic.driver"
if [[ ! -d "$DEFAULT_SOURCE" ]]; then
    DEFAULT_SOURCE="$DIR/../build/iScreen.app/Contents/Resources/mic/iScreenVirtualMic.driver"
fi
SOURCE="${1:-$DEFAULT_SOURCE}"
if [[ ! -d "$SOURCE" || -L "$SOURCE" ]]; then
    printf 'Missing driver bundle: %s\n' "$SOURCE" >&2
    printf '%s\n' 'Build the app first, or pass the .driver path explicitly.' >&2
    exit 1
fi
SOURCE="$(cd -- "$SOURCE" && pwd)"
verify() {
    /usr/bin/plutil -lint "$1/Contents/Info.plist" >/dev/null
    [[ "$(/usr/bin/plutil -extract CFBundleIdentifier raw "$1/Contents/Info.plist")" == "$BUNDLE_ID" ]] ||
        { printf 'Not an iScreen driver bundle: %s\n' "$1" >&2; return 1; }
    /usr/bin/codesign --verify --strict "$1" 2>/dev/null ||
        { printf 'Invalid signature: %s\n' "$1" >&2; return 1; }
}
verify "$SOURCE"
if (( ! CHECK )); then
    if [[ "$(id -u)" -ne 0 ]]; then
        printf '%s\n' "Installing needs administrator rights: sudo bash $0" >&2
        exit 1
    fi
    # Serialize installers before checking or moving the installed bundle.
    # Keep the inode stable; the kernel releases the lock even after SIGKILL.
    LOCK="/private/var/run/iscreen-mic-install.lockfile"
    exec 9>"$LOCK"
    if ! /usr/bin/lockf -t 0 9; then
        printf '%s\n' 'Another driver installation is in progress.' >&2
        exit 1
    fi
    STAGING=""
    BACKUP=""
    MOVED_PREVIOUS=0
    cleanup() {
        local status=$?
        trap - EXIT HUP INT TERM
        if (( MOVED_PREVIOUS )) && [[ -d "$BACKUP" && ! -e "$INSTALLED" && ! -L "$INSTALLED" ]]; then
            /bin/mv -- "$BACKUP" "$INSTALLED" || status=1
        fi
        if [[ -n "$STAGING" ]]; then /bin/rm -rf -- "$STAGING" || status=1; fi
        exit "$status"
    }
    trap cleanup EXIT
    trap 'exit 129' HUP
    trap 'exit 130' INT
    trap 'exit 143' TERM
fi
if [[ ! -e "$INSTALLED" && ! -L "$INSTALLED" ]]; then
    if (( CHECK )); then
        printf '%s\n' "Not installed: $INSTALLED（Core Audio 看不到 iScreen 麦克风）"
        exit 0
    fi
elif [[ -d "$INSTALLED" && ! -L "$INSTALLED" ]] &&
     [[ "$(/usr/bin/plutil -extract CFBundleIdentifier raw "$INSTALLED/Contents/Info.plist" 2>/dev/null || true)" == "$BUNDLE_ID" ]]; then
    if (( CHECK )); then
        SOURCE_VERSION="$(/usr/bin/plutil -extract CFBundleVersion raw "$SOURCE/Contents/Info.plist" 2>/dev/null || true)"
        INSTALLED_VERSION="$(/usr/bin/plutil -extract CFBundleVersion raw "$INSTALLED/Contents/Info.plist" 2>/dev/null || true)"
        if [[ -n "$SOURCE_VERSION" && "$SOURCE_VERSION" == "$INSTALLED_VERSION" ]]; then
            printf 'Installed driver matches bundled content version %s.\n' "$SOURCE_VERSION"
        elif /usr/bin/diff -qr "$SOURCE" "$INSTALLED" >/dev/null 2>&1; then
            printf '%s\n' 'Installed driver is byte-identical to the bundled copy.'
        else
            printf 'Installed driver version %s differs from bundled %s; run without --check to update.\n' \
                "${INSTALLED_VERSION:-unknown}" "${SOURCE_VERSION:-unknown}"
        fi
        exit 0
    fi
else
    printf 'Refusing to replace a non-iScreen bundle: %s\n' "$INSTALLED" >&2
    exit 1
fi
if (( CHECK )); then
    exit 0
fi
# Prepare and verify a complete replacement before moving the installed driver.
STAGING="$(mktemp -d /Library/Audio/Plug-Ins/HAL/.iscreen-install.XXXXXX)"
REPLACEMENT="$STAGING/iScreenVirtualMic.driver"
/bin/cp -R -- "$SOURCE" "$REPLACEMENT"
/usr/sbin/chown -R root:wheel "$REPLACEMENT"
/bin/chmod -R u+rwX,go+rX,go-w "$REPLACEMENT"
verify "$REPLACEMENT"
STAMP="$(date +%Y%m%d-%H%M%S)"
BACKUP="/Library/Audio/Plug-Ins/HAL/iScreenVirtualMic.driver.backup-$STAMP"
if [[ -e "$BACKUP" || -L "$BACKUP" ]]; then
    printf 'Backup already exists: %s\n' "$BACKUP" >&2
    exit 1
fi
if [[ -d "$INSTALLED" ]]; then
    # Arm rollback first so a signal immediately after mv cannot leave a gap.
    MOVED_PREVIOUS=1
    /bin/mv -- "$INSTALLED" "$BACKUP"
fi
/bin/mv -- "$REPLACEMENT" "$INSTALLED"
printf 'Installed: %s\n' "$INSTALLED"
[[ -d "$BACKUP" ]] && printf 'Previous copy: %s\n' "$BACKUP"
# Core Audio only scans the HAL directory at startup; restart it to load the new bundle.
/usr/bin/killall -TERM coreaudiod
for _ in {1..20}; do
    if /usr/sbin/system_profiler SPAudioDataType 2>/dev/null | /usr/bin/grep 'iScreen 麦克风' >/dev/null; then
        printf '%s\n' 'Core Audio now exposes 「iScreen 麦克风」.'
        exit 0
    fi
    /bin/sleep 0.5
done
printf '%s\n' 'Driver installed, but Core Audio has not listed the input yet. Restart the Mac if it stays missing.' >&2
exit 1
