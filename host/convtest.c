/* frank-video — the 32-bit line converter against plain arithmetic, every Y, Cb, Cr.
 *   cc -O2 -Isrc/fw host/convtest.c src/fw/convert.c -o build-host/convtest && build-host/convtest
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "convert.h"
static int cl(double v) { return v < 0 ? 0 : v > 255 ? 255 : (int)floor(v + .5); }
int main(void) {
    int worst = 0, stray = 0;
    conv32_init(0, 10, 10);
    for (int cb = 0; cb < 256; cb++) for (int cr = 0; cr < 256; cr++) {
        uint8_t y[256], b[128], r[128];
        uint32_t o[256], d[512];
        for (int i = 0; i < 256; i++) y[i] = (uint8_t)i, b[i / 2] = (uint8_t)cb, r[i / 2] = (uint8_t)cr;
        conv32_row(y, b, r, 256, o);
        conv32_row2(y, b, r, 256, d, true);
        for (int i = 16; i < 236; i++) {
            const double l = 1.16438 * (i - 16);
            const int w[3] = {cl(l + 2.01723 * (cb - 128)), cl(l - .81297 * (cr - 128) - .39176 * (cb - 128)), cl(l + 1.59603 * (cr - 128))};
            for (int k = 0; k < 3; k++) {
                const int e = abs((int)(o[i] >> (8 * k) & 255) - w[k]);
                if (e > worst) worst = e;
                const int m = (int)((o[i] >> (8 * k) & 255) + (o[i + 1] >> (8 * k) & 255)) / 2;
                if ((int)(d[2 * i + 1] >> (8 * k) & 255) != m) stray++;
            }
            if (o[i] & ~PX32(255, 255, 255) || d[2 * i] != o[i]) stray++;
        }
    }
    printf("worst error %d of 255, stray %d\n", worst, stray);
    return worst > 2 || stray;
}
