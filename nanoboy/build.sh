#!/bin/bash
# Builds build/nanoboy/NanoBoy.app (iPhone OS 3.1): a game library with two
# libretro cores linked statically, gpSP (Game Boy Advance) and Gambatte
# (Game Boy / Game Boy Color), plus the frontend in src/. Fetches the cores at
# pinned commits into build/nanoboy/src. Command Line Tools' clang and the
# port's ld64: no Xcode and no iOS SDK. Never touches an iPod.
#
#   ./nanoboy/build.sh <game.gba|.gbc|.gb>...   bundle games you own (they are
#                                       copied into the app; no games are included)
#   DYNAREC=0 ./build.sh ...            gpSP's interpreter instead of its ARM dynarec
#   ARCH=armv6 ./build.sh ...           plain iPhone OS 3 baseline (default armv7,
#                                       tuned for the iPod nano 7G's Cortex-A5)
set -euo pipefail

# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
need_repo
HERE="$NANOBOY"
SRC="$OUT/src"
GPSP="$SRC/gpsp"
GAMBATTE="$SRC/gambatte-libretro"
LRC="$SRC/libretro-common"
OBJ="$OUT/obj"
# libc and libc++ headers only: the Command Line Tools' macOS SDK is enough;
# everything links against stubs of iPhone OS 3's own libraries.
SDK="$(xcrun --show-sdk-path)"
LDW="$REPO/n31/tools/ld_wrapper.sh"
DYNAREC="${DYNAREC:-1}"

[ $# -ge 1 ] || { echo "usage: $0 <game.gba|.gbc|.gb>..." >&2; exit 2; }
for rom in "$@"; do
    [ -f "$rom" ] || { echo "No such file: $rom" >&2; exit 2; }
    case "$rom" in *.gba|*.gbc|*.gb) ;; *) echo "Not a .gba/.gbc/.gb file: $rom" >&2; exit 2 ;; esac
done

ARCH="${ARCH:-armv7}"
export IOS3_ARCH="$ARCH"
case "$ARCH" in
    armv7) TUNE=(-mcpu=cortex-a5) ;;
    armv6) TUNE=() ;;
    *) echo "ARCH must be armv6 or armv7" >&2; exit 2 ;;
esac

# fetch <dir> <url> <commit>: a clean checkout of exactly that commit
fetch() {
    local dir="$1" url="$2" commit="$3"
    echo "== $(basename "$dir") $commit"
    [ -d "$dir/.git" ] || git clone -q "$url" "$dir"
    if ! git -C "$dir" cat-file -e "$commit^{commit}" 2>/dev/null; then
        git -C "$dir" fetch -q origin ||
            { echo "Could not update $dir: delete it and retry" >&2; exit 1; }
    fi
    git -C "$dir" checkout -q --force "$commit"
    git -C "$dir" clean -qfdx
}
mkdir -p "$SRC"
fetch "$GPSP" "$GPSP_URL" "$GPSP_COMMIT"
fetch "$GAMBATTE" "$GAMBATTE_URL" "$GAMBATTE_COMMIT"
fetch "$LRC" "$LRC_URL" "$LRC_COMMIT"

rm -rf "$OBJ" "$APP"
mkdir -p "$OBJ/gba" "$OBJ/gbc" "$OBJ/app" "$APP"

# -Wno-incompatible-sysroot: the macOS SDK is used for its headers only.
BASE=(-target "$ARCH-apple-ios3.1" -marm "${TUNE[@]}" -isysroot "$SDK" -Wno-incompatible-sysroot -O2
      -fno-stack-protector -D_FORTIFY_SOURCE=0)
# No C++ runtime exists for this toolchain on iPhone OS 3 (it has GNU libstdc++,
# the SDK headers are libc++): instantiate the templates locally, no exceptions
# or RTTI, and src/cxx_shim.cpp supplies operator new/delete and the rest.
CXXFLAGS=(-std=c++11 -fno-exceptions -fno-rtti -D_LIBCPP_DISABLE_EXTERN_TEMPLATE)

# Each core keeps its libretro API under a prefix (gba_retro_init, ...) and is
# pre-linked into one object that exports nothing else, so the two cores'
# private copies of libretro-common and other internals cannot collide.
API=(set_environment set_video_refresh set_audio_sample set_audio_sample_batch
     set_input_poll set_input_state init deinit api_version get_system_info
     get_system_av_info set_controller_port_device reset run serialize_size serialize
     unserialize cheat_reset cheat_set load_game load_game_special unload_game
     get_region get_memory_data get_memory_size)

# prelink_core <prefix> <objects...>: writes $OBJ/core_<prefix>.o
prelink_core() {
    local prefix="$1"; shift
    local exports="$OBJ/$prefix/exports.txt"
    : > "$exports"
    for a in "${API[@]}"; do echo "_${prefix}_retro_$a" >> "$exports"; done
    "$LDW" -r -arch "$ARCH" -exported_symbols_list "$exports" -o "$OBJ/core_$prefix.o" "$@"
}

rename_header() {
    local prefix="$1" h="$OBJ/$1/rename.h"
    : > "$h"
    for a in "${API[@]}"; do echo "#define retro_$a ${prefix}_retro_$a" >> "$h"; done
    echo "$h"
}

# ---------------------------------------------------------------- gpSP (GBA)
echo "== gpSP (Game Boy Advance), dynarec=$DYNAREC"
GBA_DEFS=(-D__LIBRETRO__ -DHAVE_STRINGS_H -DHAVE_STDINT_H -DHAVE_INTTYPES_H -DINLINE=inline
          -DFRONTEND_SUPPORTS_RGB565 -DNDEBUG -include "$(rename_header gba)"
          -I"$GPSP" -I"$GPSP/libretro" -I"$GPSP/libretro/libretro-common/include")
if [ "$DYNAREC" = 1 ]; then
    # Full-size translation caches (10 MiB ROM + 512 KiB RAM). They are anonymous
    # mmap memory, so only the part holding generated code uses RAM, and big
    # games like The Minish Cap stop overflowing (and flushing) a 2 MiB cache.
    GBA_DEFS+=(-DHAVE_DYNAREC -DARM_ARCH -DMMAP_JIT_CACHE)
fi
# Same lists as gpSP's Makefile.common
GBA_C=(main.c gba_memory.c savestate.c input.c sound.c cheats.c memmap.c serial.c gbp.c
       rfu.c serial_proto.c libretro/libretro.c gba_cc_lut.c
       libretro/libretro-common/compat/compat_posix_string.c
       libretro/libretro-common/compat/compat_strl.c
       libretro/libretro-common/compat/fopen_utf8.c
       libretro/libretro-common/encodings/encoding_utf.c
       libretro/libretro-common/file/file_path.c
       libretro/libretro-common/file/file_path_io.c
       libretro/libretro-common/streams/file_stream.c
       libretro/libretro-common/string/stdstring.c
       libretro/libretro-common/time/rtime.c
       libretro/libretro-common/vfs/vfs_implementation.c)
if [ "$DYNAREC" = 1 ]; then
    # memmap.c's Apple path needs MAP_JIT, which iPhone OS 3 lacks;
    # src/jit_ios3.c provides the same two functions.
    NEW=(cpu_threaded.c)
    for f in "${GBA_C[@]}"; do [ "$f" = memmap.c ] || NEW+=("$f"); done
    GBA_C=("${NEW[@]}")
fi
GBA_OBJS=()
for f in "${GBA_C[@]}"; do
    o="$OBJ/gba/$(echo "$f" | tr / _).o"
    # Upstream code; its warnings are upstream's.
    clang "${BASE[@]}" "${GBA_DEFS[@]}" -std=gnu99 -w -c "$GPSP/$f" -o "$o"
    GBA_OBJS+=("$o")
done
for f in video.cc cpu.cc; do
    o="$OBJ/gba/$f.o"
    clang++ "${BASE[@]}" "${GBA_DEFS[@]}" "${CXXFLAGS[@]}" -w -c "$GPSP/$f" -o "$o"
    GBA_OBJS+=("$o")
done
# gpSP's built-in open-source BIOS (.incbin relative to the core directory)
(cd "$GPSP" && clang "${BASE[@]}" "${GBA_DEFS[@]}" -c bios_data.S -o "$OBJ/gba/bios_data.o")
GBA_OBJS+=("$OBJ/gba/bios_data.o")
if [ "$DYNAREC" = 1 ]; then
    # arm_stub.S is written for ELF: drop .type/.size, and give the C symbols
    # it calls their Mach-O leading underscore (found by assembling once).
    STUB="$OBJ/gba/arm_stub_macho.S"
    python3 -I - "$GPSP/arm/arm_stub.S" "$STUB" <<'PY'
import re, sys
s = open(sys.argv[1]).read()
s = re.sub(r"\.type\s+[^;\n]*;?", "", s)
s = re.sub(r"\.size\s+[^;\n]*", "", s)
open(sys.argv[2], "w").write(s)
PY
    (cd "$GPSP" && clang "${BASE[@]}" "${GBA_DEFS[@]}" -Iarm -c "$STUB" -o "$OBJ/gba/arm_stub_pass1.o")
    nm -u "$OBJ/gba/arm_stub_pass1.o" | awk '!/^_/{printf "#define %s _%s\n", $1, $1}' > "$OBJ/gba/arm_stub_syms.h"
    (cd "$GPSP" && clang "${BASE[@]}" "${GBA_DEFS[@]}" -Iarm -include "$OBJ/gba/arm_stub_syms.h" \
        -c "$STUB" -o "$OBJ/gba/arm_stub.o")
    if nm -u "$OBJ/gba/arm_stub.o" | grep -v '^_'; then
        echo "arm_stub.o still has symbols without a Mach-O underscore" >&2
        exit 1
    fi
    GBA_OBJS+=("$OBJ/gba/arm_stub.o")
fi
prelink_core gba "${GBA_OBJS[@]}"

# -------------------------------------------------------- Gambatte (GB / GBC)
echo "== Gambatte (Game Boy / Game Boy Color)"
# VIDEO_RGB565 as in Gambatte's Makefile: 16-bit pixels, matching what it reports
GBC_DEFS=(-D__LIBRETRO__ -DHAVE_STDINT_H -DHAVE_INTTYPES_H -DINLINE=inline
          -DFRONTEND_SUPPORTS_RGB565 -DVIDEO_RGB565 -DNDEBUG -include "$(rename_header gbc)"
          -I"$GAMBATTE/libgambatte/src" -I"$GAMBATTE/libgambatte/include"
          -I"$GAMBATTE/common" -I"$GAMBATTE/common/resample"
          -I"$GAMBATTE/libgambatte/libretro" -I"$LRC/include")
GBC_OBJS=()
# Same list as Gambatte's Makefile.common (SOURCES_CXX, no network serial)
while IFS= read -r f; do
    o="$OBJ/gbc/$(echo "$f" | tr / _).o"
    clang++ "${BASE[@]}" "${GBC_DEFS[@]}" "${CXXFLAGS[@]}" -w -c "$GAMBATTE/$f" -o "$o"
    GBC_OBJS+=("$o")
done < <(sed -n '/^SOURCES_CXX/,/^$/p' "$GAMBATTE/Makefile.common" |
         grep -o 'CORE_DIR)[^ \\]*' | sed 's|CORE_DIR)|libgambatte/src|')
for f in libgambatte/libretro/gambatte_log.c libgambatte/libretro/blipper.c \
         libgambatte/libretro/cc_resampler.c; do
    o="$OBJ/gbc/$(basename "$f").o"
    clang "${BASE[@]}" "${GBC_DEFS[@]}" -std=gnu99 -w -c "$GAMBATTE/$f" -o "$o"
    GBC_OBJS+=("$o")
done
for f in compat/compat_posix_string.c compat/compat_strcasestr.c compat/compat_strl.c \
         compat/fopen_utf8.c encodings/encoding_utf.c file/file_path.c file/file_path_io.c \
         streams/file_stream.c streams/file_stream_transforms.c string/stdstring.c string/rstrtod.c \
         time/rtime.c vfs/vfs_implementation.c; do
    o="$OBJ/gbc/lrc_$(echo "$f" | tr / _).o"
    clang "${BASE[@]}" "${GBC_DEFS[@]}" -std=gnu99 -w -c "$LRC/$f" -o "$o"
    GBC_OBJS+=("$o")
done
prelink_core gbc "${GBC_OBJS[@]}"

# ------------------------------------------------------------------ frontend
echo "== Frontend"
APP_OBJS=("$OBJ/core_gba.o" "$OBJ/core_gbc.o")
WARN=(-Wall -Wextra -Wno-cast-function-type-mismatch)
# TEST_LOG=1: status lines for NanoEmu's test harness (never in an iPod build)
APP_DEFS=()
[ "${TEST_LOG:-0}" = 1 ] && APP_DEFS+=(-DNB_TEST_LOG)
for f in "$HERE"/src/*.c; do
    o="$OBJ/app/$(basename "$f").o"
    clang "${BASE[@]}" -I"$LRC/include" -DNANOBOY_DYNAREC="$DYNAREC" ${APP_DEFS[@]+"${APP_DEFS[@]}"} \
        -std=gnu99 "${WARN[@]}" \
        -c "$f" -o "$o"
    APP_OBJS+=("$o")
done
for f in "$HERE"/src/*.cpp; do
    o="$OBJ/app/$(basename "$f").o"
    clang++ "${BASE[@]}" "${CXXFLAGS[@]}" "${WARN[@]}" -Wno-#warnings -c "$f" -o "$o"
    APP_OBJS+=("$o")
done

echo "== Linking"
# shellcheck source=../tools/link_ios3.sh
source "$ROOT/tools/link_ios3.sh"
ios3_link "$OUT" "$APP/$EXE" "${APP_OBJS[@]}"

echo "== Bundling"
cp "$HERE/app/Info.plist" "$APP/Info.plist"
plutil -convert binary1 "$APP/Info.plist"
printf 'APPL????' > "$APP/PkgInfo"
# CgBI is the PNG format SpringBoard expects
python3 "$ROOT/tools/png_to_cgbi.py" "$HERE/app/Icon.png" "$APP/Icon.png"
mkdir -p "$APP/Games"
for rom in "$@"; do cp "$rom" "$APP/Games/"; done
cp "$GPSP/COPYING" "$APP/GPSP-LICENSE.txt"
cp "$GAMBATTE/COPYING" "$APP/GAMBATTE-LICENSE.txt"
# Where the GPL source of this binary is (GPLv2 sections 2a and 3)
REV="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
cat > "$APP/SOURCE.txt" <<SRCEOF
NanoBoy.app is built from:
- nanoboy/ in https://github.com/HectorZarate/ipod-nano-ios-apps at $REV (GPL-2.0)
- gpSP, $GPSP_URL, commit $GPSP_COMMIT (GPL-2.0)
- Gambatte, $GAMBATTE_URL, commit $GAMBATTE_COMMIT (GPL-2.0)
- libretro-common, $LRC_URL, commit $LRC_COMMIT (MIT-style)
SRCEOF

# SpringBoard runs as "mobile" and must be able to read everything.
chmod 755 "$APP" "$APP/Games" "$APP/$EXE"
find "$APP" -type f ! -name "$EXE" -exec chmod 644 {} +

file "$APP/$EXE"
du -sh "$APP"
echo "Done: $APP. Next: ./nanoboy/install_emu.sh"
