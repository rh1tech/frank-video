/*
 * frank-video — a film's picture for the file browser: made smaller, its own
 * 88 colours chosen for it (median cut), the errors spread (Floyd-Steinberg).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdint.h>

#define THUMB_W 296
#define THUMB_H 200
typedef struct {
    int w, h;                           /* 0: none */
    uint32_t rgb[88];
    uint8_t px[THUMB_W * THUMB_H];      /* rows of w */
} thumb_t;

/* w x h pixels of Y, Cb, Cr (rows of stride, stride / 2), a pixel's shape
 * sar_1000 (width / height * 1000), as large as fits */
void thumb_make(thumb_t *t, const uint8_t *y, const uint8_t *cb, const uint8_t *cr, int stride, int w, int h, int sar_1000);
