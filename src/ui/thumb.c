/*
 * frank-video — a picture in 88 colours (see thumb.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "thumb.h"

#include <stdbool.h>
#include <string.h>

#include "ui_hal.h"

#define COLOURS 88
#define KEY(r, g, b) ((r) >> 3 << 10 | (g) >> 3 << 5 | (b) >> 3)

static uint8_t rgb[THUMB_H][THUMB_W][3] UI_PSRAM_BSS;
static uint16_t count[32768] UI_PSRAM_BSS;
static uint8_t near_of[32768] UI_PSRAM_BSS;     /* a colour's nearest + 1; 0: not looked for yet */
static uint16_t list[32768] UI_PSRAM_BSS, other[32768] UI_PSRAM_BSS;

static int clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

typedef struct { int first, n; uint32_t pixels; int axis, size; } box_t;
static void measure(box_t *b) {
    int lo[3] = {31, 31, 31}, hi[3] = {0, 0, 0};
    b->pixels = 0;
    for (int i = b->first; i < b->first + b->n; i++) {
        for (int k = 0; k < 3; k++) {
            const int v = list[i] >> (10 - 5 * k) & 31;
            if (v < lo[k]) lo[k] = v;
            if (v > hi[k]) hi[k] = v;
        }
        b->pixels += count[list[i]];
    }
    static const int weight[3] = {3, 4, 2};
    b->size = -1;
    for (int k = 0; k < 3; k++)
        if ((hi[k] - lo[k]) * weight[k] > b->size) b->size = (hi[k] - lo[k]) * weight[k], b->axis = 10 - 5 * k;
}

static void choose(uint32_t *pal) {
    box_t box[COLOURS] = {{0}};
    int boxes = 1;
    for (int c = 0; c < 32768; c++)
        if (count[c]) list[box[0].n++] = (uint16_t)c;
    measure(&box[0]);
    while (boxes < COLOURS) {
        /* the one with the most to gain: how wide, for how many */
        int at = -1;
        uint64_t most = 0;
        for (int i = 0; i < boxes; i++) {
            const uint64_t v = box[i].n > 1 ? (uint64_t)(box[i].size * box[i].size) * (box[i].pixels + 200) : 0;
            if (v > most) most = v, at = i;
        }
        if (at < 0) break;
        box_t *b = &box[at];
        /* in order along the axis (32 places), then half of its pixels each */
        int place[33] = {0};
        for (int i = b->first; i < b->first + b->n; i++) place[(list[i] >> b->axis & 31) + 1]++;
        for (int i = 0; i < 32; i++) place[i + 1] += place[i];
        for (int i = b->first; i < b->first + b->n; i++) other[place[list[i] >> b->axis & 31]++] = list[i];
        memcpy(list + b->first, other, (size_t)b->n * 2);
        uint32_t sum = 0;
        int cut = 1;
        for (int i = 0; i < b->n - 1; i++) {
            sum += count[list[b->first + i]];
            cut = i + 1;
            if (sum >= b->pixels / 2) break;
        }
        box[boxes] = (box_t){.first = b->first + cut, .n = b->n - cut};
        b->n = cut;
        measure(b), measure(&box[boxes]);
        boxes++;
    }
    for (int i = 0; i < COLOURS; i++) {
        uint64_t s[3] = {0};
        for (int j = box[i].first; i < boxes && j < box[i].first + box[i].n; j++)
            for (int k = 0; k < 3; k++) s[k] += (uint64_t)count[list[j]] * ((list[j] >> (10 - 5 * k) & 31) * 255 / 31);
        const uint32_t n = i < boxes && box[i].pixels ? box[i].pixels : 1;
        pal[i] = (uint32_t)(s[0] / n) << 16 | (uint32_t)(s[1] / n) << 8 | (uint32_t)(s[2] / n);
    }
}

static int nearest(const uint32_t *pal, int r, int g, int b) {
    const int key = KEY(r, g, b);
    if (near_of[key]) return near_of[key] - 1;
    int best = 0, least = 1 << 30;
    for (int i = 0; i < COLOURS; i++) {
        const int dr = r - (int)(pal[i] >> 16), dg = g - (int)(pal[i] >> 8 & 255), db = b - (int)(pal[i] & 255);
        const int d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
        if (d < least) least = d, best = i;
    }
    near_of[key] = (uint8_t)(best + 1);
    return best;
}

void thumb_make(thumb_t *t, const uint8_t *y, const uint8_t *cb, const uint8_t *cr, int stride, int w, int h, int sar_1000) {
    int tw = THUMB_W, th = (int)((int64_t)tw * h * 1000 / ((int64_t)w * sar_1000));
    if (th > THUMB_H) th = THUMB_H, tw = (int)((int64_t)th * w * sar_1000 / ((int64_t)h * 1000));
    if (tw < 8 || th < 8) {
        t->w = t->h = 0;
        return;
    }
    memset(count, 0, sizeof count);
    memset(near_of, 0, sizeof near_of);
    for (int j = 0; j < th; j++) {
        const int y0 = j * h / th, y1 = (j + 1) * h / th > y0 ? (j + 1) * h / th : y0 + 1;
        for (int i = 0; i < tw; i++) {
            const int x0 = i * w / tw, x1 = (i + 1) * w / tw > x0 ? (i + 1) * w / tw : x0 + 1;
            int sum = 0;
            for (int a = y0; a < y1; a++)
                for (int b = x0; b < x1; b++) sum += y[a * stride + b];
            const int c = (y0 >> 1) * (stride >> 1) + (x0 >> 1);
            const int l = 298 * (sum / ((y1 - y0) * (x1 - x0)) - 16) + 128, u = cb[c] - 128, v = cr[c] - 128;
            uint8_t *p = rgb[j][i];
            p[0] = (uint8_t)clamp((l + 409 * v) >> 8);
            p[1] = (uint8_t)clamp((l - 100 * u - 208 * v) >> 8);
            p[2] = (uint8_t)clamp((l + 516 * u) >> 8);
            uint16_t *n = &count[KEY(p[0], p[1], p[2])];
            if (*n < 65535) ++*n;
        }
    }
    choose(t->rgb);
    static int16_t err[2][THUMB_W + 2][3];
    memset(err, 0, sizeof err);
    for (int j = 0; j < th; j++) {
        int16_t (*now)[3] = err[j & 1], (*next)[3] = err[~j & 1];
        memset(next, 0, sizeof err[0]);
        for (int i = 0; i < tw; i++) {
            int c[3];
            for (int k = 0; k < 3; k++) c[k] = clamp(rgb[j][i][k] + (now[i + 1][k] >> 4));
            const int n = nearest(t->rgb, c[0], c[1], c[2]);
            t->px[j * tw + i] = (uint8_t)n;
            for (int k = 0; k < 3; k++) {
                const int e = c[k] - (int)(t->rgb[n] >> (16 - 8 * k) & 255);
                now[i + 2][k] = (int16_t)(now[i + 2][k] + e * 7);
                next[i][k] = (int16_t)(next[i][k] + e * 3), next[i + 1][k] = (int16_t)(next[i + 1][k] + e * 5), next[i + 2][k] = (int16_t)(next[i + 2][k] + e);
            }
        }
    }
    t->w = tw, t->h = th;
}
