/*
 * frank-video — the picture's lines on the PIO's HDMI (M1, Z0): frank-sdk's
 * hdmi_pio in its 640x480 mode, whose lines vid.c makes itself, each pixel its
 * three TMDS symbols (a copy of the driver: CMakeLists.txt, video_pio)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdint.h>

#define VID_PIO_W 640

/* vid.c's: make line L (0..479), two lines ahead of the beam, in one of the
 * four buffers and give its number, or that of one made already; -1: black */
int vid_pio_line(uint32_t L);

/* the driver's, after frank_video_set_mode(640, 480): the four buffers */
uint64_t (*vid_pio_init(void))[VID_PIO_W];
/* a channel's level (0 blue, 1 green, 2 red) as a DC-neutral symbol, in its
 * place in a pixel; a pixel is the three of them, or'ed */
uint64_t vid_pio_lane(int channel, uint32_t level);
uint64_t vid_pio_symbol(uint32_t r, uint32_t g, uint32_t b);
