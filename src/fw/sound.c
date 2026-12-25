/*
 * frank-video — the sound (see sound.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sound.h"

#include <stdio.h>

#include "cfg.h"
#include "frank/audio.h"
#include "frank/video.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"
#include "vid.h"

#define RING 32768u             /* a power of 2: 0.7 s and more */
#define FEED_US 4000

static uint32_t ring[RING] __attribute__((aligned(4), section(".psram_bss.sound")));
static volatile uint32_t w_at, r_at;
static volatile bool open_, paused = true;
static int rate_now, opened_for = -1;
static repeating_timer_t timer;
volatile uint32_t snd_starved;
static const uint16_t gains[11] = {0, 90, 180, 330, 560, 880, 1300, 1850, 2500, 3250, 4096};

static bool __not_in_flash_func(feed)(repeating_timer_t *t) {
    (void)t;
    if (!open_ || paused) return true;      /* the output plays silence by itself */
    const int g = gains[cfg.volume];
    unsigned room = frank_audio_free();
    while (room) {
        uint32_t buf[64], n = w_at - r_at;
        if (n > 64) n = 64;
        if (n > room) n = room;
        if (!n) {
            snd_starved++;
            break;
        }
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t v = ring[(r_at + i) & (RING - 1)];
            buf[i] = (uint16_t)((int16_t)v * g >> 12) | (uint32_t)(((int32_t)v >> 16) * g >> 12) << 16;
        }
        frank_audio_write(buf, n);
        r_at += n;
        room -= n;
    }
    return true;
}

static void open_output(bool again) {
    int (*const open)(frank_audio_out_t, uint32_t) = again ? frank_audio_switch : frank_audio_init;
    static const frank_audio_out_t pick[AUDIO_COUNT] = {FRANK_AUDIO_AUTO, FRANK_AUDIO_HDMI, FRANK_AUDIO_SPEAKER, FRANK_AUDIO_HEADPHONES, FRANK_AUDIO_HAT};
    const frank_audio_out_t to = VID_TV && cfg.audio == AUDIO_HDMI ? FRANK_AUDIO_AUTO : pick[cfg.audio];     /* (settings from another image) */
    int out = -1;
    if (to == FRANK_AUDIO_HDMI) frank_video_set_dvi(false);
    if (to != FRANK_AUDIO_AUTO && frank_audio_available(to)) out = open(to, (uint32_t)rate_now);
    if (out < 0) out = open(FRANK_AUDIO_AUTO, (uint32_t)rate_now);
    if (to != FRANK_AUDIO_HDMI) frank_video_set_dvi(true);
    opened_for = cfg.audio;
    open_ = out >= 0;
    printf("sound: %s at %d Hz\n", open_ ? frank_audio_name() : "no output", rate_now);
}

void snd_open(int rate) {
    const bool first = opened_for < 0;
    paused = true;
    if (rate != rate_now || opened_for != cfg.audio) {
        open_ = false;
        rate_now = rate;
        open_output(!first);
        if (first) add_repeating_timer_us(-FEED_US, feed, NULL, &timer);
    }
    snd_flush();
}
void snd_reopen(void) {
    if (opened_for < 0 || opened_for == cfg.audio) return;
    open_ = false;
    open_output(true);
}
void snd_flush(void) {
    const uint32_t s = save_and_disable_interrupts();
    w_at = r_at = 0;
    restore_interrupts(s);
}
void snd_pause(bool on) { paused = on; }
unsigned snd_filled(void) { return w_at - r_at; }
unsigned snd_room(void) { return RING - (w_at - r_at); }
uint32_t *snd_at(unsigned *n) {
    const uint32_t at = w_at & (RING - 1);
    unsigned k = RING - at;
    const unsigned room = snd_room();
    *n = k < room ? k : room;
    return &ring[at];
}
void snd_add(unsigned n) {
    __dmb();
    w_at += n;
}
uint32_t snd_heard(void) {
    if (!open_) return r_at;
    const uint32_t s = save_and_disable_interrupts();
    const uint32_t r = r_at, q = FRANK_AUDIO_RING - frank_audio_free();
    restore_interrupts(s);
    return r > q ? r - q : 0;
}
