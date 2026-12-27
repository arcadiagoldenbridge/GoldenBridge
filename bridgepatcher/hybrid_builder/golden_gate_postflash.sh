#!/bin/bash
# golden_gate_postflash.sh
# Called after createinstallmedia on the Golden Gate hybrid installer.
# Copies the Hybrid folder from SharedSupport.dmg to the USB volume root as
# GoldenGate_Hybrid/ so the deployment script and payload are available from
# the installer environment and from any other Mac.
#
# Usage: golden_gate_postflash.sh "<target volume or diskXsY device>" "<installer app path>"

set -euo pipefail

TARGET="${1:-}"
APP="${2:-}"

if [ -z "$TARGET" ] || [ -z "$APP" ]; then
    echo "usage: $0 <target-volume-or-partition> <installer-app>" >&2
    exit 2
fi

SHARED="$APP/Contents/SharedSupport/SharedSupport.dmg"
if [ ! -f "$SHARED" ]; then
    echo "SharedSupport.dmg not found in $APP" >&2
    exit 1
fi

resolve_target() {
    local arg="$1"
    if [ -d "$arg" ]; then
        printf '%s\n' "$arg"
        return 0
    fi
    local dev="$arg"
    case "$dev" in
        /dev/*) ;;
        disk[0-9]*s[0-9]*) dev="/dev/$dev" ;;
        *)
            echo "Target volume not mounted and not a disk identifier: $arg" >&2
            return 1
            ;;
    esac
    local plist
    plist="$(mktemp /tmp/gg-postflash-target.XXXXXX)"
    /usr/sbin/diskutil info -plist "$dev" > "$plist" 2>/dev/null || true
    local mp
    mp="$(/usr/libexec/PlistBuddy -c "Print :MountPoint" "$plist" 2>/dev/null || true)"
    rm -f "$plist"
    if [ -n "$mp" ] && [ -d "$mp" ]; then
        printf '%s\n' "$mp"
        return 0
    fi
    echo "Target volume for $dev is not mounted" >&2
    return 1
}

TARGET="$(resolve_target "$TARGET")"

MOUNT="$(mktemp -d /tmp/gg-postflash.XXXXXX)"
ATTACHED=0
cleanup() {
    if [ "$ATTACHED" -eq 1 ]; then
        /usr/bin/hdiutil detach -force "$MOUNT" >/dev/null 2>&1 || true
    fi
    rm -rf "$MOUNT"
}
trap cleanup EXIT

/usr/bin/hdiutil attach -readonly -nobrowse -mountpoint "$MOUNT" "$SHARED" >/dev/null
ATTACHED=1

if [ ! -d "$MOUNT/Hybrid" ]; then
    echo "Hybrid payload folder not found in SharedSupport.dmg" >&2
    exit 1
fi

DEST="$TARGET/GoldenGate_Hybrid"
rm -rf "$DEST"
mkdir -p "$DEST"
echo "Copying Golden Gate hybrid payload to $DEST ..."
/usr/bin/ditto "$MOUNT/Hybrid" "$DEST"
chmod 755 "$DEST/deploy-goldengate-hybrid.sh" 2>/dev/null || true

# Also copy the README next to the installer app on the USB.
if [ -d "$TARGET/Install macOS Golden Gate.app/Contents/Resources" ] && [ -f "$MOUNT/Hybrid/README.txt" ]; then
    /usr/bin/ditto "$MOUNT/Hybrid/README.txt" "$TARGET/Install macOS Golden Gate.app/Contents/Resources/GoldenGate_Hybrid_README.txt" 2>/dev/null || true
fi

MISSING=0
check_file() {
    if [ ! -f "$DEST/$1" ] || [ ! -s "$DEST/$1" ]; then
        echo "Missing or empty: GoldenGate_Hybrid/$1" >&2
        MISSING=1
    fi
}
check_dir() {
    if [ ! -d "$DEST/$1" ]; then
        echo "Missing folder: GoldenGate_Hybrid/$1" >&2
        MISSING=1
    fi
}

check_file "rootfs.dmg"
check_dir "hao-runtime"
check_file "System/Library/Kernels/kernel"
check_file "System/Library/KernelCollections/BootKernelExtensions.kc"
check_file "deploy-goldengate-hybrid.sh"
check_dir "tahoe-donors/tree/System/Library/Extensions"

if [ "$MISSING" -ne 0 ]; then
    echo "Golden Gate hybrid payload copy incomplete." >&2
    exit 1
fi

echo "GoldenGate_Hybrid files verified at $DEST:"
for rel in rootfs.dmg hao-runtime System/Library/Kernels/kernel System/Library/KernelCollections/BootKernelExtensions.kc deploy-goldengate-hybrid.sh; do
    echo " - $rel"
done
echo "Golden Gate hybrid payload copied successfully."
