#!/bin/bash
# Copies build/nanoboy/NanoBoy.app into the emulator's iPhone OS 3 image
# (iOSOniPodNano/build/ios3.img, or $NANOBOY_IMG) in the first free home screen
# slot. Only touches the image file on the Mac, NOT an iPod.
set -euo pipefail
# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
# shellcheck source=../tools/install_app.sh
source "$ROOT/tools/install_app.sh"
install_app
echo "Done. NanoBoy is in $EMU_IMG. Next: ./nanoboy/run_emu.sh"
