/*
 * frank-video — the player's bar: what it does, the time, how far it is
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int at_s, length_s;         /* length 0: not known */
    int volume;                 /* 0..10 */
    bool paused, seeking;
    const char *name;
} osd_t;

/* 640 x 48 pixels of 4 bits (the left one high) into `out`, by way of
 * ui_back's top; its colours */
void osd_draw(const osd_t *o, uint8_t out[48][320]);
void osd_palette(uint32_t rgb[16]);
