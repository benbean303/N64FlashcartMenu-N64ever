#!/usr/bin/env bash
# Run the freshly built menu in gopher64 (SummerCart64 + SD card emulation).
#
# gopher64 keys the virtual SD card image to the ROM's SHA256, so every rebuild
# would otherwise start with a blank card. This script carries the newest
# existing image forward to the new hash before launching, so favorites and
# ROMs on the virtual card survive rebuilds.
#
# To put games on the virtual card: double-click the .img in the saves folder
# (mounts in Finder as "SD64"), drop .z64/.n64 files in, eject, relaunch.
set -euo pipefail

ROM="$(cd "$(dirname "$0")" && pwd)/output/N64FlashcartMenu.n64"
SAVES="$HOME/Library/Containers/io.github.gopher64.gopher64/Data/Library/Application Support/gopher64/saves"

[ -f "$ROM" ] || { echo "No $ROM — run ./build-rom.sh first"; exit 1; }

HASH=$(shasum -a 256 "$ROM" | awk '{print toupper($1)}')
IMG="$SAVES/N64FlashcartMenu-$HASH.img"

if [ ! -f "$IMG" ]; then
    PREV=$(ls -t "$SAVES"/N64FlashcartMenu-*.img 2>/dev/null | head -1 || true)
    if [ -n "$PREV" ]; then
        echo "[sd] carrying SD image forward: $(basename "$PREV") -> $(basename "$IMG")"
        cp "$PREV" "$IMG"
    else
        echo "[sd] no existing SD image — gopher64 will create a blank one"
    fi
fi

open -a Gopher64 "$ROM"
