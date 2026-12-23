/* frank-video — the video decoder on a PC: an elementary stream (.m1v) to raw yuv420p in display order.
 *   cc -O2 -Isrc/mpeg host/mpvtest.c src/mpeg/mpv.c -o build-host/mpvtest && mpvtest in.m1v out.yuv [apart]
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mpv.h"
static mpv_seq_t seq;
static FILE *out;
static void put(const mpv_frame_t *f) {
    for (int y = 0; y < seq.height; y++) fwrite(f->y + y * seq.mb_w * 16, 1, seq.width, out);
    for (int y = 0; y < (seq.height + 1) / 2; y++) fwrite(f->cb + y * seq.mb_w * 8, 1, (seq.width + 1) / 2, out);
    for (int y = 0; y < (seq.height + 1) / 2; y++) fwrite(f->cr + y * seq.mb_w * 8, 1, (seq.width + 1) / 2, out);
}
int main(int argc, char **argv) {
    if (argc < 3) return 1;
    FILE *f = fopen(argv[1], "rb");
    fseek(f, 0, SEEK_END);
    size_t n = ftell(f);
    rewind(f);
    uint8_t *d = calloc(n + 64, 1);
    if (fread(d, 1, n, f) != n) return 1;
    out = fopen(argv[2], "wb");
    mpv_frame_t fr[3];
    int fwd = -1, bwd = -1, pics = 0, bad = 0, maxs = 0;
    for (size_t i = 0; i + 4 < n;) {
        if (d[i] || d[i + 1] || d[i + 2] != 1) { i++; continue; }
        if (d[i + 3] == 0xB3) {
            if (!mpv_sequence(&seq, d + i, n - i)) return 2;
            if (fwd < 0 && bwd < 0) for (int k = 0; k < 3; k++) mpv_frame_at(&fr[k], calloc(MPV_FRAME_SIZE(seq.mb_w, seq.mb_h) + 4096, 1), seq.mb_w, seq.mb_h);
            i += 4;
        } else if (d[i + 3] == 0) {
            size_t e = i + 4;
            while (e < n && !(!d[e] && !d[e + 1] && d[e + 2] == 1 && (d[e + 3] == 0 || d[e + 3] >= 0xB3))) e++;
            mpv_pic_t p;
            if (!mpv_picture(&p, d + i, e - i)) { printf("picture %d: broken header\n", pics); bad++; i = e; continue; }
            p.seq = &seq, p.apart = argc > 3;
            int to;
            for (to = 0; to == fwd || to == bwd; to++) {}
            if (p.type == MPV_B) { p.fwd = fr[fwd < 0 ? bwd : fwd], p.bwd = fr[bwd]; }
            else { to = 0; while (to == bwd || (to == fwd)) to++; if (p.type == MPV_P) p.fwd = fr[bwd]; }
            p.to = fr[to];
            if (p.slices > maxs) maxs = p.slices;
            for (int k = p.slices - 1; k >= 0; k--)          /* any order */
                if (!mpv_slice(&p, k)) { printf("picture %d type %d slice %d: broken\n", pics, p.type, k); bad++; }
            if (p.type == MPV_B) put(&fr[to]);
            else { if (bwd >= 0) put(&fr[bwd]); fwd = bwd; bwd = to; }
            pics++;
            i = e;
        } else i++;
    }
    if (bwd >= 0) put(&fr[bwd]);
    printf("%dx%d, %d pictures, %d broken, %d slices at most\n", seq.width, seq.height, pics, bad, maxs);
    return bad != 0;
}
