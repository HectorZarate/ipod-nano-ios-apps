# shellcheck shell=bash disable=SC2034  # the variables are used by the scripts that source this file
# Shared settings and helpers for the apps' scripts (sourced through each app's common.sh).
# After sourcing, the app sets EMU_IMG (the image its install_emu.sh edits), OUT, APP,
# EXE, BUNDLE_ID and REPLACES_ICON.
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"  # this repository
# The iOSOniPodNano checkout (toolchain, emulator, images): next to this repository by default
REPO="${NANO_REPO:-$(cd "$ROOT/.." && pwd)/iOSOniPodNano}"
BUILD="$REPO/build"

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
    MNT="$(mktemp -d /tmp/nanoapp_mnt.XXXX)"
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
