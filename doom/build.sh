#!/bin/bash
# Builds Doom.app (armv6, iPhone OS 3.1) from doomgeneric + app/doom_ios.c with the
# Command Line Tools' clang and the port's open-source ld64: no Xcode and no iOS SDK
# (the Command Line Tools' macOS SDK is only used for libc headers).
# Fetches doomgeneric and Freedoom at pinned versions into build/doom/src.
# Output: build/doom/Doom.app. Never touches an iPod.
set -euo pipefail
# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
need_repo

SRC="$OUT/src"
ENGINE="$SRC/doomgeneric/doomgeneric"
OBJ="$OUT/obj"
# libc headers only: the Command Line Tools' macOS SDK is enough (no Xcode or
# iOS SDK needed); everything links against stubs of iPhone OS 3's own libraries.
SDK="$(xcrun --show-sdk-path)"
mkdir -p "$SRC" "$OBJ"

echo "== doomgeneric $DOOMGENERIC_COMMIT"
if [ ! -d "$SRC/doomgeneric/.git" ]; then
    git clone -q "$DOOMGENERIC_URL" "$SRC/doomgeneric"
fi
if ! git -C "$SRC/doomgeneric" cat-file -e "$DOOMGENERIC_COMMIT^{commit}" 2>/dev/null; then
    git -C "$SRC/doomgeneric" fetch -q origin ||
        { echo "Could not update $SRC/doomgeneric: delete it and retry" >&2; exit 1; }
fi
git -C "$SRC/doomgeneric" checkout -q --force "$DOOMGENERIC_COMMIT"
git -C "$SRC/doomgeneric" clean -qfdx
# Drop the Linux zenity error box (it calls system()); errors go to stderr instead.
git -C "$SRC/doomgeneric" apply -p0 "$DOOM/patches/doomgeneric-no-zenity.patch"

WAD_ZIP="$SRC/freedoom-0.13.0.zip"
if [ ! -f "$WAD_ZIP" ]; then
    echo "== Freedoom 0.13.0"
    curl -fL --proto '=https' -o "$WAD_ZIP.part" "$FREEDOOM_URL"
    echo "$FREEDOOM_SHA256  $WAD_ZIP.part" | shasum -a 256 -c - >/dev/null ||
        { rm -f "$WAD_ZIP.part"; echo "Freedoom download checksum mismatch; retry" >&2; exit 1; }
    mv "$WAD_ZIP.part" "$WAD_ZIP"
fi
echo "$FREEDOOM_SHA256  $WAD_ZIP" | shasum -a 256 -c - >/dev/null ||
    { echo "Freedoom zip checksum mismatch: delete $WAD_ZIP and retry" >&2; exit 1; }

# -Wno-incompatible-sysroot: the macOS SDK is used for its libc headers only.
# -D_FORTIFY_SOURCE=0, -fno-stack-protector: iPhone OS 3's libSystem has no
#   __*_chk functions or stack-guard symbols to link against.
CFLAGS=(-target armv6-apple-ios3.1 -marm -isysroot "$SDK" -Wno-incompatible-sysroot -O2
        -fno-stack-protector -D_FORTIFY_SOURCE=0
        -DN31_IOS -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 -I"$ENGINE")

echo "== Compiling the engine"
rm -f "$OBJ"/*.o
OBJS=()
for f in $(sed -n 's/^SRC_DOOM = //p' "$ENGINE/Makefile" | tr ' ' '\n' | grep -v xlib | sed 's/\.o$//'); do
    # The engine is old C; its warnings are upstream's.
    clang "${CFLAGS[@]}" -DNORMALUNIX -std=gnu89 -w -c "$ENGINE/$f.c" -o "$OBJ/$f.o"
    OBJS+=("$OBJ/$f.o")
done

echo "== Compiling app/doom_ios.c"
clang "${CFLAGS[@]}" -std=gnu99 -Wall -Wextra -c "$DOOM/app/doom_ios.c" -o "$OBJ/doom_ios.o"
OBJS+=("$OBJ/doom_ios.o")

echo "== Linking (ld64, armv6, iPhone OS 3.1)"
rm -rf "$APP"
mkdir -p "$APP"
# shellcheck source=../tools/link_ios3.sh
source "$ROOT/tools/link_ios3.sh"
ios3_link "$OUT" "$APP/Doom" "${OBJS[@]}"

echo "== Bundling"
cp "$DOOM/app/Info.plist" "$APP/Info.plist"
plutil -convert binary1 "$APP/Info.plist"
printf 'APPL????' > "$APP/PkgInfo"
# CgBI is the PNG format of the stock app icons, which SpringBoard expects
python3 "$ROOT/tools/png_to_cgbi.py" "$DOOM/app/Icon.png" "$APP/Icon.png"
unzip -p "$WAD_ZIP" freedoom-0.13.0/freedoom1.wad > "$APP/freedoom1.wad"
unzip -p "$WAD_ZIP" freedoom-0.13.0/COPYING.txt > "$APP/FREEDOOM-COPYING.txt"
unzip -p "$WAD_ZIP" freedoom-0.13.0/CREDITS.txt > "$APP/FREEDOOM-CREDITS.txt"
cp "$SRC/doomgeneric/LICENSE" "$APP/DOOMGENERIC-LICENSE.txt"
# Where the GPL source of this binary is (GPLv2 sections 2a and 3)
REPO_REV="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
cat > "$APP/SOURCE.txt" <<EOF
Doom.app is built from:
- doomgeneric, https://github.com/ozkl/doomgeneric, commit $DOOMGENERIC_COMMIT
  (GPL-2.0-or-later), modified by doom/patches/doomgeneric-no-zenity.patch
- doom/ in https://github.com/HectorZarate/ipod-nano-ios-apps at $REPO_REV (MIT)
- Freedoom $FREEDOOM_URL (BSD-3-Clause)
EOF

# SpringBoard runs as "mobile" and must be able to read everything.
chmod 755 "$APP" "$APP/Doom"
find "$APP" -type f ! -name Doom -exec chmod 644 {} +

file "$APP/Doom"
du -sh "$APP"
echo "Done: $APP. Next: ./doom/install_emu.sh"
