/*
 * frank-video — a menu page's frame (see page.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "page.h"

#include <stdio.h>

#include "ui_core.h"

void page_draw(const char *board, const char *version) {
    gfx_fill(0, 0, GFX_W, PAGE_HEADER_H, C_BAR);
    gfx_fill(0, PAGE_HEADER_H, GFX_W, PAGE_FOOTER_Y - PAGE_HEADER_H, C_BG);
    gfx_fill(0, PAGE_FOOTER_Y, GFX_W, GFX_H - PAGE_FOOTER_Y, C_BAR);
    gfx_hline(0, PAGE_FOOTER_Y, GFX_W, C_DIVIDER);
    /* the colour bars, and the line under the header made of them */
    for (int i = 0; i < LOGO_COLORS; i++) {
        gfx_fill(PAGE_LOGO_X + i * 5, 14, 5, 24, (uint8_t)(LOGO_BASE + i));
        gfx_fill(i * GFX_W / LOGO_COLORS, PAGE_HEADER_H - 3, GFX_W / LOGO_COLORS, 3, (uint8_t)(LOGO_BASE + i));
    }
    const int x = text_draw(&font_title, PAGE_LOGO_X + 54, 36, "FRANK ", RAMP_CHROME);
    /* (the accent's ramp starts from the page's colour, not the bar's: near enough) */
    text_draw(&font_title, x, 36, "VIDEO", RAMP_ACCENT);

    char right[48];
    snprintf(right, sizeof right, "%s  \xC2\xB7  v%s", board, version);
    text_level_max(9);
    text_draw(&font_small, GFX_W - 24 - text_width(&font_small, right, -1), 31, right, RAMP_CHROME);
    text_level_max(15);
}
