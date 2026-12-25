/*
 * frank-video — the settings (F12): key=value lines in frank-video.ini at the
 * root of the SD card, and the memories' clocks among them.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "vid.h"

typedef struct {
    int psram_mhz, flash_mhz;           /* at most: 66 (safe) .. the board's */
    int size;                           /* VID_FIT, VID_FILL, VID_EXACT (vid.h) */
    int auto_mode;                      /* Video CD sizes in 720x576 / 720x480 */
    int smooth;                         /* twice as large: the pixels between worked out */
    vid_look_t look;                    /* the effect (vid.h) */
    int brightness, contrast, colour;   /* 0..20, 10: as recorded */
    int audio;                          /* AUDIO_* */
    int volume;                         /* 0..10 */
    int after;                          /* the film's end: AFTER_* */
    int resume;                         /* go on where the last film was left */
    int show_fps;
    int welcome;
    char last[256];                     /* the last file, and the second it was left at */
    int last_s;
} cfg_t;

/* the sound output (frank-sdk): auto (a HAT, the DAC or PWM, as it finds
 * them; plain DVI in the HDMI cable), HDMI, or a codec's */
enum { AUDIO_AUTO, AUDIO_HDMI, AUDIO_SPEAKER, AUDIO_HEADPHONES, AUDIO_HAT, AUDIO_COUNT };
enum { AFTER_STOP, AFTER_NEXT, AFTER_REPEAT };

extern cfg_t cfg;
extern bool clocks_reverted;            /* the last start with the chosen clocks failed */
#define MEM_SAFE 66

bool cfg_boot(void);                    /* read; the clocks put to work (true: mount the SD card again) */
void cfg_crash_reboot(void);     // after an abort: clocks on trial stay marked as such
void cfg_default_clocks(void);
int cfg_psram_top(void), cfg_flash_top(void);
void cfg_dvi_check(void);               /* DEL at power-on: the defaults back, saved */
void cfg_boot_ok(void);                 /* the menus are up: the clocks are proven */
bool cfg_save(void);
