/*
 * frank-video — the MPEG-1 video decoder (see mpv.h), for the Cortex-M33:
 * the codes by table (mpv_tables.h), the transform and the prediction with
 * the DSP instructions. On a PC (the host test) those are plain C.
 *
 * Its shape and the code tables come from pl_mpeg by Dominic Szablewski (MIT).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "mpv.h"

#include <string.h>

#ifdef __ARM_FEATURE_DSP
#include <arm_acle.h>
#include "pico.h"
#define MPV_TABLE __not_in_flash("mpv_tables")
#define HOT(f) __time_critical_func(f)
#define SMUAD(a, b) __smuad(a, b)
#define SMUSD(a, b) __smusd(a, b)
#define SMUADX(a, b) __smuadx(a, b)
#define SMUSDX(a, b) __smusdx(a, b)
#define SMLAD(a, b, c) __smlad(a, b, c)
#define SMLSD(a, b, c) __smlsd(a, b, c)
#define SMLADX(a, b, c) __smladx(a, b, c)
#define USAT16(a) __usat16(a, 8)
#define UXTB16(a) __uxtb16(a)
#define UXTB16_8(a) ({ uint32_t r_; __asm__("uxtb16 %0, %1, ror #8" : "=r"(r_) : "r"(a)); r_; })
#define SADD16(a, b) __sadd16(a, b)
#define PKHBT(lo, hi) ({ uint32_t r_; __asm__("pkhbt %0, %1, %2, lsl #16" : "=r"(r_) : "r"(lo), "r"(hi)); r_; })
#define PKHBT0(lo, hi) ({ uint32_t r_; __asm__("pkhbt %0, %1, %2" : "=r"(r_) : "r"(lo), "r"(hi)); r_; })
#define PKHTB16(hi, lo) ({ uint32_t r_; __asm__("pkhtb %0, %1, %2, asr #16" : "=r"(r_) : "r"(hi), "r"(lo)); r_; })
#define REV(a) __rev(a)
#define CLZ(a) __clz(a)
#else
#define MPV_TABLE
#define HOT(f) f
static inline int32_t lo16(uint32_t a) { return (int16_t)a; }
static inline int32_t hi16(uint32_t a) { return (int16_t)(a >> 16); }
#define SMUAD(a, b) (lo16(a) * lo16(b) + hi16(a) * hi16(b))
#define SMUSD(a, b) (lo16(a) * lo16(b) - hi16(a) * hi16(b))
#define SMUADX(a, b) (lo16(a) * hi16(b) + hi16(a) * lo16(b))
#define SMUSDX(a, b) (lo16(a) * hi16(b) - hi16(a) * lo16(b))
#define SMLAD(a, b, c) ((c) + SMUAD(a, b))
#define SMLSD(a, b, c) ((c) + SMUSD(a, b))
#define SMLADX(a, b, c) ((c) + SMUADX(a, b))
static inline uint32_t sat8(int32_t v) { return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v; }
static inline uint32_t USAT16(uint32_t a) { return sat8(lo16(a)) | sat8(hi16(a)) << 16; }
#define UXTB16(a) ((a) & 0x00FF00FFu)
#define UXTB16_8(a) ((a) >> 8 & 0x00FF00FFu)
static inline uint32_t SADD16(uint32_t a, uint32_t b) { return ((a + b) & 0xFFFFu) | ((a >> 16) + (b >> 16)) << 16; }
#define PKHBT(lo, hi) (((uint32_t)(lo) & 0xFFFFu) | (uint32_t)(hi) << 16)
#define PKHBT0(lo, hi) (((uint32_t)(lo) & 0xFFFFu) | ((uint32_t)(hi) & 0xFFFF0000u))
#define PKHTB16(hi, lo) (((uint32_t)(hi) & 0xFFFF0000u) | (uint32_t)(lo) >> 16)
#define REV(a) __builtin_bswap32(a)
#define CLZ(a) ((a) ? __builtin_clz(a) : 32)
#endif

#include "mpv_tables.h"

#define INLINE static inline __attribute__((always_inline))
typedef uint32_t __attribute__((aligned(1), may_alias)) u32u;
typedef uint32_t __attribute__((may_alias)) u32a;

static const uint8_t zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
/* where a coefficient goes: the block is kept turned (a row: one column of
 * the picture), so that both passes of the transform read along the rows */
static const uint8_t MPV_TABLE turned[64] = {
    0,  8,  1,  2,  9,  16, 24, 17, 10, 3,  4,  11, 18, 25, 32, 40, 33, 26, 19, 12, 5,  6,  13, 20, 27, 34, 41, 48, 56, 49, 42, 35,
    28, 21, 14, 7,  15, 22, 29, 36, 43, 50, 57, 58, 51, 44, 37, 30, 23, 31, 38, 45, 52, 59, 60, 53, 46, 39, 47, 54, 61, 62, 55, 63};
static const uint8_t def_intra[64] = {
    8,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
    22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83};
static const int fps_1000[16] = {0, 23976, 24000, 25000, 29970, 30000, 50000, 59940, 60000};

/* ---- the bits ---- */

typedef struct {
    const uint8_t *data;
    uint32_t pos, end;
} bits_t;

/* the next 25 bits at least, from the top */
INLINE uint32_t peek(const bits_t *b) { return REV(*(const u32u *)(b->data + (b->pos >> 3))) << (b->pos & 7); }
INLINE uint32_t get(bits_t *b, int n) {
    const uint32_t v = peek(b) >> (32 - n);
    b->pos += (uint32_t)n;
    return v;
}

/* ---- headers ---- */

bool mpv_sequence(mpv_seq_t *s, const uint8_t *p, size_t n) {
    s->ready = false;
    if (n < 12) return false;
    bits_t b = {p, 32, (uint32_t)n * 8};
    s->width = (int)get(&b, 12);
    s->height = (int)get(&b, 12);
    s->aspect = (int)get(&b, 4);
    s->fps_1000 = fps_1000[get(&b, 4)];
    b.pos += 18 + 1 + 10 + 1;     /* bit rate, marker, buffer size, constrained */
    uint8_t intra[64], inter[64];
    for (int i = 0; i < 64; i++) intra[i] = def_intra[zigzag[i]], inter[i] = 16;
    if (get(&b, 1)) {
        if (n < 12 + 64) return false;
        for (int i = 0; i < 64; i++) intra[i] = (uint8_t)get(&b, 8);
    }
    if (get(&b, 1)) {
        if (n < 12 + 64 || (b.pos >> 3) + 64 > n) return false;
        for (int i = 0; i < 64; i++) inter[i] = (uint8_t)get(&b, 8);
    }
    if (!s->width || !s->height) return false;
    for (int q = 0; q < 32; q++)
        for (int i = 0; i < 64; i++) {
            s->intra_q[q][i] = (uint16_t)(q * intra[i]);
            s->inter_q[q][i] = (uint16_t)(q * inter[i]);
        }
    s->mb_w = (s->width + 15) / 16;
    s->mb_h = (s->height + 15) / 16;
    if (!s->fps_1000) s->fps_1000 = 25000;
    s->ready = true;
    return true;
}

bool HOT(mpv_picture)(mpv_pic_t *pic, const uint8_t *p, size_t n) {
    pic->slices = 0;
    if (n < 8) return false;
    bits_t b = {p, 32, (uint32_t)n * 8};
    pic->temporal = (int)get(&b, 10);
    pic->type = (int)get(&b, 3);
    b.pos += 16;
    pic->full_f = pic->full_b = false;
    pic->r_f = pic->r_b = 0;
    if (pic->type == MPV_P || pic->type == MPV_B) {
        pic->full_f = get(&b, 1);
        const int f = (int)get(&b, 3);
        if (!f) return false;
        pic->r_f = f - 1;
        if (pic->type == MPV_B) {
            pic->full_b = get(&b, 1);
            const int r = (int)get(&b, 3);
            if (!r) return false;
            pic->r_b = r - 1;
        }
    } else if (pic->type != MPV_I) return false;
    pic->data = p;
    pic->bits = (uint32_t)n * 8;
    /* start codes: a byte over 1 at the third place rules three out */
    const uint8_t *q = p + 6, *const e = p + n - 4;
    while (q < e) {
        const uint8_t c = q[2];
        if (c > 1) q += 3;
        else if (q[0] | q[1]) q++;
        else if (!c) q++;
        else {
            if (q[3] >= 1 && q[3] <= 0xAF && pic->slices < MPV_MAX_SLICES) pic->at[pic->slices++] = (uint32_t)(q - p);
            q += 4;
        }
    }
    return pic->slices > 0;
}

void mpv_frame_at(mpv_frame_t *f, uint8_t *mem, int mb_w, int mb_h) {
    f->y = mem;
    f->cb = mem + mb_w * mb_h * 256;
    f->cr = f->cb + mb_w * mb_h * 64;
}

/* ---- the transform ---- */

/* cos(k pi / 16) * sqrt 2 * 2^14 */
#define W1 22725
#define W2 21407
#define W3 19266
#define W4 16383
#define W5 12873
#define W6 8867
#define W7 4520
#define PAIR(lo, hi) ((uint32_t)((lo) & 0xFFFF) | (uint32_t)(hi) << 16)
#define SH1 11
#define SH2 20

/* one line of eight, x02 = x0 | x2 << 16 and so on; short: 4..7 are 0 */
#define LINE(x02, x13, x46, x57, shorter, round, a0, a1, a2, a3, b0, b1, b2, b3)          \
    do {                                                                                  \
        const int32_t c_ = (int32_t)W4 * (int16_t)(x02) + (round);                        \
        const int32_t t_ = (int32_t)(x02) >> 16;                                          \
        a0 = c_ + W2 * t_, a1 = c_ + W6 * t_, a2 = c_ - W6 * t_, a3 = c_ - W2 * t_;       \
        b0 = SMUAD(x13, PAIR(W1, W3)), b1 = SMUSD(x13, PAIR(W3, W7));                     \
        b2 = SMUSD(x13, PAIR(W5, W1)), b3 = SMUSD(x13, PAIR(W7, W5));                     \
        if (!(shorter)) {                                                                 \
            const int32_t d_ = (int32_t)W4 * (int16_t)(x46), u_ = (int32_t)(x46) >> 16;   \
            a0 += d_ + W6 * u_, a1 += -d_ - W2 * u_, a2 += -d_ + W2 * u_, a3 += d_ - W6 * u_; \
            b0 = SMLAD(x57, PAIR(W5, W7), b0), b1 = SMLAD(x57, PAIR(-W1, -W5), b1);       \
            b2 = SMLAD(x57, PAIR(W7, W3), b2), b3 = SMLSD(x57, PAIR(W3, W1), b3);         \
        }                                                                                 \
    } while (0)

INLINE void store4(uint8_t *d, uint32_t x01, uint32_t x23, bool add) {
    /* x0 | x1 << 16, x2 | x3 << 16 */
    uint32_t even = PKHBT(x01, x23), odd = PKHTB16(x23, x01);
    if (add) {
        const uint32_t p = *(u32a *)d;
        even = SADD16(even, UXTB16(p));
        odd = SADD16(odd, UXTB16_8(p));
    }
    *(u32a *)d = USAT16(even) | USAT16(odd) << 8;
}

/* the block (turned) into 8x8 pixels, set or added; cols: which of its rows
 * have anything. The block is 0 again after it. */
INLINE void idct(int16_t *block, uint32_t cols, uint8_t *d, int stride, bool add) {
    int16_t mid[64] __attribute__((aligned(4)));   /* [picture row][column frequency] */
    const int n = cols > 15 ? 8 : 4;
    for (int u = 0; u < n; u++) {
        int16_t *o = mid + u;
        if (!(cols >> u & 1)) {
            o[0] = o[8] = o[16] = o[24] = o[32] = o[40] = o[48] = o[56] = 0;
            continue;
        }
        u32a *r = (u32a *)(block + u * 8);
        const uint32_t x01 = r[0], x23 = r[1], x45 = r[2], x67 = r[3];
        r[0] = r[1] = r[2] = r[3] = 0;
        if (!((x01 >> 16) | x23 | x45 | x67)) {
            o[0] = o[8] = o[16] = o[24] = o[32] = o[40] = o[48] = o[56] = (int16_t)((int16_t)x01 * 8);
            continue;
        }
        const uint32_t x02 = PKHBT(x01, x23), x13 = PKHTB16(x23, x01), x46 = PKHBT(x45, x67), x57 = PKHTB16(x67, x45);
        int32_t a0, a1, a2, a3, b0, b1, b2, b3;
        LINE(x02, x13, x46, x57, !(x45 | x67), 1 << (SH1 - 1), a0, a1, a2, a3, b0, b1, b2, b3);
        o[0] = (int16_t)((a0 + b0) >> SH1), o[56] = (int16_t)((a0 - b0) >> SH1);
        o[8] = (int16_t)((a1 + b1) >> SH1), o[48] = (int16_t)((a1 - b1) >> SH1);
        o[16] = (int16_t)((a2 + b2) >> SH1), o[40] = (int16_t)((a2 - b2) >> SH1);
        o[24] = (int16_t)((a3 + b3) >> SH1), o[32] = (int16_t)((a3 - b3) >> SH1);
    }
    const u32a *m = (const u32a *)mid;
    for (int y = 0; y < 8; y++, m += 4, d += stride) {
        const uint32_t x01 = m[0], x23 = m[1];
        const uint32_t x45 = n == 8 ? m[2] : 0, x67 = n == 8 ? m[3] : 0;
        const uint32_t x02 = PKHBT(x01, x23), x13 = PKHTB16(x23, x01), x46 = PKHBT(x45, x67), x57 = PKHTB16(x67, x45);
        int32_t a0, a1, a2, a3, b0, b1, b2, b3;
        LINE(x02, x13, x46, x57, n == 4, 1 << (SH2 - 1), a0, a1, a2, a3, b0, b1, b2, b3);
        store4(d, PKHBT((a0 + b0) >> SH2, (a1 + b1) >> SH2), PKHBT((a2 + b2) >> SH2, (a3 + b3) >> SH2), add);
        store4(d + 4, PKHBT((a3 - b3) >> SH2, (a2 - b2) >> SH2), PKHBT((a1 - b1) >> SH2, (a0 - b0) >> SH2), add);
    }
}
static void HOT(idct_put)(int16_t *block, uint32_t cols, uint8_t *d, int stride) { idct(block, cols, d, stride, false); }
static void HOT(idct_add)(int16_t *block, uint32_t cols, uint8_t *d, int stride) { idct(block, cols, d, stride, true); }

INLINE void dc_put(int v, uint8_t *d, int stride) {
    v = (v + 4) >> 3;
    const uint32_t w = (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v) * 0x01010101u;
    for (int y = 0; y < 8; y++, d += stride) ((u32a *)d)[0] = w, ((u32a *)d)[1] = w;
}
INLINE void dc_add(int v, uint8_t *d, int stride) {
    v = (v + 4) >> 3;
    if (!v) return;
    const uint32_t w = PKHBT(v, v);
    for (int y = 0; y < 8; y++, d += stride)
        for (int k = 0; k < 2; k++) {
            const uint32_t p = ((u32a *)d)[k];
            ((u32a *)d)[k] = USAT16(SADD16(UXTB16(p), w)) | USAT16(SADD16(UXTB16_8(p), w)) << 8;
        }
}

/* ---- the prediction ---- */

/* (a + b + 1) >> 1 in each byte */
INLINE uint32_t avg4(uint32_t a, uint32_t b) { return (a | b) - (((a ^ b) & 0xFEFEFEFEu) >> 1); }

/* w x h pixels from a picture, at half a pixel right and / or down; avg: the
 * mean of them and what is there (the two ways of a B macroblock) */
INLINE void predict(uint8_t *d, int ds, const uint8_t *s, int stride, int words, int h, int hx, int hy, bool avg) {
    for (int y = 0; y < h; y++, d += ds, s += stride)
        for (int k = 0; k < words; k++) {
            uint32_t v = ((const u32u *)s)[k];
            if (hx && hy) {
                const uint32_t r = *(const u32u *)(s + 4 * k + 1), v2 = *(const u32u *)(s + stride + 4 * k),
                               r2 = *(const u32u *)(s + stride + 4 * k + 1);
                const uint32_t e = UXTB16(v) + UXTB16(r) + UXTB16(v2) + UXTB16(r2) + 0x00020002u;
                const uint32_t o = UXTB16_8(v) + UXTB16_8(r) + UXTB16_8(v2) + UXTB16_8(r2) + 0x00020002u;
                v = (e >> 2 & 0x00FF00FFu) | (o & 0x03FC03FCu) << 6;
            } else if (hx) v = avg4(v, *(const u32u *)(s + 4 * k + 1));
            else if (hy) v = avg4(v, *(const u32u *)(s + stride + 4 * k));
            if (avg) v = avg4(v, ((const u32a *)d)[k]);
            ((u32a *)d)[k] = v;
        }
}
#define PREDICT(name, words, h, avg)                                                                         \
    static void HOT(name)(uint8_t *d, int ds, const uint8_t *s, int stride, int half) {                      \
        switch (half) {                                                                                      \
            case 0: predict(d, ds, s, stride, words, h, 0, 0, avg); break;                                       \
            case 1: predict(d, ds, s, stride, words, h, 1, 0, avg); break;                                       \
            case 2: predict(d, ds, s, stride, words, h, 0, 1, avg); break;                                       \
            default: predict(d, ds, s, stride, words, h, 1, 1, avg); break;                                      \
        }                                                                                                    \
    }
PREDICT(put16, 4, 16, false)
PREDICT(put8, 2, 8, false)
PREDICT(avg16, 4, 16, true)
PREDICT(avg8, 2, 8, true)

INLINE int clampi(int v, int hi) { return v < 0 ? 0 : v > hi ? hi : v; }

typedef struct {
    bits_t b;
    const mpv_pic_t *pic;
    int mb_w, mb_h;
    int q;
    int dc[3];
    int fx, fy, bx, by;           /* the vectors (the predictors too) */
    uint8_t *y, *cb, *cr;         /* where this macroblock goes, and the lines' lengths there */
    int ys, cs;
    int16_t block[64] __attribute__((aligned(4)));
    uint8_t apart[384] __attribute__((aligned(4)));    /* pic->apart: the macroblock */
} slice_t;

static void HOT(predict_from)(slice_t *s, const mpv_frame_t *from, int mx, int my, int vx, int vy, bool avg) {
    const int stride = s->mb_w * 16;
    int x = mx * 32 + vx, y = my * 32 + vy;          /* half pixels */
    x = clampi(x, (s->mb_w - 1) * 32), y = clampi(y, (s->mb_h - 1) * 32);
    (avg ? avg16 : put16)(s->y, s->ys, from->y + (y >> 1) * stride + (x >> 1), stride, (x & 1) | (y & 1) << 1);
    /* the colours' vector: half of it, towards 0 */
    x = clampi(mx * 16 + vx / 2, (s->mb_w - 1) * 16), y = clampi(my * 16 + vy / 2, (s->mb_h - 1) * 16);
    const int half = (x & 1) | (y & 1) << 1, cs = stride / 2, src = (y >> 1) * cs + (x >> 1);
    (avg ? avg8 : put8)(s->cb, s->cs, from->cb + src, cs, half);
    (avg ? avg8 : put8)(s->cr, s->cs, from->cr + src, cs, half);
}

/* ---- macroblocks ---- */

INLINE int vlc11(bits_t *b, const uint16_t *shorter, const uint16_t *longer) {
    const uint32_t w = peek(b) >> 21;
    const uint32_t e = w < 128 ? longer[w] : shorter[w >> 6];
    if (!e) return -1000;
    b->pos += e & 15;
    return (int)(e >> 4) - 32;
}

INLINE int vector(bits_t *b, int r, int was) {
    const int code = vlc11(b, motion_short, motion_long);
    if (!code) return was;
    int d = code < 0 ? -code : code;
    if (r) d = ((d - 1) << r) + (int)get(b, r) + 1;
    was += code < 0 ? -d : d;
    const int f = 16 << r;
    return was > f - 1 ? was - 2 * f : was < -f ? was + 2 * f : was;
}

/* the coefficients of a block, then its pixels; false: broken */
INLINE bool block(slice_t *s, const uint16_t *q, int n, bool intra, uint8_t *d, int stride) {
    int16_t *const c = s->block;
    const uint8_t *const data = s->b.data;
    uint32_t pos = s->b.pos, cols = intra ? 1 : 0, ac = 0;
    for (;;) {
        const uint32_t w = REV(*(const u32u *)(data + (pos >> 3))) << (pos & 7);
        int level;
        uint32_t neg;
        if ((int32_t)w < 0) {                      /* 1s first, else 11s; 10: the end */
            if (!intra && !n) neg = w << 1, pos += 2;
            else if (w & 0x40000000u) neg = w << 2, pos += 3;
            else {
                pos += 2;
                break;
            }
            level = 1;
        } else {
            const uint32_t z = CLZ(w);
            if (z > 11) return false;
            const uint32_t e = coef[z * 32 + ((w << z) << 1 >> 27)], len = z + (e & 15);
            level = (int)(e >> 4 & 63);
            n += (int)(e >> 10);
            if (level) neg = w << (len - 1), pos += len;
            else {                                 /* escape: 6 bits of run, 8 or 16 of level */
                if (!e) return false;
                n += (int)(w >> 20 & 63) - 63;
                level = (int8_t)(w >> 12);
                pos += 20;
                if (!(level & 127)) {
                    level = (int)(data[pos >> 3] << 8 | data[(pos >> 3) + 1]) >> (8 - (pos & 7)) & 255;
                    if (w >> 12 & 128) level -= 256;
                    pos += 8;
                }
                neg = (uint32_t)level;
                if (level < 0) level = -level;
            }
        }
        if (n > 63) return false;
        /* the sum is made odd towards 0 */
        level = intra ? (level * q[n]) >> 3 : ((2 * level + 1) * q[n]) >> 4;
        level = (level - 1) | 1;
        if (level > 2047) level = 2047;
        if (level < 0) level = 0;
        if ((int32_t)neg < 0) level = -level;
        const uint32_t t = turned[n++];
        c[t] = (int16_t)level;
        cols |= 1u << (t >> 3);
        ac |= t;
    }
    s->b.pos = pos;
    if (!ac) {                                     /* nothing but the first */
        if (intra) dc_put(c[0], d, stride);
        else dc_add(c[0], d, stride);
        c[0] = 0;
    } else if (intra) idct_put(c, cols, d, stride);
    else idct_add(c, cols, d, stride);
    return true;
}

static bool HOT(intra_block)(slice_t *s, int plane, uint8_t *d, int stride) {
    const uint32_t w = peek(&s->b), e = (plane ? dcsize_c : dcsize_y)[w >> 24];
    if (!e) return false;
    const uint32_t len = e & 15, size = e >> 4;
    s->b.pos += len;
    if (size) {
        int v = (int)(w << len >> (32 - size));
        if (!(v >> (size - 1))) v += 1 - (1 << size);
        s->dc[plane] += v;
        s->b.pos += size;
    }
    s->block[0] = (int16_t)(s->dc[plane] * 8);
    return block(s, s->pic->seq->intra_q[s->q], 1, true, d, stride);
}
static bool HOT(inter_block)(slice_t *s, uint8_t *d, int stride) {
    return block(s, s->pic->seq->inter_q[s->q], 0, false, d, stride);
}

#define T_INTRA 1
#define T_PATTERN 2
#define T_BWD 4
#define T_FWD 8
#define T_QUANT 16

static void HOT(predict_mb)(slice_t *s, int type, int mx, int my) {
    const mpv_pic_t *p = s->pic;
    if (p->type == MPV_P) {
        predict_from(s, &p->fwd, mx, my, s->fx << p->full_f, s->fy << p->full_f, false);
        return;
    }
    if (type & T_FWD) predict_from(s, &p->fwd, mx, my, s->fx << p->full_f, s->fy << p->full_f, false);
    if (type & T_BWD) predict_from(s, &p->bwd, mx, my, s->bx << p->full_b, s->by << p->full_b, type & T_FWD);
}

/* where macroblock mb is made */
INLINE void aim(slice_t *s, int mb) {
    if (s->pic->apart) return;
    const int mx = mb % s->mb_w, my = mb / s->mb_w, at = my * 8 * s->cs + mx * 8;
    s->y = s->pic->to.y + my * 16 * s->ys + mx * 16;
    s->cb = s->pic->to.cb + at, s->cr = s->pic->to.cr + at;
}
typedef struct { uint32_t w[4]; } __attribute__((may_alias)) four_t;
typedef struct { uint32_t w[2]; } __attribute__((may_alias)) two_t;
/* made apart: to its place in one go, each line a burst */
static void HOT(put_mb)(const slice_t *s, int mb) {
    const int st = s->mb_w * 16, mx = mb % s->mb_w, my = mb / s->mb_w, at = my * 4 * st + mx * 8;
    uint8_t *d = s->pic->to.y + my * 16 * st + mx * 16;
    const uint8_t *p = s->apart;
    for (int y = 0; y < 16; y++, d += st, p += 16) *(four_t *)d = *(const four_t *)p;
    d = s->pic->to.cb + at;
    for (int y = 0; y < 8; y++, d += st / 2, p += 8) *(two_t *)d = *(const two_t *)p;
    d = s->pic->to.cr + at;
    for (int y = 0; y < 8; y++, d += st / 2, p += 8) *(two_t *)d = *(const two_t *)p;
}

bool HOT(mpv_slice)(const mpv_pic_t *pic, int i) {
    slice_t s;
    memset(&s, 0, offsetof(slice_t, apart));
    s.pic = pic;
    s.mb_w = pic->seq->mb_w, s.mb_h = pic->seq->mb_h;
    s.b.data = pic->data;
    s.b.pos = (pic->at[i] + 4) * 8;
    s.b.end = i + 1 < pic->slices ? pic->at[i + 1] * 8 : pic->bits;
    s.dc[0] = s.dc[1] = s.dc[2] = 128;
    s.q = (int)get(&s.b, 5);
    while (get(&s.b, 1)) s.b.pos += 8;
    const int mbs = s.mb_w * s.mb_h;
    s.ys = pic->apart ? 16 : s.mb_w * 16, s.cs = s.ys / 2;
    if (pic->apart) s.y = s.apart, s.cb = s.apart + 256, s.cr = s.apart + 320;
    int mb = mpv_slice_row(pic, i) * s.mb_w - 1, type = 0;
    bool first = true;
    for (;;) {
        /* 23 bits of 0: the slice is over */
        if (s.b.pos >= s.b.end || !(peek(&s.b) >> 9)) return true;
        int inc = 0, v;
        while ((peek(&s.b) >> 21) == 8) inc += 33, s.b.pos += 11;    /* escape */
        while ((peek(&s.b) >> 21) == 15) s.b.pos += 11;              /* stuffing */
        while ((peek(&s.b) >> 21) == 8) inc += 33, s.b.pos += 11;
        if ((v = vlc11(&s.b, mba_short, mba_long)) < 1) return false;
        inc += v;
        if (mb + inc >= mbs) return false;
        if (!first && inc > 1) {
            /* skipped: as the last way (B), or straight from the picture before (P) */
            s.dc[0] = s.dc[1] = s.dc[2] = 128;
            if (pic->type == MPV_P) s.fx = s.fy = 0;
            else if (pic->type == MPV_I) return false;
            for (; inc > 1; inc--) {
                mb++;
                aim(&s, mb);
                predict_mb(&s, type, mb % s.mb_w, mb / s.mb_w);
                if (pic->apart) put_mb(&s, mb);
            }
        }
        mb += inc;
        first = false;
        const int mx = mb % s.mb_w, my = mb / s.mb_w;
        const uint8_t *types = pic->type == MPV_I ? type_i : pic->type == MPV_P ? type_p : type_b;
        const uint32_t e = types[peek(&s.b) >> 26];
        if (!e) return false;
        s.b.pos += e & 7;
        type = (int)(e >> 3);
        if (type & T_QUANT) s.q = (int)get(&s.b, 5);
        aim(&s, mb);
        uint8_t *const y = s.y;
        const int stride = s.ys;
        if (type & T_INTRA) {
            s.fx = s.fy = s.bx = s.by = 0;
            if (!intra_block(&s, 0, y, stride) || !intra_block(&s, 0, y + 8, stride) || !intra_block(&s, 0, y + 8 * stride, stride) ||
                !intra_block(&s, 0, y + 8 * stride + 8, stride) || !intra_block(&s, 1, s.cb, s.cs) ||
                !intra_block(&s, 2, s.cr, s.cs))
                return false;
            if (pic->apart) put_mb(&s, mb);
            continue;
        }
        s.dc[0] = s.dc[1] = s.dc[2] = 128;
        if (type & T_FWD) s.fx = vector(&s.b, pic->r_f, s.fx), s.fy = vector(&s.b, pic->r_f, s.fy);
        else if (pic->type == MPV_P) s.fx = s.fy = 0;
        if (type & T_BWD) s.bx = vector(&s.b, pic->r_b, s.bx), s.by = vector(&s.b, pic->r_b, s.by);
        predict_mb(&s, type, mx, my);
        if (type & T_PATTERN) {
            const uint32_t c = cbp[peek(&s.b) >> 23];
            if (!c) return false;
            s.b.pos += c & 15;
            const uint32_t on = c >> 4;
            if (on & 32 && !inter_block(&s, y, stride)) return false;
            if (on & 16 && !inter_block(&s, y + 8, stride)) return false;
            if (on & 8 && !inter_block(&s, y + 8 * stride, stride)) return false;
            if (on & 4 && !inter_block(&s, y + 8 * stride + 8, stride)) return false;
            if (on & 2 && !inter_block(&s, s.cb, s.cs)) return false;
            if (on & 1 && !inter_block(&s, s.cr, s.cs)) return false;
        }
        if (pic->apart) put_mb(&s, mb);
    }
}
