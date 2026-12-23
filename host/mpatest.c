/* frank-video — the sound decoder on a PC: .mp2 to raw 16-bit stereo.
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "mpa.h"
int main(int argc, char **argv) {
    static mpa_t m; static uint8_t d[1 << 24]; uint32_t out[MPA_SAMPLES]; mpa_info_t h; int n = 0;
    if (argc < 3) return 1;
    FILE *f = fopen(argv[1], "rb"), *o = fopen(argv[2], "wb");
    size_t len = fread(d, 1, sizeof d - 64, f);
    mpa_reset(&m);
    for (size_t i = 0; i + 4 < len;) {
        int b = mpa_header(&h, d + i);
        if (!b) { i++; continue; }
        if (!mpa_decode(&m, d + i, out)) return 2;
        fwrite(out, 4, MPA_SAMPLES, o); i += b; n++;
    }
    printf("%d frames, %d Hz, %d channels, %d kbps\n", n, h.rate, h.channels, h.kbps);
}
