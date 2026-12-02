#!/bin/bash
# Copies build/doom/Doom.app into the emulator's iPhone OS 3 image
# (iOSOniPodNano/build/ios3.img, or $DOOM_IMG), puts it on the first home screen
# page in place of Nike + iPod, and registers it in SpringBoard's install cache.
# Before copying, checks every symbol Doom imports against that image's own dyld
# shared cache. Only touches the image file on the Mac, NOT an iPod.
set -euo pipefail
# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
need_repo
need_image_closed
[ -x "$APP/Doom" ] || { echo "Missing $APP. Run ./doom/build.sh first." >&2; exit 1; }

# One backup of the image as it was before Doom (about 900 MB). To undo the
# install: mv "$EMU_IMG.before-doom" "$EMU_IMG"
if [ ! -f "$EMU_IMG.before-doom" ]; then
    echo "== Backing up the image -> $EMU_IMG.before-doom"
    cp "$EMU_IMG" "$EMU_IMG.before-doom.part"
    mv "$EMU_IMG.before-doom.part" "$EMU_IMG.before-doom"
fi

img_mount
[ -d "$MNT/System/Library/CoreServices/SpringBoard.app" ] ||
    { echo "$EMU_IMG does not look like an iPhone OS root image" >&2; exit 1; }

echo "== Checking Doom's imports against this image"
python3 "$ROOT/tools/check_imports.py" \
    "$MNT/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv6" "$APP/Doom"

echo "== Copying Doom.app to /Applications"
rm -rf "$MNT/Applications/Doom.app"
ditto --noqtn "$APP" "$MNT/Applications/Doom.app"
chmod -R u+rwX,go+rX "$MNT/Applications/Doom.app"

echo "== Home screen: $BUNDLE_ID in place of $REPLACES_ICON"
python3 - "$MNT/System/Library/CoreServices/SpringBoard.app" \
    "$MNT/private/var/mobile/Library/Preferences/com.apple.springboard.plist" \
    "$BUNDLE_ID" "$REPLACES_ICON" <<'EOF'
import plistlib
import sys
from pathlib import Path

base, saved, bundle_id, replace_id = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], sys.argv[4]
# The stock layouts (one per device model; N31AP is the iPod nano), plus the
# layout SpringBoard saves once the image has been booted. Layouts without the
# icon being replaced are left alone.
paths = sorted(base.glob("N*AP.plist")) + ([saved] if saved.exists() else [])
placed = 0
for path in paths:
    try:
        data = plistlib.loads(path.read_bytes())
        icons = [icon for page in data["iconState"]["iconLists"]
                 for row in page["iconMatrix"] for icon in row if isinstance(icon, dict)]
    except (plistlib.InvalidFileException, KeyError, TypeError, ValueError):
        if path == saved:
            print(f"  {path.name}: saved layout not recognised; Doom may appear on the last page")
        continue                        # not a layout in the format this script knows
    if any(i.get("displayIdentifier") == bundle_id for i in icons):
        print(f"  {path.name}: already present")
        placed += 1
        continue
    old = [i for i in icons if i.get("displayIdentifier") == replace_id]
    if len(old) != 1:
        continue
    old[0]["displayIdentifier"] = bundle_id
    path.write_bytes(plistlib.dumps(data, fmt=plistlib.FMT_BINARY))
    print(f"  {path.name}: added")
    placed += 1
if not placed:
    sys.exit(f"no home screen layout has a {replace_id} icon to replace")
EOF
python3 "$ROOT/tools/add_to_install_cache.py" "$MNT" /Applications/Doom.app
# Icons: an app added offline is missing from the LaunchServices database, and
# SpringBoard then shows it as a blank tile (as iOSOniPodNano's examples/nanochat notes). Remove the
# database and SpringBoard's icon cache; iOS rebuilds both on the next boot.
CACHES="$MNT/private/var/mobile/Library/Caches"
rm -f "$CACHES"/com.apple.LaunchServices-*.csstore
[ -d "$CACHES/com.apple.IconsCache" ] && find "$CACHES/com.apple.IconsCache" -mindepth 1 -delete
img_finish

echo "Done. Doom is in $EMU_IMG. Next: ./doom/run_emu.sh"
