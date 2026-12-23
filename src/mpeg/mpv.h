/*
 * frank-video — the MPEG-1 video decoder: a picture's slices, each on its
 * own, so that two cores share a picture.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MPV_MAX_SLICES 64
#define MPV_SLACK 16              /* readable bytes past a picture's data */

enum { MPV_I = 1, MPV_P = 2, MPV_B = 3 };

/* a picture in memory: Y (stride 16 * mb_w), Cb, Cr (half of it) */
typedef struct {
    uint8_t *y, *cb, *cr;
} mpv_frame_t;
#define MPV_FRAME_SIZE(mb_w, mb_h) ((mb_w) * (mb_h) * 384)

typedef struct {
    int width, height, mb_w, mb_h;
    int fps_1000;                 /* pictures a second * 1000 */
    int aspect;                   /* the header's code: a pixel's height / width */
    bool ready;
    uint16_t intra_q[32][64];     /* quantiser scale * matrix, in the coefficients' order */
    uint16_t inter_q[32][64];
} mpv_seq_t;

typedef struct {
    int type;                     /* MPV_I, P, B */
    int temporal;                 /* its place in the group */
    bool full_f, full_b;
    int r_f, r_b;                 /* the vectors' residual bits */
    const uint8_t *data;
    uint32_t bits;                /* of data */
    int slices;
    uint32_t at[MPV_MAX_SLICES];  /* each slice's start code: offset in data */
    /* set by the caller */
    const mpv_seq_t *seq;
    mpv_frame_t to, fwd, bwd;
    bool apart;                   /* macroblocks are made on the stack and written to `to` whole: for memory
                                     that is slow to read back (PSRAM, by its uncached address) */
} mpv_pic_t;

/* A sequence header (from its start code): false: broken, or bigger than
 * max_mbs macroblocks */
bool mpv_sequence(mpv_seq_t *s, const uint8_t *p, size_t n);
/* A picture (from its start code up to the next picture's, group's or
 * sequence's): its header and where its slices are. MPV_SLACK bytes past n
 * must be readable. */
bool mpv_picture(mpv_pic_t *pic, const uint8_t *p, size_t n);
/* The macroblock row (0..) slice i starts in */
static inline int mpv_slice_row(const mpv_pic_t *pic, int i) { return pic->data[pic->at[i] + 3] - 1; }
/* Decodes slice i. Any core, any order: the slices of a picture need only
 * its reference pictures. false: broken data (what it had is drawn). */
bool mpv_slice(const mpv_pic_t *pic, int i);
void mpv_frame_at(mpv_frame_t *f, uint8_t *mem, int mb_w, int mb_h);
