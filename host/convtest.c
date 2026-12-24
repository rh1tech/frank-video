/* frank-video — the 32-bit line converter against plain arithmetic, every Y, Cb, Cr.
 *   cc -O2 -Isrc/fw host/convtest.c src/fw/convert.c -o build-host/convtest && build-host/convtest
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "convert.h"
static int cl(double v) { return v < 0 ? 0 : v > 255 ? 255 : (int)floor(v + .5); }
static conv32_c_t c[360];
int main(void) {
    int worst = 0, stray = 0;
    conv32_init(0, 10, 10, 256, 0, 160);
    for (int cb = 0; cb < 256; cb++) for (int cr = 0; cr < 256; cr++) {
        uint8_t y[256], b[128], r[128];
        uint32_t o[256], d[512];
        for (int i = 0; i < 256; i++) y[i] = (uint8_t)i, b[i / 2] = (uint8_t)cb, r[i / 2] = (uint8_t)cr;
        conv32_colours(b, r, 128, c);
        conv32_row(y, c, 256, o, false);
        conv32_row2(y, c, 256, d, true, false);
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
    /* the rows by steps, and the grille, against the plain ones: every width */
    uint8_t y[720], b[360], r[360];
    static uint32_t plain[720], got[760], want[760];
    static uint16_t steps[360];
    for (int i = 0; i < 720; i++) y[i] = (uint8_t)rand(), b[i / 2] = (uint8_t)rand(), r[i / 2] = (uint8_t)rand();
    conv32_colours(b, r, 180, c), conv32_colours(b + 180, r + 180, 180, c + 180);
    conv32_row(y, c, 720, plain, false);
    int bad = 0, widths = 0;
    for (int sw = 160; sw <= 720; sw += 2)
        for (int w = 320; w <= 720; w += 4) {
            if (!conv32_steps(steps, sw, w)) { if (w <= 2 * sw) bad++; continue; }
            widths++;
            if (conv32_row_any(y, c, sw, steps, got, false) != got + w) bad++;
            for (int i = 0; i < w; i++) if (got[i] != plain[(i * 2 + 1) * sw / (w * 2)]) { bad++; break; }
        }
    for (int n = 2; n <= 720; n += 2) {
        for (int i = 0; i < n; i++) want[i] = plain[i] - (plain[i] >> 2 & (0x3F3F3F & ~(0xFF0000u >> (i % 3 * 8))));
        if (conv32_row_grille(y, c, n, got) != got + n) bad++;
        for (int i = 0; i < n; i++) if (got[i] != want[i]) { bad++; break; }
        for (int i = 0; i < n; i++) got[i] = plain[i];
        conv32_grille(got, n);
        for (int i = 0; i < n; i++) if (got[i] != want[i]) { bad++; break; }
    }
    /* coarse colours: those of the means, twice each */
    static conv32_c_t k[360], m[180];
    uint8_t mb[180], mr[180];
    for (int i = 0; i < 180; i++) mb[i] = (uint8_t)((b[2 * i] + b[2 * i + 1]) >> 1), mr[i] = (uint8_t)((r[2 * i] + r[2 * i + 1]) >> 1);
    conv32_colours(mb, mr, 180, m), conv32_colours_coarse(b, r, 360, k);
    for (int i = 0; i < 360; i++) if (k[i].more != m[i / 2].more || k[i].less != m[i / 2].less) { bad++; break; }
    /* a tape with nothing wrong: grey stays grey, and rows end where they should */
    uint8_t flat[720], grey[360];
    static uint32_t none[360];
    uint32_t st[2];
    for (int i = 0; i < 720; i++) flat[i] = 126, grey[i / 2] = 128;
    conv32_colours_tape(grey, grey, 180, k, 100, st, true);
    for (int n = 320; n <= 720; n += 4) {
        if (conv32_tape(flat, k, n, none, got) != got + n) bad++;
        for (int i = 0; i < n; i++) if (got[i] != PX32(128, 128, 128)) { bad++; break; }
    }
    conv32_steps(steps, 560, 640);
    if (conv32_tape_any(flat, k, 560, none, steps, got) != got + 640) bad++;
    for (int i = 0; i < 640; i++) if (got[i] != PX32(128, 128, 128)) { bad++; break; }
    if (conv32_tape2(flat, k, 320, none, got) != got + 640) bad++;
    for (int i = 0; i < 640; i++) if (got[i] != PX32(128, 128, 128)) { bad++; break; }
    printf("%d widths by steps, 360 with the grille: %d wrong\n", widths, bad);
    stray += bad;
    printf("worst error %d of 255, stray %d\n", worst, stray);
    return worst > 3 || stray;      /* (the colours are halved on the way) */
}
