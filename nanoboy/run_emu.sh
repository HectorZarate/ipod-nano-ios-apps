#!/bin/bash
# Starts NanoEmu with the iPhone OS 3 image (build/ios3.img). NanoBoy is on the
# home screen. In the emulator window: h = Home, p = Power.
set -euo pipefail
# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
need_repo
cd "$REPO"
exec ./start emu 3
