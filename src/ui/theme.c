/*
 * frank-video — the menus' palette (see theme.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "theme.h"

#include "palette.h"

void theme_load_palette(void) {
    pal_set(C_BG, RGB_PAGE);
    pal_set(C_BAR, RGB_BAR);
    pal_set(C_CARD, RGB_CARD);
    pal_set(C_DIVIDER, RGB_DIVIDER);
    pal_set(C_ACCENT, RGB_ACCENT);
    pal_set(C_ACCENT_DARK, RGB_ACCENT_DARK);
    pal_set(C_WHITE, RGB_TEXT);
    pal_set(C_BLACK, 0);
    pal_set(C_GREY, RGB_GREY);
    pal_set(C_GREY_MID, RGB_GREY_MID);
    pal_set(C_GREY_DARK, RGB_GREY_DARK);
    pal_set(C_SEL, RGB_SEL);
    pal_set(C_GOLD, RGB_GOLD);
    pal_set(C_SEL_DIM, RGB_SEL_DIM);
    pal_set(C_GOLD_DARK, RGB_GOLD_DARK);
    pal_set(C_SPARE1, RGB_PAGE);
    pal_ramp(RAMP_TEXT, RGB_PAGE, RGB_TEXT);
    pal_ramp(RAMP_MUTED, RGB_PAGE, RGB_MUTED);
    pal_ramp(RAMP_ACCENT, RGB_PAGE, RGB_ACCENT);
    pal_ramp(RAMP_SHADOW, RGB_PAGE, RGB_SHADOW);
    pal_ramp(RAMP_CARD, RGB_PAGE, RGB_CARD);
    pal_ramp(RAMP_ONCARD, RGB_CARD, RGB_TEXT);
    pal_ramp(RAMP_ONSEL, RGB_SEL, RGB_ONSEL);
    pal_ramp(RAMP_CHROME, RGB_BAR, RGB_TEXT);
    static const uint32_t bars[LOGO_COLORS] = {0xF0F0F0, 0xE0D820, 0x20C8D8, 0x28C038, 0xC830C8, 0xD83028, 0x2838D0, 0x101010};
    for (int i = 0; i < LOGO_COLORS; i++) pal_set(LOGO_BASE + i, bars[i]);
}
