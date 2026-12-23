/*
 * frank-video — the sound: decoded frames in a ring in PSRAM, taken to
 * frank-sdk's output by a timer.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

void snd_open(int rate);        /* the output at this rate; empty and paused */
void snd_reopen(void);          /* after the setting changed */
void snd_flush(void);
void snd_pause(bool on);
unsigned snd_room(void);
unsigned snd_filled(void);
uint32_t *snd_at(unsigned *n);  /* where to write: *n frames there in one piece */
void snd_add(unsigned n);       /* written */
uint32_t snd_heard(void);       /* frames since the flush that have left for the ear */
extern volatile uint32_t snd_starved;
