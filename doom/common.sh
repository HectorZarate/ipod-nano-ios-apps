# shellcheck shell=bash disable=SC2034  # the variables are used by the scripts that source this file
# Settings for the Doom scripts (sourced, not run directly).
DOOM="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=../tools/common.sh
source "$DOOM/../tools/common.sh"
EMU_IMG="${DOOM_IMG:-$BUILD/ios3.img}"  # the image install_emu.sh adds Doom to
OUT="$ROOT/build/doom"          # under this repository's git-ignored build/ directory
APP="$OUT/Doom.app"
EXE=Doom
BUNDLE_ID=com.n31.doom
# The stock icon Doom takes the place of on the home screen
REPLACES_ICON=com.apple.nike

# Pinned inputs. build.sh fetches them into $OUT/src and checks them.
DOOMGENERIC_URL=https://github.com/ozkl/doomgeneric.git
DOOMGENERIC_COMMIT=e257a09527062bfb986b6e5e0780839b6cbd5b71
FREEDOOM_URL=https://github.com/freedoom/freedoom/releases/download/v0.13.0/freedoom-0.13.0.zip
FREEDOOM_SHA256=3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59
