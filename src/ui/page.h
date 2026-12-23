/*
 * frank-video — a menu page's frame: the header with the logo, the board and
 * the version, the footer for the buttons.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#define PAGE_HEADER_H 52
#define PAGE_LOGO_X 24        /* the logo's left edge: the screens' titles start there too */
#define PAGE_FOOTER_Y 428
#define PAGE_FOOTER_RECT 0, PAGE_FOOTER_Y + 1, 640, 480 - PAGE_FOOTER_Y - 1

/* The header, the footer and an empty page, into the current target */
void page_draw(const char *board, const char *version);
