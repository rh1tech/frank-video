/*
 * frank-video — the player's bar (see osd.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "osd.h"

#include <stdio.h>
#include <string.h>

#include "ui_core.h"

#define H 48
/* bar colours: 0..10 black to white, then these */
enum { O_ACCENT = 11, O_TRACK, O_DIM };

void osd_palette(uint32_t rgb[16]) {
    memset(rgb, 0, 16 * sizeof *rgb);
    for (int i = 0; i <= 10; i++) rgb[i] = pal_mix(RGB_BAR, RGB_TEXT, i * 256 / 10);
    rgb[O_ACCENT] = RGB_ACCENT, rgb[O_TRACK] = RGB_DIVIDER, rgb[O_DIM] = RGB_ACCENT_DARK;
}

static void clock_text(char *b, size_t n, int s) {
    if (s >= 3600) snprintf(b, n, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else snprintf(b, n, "%d:%02d", s / 60, s % 60);
}

void osd_draw(const osd_t *o, uint8_t out[48][320]) {
    char a[16], b[16];
    clock_text(a, sizeof a, o->at_s), clock_text(b, sizeof b, o->length_s);
    gfx_target(ui_back);
    gfx_fill(0, 0, GFX_W, H, C_BAR);
    /* what it does */
    if (o->paused) gfx_fill(24, 16, 5, 16, C_ACCENT), gfx_fill(33, 16, 5, 16, C_ACCENT);
    else
        for (int i = 0; i < 9; i++) {
            gfx_fill(24 + i, 15 + i, 1, 18 - 2 * i, C_ACCENT);
            if (o->seeking) gfx_fill(33 + i, 15 + i, 1, 18 - 2 * i, C_ACCENT);
        }
    int x = text_draw(&font_bold, 52, 21, a, RAMP_CHROME) + 14;
    /* the loudness, right */
    for (int i = 0; i < 10; i++) gfx_fill(616 - (10 - i) * 6, 20 - i, 4, 3 + i, i < o->volume ? C_ACCENT : C_DIVIDER);
    int right = 616 - 60 - 16;
    if (o->length_s) {
        right -= text_width(&font_bold, b, -1);
        text_draw(&font_bold, right, 21, b, RAMP_CHROME);
        right -= 14;
    }
    if (o->name) {
        text_level_max(10);
        text_draw_fit(&font_small, x, 20, right - x, o->name, RAMP_CHROME);
        text_level_max(15);
    }
    /* how far */
    gfx_fill(52, 32, 564, 4, C_DIVIDER);
    if (o->length_s) {
        int w = (int)((int64_t)564 * o->at_s / o->length_s);
        if (w > 564) w = 564;
        gfx_fill(52, 32, w, 4, C_ACCENT);
        gfx_fill(52 + w - 2, 29, 4, 10, C_WHITE);
    }
    gfx_target(NULL);
    uint8_t to[256] = {0};
    for (int i = 0; i < 16; i++) to[RAMP_CHROME + i] = (uint8_t)(i * 10 / 15);
    to[C_ACCENT] = O_ACCENT, to[C_DIVIDER] = O_TRACK, to[C_WHITE] = 10;
    for (int y = 0; y < H; y++) {
        const uint8_t *s = ui_back + y * GFX_W;
        for (int i = 0; i < 320; i++, s += 2) out[y][i] = (uint8_t)(to[s[0]] << 4 | to[s[1]]);
    }
}
