/*
 * frank-video — a scan line of a decoded picture (Y, Cb, Cr) into the
 * output's pixels, dithered: BGR555 for the HSTX, RGB444 for the PIO.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* bits a channel: 5 or 4. brightness -10..10, contrast and colour 0..20 (10: as it is) */
void conv_init(int bits, int brightness, int contrast, int colour);
/* n pixels (even) of picture row `row`; out: word-aligned */
void conv_row(const uint8_t *y, const uint8_t *cb, const uint8_t *cr, int n, uint32_t row, uint16_t *out);

/* The HSTX takes 8 bits a lane from anywhere in a word: a pixel is a word,
 * 0x00RRGGBB, with nothing to pack or to dither. */
#define PX32(r, g, b) ((uint32_t)(r) << 16 | (uint32_t)(g) << 8 | (uint32_t)(b))
void conv32_init(int brightness, int contrast, int colour);
void conv32_row(const uint8_t *y, const uint8_t *cb, const uint8_t *cr, int n, uint32_t *out);
/* the same, each pixel twice; smooth: the second is half way to the next */
void conv32_row2(const uint8_t *y, const uint8_t *cb, const uint8_t *cr, int n, uint32_t *out, bool smooth);
/* n pixels (a multiple of 4) half way between two lines */
void conv32_mean(const uint32_t *a, const uint32_t *b, int n, uint32_t *out);
