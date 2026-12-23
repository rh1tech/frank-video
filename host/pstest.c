/* frank-video — the demuxer on a PC, fed in uneven pieces: file to .v and .a
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ps.h"
static FILE *fv, *fa; static int vp, ap; static int64_t v0 = PS_NO_PTS, a0 = PS_NO_PTS;
static void v(void *u, const uint8_t *p, size_t n, int64_t t) { (void)u; if (t != PS_NO_PTS) { vp++; if (v0 == PS_NO_PTS) v0 = t; } fwrite(p, 1, n, fv); }
static void a(void *u, const uint8_t *p, size_t n, int64_t t) { (void)u; if (t != PS_NO_PTS) { ap++; if (a0 == PS_NO_PTS) a0 = t; } fwrite(p, 1, n, fa); }
int main(int argc, char **argv) {
    static uint8_t d[1 << 26], in[1 << 18];
    if (argc < 4) return 1;
    size_t n = fread(d, 1, sizeof d, fopen(argv[1], "rb")), have = 0;
    fv = fopen(argv[2], "wb"), fa = fopen(argv[3], "wb");
    ps_t s = {.video = v, .audio = a, .bare = ps_probe(d, n) == 2};
    for (size_t i = 0; i < n || have;) {
        size_t k = 1 + rand() % 70000; if (k > n - i) k = n - i;
        memcpy(in + have, d + i, k); i += k; have += k;
        size_t used = ps_feed(&s, in, have, i == n);
        memmove(in, in + used, have -= used); if (i == n) break;
    }
    printf("probe %d, %d packets, video stamps %d from %.3f, sound %d from %.3f; last %.3f\n", ps_probe(d, n), s.packets, vp, v0 / 90000., ap, a0 / 90000., ps_find_pts(d + (n > 65536 ? n - 65536 : 0), n > 65536 ? 65536 : n, 0xE0, true) / 90000.);
}
