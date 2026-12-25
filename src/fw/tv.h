/*
 * frank-video — a scan line for a television: Y, Cb, Cr (or the menus'
 * palette) straight into composite's samples, four a cycle of the colour
 * carrier. Two outputs: one PWM pin (cvbs, 240 lines a field, the same ones
 * each time) and eight pins with resistors (composite, 480 interlaced).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The picture's samples in a line, a multiple of 4 (640 square pixels are 747) */
#if FRANK_VIDEO_OUT_CVBS
#define TV_W 748
#define TV_STEP 2               /* screen lines (of 480) in one of the output's */
typedef uint16_t tv_out_t;      /* a PWM level */
#else
#define TV_W 736
#define TV_STEP 1
typedef uint8_t tv_out_t;       /* the eight pins */
#endif

/* A line before it is modulated: Y's level at each sample, and what the
 * colour adds to each four */
typedef struct {
    uint8_t y[TV_W];
    uint32_t c[TV_W / 4];
} tv_line_t;

void tv_init(uint32_t sys_hz);
/* of films. gain: of 256; lift: added to Y, of 255 */
void tv_colours(int brightness, int contrast, int colour, int gain, int lift);
void tv_colour(uint32_t rgb, uint8_t *y, uint32_t *c);          /* one of a palette */
extern uint8_t tv_black;

/* parts of a line, from sample x (a multiple of 4), n samples */
void tv_fill(tv_line_t *l, int x, int n);
/* a film's: map: the pixel of each sample. y2: another row, the mean of the two; or NULL */
void tv_film(tv_line_t *l, int x, int n, const uint8_t *y, const uint8_t *y2, const uint8_t *cb, const uint8_t *cr, const uint16_t *map, int sw);
/* two rows of palette entries (or the same twice) */
void tv_index(tv_line_t *l, const uint8_t *a, const uint8_t *b, const uint16_t *map, const uint8_t *pal_y, const uint32_t *pal_c);

/* What an old set or a tape does to a part of a line, once it is made:
 * all of it darker (of: of 256); */
void tv_dark(tv_line_t *l, int x, int n, uint32_t of);
/* columns of red, green and blue, a cycle of the carrier wide: composite has no finer colours; */
void tv_grille(tv_line_t *l, int x, int n);
/* Y softer, noise (vhs.h's words) added, the colours smeared to the right
 * (sharp: of 256, how much of a new one shows at once); */
void tv_tape(tv_line_t *l, int x, int n, const uint32_t *noise, int noise_n, int sharp);
/* a dropout */
void tv_drop(tv_line_t *l, int x, int n);

/* The samples. neg: the carrier the other way up; seed: any, another each line */
void tv_modulate(const tv_line_t *l, bool neg, uint32_t seed, tv_out_t *out);

/* vid.c's, called by the driver from its line interrupt (CMakeLists.txt,
 * video_tv): screen line L (0..479) into TV_W samples. false: a black one */
bool vid_tv_line(uint32_t L, bool neg, tv_out_t *out);
