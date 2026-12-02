# shellcheck shell=bash
# The install step every app's install_emu.sh runs (sourced after tools/common.sh):
# copies $APP into the emulator's iPhone OS 3 image $EMU_IMG, puts it on the home
# screen and registers it in SpringBoard's install cache. Before copying, checks
# every symbol the app imports against that image's own dyld shared cache.
# Only touches the image file on this Mac, never an iPod.
#
# Uses: APP, EXE, BUNDLE_ID, REPLACES_ICON (a stock icon to take the place of, or
# empty for the first free home screen slot), EMU_IMG.

install_app() {
    local name label
    name="$(basename "$APP")"
    label="$(basename "$APP" .app | tr '[:upper:]' '[:lower:]')"
    need_repo
    need_image_closed
    [ -x "$APP/$EXE" ] || { echo "Missing $APP. Run its build.sh first." >&2; exit 1; }

    # One backup of the image as it was before this app (about 900 MB). To undo
    # the install: mv "$EMU_IMG.before-$label" "$EMU_IMG"
    if [ ! -f "$EMU_IMG.before-$label" ]; then
        echo "== Backing up the image -> $EMU_IMG.before-$label"
        cp "$EMU_IMG" "$EMU_IMG.before-$label.part"
        mv "$EMU_IMG.before-$label.part" "$EMU_IMG.before-$label"
    fi

    img_mount
    [ -d "$MNT/System/Library/CoreServices/SpringBoard.app" ] ||
        { echo "$EMU_IMG does not look like an iPhone OS root image" >&2; exit 1; }

    echo "== Checking $EXE's imports against this image"
    python3 "$ROOT/tools/check_imports.py" \
        "$MNT/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv6" "$APP/$EXE"

    echo "== Copying $name to /Applications"
    rm -rf "${MNT:?}/Applications/$name"
    ditto --noqtn "$APP" "$MNT/Applications/$name"
    chmod -R u+rwX,go+rX "$MNT/Applications/$name"

    echo "== Home screen: $BUNDLE_ID${REPLACES_ICON:+ in place of $REPLACES_ICON}"
    python3 - "$MNT/System/Library/CoreServices/SpringBoard.app" \
        "$MNT/private/var/mobile/Library/Preferences/com.apple.springboard.plist" \
        "$BUNDLE_ID" "$REPLACES_ICON" <<'PY'
import plistlib
import sys
from pathlib import Path

base, saved, bundle_id, replace_id = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], sys.argv[4]
# The stock layouts (one per device model; N31AP is the iPod nano), plus the
# layout SpringBoard saves once the image has been booted.
paths = sorted(base.glob("N*AP.plist")) + ([saved] if saved.exists() else [])
placed = 0
for path in paths:
    try:
        data = plistlib.loads(path.read_bytes())
        if path == saved and "iconState" not in data:
            continue                    # SpringBoard hasn't saved a layout of its own
        pages = data["iconState"]["iconLists"]
        icons = [icon for page in pages for row in page["iconMatrix"] for icon in row
                 if isinstance(icon, dict)]
    except (plistlib.InvalidFileException, KeyError, TypeError, ValueError):
        if path == saved:
            print(f"  {path.name}: saved layout not recognised; the app may appear on the last page")
        continue                        # not a layout in the format this script knows
    if any(i.get("displayIdentifier") == bundle_id for i in icons):
        print(f"  {path.name}: already present")
        placed += 1
        continue
    if replace_id:
        old = [i for i in icons if i.get("displayIdentifier") == replace_id]
        if len(old) != 1:
            continue
        old[0]["displayIdentifier"] = bundle_id
    else:
        # The first free place: a short row, else a new row on a page that isn't
        # full, else a new page (pages are rows x columns; the nano's are 3 x 3).
        new = {"displayIdentifier": bundle_id}
        rows = [page["iconMatrix"] for page in pages]
        width = max(len(r) for m in rows for r in m)
        height = max(len(m) for m in rows)
        for m in rows:
            short = [r for r in m if len(r) < width]
            if short:
                short[0].append(new)
                break
            if len(m) < height:
                m.append([new])
                break
        else:
            pages.append({"iconMatrix": [[new]]})
    path.write_bytes(plistlib.dumps(data, fmt=plistlib.FMT_BINARY))
    print(f"  {path.name}: added")
    placed += 1
if not placed:
    where = f"a {replace_id} icon to replace" if replace_id else "a free slot"
    sys.exit(f"no home screen layout has {where}")
PY
    python3 "$ROOT/tools/add_to_install_cache.py" "$MNT" "/Applications/$name"
    # Icons: an app added offline is missing from the LaunchServices database, and
    # SpringBoard then shows it as a blank tile (as iOSOniPodNano's examples/nanochat
    # notes). Remove the database and SpringBoard's icon cache; iOS rebuilds both on
    # the next boot.
    local caches="$MNT/private/var/mobile/Library/Caches"
    rm -f "$caches"/com.apple.LaunchServices-*.csstore
    if [ -d "$caches/com.apple.IconsCache" ]; then
        find "$caches/com.apple.IconsCache" -mindepth 1 -delete
    fi
    img_finish
}
