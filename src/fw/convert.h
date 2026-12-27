/*
 * frank-video — a scan line of a decoded picture (Y, Cb, Cr) into the
 * output's pixels: BGR555, dithered, for the PIO; 8 bits a channel for the HSTX.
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
/* A row is made in two steps. Its colours first: what Cb and Cr add to Y's
 * part, and take away, for each two pixels. Two rows share them: they are
 * worked out once, and a part of them at a time if need be. */
typedef struct { uint32_t more, less; } conv32_c_t;
/* gain: of 256; lift: added to Y's part, of 255; dark: Y's part for the dark lines, of 256 */
void conv32_init(int brightness, int contrast, int colour, int gain, int lift, int dark);
void conv32_colours(const uint8_t *cb, const uint8_t *cr, int n, conv32_c_t *c);
/* the same, faster: each two alike. n: a multiple of 4 (rounded up: 3 past the end may be written) */
void conv32_colours_coarse(const uint8_t *cb, const uint8_t *cr, int n, conv32_c_t *c);
/* the same for a row from a tape: one for each four pixels (n: of these, even),
 * smeared to the right. sharp: of 256, how much of a new colour shows at once;
 * state: kept between the parts of a row */
void conv32_colours_tape(const uint8_t *cb, const uint8_t *cr, int n, conv32_c_t *c, int sharp, uint32_t state[2], bool first);

/* Then its pixels; all give back the end of what they wrote. n: pixels of the
 * picture, even. dark: the darker line of the two (conv32_init) */
uint32_t *conv32_row(const uint8_t *y, const conv32_c_t *c, int n, uint32_t *out, bool dark);
/* the same, each pixel twice; smooth: the second is half way to the next
 * (without it there are no dark lines) */
uint32_t *conv32_row2(const uint8_t *y, const conv32_c_t *c, int n, uint32_t *out, bool smooth, bool dark);
/* the same, each pixel 0, 1 or 2 times: a step for each two of them, by
 * conv32_steps (false: from sw to w pixels takes more than that). One pixel
 * past the end is written over. */
bool conv32_steps(uint16_t *steps, int sw, int w);
uint32_t *conv32_row_any(const uint8_t *y, const conv32_c_t *c, int n, const uint16_t *steps, uint32_t *out, bool dark);
/* n pixels (a multiple of 4) half way between two lines */
void conv32_mean(const uint32_t *a, const uint32_t *b, int n, uint32_t *out);
/* An aperture grille: columns red, green, blue in turn, each with less of the
 * other two. Over a line of n pixels; or while the row is made. */
void conv32_grille(uint32_t *line, int n);
uint32_t *conv32_row_grille(const uint8_t *y, const conv32_c_t *c, int n, uint32_t *out);
/* From a tape, with its colours: Y as sharp as half the pixels, and noise added (a word for
 * each two pixels). n: a multiple of 4 */
uint32_t *conv32_tape(const uint8_t *y, const conv32_c_t *c, int n, const uint32_t *noise, uint32_t *out);
uint32_t *conv32_tape2(const uint8_t *y, const conv32_c_t *c, int n, const uint32_t *noise, uint32_t *out);
uint32_t *conv32_tape_any(const uint8_t *y, const conv32_c_t *c, int n, const uint32_t *noise, const uint16_t *steps, uint32_t *out);
