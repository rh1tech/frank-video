/*
 * frank-video — the MPEG program stream (.mpg, a Video CD's .dat) taken
 * apart into its video and its sound; a bare video stream (.m1v) passes as
 * it is.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PS_NO_PTS INT64_MIN
#define PS_HZ 90000

typedef struct {
    /* a piece of a stream, with the time (90 kHz) of the first picture or
     * sound frame that begins in it, or PS_NO_PTS */
    void (*video)(void *user, const uint8_t *p, size_t n, int64_t pts);
    void (*audio)(void *user, const uint8_t *p, size_t n, int64_t pts);
    void *user;
    int audio_id;             /* the sound track taken: 0 the first one met, else 0xC0..0xDF */
    bool bare;                /* no packs: a video stream alone */
    int packets;
} ps_t;

/* What a file is, by its first bytes: 0 no MPEG, 1 a program stream, 2 a bare video stream */
int ps_probe(const uint8_t *p, size_t n);
/* Takes whole packets out of p; returns the bytes used (what is left goes in
 * front of the next piece). end: nothing follows. */
size_t ps_feed(ps_t *s, const uint8_t *p, size_t n, bool end);
/* The first (last: the last) time of stream (0xE0 video, 0xC0 sound) in p; PS_NO_PTS: none */
int64_t ps_find_pts(const uint8_t *p, size_t n, int stream, bool last);
