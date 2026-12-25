/*
 * frank-video — the VHS look: what a worn tape does to each row (the colours'
 * smear and the noise are convert.h's conv32_tape).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdint.h>

/* its noise: weak, then strong; a word for each two pixels */
#define VHS_NOISE 512
#define VHS_ROW_NOISE 360       /* the most a row can take */
typedef struct {
    int right;                  /* the row starts this many screen pixels late */
    const uint32_t *noise;
    int drop_x, drop_w;         /* a dropout: a bright dash; drop_w 0: none */
} vhs_row_t;

/* 0..10 each */
typedef struct {
    int smear;                  /* the colours, to the right */
    int fade;                   /* and paler */
    int noise;
    int wobble;                 /* rows that do not start in line */
    int tracking;               /* the band that climbs, and the torn lines at the bottom */
    int dropouts;
} vhs_look_t;
/* noise: 2 * VHS_NOISE words, filled here */
void vhs_init(uint32_t *noise, const vhs_look_t *l);
int vhs_lift(const vhs_look_t *l);      /* for Y's table: the noise only adds */
int vhs_sharp(const vhs_look_t *l);     /* conv32_colours_tape's */
void vhs_frame(void);           /* at each blank */
/* line `at` of `h` on the screen, w pixels wide */
void vhs_row(int at, int w, int h, vhs_row_t *r);
void vhs_drop(const vhs_row_t *r, uint32_t *line);
