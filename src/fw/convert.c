/*
 * frank-video — lines of Y, Cb, Cr into RGB (see convert.h)
 *
 * Two pixels share a chroma sample. The channels are worked on as pairs of
 * 16-bit halves: red with blue, and the two pixels' greens together. The
 * dither is added to Y before its table: a step of the output is 8 (or 16)
 * levels, so the 4x4 pattern spreads what the output cannot show.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "convert.h"

#ifdef PICO_ON_DEVICE
#include <arm_acle.h>
#include "pico.h"
#define SADD16 __sadd16
#define USAT8X2(v) __usat16(v, 8)
#define HOT(f) __not_in_flash_func(f)
#else
#define HOT(f) f
static uint32_t SADD16(uint32_t a, uint32_t b) { return ((a + b) & 0xFFFF) | ((a >> 16) + (b >> 16)) << 16; }
static uint32_t sat8(uint32_t v) { const int s = (int16_t)v; return (uint32_t)(s < 0 ? 0 : s > 255 ? 255 : s); }
static uint32_t USAT8X2(uint32_t v) { return sat8(v) | sat8(v >> 16) << 16; }
#endif

static uint32_t luma[256 + 16];              /* Y, twice */
static struct { uint32_t rb, gg; } tcr[256], tcb[256];
static uint8_t dither[4][4];
static int depth = 5;

static uint32_t both(int lo, int hi) { return (uint16_t)lo | (uint32_t)(uint16_t)hi << 16; }

void conv_init(int bits, int brightness, int contrast, int colour) {
    static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    depth = bits;
    for (int i = 0; i < 16; i++) dither[i >> 2][i & 3] = (uint8_t)(bayer[i >> 2][i & 3] >> (bits == 5 ? 1 : 0));
    const float c = 1.16438f * (float)(contrast + 10) / 20.0f, s = c / 1.16438f * (float)colour / 10.0f;
    for (int i = 0; i < 256 + 16; i++) {
        float v = (float)(i - 16) * c + (float)(brightness * 6);
        if (contrast != 10) v += (10 - contrast) * 3.2f;
        const int n = (int)(v + 512.5f) - 512;
        luma[i] = both(n, n);
    }
    for (int i = 0; i < 256; i++) {
        const float d = (float)(i - 128) * s;
        const int r = (int)(1.59603f * d + 1024.5f) - 1024, g1 = (int)(-0.81297f * d + 1024.5f) - 1024;
        const int b = (int)(2.01723f * d + 1024.5f) - 1024, g2 = (int)(-0.39176f * d + 1024.5f) - 1024;
        tcr[i].rb = both(r, 0), tcr[i].gg = both(g1, g1);
        tcb[i].rb = both(0, b), tcb[i].gg = both(g2, g2);
    }
}

void HOT(conv_row)(const uint8_t *y, const uint8_t *cb, const uint8_t *cr, int n, uint32_t row, uint16_t *out) {
    const uint8_t *const dr = dither[row & 3];
    const uint32_t *const l0 = luma + dr[0], *const l1 = luma + dr[1], *const l2 = luma + dr[2], *const l3 = luma + dr[3];
    uint32_t *o = (uint32_t *)out, *const end = o + n / 2;
#define PAIR(la, lb, k, MASK, RB, G)                                                          \
    {                                                                                         \
        const uint32_t u = *cb++, v = *cr++;                                                  \
        const uint32_t rb = SADD16(tcr[v].rb, tcb[u].rb), gg = SADD16(tcr[v].gg, tcb[u].gg);  \
        const uint32_t a = la[y[k]], b = lb[y[(k) + 1]];                                      \
        const uint32_t p = USAT8X2(SADD16(a, rb)) & MASK, q = USAT8X2(SADD16(b, rb)) & MASK;  \
        const uint32_t g = USAT8X2(SADD16((a & 0xFFFF) | b << 16, gg)) & MASK;                \
        *o++ = (((RB(p)) & 0xFFFF) | (RB(q)) << 16) | G(g);                                   \
    }
#define RB5(p) ((p) >> 3 | (p) >> 9)
#define G5(g) ((g) << 2)
#define RB4(p) ((p) << 4 | (p) >> 20)
#define G4(g) (g)
    if (depth == 5)
        for (; o < end; y += 4) {
            PAIR(l0, l1, 0, 0x00F800F8u, RB5, G5)
            if (o == end) break;
            PAIR(l2, l3, 2, 0x00F800F8u, RB5, G5)
        }
    else
        for (; o < end; y += 4) {
            PAIR(l0, l1, 0, 0x00F000F0u, RB4, G4)
            if (o == end) break;
            PAIR(l2, l3, 2, 0x00F000F0u, RB4, G4)
        }
}

/* ---- 32-bit pixels ----
 * The channels are bytes, and the processor adds, takes away and halves four
 * bytes at once, stopping at 0 and 255: Y in all three, plus what the colours
 * add, less what they take. The same time whatever is in the picture. */
#ifdef PICO_ON_DEVICE
#define UQADD8 __uqadd8
#define UQSUB8 __uqsub8
#define UHADD8 __uhadd8
#else
#define BYTES(name, expr)                                                          \
    static uint32_t name(uint32_t a, uint32_t b) {                                 \
        uint32_t o = 0;                                                            \
        for (int i = 0; i < 32; i += 8) {                                          \
            const int x = (int)(a >> i & 255), y = (int)(b >> i & 255), v = expr;  \
            o |= (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v) << i;                   \
        }                                                                          \
        return o;                                                                  \
    }
BYTES(UQADD8, x + y)
BYTES(UQSUB8, x - y)
BYTES(UHADD8, (x + y) >> 1)
#endif

static uint32_t luma32[256];
static struct { uint32_t more, less; } cr32[256], cb32[256];

static int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int near(float v) { return (int)(v + 1024.5f) - 1024; }
void conv32_init(int brightness, int contrast, int colour) {
    const float c = 1.16438f * (float)(contrast + 10) / 20.0f, s = c / 1.16438f * (float)colour / 10.0f;
    for (int i = 0; i < 256; i++) {
        float v = (float)(i - 16) * c + (float)(brightness * 6);
        if (contrast != 10) v += (10 - contrast) * 3.2f;
        const uint32_t n = (uint32_t)within(near(v), 0, 255);
        luma32[i] = PX32(n, n, n);
        const float d = (float)(i - 128) * s;
        /* (green has two parts: 127 at most each, their sum is a byte) */
        const int r = near(1.59603f * d), g1 = near(-0.81297f * d), g2 = near(-0.39176f * d), b = near(2.01723f * d);
        cr32[i].more = PX32(within(r, 0, 255), within(g1, 0, 127), 0), cr32[i].less = PX32(within(-r, 0, 255), within(-g1, 0, 127), 0);
        cb32[i].more = PX32(0, within(g2, 0, 127), within(b, 0, 255)), cb32[i].less = PX32(0, within(-g2, 0, 127), within(-b, 0, 255));
    }
}

#define TWO                                                                              \
    const uint32_t u = *cb++, v = *cr++;                                                 \
    const uint32_t up = cr32[v].more + cb32[u].more, down = cr32[v].less + cb32[u].less; \
    const uint32_t more = UQSUB8(up, down), less = UQSUB8(down, up);  /* (green: the sum) */ \
    const uint32_t p = UQSUB8(UQADD8(luma32[y[0]], more), less);                         \
    const uint32_t q = UQSUB8(UQADD8(luma32[y[1]], more), less);                         \
    y += 2;

void HOT(conv32_row)(const uint8_t *y, const uint8_t *cb, const uint8_t *cr, int n, uint32_t *o) {
    for (uint32_t *const end = o + n; o < end; o += 2) {
        TWO
        o[0] = p, o[1] = q;
    }
}
void HOT(conv32_row2)(const uint8_t *y, const uint8_t *cb, const uint8_t *cr, int n, uint32_t *o, bool smooth) {
    uint32_t *const end = o + 2 * n;
    if (!smooth) {
        for (; o < end; o += 4) {
            TWO
            o[0] = p, o[1] = p, o[2] = q, o[3] = q;
        }
        return;
    }
    uint32_t *const first = o;
    uint32_t was = 0;
    for (; o < end; o += 4) {
        TWO
        o[-1 + (o == first)] = UHADD8(was, p);      /* (the first: written over at once) */
        o[0] = p, o[1] = UHADD8(p, q), o[2] = q;
        was = q;
    }
    o[-1] = was;
}
void HOT(conv32_mean)(const uint32_t *a, const uint32_t *b, int n, uint32_t *o) {
    for (uint32_t *const end = o + n; o < end; o += 4, a += 4, b += 4) {
        const uint32_t p = UHADD8(a[0], b[0]), q = UHADD8(a[1], b[1]), r = UHADD8(a[2], b[2]), s = UHADD8(a[3], b[3]);
        o[0] = p, o[1] = q, o[2] = r, o[3] = s;
    }
}
