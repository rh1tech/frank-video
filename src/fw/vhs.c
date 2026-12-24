/*
 * frank-video — the VHS look (see vhs.h)
 *
 *   everywhere     a slow wave of some pixels, a line in eight a pixel off
 *   the bottom     the head switch: the last lines torn to the right
 *   now and then   a band of bad tracking climbs up the picture
 *   here and there a dropout
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "vhs.h"

#ifdef PICO_ON_DEVICE
#include "pico.h"
#define HOT(f) __not_in_flash_func(f)
#else
#define HOT(f) f
#endif

#define SWITCH_H 9              /* lines */
#define BAND_H 28
#define BAND_TIME 200           /* refreshes it takes to climb */
#define MOST_NOISE 360          /* words a row can take */

static const uint32_t *weak;
static uint32_t rnd = 0x2545F491, frame;
static vhs_look_t look;
static int band_now = -1000;    /* the band: of 256 heights */
static uint32_t band_at, band_every = 1000;

static inline uint32_t dice(void) {
    rnd ^= rnd << 13, rnd ^= rnd >> 17, rnd ^= rnd << 5;
    return rnd;
}

int vhs_lift(const vhs_look_t *l) { return -l->noise * 5 / 2; }
int vhs_sharp(const vhs_look_t *l) { return 256 - l->smear * 23; }

void vhs_init(uint32_t *noise, const vhs_look_t *l) {
    look = *l;
    band_every = 1500 - 120 * (uint32_t)l->tracking;        /* 5: 15 seconds; 10: 5 */
    band_at = 120;                                          /* the first one soon */
    band_now = -1000;
    const uint32_t lo = 5 * (uint32_t)l->noise, hi = 70 + 12 * (uint32_t)l->tracking;
    for (int i = 0; i < 2 * VHS_NOISE; i++) {
        const uint32_t d = dice(), a = d >> 8 & 255, b = d >> 16 & 255;
        /* weak: most near the middle; strong: most dark, some white */
        const uint32_t v = i < VHS_NOISE ? (a + b) * lo / 510 : a * b / 255 * hi / 255;
        noise[i] = v * 0x010101u;
    }
    weak = noise;
}

void HOT(vhs_frame)(void) {
    frame++;
    if (!band_at) band_at = band_every;
    band_at--;
    band_now = look.tracking && band_at < BAND_TIME ? (int)(band_at * 300 / BAND_TIME) - 40 : -1000;
}

void HOT(vhs_row)(int at, int w, int h, vhs_row_t *r) {
    /* a triangle wave, 64 lines long, climbing */
    const uint32_t d = dice(), t = ((uint32_t)at + frame) & 63, wave = t < 32 ? t : 63 - t;
    int right = look.wobble ? (int)(wave * (uint32_t)look.wobble >> 6) + ((d & 7) == 0) : 0;
    const uint32_t *noise = weak + ((d >> 3 & 0xFF) * (VHS_NOISE - MOST_NOISE) >> 8);
    r->drop_w = 0;
    const int left = h - at;                    /* lines to the bottom */
    const int in_band = at - (band_now * h >> 8);
    if (left <= SWITCH_H && look.tracking) {
        right += 4 + (SWITCH_H - left) * (SWITCH_H - left) / 2 + (int)(d >> 11 & 3);
        if (left <= SWITCH_H / 2) noise += VHS_NOISE;
    } else if ((unsigned)in_band < BAND_H) {
        const int deep = in_band < BAND_H / 2 ? in_band : BAND_H - 1 - in_band;      /* 0 .. 13 */
        right += deep * look.tracking / 12 + (int)(d >> 11 & 3);
        if ((int)(d >> 13 & 15) < deep + 1) noise += VHS_NOISE;
    } else if ((d >> 13 & 0xFFF) < (uint32_t)look.dropouts) {
        r->drop_w = 16 + (int)(d >> 25 & 63);
        r->drop_x = (int)((dice() >> 16) * (uint32_t)(w - 96) >> 16) + 8;
    }
    r->right = right;
    r->noise = noise;
}

/* white, then fading */
void HOT(vhs_drop)(const vhs_row_t *r, uint32_t *line) {
    uint32_t *o = line + r->drop_x;
    for (int i = r->drop_w; i > 0; i--) *o++ = (uint32_t)(i > 12 ? 230 : 60 + i * 14) * 0x010101u;
}
