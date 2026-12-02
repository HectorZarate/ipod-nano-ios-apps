#!/bin/bash
# Copies build/doom/Doom.app into the emulator's iPhone OS 3 image
# (iOSOniPodNano/build/ios3.img, or $DOOM_IMG) in place of Nike + iPod on the
# first home screen page. Only touches the image file on the Mac, NOT an iPod.
set -euo pipefail
# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
# shellcheck source=../tools/install_app.sh
source "$ROOT/tools/install_app.sh"
install_app
echo "Done. Doom is in $EMU_IMG. Next: ./doom/run_emu.sh"
