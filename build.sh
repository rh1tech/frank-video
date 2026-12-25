#!/bin/bash
#
# frank-video — an MPEG-1 video player for RP2350
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# https://github.com/rh1tech/frank-video
#
# Licensed under the GNU General Public License v3.0 or later.
# See LICENSE for the full license text.
#
# Usage: ./build.sh [BOARD] [composite|cvbs] [usb|uart] [-clean] [cmake options...]
#   BOARD    M1 M2 NA NB FZ FN Z0 OP AF OL PB (default M2)
#   composite, cvbs   a television's picture instead of HDMI's: M2 (FRANK PGA
#            rev A), PB (FRANK PGA rev B, one pin)
#   uart     the console on UART0 (a debug probe; PB), USB stays the keyboard's
#   usb      a development build: the USB CDC console on the native port
#            ("~BOOT~", "~C help~"), the keyboard on PS/2 or PIO-USB.
#            Without it the native port is the keyboard's and the gamepads'.
#   -clean   start the build directory over
# Output: build/<board>[-<output>][-usb|-uart]/<board>_frank-video_<output>.uf2
# FRANK_SDK may point at another frank-sdk checkout (default: ./frank-sdk).

set -euo pipefail
cd "$(dirname "$0")"
BOARD=M2; USB=0; UART=0; OUT=; CLEAN=0; OPTS=()
for a in "$@"; do
    case $a in
        usb) USB=1 ;;
        uart) UART=1 ;;
        composite|cvbs) OUT=$a ;;
        -clean) CLEAN=1 ;;
        -D*) OPTS+=("$a") ;;
        -h|--help) sed -n 11,24p "$0"; exit 0 ;;
        *) BOARD=$(echo "$a" | tr a-z A-Z) ;;
    esac
done
B=build/$(echo "$BOARD" | tr A-Z a-z)
[ -n "$OUT" ] && B=$B-$OUT && OPTS+=(-DFRANK_VIDEO_OUT=$OUT)
[ $UART = 1 ] && B=$B-uart && OPTS+=(-DFRANK_CONSOLE=uart -DFRANK_USB_HOST=native)
[ $USB = 1 ] && B=$B-usb && OPTS+=(-DFRANK_CONSOLE=usb)
[ $CLEAN = 1 ] && rm -rf "$B"
mkdir -p build
# The shell may export a stale PICO_SDK_PATH; use it only if it exists.
[ -d "${PICO_SDK_PATH:-}" ] || PICO_SDK_PATH="$HOME/pico/pico-sdk"
cmake -S . -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DFRANK_BOARD="$BOARD" \
    -DPICO_SDK_PATH="$PICO_SDK_PATH" ${FRANK_SDK:+-DFRANK_SDK_PATH=$FRANK_SDK} ${OPTS[@]+"${OPTS[@]}"} \
    > "$B.cmake.log" 2>&1 || { tail -20 "$B.cmake.log"; exit 1; }
grep "frank-video: " "$B.cmake.log" | sed 's/^-- //'
if ! ninja -C "$B" > "$B.build.log" 2>&1; then
    grep -E "error|FAILED|undefined|overflow" "$B.build.log" | cut -c1-300 | head -20
    echo "build failed: $B.build.log" >&2; exit 1
fi
grep -E "warning:" "$B.build.log" | grep -v "pico-sdk/\|frank-sdk/" || true
grep -E "^ +(RAM|PSRAM):" "$B.build.log" | sed 's/^ */  /'
ls -1 "$B"/*.uf2
