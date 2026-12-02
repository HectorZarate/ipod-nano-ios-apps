# shellcheck shell=bash disable=SC2034  # the variables are used by the scripts that source this file
# Shared settings and helpers for the Doom example scripts (sourced, not run directly).
DOOM="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$DOOM/.." && pwd)"  # this repository
# The iOSOniPodNano checkout (toolchain, emulator, images): next to this repository by default
REPO="${NANO_REPO:-$(cd "$ROOT/.." && pwd)/iOSOniPodNano}"
BUILD="$REPO/build"
OUT="$ROOT/build/doom"          # under this repository's git-ignored build/ directory
APP="$OUT/Doom.app"
EMU_IMG="${DOOM_IMG:-$BUILD/ios3.img}"
BUNDLE_ID=com.n31.doom
# The stock icon Doom takes the place of on the home screen
REPLACES_ICON=com.apple.nike

# Pinned inputs. build.sh fetches them into $OUT/src and checks them.
DOOMGENERIC_URL=https://github.com/ozkl/doomgeneric.git
DOOMGENERIC_COMMIT=e257a09527062bfb986b6e5e0780839b6cbd5b71
FREEDOOM_URL=https://github.com/freedoom/freedoom/releases/download/v0.13.0/freedoom-0.13.0.zip
FREEDOOM_SHA256=3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59

need_repo() {
    if [ ! -x "$REPO/start" ]; then
        echo "iOSOniPodNano not found in $REPO." >&2
        echo "Clone https://github.com/nfzerox/iOSOniPodNano next to this repository, or set NANO_REPO." >&2
        exit 1
    fi
    if [ ! -x "$BUILD/ld64/bin/arm-apple-darwin11-ld" ]; then
        echo "The port's toolchain isn't built yet. Run: ./start build" >&2
        exit 1
    fi
}

need_image_closed() {
    [ -f "$EMU_IMG" ] || { echo "Missing $EMU_IMG. Run: ./start rootfs 3" >&2; exit 1; }
    # Only ever an image on this Mac's own disk: never one on an iPod (or any
    # other mounted volume), whose flash must not take uncheckpointed writes.
    local real dev_img dev_root bad
    # The fully resolved path, symlinks included, is what gets checked and mounted
    # (the backup keeps the name given, next to it).
    real="$(python3 -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' "$EMU_IMG")"
    EMU_REAL="$real"
    dev_img="$(stat -f %d "$real")"
    dev_root="$(stat -f %d /)"
    case "$real" in
        /Volumes/*) bad=1 ;;
        *) bad=0 ;;
    esac
    if [ "$bad" = 1 ] || { [ "$dev_img" != "$dev_root" ] &&
                           [ "$dev_img" != "$(stat -f %d /System/Volumes/Data 2>/dev/null)" ]; }; then
        echo "$EMU_IMG is not on this Mac's own disk. This script only edits emulator images" >&2
        echo "on this Mac's own disk; it never writes to an iPod or another volume." >&2
        exit 1
    fi
    if pgrep -f qemu-system-arm >/dev/null; then
        echo "The emulator is running. Close the NanoEmu window and try again." >&2
        exit 1
    fi
}

# Detaches the image (and removes the mount folder) whatever happened.
img_cleanup() {
    if [ -n "${MNT:-}" ]; then
        diskutil unmount "$MNT" >/dev/null 2>&1 || diskutil unmount force "$MNT" >/dev/null 2>&1 || true
        rmdir "$MNT" 2>/dev/null || true
    fi
    [ -n "${DEV:-}" ] && { hdiutil detach "$DEV" >/dev/null 2>&1 || hdiutil detach -force "$DEV" >/dev/null 2>&1 || true; }
}

img_attach() {
    hdiutil attach -nomount -nobrowse -imagekey diskimage-class=CRawDiskImage "$EMU_REAL" |
        head -1 | awk '{print $1}'
}

# Mounts the emulator's raw HFS+ image at $MNT (read-write).
img_mount() {
    MNT="$(mktemp -d /tmp/doom_mnt.XXXX)"
    DEV=""
    trap img_cleanup EXIT
    DEV="$(img_attach)"
    diskutil mount -mountPoint "$MNT" "$DEV" >/dev/null
}

# Unmounts, then fixes file owners (root / mobile) and checks the file system,
# the same way n31/tools/build_ios3_rootfs.py does.
img_finish() {
    local i
    for i in 1 2 3; do
        diskutil unmount "$MNT" >/dev/null 2>&1 && break
        [ "$i" = 3 ] && { echo "Could not unmount $MNT (is a Finder window open on it?)" >&2; exit 1; }
        sleep 1
    done
    rmdir "$MNT" 2>/dev/null || true
    MNT=""
    hdiutil detach "$DEV" >/dev/null
    DEV=""
    echo "== Fixing HFS+ file owners (root/mobile)"
    python3 "$REPO/n31/tools/hfs_fix_owners.py" "$EMU_REAL" >/dev/null
    DEV="$(img_attach)"                 # still covered by the EXIT trap
    # fsck repairs hard-link chains touched by the owner fix; the second pass must be clean
    fsck_hfs -fy "$DEV" >/dev/null 2>&1 || true
    fsck_hfs -fn "$DEV" >/dev/null || { echo "fsck_hfs found errors in $EMU_IMG" >&2; exit 1; }
    hdiutil detach "$DEV" >/dev/null
    DEV=""
    trap - EXIT
}
