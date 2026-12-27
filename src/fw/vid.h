/*
 * frank-video — the picture: decoded frames shown at their time, straight
 * from Y, Cb, Cr (no RGB frame buffer); the player's bar over them; or the
 * menus' 640x480 screen.
 *
 * Core 1 runs the output: a line's pixels are made in its interrupt; between
 * the lines it runs vid_idle (the decoder's work). Core 0 queues frames.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "pico.h"               /* the board: FRANK_VIDEO_HDMI_BACKEND_HSTX, or files disagree on the output */
#include "frank/video.h"
#include "mpv.h"
#include "vhs.h"

/* the outputs: VID_TV (CMakeLists.txt), a television's composite (tv.h);
 * the HSTX; or else HDMI by the PIO */
#define VID_HSTX (FRANK_VIDEO_HDMI_BACKEND_HSTX && !VID_TV)
#define VID_PIO (!VID_HSTX && !VID_TV)

/* The pictures' memory: three of 320x240, one of 640x360 (368 rows), or the
 * menus' screen */
#if VID_PIO                     /* (its lines and tables take 45 KB) */
#define VID_ARENA (640 * 480)
#else
#define VID_ARENA MPV_FRAME_SIZE(40, 23)
#endif
#define VID_SCREEN (640 * 480)
extern uint8_t vid_arena[VID_ARENA];

void vid_init(void);                    /* on core 0: the output, started on core 1 */
extern void (*volatile vid_idle)(void); /* core 1's work between the lines (SRAM) */
void vid_wait_vsync(void);
extern volatile uint32_t vid_vsyncs;

/* the menus: the arena is their screen */
void vid_menus(bool on);
void vid_black(bool on);
void vid_palette(const uint32_t *rgb);

/* How a w x h picture sits on the screen */
typedef struct {
    int w, h;            /* of the frames shown, pixels */
    int sar_1000;        /* a pixel's width / height * 1000 */
    int size;            /* VID_FIT, FILL, EXACT */
    bool auto_mode;      /* the output's mode after the picture (Video CD) */
} vid_view_t;
enum { VID_FIT, VID_FILL, VID_EXACT };
void vid_view(const vid_view_t *v);
void vid_colours(int brightness, int contrast, int colour);
/* An old set's or a tape's look (HSTX and composite); from the next vid_colours and vid_view */
enum { VID_PLAIN, VID_SCANLINES, VID_GRILLE, VID_VHS, VID_EFFECTS };
typedef struct {
    int effect;
    int scanlines;                      /* how dark they are, 0..10 */
    vhs_look_t vhs;
} vid_look_t;
void vid_look(const vid_look_t *l);
void vid_smooth(bool on);               /* twice as large: with the pixels between worked out (HSTX) */
const char *vid_view_text(void);

/* The clock: media time (us) now; moved by the player */
extern volatile int64_t vid_clock_off;  /* time_us_64 - media time */
extern volatile bool vid_clock_runs;
int64_t vid_now(void);
void vid_set_now(int64_t media_us);
void vid_pause(bool on);

/* The queue: frames in the order shown, numbered from 1. A frame goes up at
 * the blank nearest its time once it is ready. */
uint32_t vid_queue(const mpv_frame_t *f, int64_t due_us, bool ready);   /* its number */
bool vid_queue_full(void);
void vid_ready(uint32_t seq);           /* (from either core) */
extern volatile uint32_t vid_shown;     /* the last number dealt with: shown, or dropped */
extern volatile uint32_t vid_dropped;   /* frames never shown: late */
void vid_flush(void);                   /* what is queued goes; what is shown stays */
/* May picture row `row` of frame number seq's memory be written? The frame
 * is off the screen, or in its last refresh with the beam past that row. */
bool vid_row_free(uint32_t seq, int row);

/* the bar: VID_BAR_H rows of 640 4-bit pixels (the left one high) */
#define VID_BAR_H 48
extern uint8_t vid_bar[VID_BAR_H][320];
void vid_bar_palette(const uint32_t rgb[16]);
void vid_bar_show(bool on);
void vid_text(const char *s);           /* the counter in the corner; NULL: none */
