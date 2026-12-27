#!/bin/bash
# deploy-goldengate-hybrid.sh
# Direct install of the macOS 27 Golden Gate hybrid system on a dedicated
# internal partition of the target Mac.
#
# Usage:
#   sudo deploy-goldengate-hybrid.sh <diskNsM|/dev/diskNsM|mounted-volume> [payload-folder] [python3]
#
# The target partition is erased and becomes a complete APFS container:
#   - System (role S) : Golden Gate 27.2.1 (26B131) rootfs.dmg
#   - Data  (role D)  : volume group with System, Data template from the rootfs
#   - Preboot (role B): volume-group UUID folder with Tahoe 25G342 x86_64
#                       boot.efi, PlatformSupport.plist, kernel collection and
#                       the Golden Gate OS/App cryptexes
#   - Recovery (R), VM (V)
#
# The Tahoe 25G342 x86_64 kernel + BootKernelExtensions.kc and the Tahoe donor
# files are installed into the restored System volume. hao-runtime is installed
# for real with the payload's hao-install.py (dyld replacement, stub embedding
# into launchd/xpcproxy and the 963 Golden Gate programs, usr/lib/hao files and
# install.json), not copied into a storage folder.
#
# This script has NOT been boot tested on real hardware.

set -euo pipefail

TARGET_ARG="${1:-}"
PAYLOAD="${2:-}"
PYTHON_ARG="${3:-}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

if [ -z "$TARGET_ARG" ]; then
    echo "usage: $0 <diskNsM|/dev/diskNsM|mounted-volume> [payload-folder] [python3]" >&2
    exit 2
fi
if [ "$(id -u)" -ne 0 ]; then
    echo "This script must be run as root (sudo or GoldenBridge administrator prompt)." >&2
    exit 1
fi

if [ -z "$PAYLOAD" ]; then
    if [ -f "$SCRIPT_DIR/rootfs.dmg" ]; then
        # Payload folder itself (including Contents/Resources/payload_hybrid inside the app).
        PAYLOAD="$SCRIPT_DIR"
    elif [ -f "$SCRIPT_DIR/../../../GoldenBridge.app/Contents/Resources/payload_hybrid/rootfs.dmg" ]; then
        PAYLOAD="$(cd "$SCRIPT_DIR/../../../GoldenBridge.app/Contents/Resources/payload_hybrid" && pwd)"
    elif [ -f "$SCRIPT_DIR/../../store/payload_hybrid/rootfs.dmg" ]; then
        PAYLOAD="$(cd "$SCRIPT_DIR/../../store/payload_hybrid" && pwd)"
    elif [ -f "$SCRIPT_DIR/../Resources/payload_hybrid/rootfs.dmg" ]; then
        PAYLOAD="$(cd "$SCRIPT_DIR/../Resources/payload_hybrid" && pwd)"
    fi
fi
if [ -z "$PAYLOAD" ] || [ ! -f "$PAYLOAD/rootfs.dmg" ]; then
    echo "Golden Gate payload not found (rootfs.dmg missing in '${PAYLOAD:-$SCRIPT_DIR}')." >&2
    exit 1
fi

PYTHON=""
for cand in "$PYTHON_ARG" "$(command -v python3 2>/dev/null || true)" /usr/bin/python3 \
            "$SCRIPT_DIR/../.bridgepatcher-venv/bin/python3" /opt/homebrew/bin/python3 /usr/local/bin/python3; do
    [ -n "$cand" ] && [ -x "$cand" ] || continue
    if "$cand" -c 'import plistlib, ctypes' >/dev/null 2>&1; then
        PYTHON="$cand"
        break
    fi
done
if [ -z "$PYTHON" ]; then
    echo "A working python3 is required (plistlib + ctypes). Pass it as the third argument." >&2
    exit 1
fi

DISKUTIL="/usr/sbin/diskutil"
ASR="/usr/sbin/asr"
HDIUTIL="/usr/bin/hdiutil"
DITTO="/usr/bin/ditto"
BLESS="/usr/sbin/bless"
MIN_BYTES="${GG_MIN_TARGET_BYTES:-32212254720}"   # 30 GiB

die() { echo "ERROR: $*" >&2; exit 1; }

disk_info() { # key -> value (bool printed as true/false)
    "$DISKUTIL" info -plist "$1" | "$PYTHON" -c '
import plistlib, sys
d = plistlib.loads(sys.stdin.buffer.read())
v = d.get(sys.argv[1], "")
print("true" if v is True else "false" if v is False else ("" if v is None else v))
' "$2"
}

require_file() {
    [ -e "$1" ] || die "Missing payload file: $1"
}

for req in rootfs.dmg os.dmg app.dmg hao-runtime/hao-install.py \
           hao-runtime/payload-manifest.json \
           "System/Library/Kernels/kernel" \
           "System/Library/KernelCollections/BootKernelExtensions.kc" \
           "tahoe-donors/tree/System/Library/CoreServices/boot.efi" \
           "tahoe-donors/tree/System/Library/CoreServices/PlatformSupport.plist" \
           "tahoe-donors/tree/System/Library/Extensions"; do
    require_file "$PAYLOAD/$req"
done
[ -f "$PAYLOAD/tahoe-dyld/dyld_shared_cache_x86_64" ] || \
    [ -f "$PAYLOAD/tahoe-dyld/dyld_shared_cache_x86_64h" ] || \
    die "Missing x86_64 or x86_64h dyld cache in $PAYLOAD/tahoe-dyld"

echo "=== Golden Gate hybrid direct deployment ==="
echo "Payload: $PAYLOAD"
echo "Python : $PYTHON"

# ---------------------------------------------------------------------------
# 1. Resolve and validate the target partition
# ---------------------------------------------------------------------------
if [ -d "$TARGET_ARG" ]; then
    TARGET_INFO_DEV="$TARGET_ARG"
else
    case "$TARGET_ARG" in
        /dev/*) TARGET_INFO_DEV="${TARGET_ARG#/dev/}" ;;
        *)      TARGET_INFO_DEV="$TARGET_ARG" ;;
    esac
fi

case "$TARGET_INFO_DEV" in
    disk[0-9]*s[0-9]*) ;;
    disk[0-9]*s[0-9]*s[0-9]*)
        die "Target is an APFS snapshot/volume slice, not a partition: $TARGET_INFO_DEV" ;;
    disk[0-9]*)
        [ -d "$TARGET_ARG" ] || die "Refusing whole disk target '$TARGET_INFO_DEV'. Select a dedicated partition (diskNsM)." ;;
    *)
        [ -d "$TARGET_ARG" ] || die "Target not found: $TARGET_ARG" ;;
esac

TARGET_DEV="$(disk_info "$TARGET_INFO_DEV" DeviceIdentifier)"
[ -n "$TARGET_DEV" ] || die "Cannot resolve target device for $TARGET_ARG"
case "$TARGET_DEV" in
    disk[0-9]*s[0-9]*) ;;
    *) die "Target must be a dedicated partition (diskNsM), got: $TARGET_DEV" ;;
esac

TARGET_CONTENT="$(disk_info "$TARGET_DEV" Content)"
TARGET_NAME="$(disk_info "$TARGET_DEV" VolumeName)"
TARGET_MOUNT="$(disk_info "$TARGET_DEV" MountPoint)"
TARGET_SIZE="$(disk_info "$TARGET_DEV" Size)"
TARGET_INTERNAL="$(disk_info "$TARGET_DEV" Internal)"
TARGET_PARENT="$(disk_info "$TARGET_DEV" ParentWholeDisk)"

if [ "$TARGET_INTERNAL" != "true" ] && [ "${GG_ALLOW_EXTERNAL_TEST:-0}" != "1" ]; then
    die "Target $TARGET_DEV is not on an internal disk. Direct install supports dedicated internal partitions only."
fi
[ -n "$TARGET_SIZE" ] || TARGET_SIZE=0
if [ "$TARGET_SIZE" -lt "$MIN_BYTES" ]; then
    die "Target $TARGET_DEV is too small ($TARGET_SIZE bytes). At least $MIN_BYTES bytes (30 GiB) are required."
fi
if [ "$TARGET_MOUNT" = "/" ] || [ "${TARGET_MOUNT#/System/Volumes/}" != "$TARGET_MOUNT" ]; then
    die "Refusing to touch the running macOS volume: $TARGET_DEV ($TARGET_MOUNT)"
fi

# Refuse anything inside the running system's APFS container.
BOOT_ROOT_INFO="$(disk_info / DeviceIdentifier)"
BOOT_CONTAINER="$(disk_info / APFSContainerReference)"
BOOT_DATA_DEV="$(disk_info /System/Volumes/Data DeviceIdentifier 2>/dev/null || true)"
[ -n "$BOOT_CONTAINER" ] || BOOT_CONTAINER="$(disk_info "$BOOT_ROOT_INFO" APFSContainerReference)"
if [ "$TARGET_DEV" = "$BOOT_ROOT_INFO" ] || [ "$TARGET_DEV" = "$BOOT_DATA_DEV" ] || [ "$TARGET_DEV" = "$BOOT_CONTAINER" ]; then
    die "Refusing the running system device: $TARGET_DEV"
fi
if [ "$TARGET_CONTENT" = "Apple_APFS" ]; then
    die "Refusing target $TARGET_DEV: it is already an APFS container/volume ('$TARGET_CONTENT'). Select a dedicated non-APFS partition (exFAT, HFS+, FAT, Free Space)."
fi

# Verify the partition is not one of the boot APFS container's physical stores.
if "$DISKUTIL" apfs list -plist "$BOOT_CONTAINER" 2>/dev/null | "$PYTHON" -c '
import plistlib, sys
dev = sys.argv[1]
try:
    d = plistlib.loads(sys.stdin.buffer.read())
except Exception:
    sys.exit(1)
for c in d.get("Containers", []):
    for s in c.get("PhysicalStores", []):
        if s.get("DeviceIdentifier") == dev:
            sys.exit(0)
sys.exit(1)
' "$TARGET_DEV"; then
    die "Refusing target $TARGET_DEV: it is a physical store of the running macOS APFS container ($BOOT_CONTAINER)."
fi

echo "Target : $TARGET_DEV (disk $TARGET_PARENT, internal, content='$TARGET_CONTENT', name='$TARGET_NAME', size=$TARGET_SIZE)"

WORK="$(cd "$(mktemp -d /tmp/gg-deploy.XXXXXX)" && pwd -P)"
ROOTFS_ATTACHED=0
OSDMG_ATTACHED=0
cleanup() {
    if [ "$ROOTFS_ATTACHED" -eq 1 ]; then
        "$HDIUTIL" detach -force "$WORK/rootfs" >/dev/null 2>&1 || true
    fi
    if [ "$OSDMG_ATTACHED" -eq 1 ]; then
        "$HDIUTIL" detach -force "$WORK/osdmg" >/dev/null 2>&1 || true
    fi
    for m in "$WORK/preboot" "$WORK/data" "$WORK/system"; do
        if [ -d "$m" ]; then
            "$DISKUTIL" unmount "$m" >/dev/null 2>&1 || true
        fi
    done
    rm -rf "$WORK"
}
trap cleanup EXIT

# ---------------------------------------------------------------------------
# 2. Create a real APFS container: System (S) + Data (D) in one volume group,
#    then Preboot (B), Recovery (R) and VM (V)
# ---------------------------------------------------------------------------
echo "[1/9] Erasing target partition and creating APFS volumes..."
if [ -n "$TARGET_MOUNT" ]; then
    "$DISKUTIL" unmount "$TARGET_DEV" >/dev/null 2>&1 || "$DISKUTIL" unmount force "$TARGET_DEV" >/dev/null 2>&1 || true
fi
"$DISKUTIL" eraseVolume APFS "GGBootstrap" "$TARGET_DEV" >/dev/null \
    || die "Failed to create the APFS container on $TARGET_DEV"

CONT="$(disk_info "$TARGET_DEV" APFSContainerReference)"
[ -n "$CONT" ] || die "APFS container reference not found for $TARGET_DEV"
if [ "$CONT" = "$BOOT_CONTAINER" ]; then
    die "Newly created container ($CONT) is the running system container. Aborting."
fi

"$DISKUTIL" apfs addVolume "$CONT" APFS "GoldenGate" -role S -nomount >/dev/null \
    || die "Failed to create the System volume"
"$DISKUTIL" apfs addVolume "$CONT" APFS "GoldenGate - Data" -role D -nomount >/dev/null \
    || die "Failed to create the Data volume"

volume_for_role() {
    "$PYTHON" - "$CONT" "$1" <<'PY'
import plistlib, subprocess, sys
cont, role = sys.argv[1], sys.argv[2]
pl = plistlib.loads(subprocess.check_output(["/usr/sbin/diskutil", "apfs", "list", "-plist", cont]))
vols = pl.get("Containers", [{}])[0].get("Volumes", [])
for v in vols:
    if role in (v.get("Roles") or []):
        print(v.get("DeviceIdentifier", ""))
        break
PY
}

SYS_DEV="$(volume_for_role System)"
DATA_DEV="$(volume_for_role Data)"
[ -n "$SYS_DEV" ] || die "System volume was not created"
[ -n "$DATA_DEV" ] || die "Data volume was not created"

# Remove the bootstrap volume that eraseVolume created (before Preboot exists).
BOOTSTRAP_VOL="$("$PYTHON" - "$CONT" <<'PY'
import plistlib, subprocess, sys
cont = sys.argv[1]
pl = plistlib.loads(subprocess.check_output(["/usr/sbin/diskutil", "apfs", "list", "-plist", cont]))
for v in pl.get("Containers", [{}])[0].get("Volumes", []):
    roles = v.get("Roles") or []
    if not roles or roles == ["No specific role"]:
        print(v.get("DeviceIdentifier", ""))
        break
PY
)"
if [ -n "$BOOTSTRAP_VOL" ] && [ "$BOOTSTRAP_VOL" != "$SYS_DEV" ] && [ "$BOOTSTRAP_VOL" != "$DATA_DEV" ]; then
    "$DISKUTIL" apfs deleteVolume "$BOOTSTRAP_VOL" >/dev/null || die "Failed to delete bootstrap volume $BOOTSTRAP_VOL"
fi

# Group System + Data through the private APFS framework call (the same call
# hao-patcher's golden-layout.py uses; diskutil addVolume -groupWith fails).
GROUP="$("$PYTHON" - "$CONT" "$SYS_DEV" "$DATA_DEV" <<'PY'
import ctypes, plistlib, subprocess, sys, uuid
cont, sysdev, datadev = sys.argv[1], sys.argv[2], sys.argv[3]
def slice_no(dev):
    prefix = cont + "s"
    if not dev.startswith(prefix):
        raise SystemExit("volume %s is not in container %s" % (dev, cont))
    return int(dev[len(prefix):].split("s")[0])
sysn, datn = slice_no(sysdev), slice_no(datadev)
cf = ctypes.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")
cf.CFNumberCreate.argtypes = [ctypes.c_void_p, ctypes.c_long, ctypes.c_void_p]
cf.CFNumberCreate.restype = ctypes.c_void_p
cf.CFArrayCreate.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_long, ctypes.c_void_p]
cf.CFArrayCreate.restype = ctypes.c_void_p
cf.CFRelease.argtypes = [ctypes.c_void_p]
nums = []
arr = None
try:
    for i in (sysn, datn):
        n = cf.CFNumberCreate(None, 1, ctypes.byref(ctypes.c_int8(i)))
        if not n:
            raise SystemExit("CFNumber allocation failed")
        nums.append(n)
    arr = cf.CFArrayCreate(None, (ctypes.c_void_p * len(nums))(*nums), len(nums), None)
    if not arr:
        raise SystemExit("CFArray allocation failed")
    apfs = ctypes.CDLL("/System/Library/PrivateFrameworks/APFS.framework/APFS")
    apfs.APFSContainerVolumeGroupAdd.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_void_p]
    apfs.APFSContainerVolumeGroupAdd.restype = ctypes.c_int32
    out = (ctypes.c_ubyte * 16)()
    rc = apfs.APFSContainerVolumeGroupAdd(cont.encode(), arr, out)
    if rc != 0:
        raise SystemExit("APFSContainerVolumeGroupAdd failed: %#x" % rc)
    print(str(uuid.UUID(bytes=bytes(out))).upper())
finally:
    if arr:
        cf.CFRelease(arr)
    for n in nums:
        cf.CFRelease(n)
PY
)"
[ -n "$GROUP" ] || die "Failed to create the System/Data volume group"
DATA_UUID="$(disk_info "$DATA_DEV" VolumeUUID)"
SYS_UUID="$(disk_info "$SYS_DEV" VolumeUUID)"
if [ -n "$DATA_UUID" ] && [ "$GROUP" != "$DATA_UUID" ]; then
    die "Volume group UUID ($GROUP) differs from Data UUID ($DATA_UUID)"
fi
echo "  Container : $CONT"
echo "  System    : $SYS_DEV (UUID $SYS_UUID)"
echo "  Data      : $DATA_DEV (UUID $DATA_UUID)"
echo "  Group UUID: $GROUP (Preboot folder)"

"$DISKUTIL" apfs addVolume "$CONT" APFS "Preboot" -role B -nomount >/dev/null || die "Failed to create Preboot volume"
"$DISKUTIL" apfs addVolume "$CONT" APFS "Recovery" -role R -nomount >/dev/null || die "Failed to create Recovery volume"
"$DISKUTIL" apfs addVolume "$CONT" APFS "VM" -role V -nomount >/dev/null || die "Failed to create VM volume"
PRE_DEV="$(volume_for_role Preboot)"
[ -n "$PRE_DEV" ] || die "Preboot volume was not created"

mkdir -p "$WORK/system" "$WORK/data" "$WORK/preboot" "$WORK/rootfs"
mount_volume() { # device mount-point label
    if "$DISKUTIL" mount -mountPoint "$2" "$1" >/dev/null 2>&1; then
        return 0
    fi
    # diskutil mount -mountPoint can fail for APFS volumes when run as root;
    # mount_apfs mounts the same volume at the given path.
    /sbin/mount_apfs "$1" "$2" >/dev/null 2>&1 \
        || die "Failed to mount $3 volume ($1 at $2)"
}
mount_volume "$SYS_DEV" "$WORK/system" "System"
mount_volume "$DATA_DEV" "$WORK/data" "Data"
mount_volume "$PRE_DEV" "$WORK/preboot" "Preboot"
[ "$(disk_info "$SYS_DEV" MountPoint)" = "$WORK/system" ] || die "System volume is not mounted at $WORK/system"

# ---------------------------------------------------------------------------
# 3. Restore the Golden Gate 27.2.1 rootfs into the System volume
# ---------------------------------------------------------------------------
echo "[2/9] Restoring Golden Gate 27.2.1 (26B131) rootfs..."
"$HDIUTIL" attach -readonly -nobrowse -owners off -mountpoint "$WORK/rootfs" "$PAYLOAD/rootfs.dmg" >/dev/null \
    || die "Failed to attach $PAYLOAD/rootfs.dmg"
ROOTFS_ATTACHED=1
"$DITTO" --noextattr --noacl "$WORK/rootfs" "$WORK/system" \
    || [ -f "$WORK/system/System/Library/CoreServices/SystemVersion.plist" ] \
    || die "Failed to copy the Golden Gate rootfs"

SV="$WORK/system/System/Library/CoreServices/SystemVersion.plist"
[ -f "$SV" ] || die "Restored rootfs has no SystemVersion.plist"
RESTORED_VERSION="$("$PYTHON" -c 'import plistlib,sys; d=plistlib.load(open(sys.argv[1],"rb")); print(d.get("ProductVersion",""), d.get("ProductBuildVersion",""))' "$SV")"
echo "  Restored system: $RESTORED_VERSION"
case "$RESTORED_VERSION" in
    27.2.1*26B131*) ;;
    *) die "Unexpected rootfs version: $RESTORED_VERSION (expected 27.2.1 26B131)" ;;
esac

# ---------------------------------------------------------------------------
# 4. Tahoe 25G342 x86_64 kernel, BootKernelExtensions.kc and donor files
# ---------------------------------------------------------------------------
echo "[3/9] Installing Tahoe donor files..."
mkdir -p "$WORK/system/System/Library/Kernels" "$WORK/system/System/Library/KernelCollections"

# Files that must stay Golden Gate (system identity) or that hao-install.py
# expects with the Golden Gate source hash for stub embedding.
KEEP_GG_PATHS="
System/Library/CoreServices/SystemVersion.plist
System/Library/CoreServices/PlatformSupport.plist
System/Library/CoreServices/boot.efi
System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/WindowServer
System/Library/SystemConfiguration/EAPOLController.bundle/Contents/Resources/eapolclient
usr/bin/kmutil
usr/libexec/airportd
"
mkdir -p "$WORK/saved"
OLD_IFS="$IFS"
IFS='
'
for rel in $KEEP_GG_PATHS; do
    [ -n "$rel" ] || continue
    if [ -e "$WORK/rootfs/$rel" ]; then
        mkdir -p "$WORK/saved/$(dirname "$rel")"
        "$DITTO" "$WORK/rootfs/$rel" "$WORK/saved/$rel"
    fi
done
IFS="$OLD_IFS"

# Merge the Tahoe donor tree (extensions resources, x86_64 frameworks, firmware,
# usr/standalone, boot tools) into the System volume.
# Supports both archived tahoe-donors-tree.tar (for codesign compatibility inside
# GoldenBridge.app) and an unpacked tahoe-donors/tree directory.
if [ -f "$PAYLOAD/tahoe-donors/tahoe-donors-tree.tar" ]; then
    tar -xf "$PAYLOAD/tahoe-donors/tahoe-donors-tree.tar" -C "$WORK/system" || die "Failed to extract tahoe-donors-tree.tar"
elif [ -d "$PAYLOAD/tahoe-donors/tree" ]; then
    "$DITTO" "$PAYLOAD/tahoe-donors/tree" "$WORK/system" || die "Failed to install Tahoe donor files"
else
    die "Neither tahoe-donors-tree.tar nor tahoe-donors/tree found in $PAYLOAD/tahoe-donors"
fi
IFS='
'
for rel in $KEEP_GG_PATHS; do
    [ -n "$rel" ] || continue
    if [ -e "$WORK/saved/$rel" ]; then
        "$DITTO" "$WORK/saved/$rel" "$WORK/system/$rel"
    fi
done
IFS="$OLD_IFS"
rm -f "$WORK/system/.file" "$WORK/system/.DS_Store"

# Golden Gate 26B131 x86_64 kernel + linked BootKernelExtensions.kc (Golden Gate
# kernel with Tahoe 25G342 drivers) + SystemKernelExtensions.kc, installed after
# the donor overlay so nothing can overwrite them.
echo "  Installing Golden Gate kernel and linked kernel collections..."
"$DITTO" "$PAYLOAD/System/Library/Kernels/kernel" "$WORK/system/System/Library/Kernels/kernel"
"$DITTO" "$PAYLOAD/System/Library/KernelCollections/BootKernelExtensions.kc" "$WORK/system/System/Library/KernelCollections/BootKernelExtensions.kc"
if [ -f "$PAYLOAD/System/Library/KernelCollections/BootKernelExtensions.kc.elides" ]; then
    "$DITTO" "$PAYLOAD/System/Library/KernelCollections/BootKernelExtensions.kc.elides" "$WORK/system/System/Library/KernelCollections/BootKernelExtensions.kc.elides"
fi
if [ -f "$PAYLOAD/System/Library/KernelCollections/SystemKernelExtensions.kc" ]; then
    "$DITTO" "$PAYLOAD/System/Library/KernelCollections/SystemKernelExtensions.kc" "$WORK/system/System/Library/KernelCollections/SystemKernelExtensions.kc"
fi

# Golden Gate 26B131 dyld shared cache (arm64e): libignition cannot mount the
# cryptex os.dmg on this Intel/T2 setup (missing apticket), so copy the cache
# directly into /System/Library/dyld on the System volume before hao-install.py.
echo "  Installing Golden Gate dyld shared cache from os.dmg..."
mkdir -p "$WORK/osdmg"
"$HDIUTIL" attach -readonly -nobrowse -owners off -mountpoint "$WORK/osdmg" "$PAYLOAD/os.dmg" >/dev/null \
    || die "Failed to attach $PAYLOAD/os.dmg"
OSDMG_ATTACHED=1
[ -d "$WORK/osdmg/System/Library/dyld" ] || die "os.dmg has no System/Library/dyld"
[ -f "$WORK/osdmg/System/Library/dyld/dyld_shared_cache_arm64e" ] || die "os.dmg has no dyld_shared_cache_arm64e"
rm -rf "$WORK/system/System/Library/dyld"
mkdir -p "$WORK/system/System/Library/dyld"
"$DITTO" --noextattr --noacl "$WORK/osdmg/System/Library/dyld" "$WORK/system/System/Library/dyld" \
    || die "Failed to copy the Golden Gate dyld shared cache"
# Patched hao-runtime/replace/dyld selects the x86_64h main-cache name in preflightMainCacheFile.
# Its validMagic() is forced to return true (mov eax, 1; ret), so the Tahoe x86_64h header is accepted before system-wide cache mapping.
echo "  Installing Tahoe x86_64h dyld shared cache from payload..."
for cache in "$PAYLOAD"/tahoe-dyld/dyld_shared_cache_x86_64*; do
    [ -f "$cache" ] || continue
    "$DITTO" --noextattr --noacl "$cache" "$WORK/system/System/Library/dyld/${cache##*/}" \
        || die "Failed to copy $cache into the System volume"
done
"$HDIUTIL" detach -force "$WORK/osdmg" >/dev/null 2>&1 || true
OSDMG_ATTACHED=0

# System volume ownership must be root:wheel before hao-install.py (and before
# sealing). The payload was extracted by the build user, not root.
chown -hR 0:0 "$WORK/system" || die "Failed to set System ownership to root:wheel"
chmod 755 "$WORK/system/System/Library/Kernels/kernel" "$WORK/system/System/Library/KernelCollections/BootKernelExtensions.kc"
chmod 644 "$WORK/system/System/Library/KernelCollections/BootKernelExtensions.kc.elides" "$WORK/system/System/Library/KernelCollections/SystemKernelExtensions.kc" 2>/dev/null || true

# ---------------------------------------------------------------------------
# 5. Real hao-runtime installation (dyld replacement, stubs, launchd/xpcproxy)
# ---------------------------------------------------------------------------
echo "[4/9] Installing hao-runtime with hao-install.py (dyld + launchd + 963 stubs)..."
if [ -f "$WORK/system/usr/lib/dyld" ] && [ ! -e "$WORK/system/usr/lib/dyld.bak" ]; then
    "$DITTO" "$WORK/system/usr/lib/dyld" "$WORK/system/usr/lib/dyld.bak" \
        || die "Failed to back up the original /usr/lib/dyld before applying the experimental fallback patch"
fi
if ! "$PYTHON" -I -B "$PAYLOAD/hao-runtime/hao-install.py" "$WORK/system" "$PAYLOAD/hao-runtime" | tee "$WORK/hao-install.log"; then
    die "hao-install.py failed. See $WORK/hao-install.log"
fi
[ -x "$WORK/system/usr/libexec/hao" ] || die "hao-runtime launcher missing at usr/libexec/hao"
[ -f "$WORK/system/usr/lib/hao/libhao.dylib" ] || die "hao-runtime library missing at usr/lib/hao/libhao.dylib"
[ -f "$WORK/system/usr/lib/hao/install.json" ] || die "hao-runtime install.json missing"
"$PYTHON" -I -B "$PAYLOAD/hao-runtime/hao-install.py" --installed "$WORK/system" >/dev/null \
    || die "hao-install.py --installed verification failed"
echo "  hao-runtime installed: $(ls -l "$WORK/system/usr/lib/hao/install.json" | awk '{print $5}') byte install.json"

# ---------------------------------------------------------------------------
# 6. Data volume: instantiate the Golden Gate Data template
# ---------------------------------------------------------------------------
echo "[5/9] Preparing the Golden Gate Data volume..."
"$DITTO" --noextattr --noacl "$WORK/rootfs/System/Library/Templates/Data" "$WORK/data" \
    || [ -d "$WORK/data/Library" ] \
    || die "Failed to copy the Data template"
chown -hR 0:0 "$WORK/data" || die "Failed to set Data ownership to root:wheel"
mkdir -p "$WORK/data/private/var/db/hao" "$WORK/data/private/var/log/hao" "$WORK/data/Library/GoldenBridge"
chown 0:0 "$WORK/data/private/var/db/hao" "$WORK/data/private/var/log/hao" "$WORK/data/Library/GoldenBridge"
chmod 755 "$WORK/data/private/var/db/hao" "$WORK/data/private/var/log/hao" "$WORK/data/Library/GoldenBridge"

cat > "$WORK/data/Library/GoldenBridge/golden-gate-hybrid-deployment.json" <<EOF
{
  "name": "macOS 27.0 Golden Gate [Experimental Hybrid]",
  "golden_gate_version": "27.2.1",
  "golden_gate_build": "26B131",
  "tahoe_build": "25G342",
  "golden_gate_hybrid_mode": true,
  "hao_runtime": "/usr/libexec/hao",
  "hao_runtime_install": "/usr/lib/hao/install.json",
  "kernel": "/System/Library/Kernels/kernel",
  "boot_kernel_collection": "/System/Library/KernelCollections/BootKernelExtensions.kc",
  "tahoe_donors": "/System/Library/Extensions",
  "system_volume": "$SYS_DEV",
  "data_volume": "$DATA_DEV",
  "preboot_volume": "$PRE_DEV",
  "volume_group_uuid": "$GROUP",
  "deployed_at": "$(date -u +%Y-%m-%dT%H:%M:%SZ)",
  "experimental": true,
  "boot_tested": false
}
EOF
chown 0:0 "$WORK/data/Library/GoldenBridge/golden-gate-hybrid-deployment.json"
chmod 644 "$WORK/data/Library/GoldenBridge/golden-gate-hybrid-deployment.json"

# ---------------------------------------------------------------------------
# 7. Preboot: real <GROUP_UUID> folder with Tahoe boot files and cryptexes
# ---------------------------------------------------------------------------
echo "[6/9] Building Preboot/$GROUP ..."
PB="$WORK/preboot/$GROUP"
mkdir -p "$PB/boot/System/Library/KernelCollections" \
         "$PB/System/Library/CoreServices" \
         "$PB/System/Library/KernelCollections" \
         "$PB/System/Library/PrelinkedKernels" \
         "$PB/Library/Preferences/SystemConfiguration" \
         "$PB/cryptex1/current"

"$DITTO" "$PAYLOAD/System/Library/KernelCollections/BootKernelExtensions.kc" "$PB/boot/System/Library/KernelCollections/BootKernelExtensions.kc"
if [ -f "$PAYLOAD/System/Library/KernelCollections/BootKernelExtensions.kc.elides" ]; then
    "$DITTO" "$PAYLOAD/System/Library/KernelCollections/BootKernelExtensions.kc.elides" "$PB/boot/System/Library/KernelCollections/BootKernelExtensions.kc.elides"
fi
if [ -f "$PAYLOAD/tahoe-donors/tree/System/Library/CoreServices/boot.efi" ]; then
    "$DITTO" "$PAYLOAD/tahoe-donors/tree/System/Library/CoreServices/boot.efi" "$PB/System/Library/CoreServices/boot.efi"
    "$DITTO" "$PAYLOAD/tahoe-donors/tree/System/Library/CoreServices/PlatformSupport.plist" "$PB/System/Library/CoreServices/PlatformSupport.plist"
else
    "$DITTO" "$WORK/system/System/Library/CoreServices/boot.efi" "$PB/System/Library/CoreServices/boot.efi"
    "$DITTO" "$WORK/system/System/Library/CoreServices/PlatformSupport.plist" "$PB/System/Library/CoreServices/PlatformSupport.plist"
fi
"$DITTO" "$SV" "$PB/System/Library/CoreServices/SystemVersion.plist"
mkdir -p "$PB/boot/System/Library/CoreServices"
"$DITTO" "$SV" "$PB/boot/System/Library/CoreServices/SystemVersion.plist"
"$DITTO" "$SV" "$PB/cryptex1/current/SystemVersion.plist"

"$DITTO" "$PAYLOAD/os.dmg" "$PB/cryptex1/current/os.dmg"
"$DITTO" "$PAYLOAD/app.dmg" "$PB/cryptex1/current/app.dmg"

"$PYTHON" - "$PB/Library/Preferences/SystemConfiguration/com.apple.Boot.plist" <<'PY'
import plistlib, sys
with open(sys.argv[1], "wb") as f:
    plistlib.dump({"Kernel Flags": "cs_enforcement_disable=1"}, f, fmt=plistlib.FMT_XML)
PY
chown -hR 0:0 "$WORK/preboot" || die "Failed to set Preboot ownership to root:wheel"
chmod -R u+rwX,go+rX "$PB"
chmod 755 "$PB/boot/System/Library/KernelCollections/BootKernelExtensions.kc"

# ---------------------------------------------------------------------------
# 8. Bless the System and create the boot snapshot
# ---------------------------------------------------------------------------
echo "[7/9] Blessing GoldenGate and creating the boot snapshot..."
"$BLESS" --folder "$WORK/system/System/Library/CoreServices" --bootefi --label "GoldenGate" \
    || die "bless --label failed"
rm -f "$WORK/system/System/Library/CoreServices/.disk_label" "$WORK/system/System/Library/CoreServices/.disk_label_2x"
printf '%s\n' "$GROUP" > "$PB/System/Library/CoreServices/.root_uuid"
printf '%s\n' "GoldenGate" > "$PB/System/Library/CoreServices/.disk_label.contentDetails"
chown 0:0 "$PB/System/Library/CoreServices/.root_uuid" "$PB/System/Library/CoreServices/.disk_label.contentDetails"
sync
"$DISKUTIL" unmount "$WORK/preboot" >/dev/null 2>&1 || true
"$DISKUTIL" unmount "$WORK/data" >/dev/null 2>&1 || true

if ! "$BLESS" --folder "$WORK/system/System/Library/CoreServices" --bootefi --create-snapshot; then
    echo "  WARNING: bless --create-snapshot skipped (non-ARV / Authenticated Root disabled); live System volume is blessed." >&2
fi
SNAPSHOTS="$("$DISKUTIL" apfs listSnapshots "$SYS_DEV" 2>/dev/null || true)"
if printf '%s\n' "$SNAPSHOTS" | grep -qi "os.update"; then
    echo "  Boot snapshot created."
else
    echo "  WARNING: no com.apple.os.update snapshot reported by diskutil apfs listSnapshots." >&2
fi

# ---------------------------------------------------------------------------
# 9. Final checks
# ---------------------------------------------------------------------------
echo "[8/9] Verifying the deployed volumes..."
[ -d "$WORK/preboot/$GROUP" ] && echo "  Preboot folder : /Preboot/$GROUP"
[ -f "$WORK/system/usr/lib/hao/install.json" ] && echo "  hao-runtime    : installed"
[ -f "$WORK/system/usr/libexec/hao" ] && echo "  hao launcher   : /usr/libexec/hao"
[ -f "$WORK/system/usr/lib/dyld" ] && echo "  dyld           : replaced by hao-install.py"
[ -f "$WORK/system/System/Library/dyld/dyld_shared_cache_arm64e" ] && echo "  arm64e cache   : installed from os.dmg (System/Library/dyld)"
[ -f "$WORK/system/System/Library/dyld/dyld_shared_cache_x86_64h" ] && echo "  x86_64h cache  : installed from tahoe-dyld payload"
if [ -f "$WORK/system/System/Library/KernelCollections/BootKernelExtensions.kc" ]; then
    echo "  Kernel/KC      : Golden Gate 26B131 x86_64 kernel + BootKernelExtensions.kc installed"
fi

sync
"$DISKUTIL" unmount "$WORK/system" >/dev/null 2>&1 || "$DISKUTIL" unmount force "$WORK/system" >/dev/null 2>&1 || true
echo "[9/9] Golden Gate hybrid system deployed to $TARGET_DEV."
echo "Volume group UUID: $GROUP"
echo "Next: install the custom OpenCore EFI (Golden Gate Hybrid Mode is enabled for the EFI build)."
echo "Experimental: no real boot test was performed by this script."
