#!/bin/bash
# frank-video — the menu screens rendered on this machine (no board needed),
# through the firmware's own drawing code, as PNGs.
#
#   SHOT=picture.yuv tools/host_render.sh [OUT_DIR]   (default build-host/ui)
#
# FN_PIO=1 "$OUT/host_render" "$OUT" shows the PIO outputs' colours.
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build-host/ui}
mkdir -p "$OUT"
U=src/ui
cc -O1 -g -Wall -Wno-unused-function -Isrc -I$U -I$U/fonts tools/host_render.c $U/*.c -lm -o "$OUT/host_render"
"$OUT/host_render" "$OUT"
${PYTHON:-python3} - "$OUT" <<'PY'
import glob, os, sys
from PIL import Image
for p in glob.glob(os.path.join(sys.argv[1], "*.ppm")):
    Image.open(p).save(p[:-4] + ".png")
    os.remove(p)
PY
echo "PNGs in $OUT/"
