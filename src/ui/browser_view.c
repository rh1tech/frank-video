/*
 * frank-video — the file browser's picture (see browser_view.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "browser_view.h"

#include <stdio.h>
#include <string.h>

#include "ui_core.h"

static void size_text(char *buf, size_t n, uint32_t size) {
    if (size >= 1024u * 1024 * 1024) snprintf(buf, n, "%lu.%lu GB", (unsigned long)(size >> 30), (unsigned long)((size >> 20) % 1024 * 10 / 1024));
    else if (size >= 1024 * 1024) snprintf(buf, n, "%lu MB", (unsigned long)((size + 524288) >> 20));
    else snprintf(buf, n, "%lu KB", (unsigned long)((size + 1023) >> 10));
}

static void icon(bv_kind_t kind, int x, int y, bool chosen) {
    if (kind == BV_DIR) {
        gfx_fill(x, y, 6, 3, C_GOLD), gfx_fill(x, y + 2, 14, 9, C_GOLD);
        gfx_fill(x, y + 4, 14, 1, C_GOLD_DARK);
    } else if (kind == BV_UP) {
        for (int i = 0; i < 6; i++) gfx_fill(x + 6 - i, y + i, 2 * i + 1, 1, chosen ? C_BAR : C_GREY);
        gfx_fill(x + 5, y + 6, 3, 5, chosen ? C_BAR : C_GREY);
    } else {                                    /* a piece of film */
        gfx_fill(x, y, 14, 11, chosen ? C_BAR : C_GREY_MID);
        gfx_fill(x + 3, y + 1, 8, 9, chosen ? C_ACCENT : C_GREY);
        for (int i = 0; i < 3; i++) gfx_fill(x + 1, y + 1 + i * 4, 1, 2, C_WHITE), gfx_fill(x + 12, y + 1 + i * 4, 1, 2, C_WHITE);
    }
}

void bv_draw_list(const bv_t *v) {
    char count[24];
    snprintf(count, sizeof count, "%d", v->count);
    const int cw = text_width(&font_small, count, -1);
    text_draw(&font_small, BV_LIST_X + BV_LIST_W - cw, 80, count, RAMP_MUTED);
    text_draw_fit(&font_small, BV_LIST_X, 80, BV_LIST_W - cw - 20, v->path, RAMP_ACCENT);
    for (int r = 0; r < BV_ROWS && v->top + r < v->count; r++) {
        const int i = v->top + r, x = BV_LIST_X, y = BV_LIST_Y + r * BV_ROW_H;
        const bool chosen = i == v->sel;
        const bv_entry_t *e = v->entry(i);
        if (chosen) gfx_round_rect(x - 8, y, BV_LIST_W + 16, BV_ROW_H - 2, 6, RAMP_ACCENT);
        icon(e->kind, x, y + 7, chosen);
        int name_w = BV_LIST_W - 22;
        if (e->kind == BV_FILE) {
            char s[16];
            size_text(s, sizeof s, e->size);
            const int sw = text_width(&font_small, s, -1);
            text_draw(&font_small, x + BV_LIST_W - sw, y + 16, s, chosen ? RAMP_ONSEL : RAMP_MUTED);
            name_w -= sw + 10;
        }
        text_draw_fit(e->kind == BV_FILE ? &font_body : &font_bold, x + 22, y + 17, name_w, e->kind == BV_UP ? ".." : e->name,
                      chosen ? RAMP_ONSEL : RAMP_TEXT);
    }
    const int tx = BV_LIST_X + BV_LIST_W + 10, th = BV_ROWS * BV_ROW_H - 2;
    if (v->count > BV_ROWS) {
        gfx_fill(tx, BV_LIST_Y, 2, th, C_DIVIDER);
        int h = th * BV_ROWS / v->count;
        if (h < 16) h = 16;
        gfx_fill(tx, BV_LIST_Y + (th - h) * v->top / (v->count - BV_ROWS), 2, h, C_GREY_MID);
    }
    if (!v->count)
        text_draw_wrap(&font_body, BV_LIST_X, BV_LIST_Y + 17, BV_LIST_W, 20, 4,
                       "No films here. Put MPEG-1 files (.mpg) into the card's video folder: tools/convert_video.sh makes them.", RAMP_MUTED, true);
}

void bv_draw_detail(const bv_t *v) {
    const bv_entry_t *e = v->count ? v->entry(v->sel) : NULL;
    const int x = BV_DETAIL_X;
    int y = BV_DETAIL_Y;
    const thumb_t *t = v->info && v->thumb && v->thumb->w ? v->thumb : NULL;
    gfx_fill(x - 2, y - 2, BV_DETAIL_W + 4, THUMB_H + 4, C_DIVIDER);
    gfx_fill(x, y, BV_DETAIL_W, THUMB_H, C_BLACK);
    if (t) gfx_blit(x + (BV_DETAIL_W - t->w) / 2, y + (THUMB_H - t->h) / 2, t->px, t->w, t->h, t->w, ART_BASE, 1, 0, -1);
    if (!e || e->kind != BV_FILE) return;

    char title[128];
    snprintf(title, sizeof title, "%s", e->name);
    char *dot = strrchr(title, '.');
    if (dot && dot != title) *dot = 0;
    for (char *p = title; *p; p++)
        if (*p == '_') *p = ' ';
    y += THUMB_H + 32;
    y += (text_draw_wrap(&font_head, x, y, BV_DETAIL_W, 26, 2, title, RAMP_TEXT, true) - 1) * 26 + 24;
    if (!v->info) return;
    for (int i = 0; i < BV_FACTS && v->info->fact[i][0]; i++, y += 19)
        text_draw_fit(i ? &font_small : &font_bold, x, y, BV_DETAIL_W, v->info->fact[i], RAMP_MUTED);
    if (v->info->warn[0]) text_draw_wrap(&font_small, x, y, BV_DETAIL_W, 16, 2, v->info->warn, RAMP_ACCENT, true);
}

void bv_draw_footer(const bv_t *v) {
    const int y = PAGE_FOOTER_Y + 13;
    const bv_entry_t *e = v->count ? v->entry(v->sel) : NULL;
    int x = 24;
    if (e) x = ui_hint(x, y, UI_BTN_A, e->kind == BV_FILE ? "Play" : "Open");
    if (!v->at_root) x = ui_hint(x, y, UI_BTN_B, "Up");
    if (!v->note || !text_is_crisp()) x = ui_hint(x, y, UI_BTN_MENU, "Settings");     /* (composite: no room for both) */
    char pos[24];
    const char *t = v->note;
    if (!t) snprintf(pos, sizeof pos, v->count ? "%d / %d" : " ", v->sel + 1, v->count), t = pos;
    text_level_max(12);
    text_draw(&font_small, GFX_W - 24 - text_width(&font_small, t, -1), y + 18, t, RAMP_CHROME);
    text_level_max(15);
}
