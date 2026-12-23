/*
 * frank-video — the player: a file from the card, its pictures decoded ahead
 * and queued (vid.h), its sound (sound.h), and the clock both keep to.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int w, h, fps_1000, sar_1000;
    int64_t first_us, length_us;    /* the first picture's time; 0: length not known */
    uint32_t size;                  /* bytes */
    int audio_rate, audio_channels, audio_kbps;    /* rate 0: no sound */
    bool bare;                      /* a video stream alone */
} movie_t;

typedef enum { PL_CLOSED, PL_FILLING, PL_PLAYING, PL_ENDED, PL_FAILED } pl_state_t;

/* The facts of a file; NULL, or why it cannot be played. want_picture: also
 * a picture from the first part of it, decoded to *frame (player memory,
 * until the next call); its size in m */
#include "mpv.h"
const char *movie_read(const char *path, movie_t *m, mpv_frame_t *frame, int *stride);

const char *player_open(const char *path, int64_t from_us);  /* NULL, or why not */
void player_close(void);
pl_state_t player_step(void);       /* a piece of the work: call it all the time */
void player_pause(bool on);
bool player_paused(void);
void player_seek(int64_t us);       /* from the start of the film */
int64_t player_at(void);            /* the same */
const movie_t *player_movie(void);
bool player_halves(int w, int h);   /* a film of this size is shown at half of it */
void player_view(void);             /* the settings of the picture, taken */
/* The arena lent to the menus and back (the pictures wait in PSRAM) */
void player_park(void);
void player_unpark(void);
/* pictures shown and lost in the last second */
void player_rates(int *shown_10, uint32_t *lost);
void player_stats(void);            /* the console's */
extern bool player_flat_out;        /* the bench: no clock, as fast as it goes */
