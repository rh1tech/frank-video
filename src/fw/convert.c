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
 * add, less what they take. The same time whatever is in the picture.
 *
 * The loops are in a bank of the SRAM no one else uses (4 KB): in the common
 * ones each instruction waits for the other core's, and for its own data. Those
 * of small films have the time, and stay there. */
#ifdef PICO_ON_DEVICE
#define OWN(f) __noinline __scratch_y("conv") f
#define UQADD8 __uqadd8
#define UQSUB8 __uqsub8
#define UHADD8 __uhadd8
#else
#define OWN(f) f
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

typedef uint32_t __attribute__((may_alias, aligned(1))) u32u;
static uint32_t lit_y[256], dark_y[256];
/* what a colour adds, halved, on top of 128: so the sum of the two is one add,
 * and what is over 128 is added, what is under it taken away (twice). Green
 * has a part in both, 128 shared between them. */
static uint32_t of_cr[256], of_cb[256];
#define G_CB 43
/* the colours of the dark lines, in quarters, all or half: Y's part is exact,
 * and in the dark no one sees that theirs is not */
static int dark_c;

static int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int near(float v) { return (int)(v + 1024.5f) - 1024; }
void conv32_init(int brightness, int contrast, int colour, int gain, int lift, int dark) {
    const float k = (float)gain / 256.0f;
    const float c = 1.16438f * (float)(contrast + 10) / 20.0f, s = k * c / 1.16438f * (float)colour / 10.0f;
    for (int i = 0; i < 256; i++) {
        float v = (float)(i - 16) * c + (float)(brightness * 6);
        if (contrast != 10) v += (10 - contrast) * 3.2f;
        const uint32_t n = (uint32_t)within(near(v * k + (float)lift), 0, 255), m = (uint32_t)within(near(v * (float)dark / 256.0f), 0, 255);
        lit_y[i] = PX32(n, n, n), dark_y[i] = PX32(m, m, m);
        const float d = (float)(i - 128) * s;
        const int r = near(1.59603f * d / 2), g1 = near(-0.81297f * d / 2), g2 = near(-0.39176f * d / 2), b = near(2.01723f * d / 2);
        of_cr[i] = PX32(128 + within(r, -128, 127), 128 - G_CB + within(g1, G_CB - 128, 127 - G_CB), 0);
        of_cb[i] = PX32(0, G_CB + within(g2, -G_CB, G_CB), 128 + within(b, -128, 127));
    }
    dark_c = dark * 4 < gain * 3 ? 2 : 4;
}

/* ---- the colours ---- */

#define COLOURS(u, v, k)                                                         \
    {                                                                            \
        const uint32_t sum = tr[v] + tb[u];                                      \
        const uint32_t up = UQSUB8(sum, 0x808080), down = UQSUB8(0x808080, sum); \
        c[k].more = UQADD8(up, up), c[k].less = UQADD8(down, down);              \
    }
void OWN(conv32_colours)(const uint8_t *cb, const uint8_t *cr, int n, conv32_c_t *c) {
    const uint32_t *const tr = of_cr, *const tb = of_cb;
    for (conv32_c_t *const end = c + (n & ~3); c < end; c += 4, cb += 4, cr += 4) {
        const uint32_t u = *(const u32u *)cb, v = *(const u32u *)cr;
        COLOURS(u & 255, v & 255, 0)
        COLOURS(u >> 8 & 255, v >> 8 & 255, 1)
        COLOURS(u >> 16 & 255, v >> 16 & 255, 2)
        COLOURS(u >> 24, v >> 24, 3)
    }
    for (n &= 3; n > 0; n--, c++, cb++, cr++) COLOURS(*cb, *cr, 0)
}
void OWN(conv32_colours_coarse)(const uint8_t *cb, const uint8_t *cr, int n, conv32_c_t *c) {
    const uint32_t *const tr = of_cr, *const tb = of_cb;
    for (conv32_c_t *const end = c + n; c < end; c += 4, cb += 4, cr += 4) {
        uint32_t u = *(const u32u *)cb, v = *(const u32u *)cr;
        u = UHADD8(u, u >> 8), v = UHADD8(v, v >> 8);
        COLOURS(u & 255, v & 255, 0)
        COLOURS(u >> 16 & 255, v >> 16 & 255, 2)
        c[1] = c[0], c[3] = c[2];
    }
}
void OWN(conv32_colours_tape)(const uint8_t *cb, const uint8_t *cr, int n, conv32_c_t *c, int sharp, uint32_t state[2], bool first) {
    const uint32_t *const tr = of_cr, *const tb = of_cb;
    /* a part of the way to the new one at each step */
    uint32_t su = first ? 256u * *cb : state[0], sv = first ? 256u * *cr : state[1];
#define SMEAR(u, v, k)                                                  \
    su += (uint32_t)sharp * ((u) - (su >> 8)), sv += (uint32_t)sharp * ((v) - (sv >> 8)); \
    COLOURS(su >> 8, sv >> 8, k)
    for (conv32_c_t *const end = c + n; c < end; c += 2, cb += 4, cr += 4) {
        uint32_t u = *(const u32u *)cb, v = *(const u32u *)cr;
        u = UHADD8(u, u >> 8), v = UHADD8(v, v >> 8);
        SMEAR(u & 255, v & 255, 0)
        SMEAR(u >> 16 & 255, v >> 16 & 255, 1)
    }
    state[0] = su, state[1] = sv;
}

/* ---- the pixels ---- */

#define INLINE static inline __attribute__((always_inline))
/* quarters: of the colours, 4 all */
INLINE uint32_t part(uint32_t c, int quarters) {
    return quarters == 4 ? c : c >> 1 & 0x7F7F7F;
}
#define TWO                                                                         \
    const uint32_t more = part(c->more, quarters), less = part(c->less, quarters);  \
    const uint32_t p = UQSUB8(UQADD8(ly[y[0]], more), less);                        \
    const uint32_t q = UQSUB8(UQADD8(ly[y[1]], more), less);                        \
    y += 2, c++;
/* four at once */
#define FOUR                                                                              \
    const uint32_t w = *(const u32u *)y;                                                  \
    const uint32_t m0 = part(c[0].more, quarters), l0 = part(c[0].less, quarters);        \
    const uint32_t m1 = part(c[1].more, quarters), l1 = part(c[1].less, quarters);        \
    uint32_t p = ly[w & 255], q = ly[w >> 8 & 255], r = ly[w >> 16 & 255], s = ly[w >> 24]; \
    p = UQADD8(p, m0), q = UQADD8(q, m0), r = UQADD8(r, m1), s = UQADD8(s, m1);           \
    p = UQSUB8(p, l0), q = UQSUB8(q, l0), r = UQSUB8(r, l1), s = UQSUB8(s, l1);           \
    y += 4, c += 2;
/* f for the lit line, or for the dark one with its part of the colours */
#define EITHER(f, ...)                                                          \
    return !dark ? f(lit_y, 4, __VA_ARGS__) : dark_c == 2 ? f(dark_y, 2, __VA_ARGS__) : f(dark_y, 4, __VA_ARGS__);

INLINE uint32_t *row(const uint32_t *ly, int quarters, const uint8_t *y, const conv32_c_t *c, int n, uint32_t *o) {
    for (uint32_t *const end = o + (n & ~3); o < end; o += 4) {
        FOUR
        o[0] = p, o[1] = q, o[2] = r, o[3] = s;
    }
    if (n & 2) {
        TWO
        o[0] = p, o[1] = q;
        o += 2;
    }
    return o;
}
uint32_t *OWN(conv32_row)(const uint8_t *y, const conv32_c_t *c, int n, uint32_t *o, bool dark) { EITHER(row, y, c, n, o) }

INLINE uint32_t *row2(const uint32_t *ly, int quarters, const uint8_t *y, const conv32_c_t *c, int n, uint32_t *o) {
    uint32_t *const end = o + 2 * n;
    uint32_t was;
    {
        TWO
        o[0] = p, o[1] = UHADD8(p, q), o[2] = q;
        was = q;
    }
    for (o += 4; o < end; o += 4) {
        TWO
        o[-1] = UHADD8(was, p), o[0] = p, o[1] = UHADD8(p, q), o[2] = q;
        was = q;
    }
    o[-1] = was;
    return o;
}
INLINE uint32_t *row2_steps(const uint32_t *ly, int quarters, const uint8_t *y, const conv32_c_t *c, int n, uint32_t *o) {
    for (uint32_t *const end = o + 2 * n; o < end; o += 4) {
        TWO
        o[0] = p, o[1] = p, o[2] = q, o[3] = q;
    }
    return o;
}
uint32_t *HOT(conv32_row2)(const uint8_t *y, const conv32_c_t *c, int n, uint32_t *o, bool smooth, bool dark) {
    if (!smooth) return row2_steps(lit_y, 4, y, c, n, o);
    EITHER(row2, y, c, n, o)
}

bool conv32_steps(uint16_t *steps, int sw, int w) {
    if (w > 2 * sw || w < 1) return false;
    int at = 0;
    for (int k = 0; k < sw / 2; k++) {
        int n[2];
        for (int h = 0; h < 2; h++)
            for (n[h] = 0; at < w && (at * 2 + 1) * sw / (w * 2) == k * 2 + h; at++) n[h]++;
        if (n[0] > 2 || n[1] > 2) return false;
        steps[k] = (uint16_t)(n[0] * 4 | n[1] * 4 << 8);     /* in bytes */
    }
    return true;
}
/* each is written twice, and stays as often as its step says */
#ifdef PICO_ON_DEVICE
#define ON_BY(o, by, b) __asm("uxtab %0, %0, %1, ror %2" : "+r"(o) : "r"(by), "I"(8 * (b)))
#else
#define ON_BY(o, by, b) o = (uint32_t *)((uint8_t *)o + ((by) >> 8 * (b) & 255))
#endif
#define PUT_ANY(p, q, b)       \
    o[0] = p, o[1] = p;        \
    ON_BY(o, by, b);           \
    o[0] = q, o[1] = q;        \
    ON_BY(o, by, (b) + 1);
INLINE uint32_t *row_any(const uint32_t *ly, int quarters, const uint8_t *y, const conv32_c_t *c, int n, const uint16_t *steps, uint32_t *o) {
    for (const uint8_t *const end = y + (n & ~3); y < end;) {
        FOUR
        const uint32_t by = *(const u32u *)steps;
        steps += 2;
        PUT_ANY(p, q, 0)
        PUT_ANY(r, s, 2)
    }
    if (n & 2) {
        TWO
        const uint32_t by = *steps;
        PUT_ANY(p, q, 0)
    }
    return o;
}
uint32_t *OWN(conv32_row_any)(const uint8_t *y, const conv32_c_t *c, int n, const uint16_t *steps, uint32_t *o, bool dark) { EITHER(row_any, y, c, n, steps, o) }

void HOT(conv32_mean)(const uint32_t *a, const uint32_t *b, int n, uint32_t *o) {
    for (uint32_t *const end = o + n; o < end; o += 4, a += 4, b += 4) {
        const uint32_t p = UHADD8(a[0], b[0]), q = UHADD8(a[1], b[1]), r = UHADD8(a[2], b[2]), s = UHADD8(a[3], b[3]);
        o[0] = p, o[1] = q, o[2] = r, o[3] = s;
    }
}

/* ---- the CRT's columns ---- */

/* the others at 3/4 (frank-nes: 180 / 256) */
#define ONLY(p, mask) ((p) - ((p) >> 2 & (mask)))
#define NOT_R PX32(0, 0x3F, 0x3F)
#define NOT_G PX32(0x3F, 0, 0x3F)
#define NOT_B PX32(0x3F, 0x3F, 0)
void OWN(conv32_grille)(uint32_t *o, int n) {
    uint32_t *const end = o + n;
#ifdef PICO_ON_DEVICE
    {
        uint32_t *const last = o + n / 6 * 6;
        register uint32_t a __asm("r2"), b __asm("r3"), c __asm("r4"), d __asm("r5"), e __asm("r6"), f __asm("r8"), t;
        while (o < last)
            __asm volatile("ldmia %0, {r2, r3, r4, r5, r6, r8}\n"
                           "and %7, %8, r2, lsr #2\n sub r2, r2, %7\n and %7, %9, r3, lsr #2\n sub r3, r3, %7\n"
                           "and %7, %10, r4, lsr #2\n sub r4, r4, %7\n and %7, %8, r5, lsr #2\n sub r5, r5, %7\n"
                           "and %7, %9, r6, lsr #2\n sub r6, r6, %7\n and %7, %10, r8, lsr #2\n sub r8, r8, %7\n"
                           "stmia %0!, {r2, r3, r4, r5, r6, r8}"
                           : "+r"(o), "=&r"(a), "=&r"(b), "=&r"(c), "=&r"(d), "=&r"(e), "=&r"(f), "=&r"(t)
                           : "r"(NOT_R), "r"(NOT_G), "r"(NOT_B) : "memory");
    }
#endif
    for (; end - o >= 6; o += 6) {
        const uint32_t a = o[0], b = o[1], c = o[2], d = o[3], e = o[4], f = o[5];
        o[0] = ONLY(a, NOT_R), o[1] = ONLY(b, NOT_G), o[2] = ONLY(c, NOT_B);
        o[3] = ONLY(d, NOT_R), o[4] = ONLY(e, NOT_G), o[5] = ONLY(f, NOT_B);
    }
    if (o < end) o[0] = ONLY(o[0], NOT_R), o++;
    if (o < end) o[0] = ONLY(o[0], NOT_G), o++;
    if (o < end) o[0] = ONLY(o[0], NOT_B), o++;
    if (o < end) o[0] = ONLY(o[0], NOT_R), o++;
    if (o < end) o[0] = ONLY(o[0], NOT_G), o++;
}
uint32_t *OWN(conv32_row_grille)(const uint8_t *y, const conv32_c_t *c, int n, uint32_t *o) {
    const uint32_t *const ly = lit_y;
    const int quarters = 4;
#define FOUR_ONLY(k, a, b, d, e) \
    { FOUR o[k] = ONLY(p, a), o[(k) + 1] = ONLY(q, b), o[(k) + 2] = ONLY(r, d), o[(k) + 3] = ONLY(s, e); }
    for (; n >= 12; n -= 12, o += 12) {
        FOUR_ONLY(0, NOT_R, NOT_G, NOT_B, NOT_R)
        FOUR_ONLY(4, NOT_G, NOT_B, NOT_R, NOT_G)
        FOUR_ONLY(8, NOT_B, NOT_R, NOT_G, NOT_B)
    }
    uint32_t *const rest = o;
    for (; n > 0; n -= 2, o += 2) {
        TWO
        o[0] = p, o[1] = q;
    }
    conv32_grille(rest, (int)(o - rest));
    return o;
}

/* ---- a tape's ---- */

#define TAPE(luma, nz) UQSUB8(UQADD8(UQADD8(ly[luma], nz), more), less)
#define TAPE_FOUR const uint32_t more = c->more, less = c->less;
/* the means of Y by twos, in bytes 0 and 2 */
#define MEANS const uint32_t w_ = *(const u32u *)y, w = UHADD8(w_, w_ >> 8);
uint32_t *OWN(conv32_tape)(const uint8_t *y, const conv32_c_t *c, int n, const uint32_t *noise, uint32_t *o) {
    const uint32_t *const ly = lit_y;
    uint32_t was = ly[*y];
    for (uint32_t *const end = o + n; o < end; o += 4, y += 4, c++, noise += 2) {
        TAPE_FOUR
        MEANS
        const uint32_t p = TAPE(w & 255, noise[0]), q = TAPE(w >> 16 & 255, noise[1]);
        o[0] = UHADD8(was, p), o[1] = p, o[2] = UHADD8(p, q), o[3] = q;
        was = q;
    }
    return o;
}
uint32_t *HOT(conv32_tape2)(const uint8_t *y, const conv32_c_t *c, int n, const uint32_t *noise, uint32_t *o) {
    const uint32_t *const ly = lit_y;
    uint32_t was = ly[*y];
    for (uint32_t *const end = o + 2 * n; o < end; o += 8, y += 4, c++, noise += 2) {
        TAPE_FOUR
        const uint32_t p = TAPE(y[0], noise[0]), q = TAPE(y[1], noise[0]), r = TAPE(y[2], noise[1]), s = TAPE(y[3], noise[1]);
        o[0] = UHADD8(was, p), o[1] = p, o[2] = UHADD8(p, q), o[3] = q;
        o[4] = UHADD8(q, r), o[5] = r, o[6] = UHADD8(r, s), o[7] = s;
        was = s;
    }
    return o;
}
uint32_t *OWN(conv32_tape_any)(const uint8_t *y, const conv32_c_t *c, int n, const uint32_t *noise, const uint16_t *steps, uint32_t *o) {
    const uint32_t *const ly = lit_y;
    uint32_t was = ly[*y];
    for (const uint8_t *const end = y + n; y < end; y += 4, c++, noise += 2, steps += 2) {
        TAPE_FOUR
        MEANS
        const uint32_t q = TAPE(w & 255, noise[0]), s = TAPE(w >> 16 & 255, noise[1]), by = *(const u32u *)steps;
        const uint32_t p = UHADD8(was, q), r = UHADD8(q, s);
        PUT_ANY(p, q, 0)
        PUT_ANY(r, s, 2)
        was = s;
    }
    return o;
}
