# shellcheck shell=bash disable=SC2034  # the variables are used by the scripts that source this file
# Settings for the NanoBoy scripts (sourced, not run directly).
NANOBOY="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=../tools/common.sh
source "$NANOBOY/../tools/common.sh"
EMU_IMG="${NANOBOY_IMG:-$BUILD/ios3.img}"  # the image install_emu.sh adds NanoBoy to
OUT="$ROOT/build/nanoboy"       # under this repository's git-ignored build/ directory
APP="$OUT/NanoBoy.app"
EXE=NanoBoy
BUNDLE_ID=com.n31.nanoboy
REPLACES_ICON=""                # the first free slot on the home screen

# Pinned sources. build.sh fetches them into $OUT/src.
GPSP_URL=https://github.com/libretro/gpsp.git
GPSP_COMMIT=5819380c2ffb0900219d700a382ee68c464ebb99
GAMBATTE_URL=https://github.com/libretro/gambatte-libretro.git
GAMBATTE_COMMIT=b14881d382d251c75dcf465ccc9e0f1e1bb39ca9
# Newer than the copy inside gpSP; Gambatte needs it
LRC_URL=https://github.com/libretro/libretro-common.git
LRC_COMMIT=ae22debd425c33fe355ac2e51d9a140d7e8b3fa6
