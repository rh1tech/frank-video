/*
 * frank-video — lines for a television (see tv.h)
 *
 * The outputs have few levels: some 14 of the PWM's from black to white, 50
 * of the resistors'. A sample is worked out finer than that (3 or 2 bits
 * more), and what is cut off is added to the sample four later: one cycle of
 * the carrier. So the error is nothing at the frequencies that matter, the
 * picture's low ones and the carrier's own, and no steps or false colours show.
 *
 * Y goes through a notch at the carrier (the mean with the sample half a
 * cycle before): fine detail does not turn into colours.
 *
 * Everything is four samples at a time, a byte each.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "tv.h"

#include <arm_acle.h>
#include "pico.h"

/* a bank of the SRAM of their own, as convert.c's loops */
#define OWN(f) __noinline __scratch_y("tv") f

/* levels in units: 1 / (1 << FRAC) of an output's step */
#if FRANK_VIDEO_OUT_CVBS
#define FRAC 3
#define SAMPLE_HZ (315000000.0f / 22.0f)
#else
#define FRAC 2
#endif
#define HOT(f) __not_in_flash_func(f)
#define LANES(b) ((uint32_t)(b) * 0x01010101u)

uint8_t tv_black;
static uint32_t span;                           /* black to white */
static float black_u, white_u, chroma_u;        /* units; chroma's: for 1.0 of U or V */
static uint8_t film_y[256];
static uint32_t film_cb[256], film_cr[256];
static uint32_t tint[3][16];    /* by a column, and Y / 16 */

static int near(float v) { return (int)(v + 1024.5f) - 1024; }
static int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* (a, b, -a, -b): half a cycle later the carrier is the other way up */
static uint32_t cycle(float a, float b) {
    const int i = within(near(a), -127, 127), j = within(near(b), -127, 127);
    return (uint32_t)(i & 255) | (uint32_t)(j & 255) << 8 | (uint32_t)(-i & 255) << 16 | (uint32_t)(-j & 255) << 24;
}
/* B - Y and R - Y (0..1) at the picture's first four samples */
static uint32_t carrier(float by, float ry) {
#if FRANK_VIDEO_OUT_CVBS
    /* U sin + V cos, from half a cycle on (cvbs.c: the picture starts on phase 2) */
    return cycle(-0.877f * ry * chroma_u, -0.493f * by * chroma_u);
#else
    /* tv-software's axes and phase, 3 samples (a multiple of 4 more) into its
     * picture; turned by 12 degrees, as a test card's bars came out */
    const float q = 0.4127f * by + 0.4778f * ry, i = -0.268f * by + 0.7358f * ry;
    const float cos12 = 0.97815f, sin12 = 0.20791f;
    return cycle((q * sin12 - i * cos12) * chroma_u, (-i * sin12 - q * cos12) * chroma_u);
#endif
}

void tv_init(uint32_t sys_hz) {
#if FRANK_VIDEO_OUT_CVBS
    /* full duty is 1.65 V: NTSC's black (7.5 IRE) and white in units */
    const float mv = (float)(1 << FRAC) * (float)(int)((float)sys_hz / SAMPLE_HZ + 0.5f) / 1650.0f;
    black_u = (286.0f + 0.075f * 714.0f) * mv;
    white_u = 1000.0f * mv;
    chroma_u = white_u - black_u;
#else
    (void)sys_hz;
    black_u = 13 << FRAC, white_u = 63 << FRAC;         /* (blanking at 9: CMakeLists.txt, video_tv) */
    chroma_u = white_u - black_u;
#endif
    tv_black = (uint8_t)near(black_u);
    span = (uint32_t)near(white_u - black_u);
}

void tv_colours(int brightness, int contrast, int colour, int gain, int lift) {
    const float g = (float)gain / 256.0f, k = (float)(contrast + 10) / 20.0f, s = g * k * (float)colour / 10.0f / 224.0f;
    for (int i = 0; i < 256; i++) {
        float v = (float)(i - 16) * k / 219.0f + (float)brightness * 6 / 255.0f;
        if (contrast != 10) v += (float)(10 - contrast) * 3.2f / 255.0f;
        v = v * g + (float)lift / 255.0f;
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        film_y[i] = (uint8_t)near(black_u + v * (white_u - black_u));
        const float d = (float)(i - 128) * s;
        film_cb[i] = carrier(1.772f * d, 0), film_cr[i] = carrier(0, 1.402f * d);
    }
    /* the grille: a grey with a quarter less of two of its colours */
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < 16; i++) {
            const float v = ((float)(i * 16 + 8) - black_u) / (white_u - black_u), q = v < 0 ? 0 : v > 1 ? 0.25f : v / 4;
            const float y = c == 0 ? 0.299f : c == 1 ? 0.587f : 0.114f;
            tint[c][i] = carrier(((c == 2) - y) * q, ((c == 0) - y) * q);
        }
}

void tv_colour(uint32_t rgb, uint8_t *y, uint32_t *c) {
    const float r = (float)(rgb >> 16 & 255) / 255.0f, g = (float)(rgb >> 8 & 255) / 255.0f, b = (float)(rgb & 255) / 255.0f;
    const float l = 0.299f * r + 0.587f * g + 0.114f * b;
    *y = (uint8_t)near(black_u + l * (white_u - black_u));
    *c = carrier(b - l, r - l);
}

typedef uint32_t __attribute__((may_alias, aligned(1))) u32u;
typedef uint32_t __attribute__((may_alias)) u32a;

void OWN(tv_fill)(tv_line_t *l, int x, int n) {
    volatile uint32_t *y = (volatile uint32_t *)(l->y + x), *c = &l->c[x >> 2];     /* (volatile: no memset, that is in flash) */
    const uint32_t v = LANES(tv_black);
    for (; n > 0; n -= 4) *y++ = v, *c++ = 0;
}

void OWN(tv_film)(tv_line_t *l, int x, int n, const uint8_t *y, const uint8_t *y2, const uint8_t *cb, const uint8_t *cr, const uint16_t *map, int sw) {
    static uint32_t mean[720 / 4 + 1];
    if (y2) {
        for (int i = 0; i < (sw + 3) >> 2; i++) mean[i] = __uhadd8(((const u32u *)y)[i], ((const u32u *)y2)[i]);
        y = (const uint8_t *)mean;
    }
    u32a *d = (u32a *)(l->y + x), *const end = d + (n >> 2);
    uint32_t *c = &l->c[x >> 2];
    const uint8_t *const t = film_y;
    for (; d < end; map += 4) {
        const uint32_t m0 = map[0], m1 = map[1], m2 = map[2], m3 = map[3];
        *d++ = t[y[m0]] | (uint32_t)t[y[m1]] << 8 | (uint32_t)t[y[m2]] << 16 | (uint32_t)t[y[m3]] << 24;
        *c++ = __qadd8(film_cb[cb[m2 >> 1]], film_cr[cr[m2 >> 1]]);
    }
}

void OWN(tv_index)(tv_line_t *l, const uint8_t *a, const uint8_t *b, const uint16_t *map, const uint8_t *py, const uint32_t *pc) {
    u32a *d = (u32a *)l->y, *const end = d + TV_W / 4;
    uint32_t *c = l->c;
    for (; d < end; map += 4) {
        const uint32_t m0 = map[0], m1 = map[1], m2 = map[2], m3 = map[3];
        const uint32_t a0 = a[m0], a2 = a[m2], b1 = b[m1], b3 = b[m3];
        const uint32_t p = py[a0] | (uint32_t)py[a[m1]] << 8 | (uint32_t)py[a2] << 16 | (uint32_t)py[a[m3]] << 24;
        const uint32_t q = py[b[m0]] | (uint32_t)py[b1] << 8 | (uint32_t)py[b[m2]] << 16 | (uint32_t)py[b3] << 24;
        *d++ = __uhadd8(p, q);
        *c++ = __shadd8(__shadd8(pc[a0], pc[a2]), __shadd8(pc[b1], pc[b3]));
    }
}

void HOT(tv_dark)(tv_line_t *l, int x, int n, uint32_t of) {
    const uint32_t two = 0x00FF00FFu, top = 0x80808080u;
    const uint32_t ky = (256 - of) * tv_black * 0x10001u, kc = (256 - of) * 128 * 0x10001u;
    u32a *y = (u32a *)(l->y + x), *const end = y + (n >> 2);
    uint32_t *c = &l->c[x >> 2];
    for (; y < end; y++, c++) {
        const uint32_t w = *y, v = *c ^ top;
        *y = (((w & two) * of + ky) >> 8 & two) | (((w >> 8 & two) * of + ky) & ~two);
        *c = ((((v & two) * of + kc) >> 8 & two) | (((v >> 8 & two) * of + kc) & ~two)) ^ top;
    }
}

void HOT(tv_grille)(tv_line_t *l, int x, int n) {
    const uint32_t black = LANES(tv_black);
    u32a *y = (u32a *)(l->y + x), *const end = y + (n >> 2);
    uint32_t *c = &l->c[x >> 2];
#define COLUMN(k, less)                                             \
    {                                                               \
        const uint32_t w = *y;                                      \
        *c = __qadd8(*c, tint[k][w >> 12 & 15]), c++;               \
        *y++ = __uqsub8(w, less(__uqsub8(w, black)));               \
    }
    /* Y less by what the two colours had in it: 0.18, 0.10, 0.22 */
#define LESS_R(v) (((v) >> 3 & 0x1F1F1F1F) + ((v) >> 4 & 0x0F0F0F0F))
#define LESS_G(v) ((v) >> 3 & 0x1F1F1F1F)
#define LESS_B(v) ((v) >> 2 & 0x3F3F3F3F)
    while (end - y >= 3) {
        COLUMN(0, LESS_R)
        COLUMN(1, LESS_G)
        COLUMN(2, LESS_B)
    }
}

void HOT(tv_tape)(tv_line_t *l, int x, int n, const uint32_t *noise, int noise_n, int sharp) {
    u32a *y = (u32a *)(l->y + x), *const end = y + (n >> 2);
    uint32_t *c = &l->c[x >> 2];
    const uint32_t *nz = noise, *const last = noise + noise_n - 1;
    uint32_t was = *y;
    int a = (int8_t)*c * 256, b = (int8_t)(*c >> 8) * 256;
    for (; y < end; c++) {
        const uint32_t w = *y, v = *c;
        uint32_t s = (nz[0] & 0xFFFF) | nz[1] << 16;        /* of 255: black to white is 112 units, or 200 */
        s = FRAC == 3 ? s >> 1 & 0x7F7F7F7F : s - (s >> 2 & 0x3F3F3F3F);
        *y++ = __uqadd8(__uhadd8(w, w << 8 | was >> 24), s);
        was = w;
        nz += 2;
        if (nz >= last) nz = noise;
        a += sharp * ((int8_t)v - (a >> 8)), b += sharp * ((int8_t)(v >> 8) - (b >> 8));
        const uint32_t p = ((uint32_t)(a >> 8) & 255) | ((uint32_t)(b >> 8) & 255) << 8;
        *c = p | __ssub8(0, p) << 16;
    }
}

/* white, then fading */
void HOT(tv_drop)(tv_line_t *l, int x, int n) {
    for (; n > 0 && x < TV_W; n--, x++) {
        l->y[x] = (uint8_t)(tv_black + (span * (uint32_t)(n > 12 ? 230 : 60 + n * 14) >> 8));
        l->c[x >> 2] = 0;
    }
}

void OWN(tv_modulate)(const tv_line_t *l, bool neg, uint32_t seed, tv_out_t *out) {
    const u32a *y = (const u32a *)l->y;
    const uint32_t *c = l->c, *const end = c + TV_W / 4;
    const uint32_t cut = LANES((1 << FRAC) - 1), turn = neg ? 16 : 0, top = 0x80808080u;
    uint32_t err = seed & cut, was = LANES(tv_black);
    u32a *o = (u32a *)out;
    while (c < end) {
        const uint32_t w = *y++, v = *c++;
        const uint32_t s = __uhadd8(w, w << 16 | was >> 16) ^ top;
        was = w;
        const uint32_t p = __uqadd8(__qadd8(s, __ror(v, turn)) ^ top, err);
        err = p & cut;
#if FRANK_VIDEO_OUT_CVBS
        const uint32_t q = p >> FRAC & LANES(255 >> FRAC);
        o[0] = (q & 0xFF) | (q & 0xFF00) << 8;
        o[1] = (q >> 16 & 0xFF) | (q >> 24) << 16;
        o += 2;
#else
        /* the resistors' order on the pins, and no sync (tv-software's CONV_DAC) */
        const uint32_t q = p >> FRAC;
        *o++ = (q << 2 & LANES(0x30)) | (q >> 2 & LANES(0x0C)) | (q & LANES(3)) | LANES(0x40);
#endif
    }
}
