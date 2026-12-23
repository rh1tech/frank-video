/*
 * frank-video — the welcome screen (see welcome.h): a test card as the
 * stations sent before the programmes began: the grid, the circle, colour bars,
 * gratings, the grey steps, and the station's name in black boxes.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "welcome.h"

#include <math.h>
#include <stdio.h>

#include "ui_core.h"

#define CX 320
#define CY 216
#define R 196
#define SECONDS 10

/* the card's colours, in the picture's entries */
#define K_LINE ART_BASE             /* 16: the field -> white, for the circle's edge */
#define K_IN (ART_BASE + 16)        /* 6 greys: the steps */
#define K_YELLOW (ART_BASE + 24)
#define K_RED (ART_BASE + 25)
#define K_LIGHT (ART_BASE + 26)
#define FIELD 0x5E666CU

static void hspan(int y, int x0, int x1, uint8_t c) {   /* cut to the circle */
    const int dy = y - CY, half = (int)sqrtf((float)(R * R - dy * dy));
    if (x0 < CX - half) x0 = CX - half;
    if (x1 > CX + half) x1 = CX + half;
    if (x1 > x0) gfx_hline(x0, y, x1 - x0, c);
}

static void card(void) {
    pal_ramp(K_LINE, FIELD, 0xF4F4F4);
    for (int i = 0; i < 6; i++) {
        const uint32_t g = (uint32_t)(i * 48 + 8);
        pal_set(K_IN + i, g << 16 | g << 8 | g);
    }
    pal_set(K_YELLOW, 0xE0D820), pal_set(K_RED, 0xD83028), pal_set(K_LIGHT, 0xD0D4D6);

    gfx_fill(0, 0, GFX_W, GFX_H, K_LINE);
    for (int x = 0; x <= GFX_W; x += 40) gfx_fill(x - 1, 0, 2, GFX_H, K_LINE + 15);
    for (int y = 16; y < GFX_H; y += 40) gfx_fill(0, y - 1, GFX_W, 2, K_LINE + 15);
    /* the edges: black and white in turn */
    for (int i = 0; i < 16; i++) {
        const uint8_t a = i & 1 ? C_BLACK : K_LINE + 15;
        gfx_fill(i * 40, 0, 40, 8, a), gfx_fill(i * 40, GFX_H - 8, 40, 8, a);
        if (i < 12) gfx_fill(0, i * 40, 8, 40, a), gfx_fill(GFX_W - 8, i * 40, 8, 40, a);
    }

    for (int y = CY - R + 1; y < CY + R; y++) {
        if (y < 56) hspan(y, 0, 640, K_LIGHT);
        else if (y < 128) hspan(y, 0, 640, C_BAR);                          /* FRANK */
        else if (y < 212)
            for (int i = 0; i < 8; i++) hspan(y, CX - R + i * R / 4, CX - R + (i + 1) * R / 4, (uint8_t)(LOGO_BASE + i));
        else if (y < 244) {                                                 /* the middle: the grid on black */
            hspan(y, 0, 640, C_BAR);
            if (y == 227 || y == 228) hspan(y, 0, 640, K_LINE + 15);
            for (int x = 120; x <= 520; x += 40) hspan(y, x - 1, x + 1, K_LINE + 15);
        } else if (y < 284) {                                               /* finer and finer */
            static const uint8_t step[5] = {8, 5, 3, 2, 1};
            hspan(y, 0, 640, C_BAR);
            for (int k = 0; k < 5; k++)
                for (int x = CX - R + k * 79; x < CX - R + (k + 1) * 79 - 4; x += 2 * step[k]) hspan(y, x, x + step[k], K_LIGHT);
        } else if (y < 316)
            for (int i = 0; i < 6; i++) hspan(y, CX - R + i * R / 3, CX - R + (i + 1) * R / 3, (uint8_t)(K_IN + i));
        else if (y < 382) hspan(y, 0, 640, C_BAR);                          /* VIDEO */
        else hspan(y, 0, 640, K_YELLOW), hspan(y, CX - 24, CX + 24, K_RED);
    }
    /* the circle itself */
    for (int y = CY - R - 3; y <= CY + R + 3; y++)
        for (int x = CX - R - 3; x <= CX + R + 3; x++) {
            const int d2 = (x - CX) * (x - CX) + (y - CY) * (y - CY);
            if (d2 < (R - 3) * (R - 3) || d2 > (R + 3) * (R + 3)) continue;
            const float d = fabsf(sqrtf((float)d2) - (float)R);
            const float a = d < 1.5f ? 1 : 2.5f - d;
            if (a > 0) gfx_hline(x, y, 1, (uint8_t)(K_LINE + (int)(a * 15)));
        }
    text_draw_center(&font_logo, CX, 114, "FRANK", RAMP_CHROME);
    text_draw_center(&font_logo, CX, 371, "VIDEO", RAMP_CHROME);
}

static void caption(int y, const char *s, uint8_t ramp) {
    const int w = text_width(&font_small, s, -1) + 24;
    gfx_fill(CX - w / 2, y, w, 20, C_BAR);
    text_draw_center(&font_small, CX, y + 14, s, ramp);
}

bool welcome_run(const char *board, const char *version, const char *clocks, const char *notice) {
    theme_load_palette();
    gfx_target(ui_bg);
    card();
    char foot[96];
    snprintf(foot, sizeof foot, "v%s  \xC2\xB7  %s  \xC2\xB7  %s", version, board, clocks);
    caption(424, notice ? notice : foot, RAMP_CHROME);
    caption(446, "\xC2\xA9 2026 Mikhail Matveev, https://rh1.tech", RAMP_CHROME);
    gfx_target(NULL);
    ui_restore();
    ui_mouse_show(false);
    ui_show(0);
    ui_present();
    ui_input_flush();
    ui_fade_in(12);

    const uint32_t t0 = ui_hal_ms();
    uint32_t in = 0;
    while (ui_hal_ms() - t0 < SECONDS * 1000u) {
        in = ui_input(NULL);
        if (in & UI_BTN_MOUSE && !ui_clicked) in &= ~UI_BTN_MOUSE;
        if (in) break;
        ui_hal_wait_vblank();
    }
    ui_fade_out(12);
    ui_mouse_show(true);
    return in & (UI_BTN_MENU | UI_BTN_START | UI_BTN_SELECT);
}
