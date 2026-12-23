/*
 * frank-video — the file browser's picture: the card's folder on the left, the
 * chosen film on the right, a picture of it and its facts. Drawing only:
 * src/fw/browser.c owns the files.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "page.h"
#include "thumb.h"

#define BV_LIST_X 24
#define BV_LIST_W 252
#define BV_LIST_Y 92            /* the first row */
#define BV_ROW_H 26
#define BV_ROWS 12
#define BV_DETAIL_X 320
#define BV_DETAIL_Y 72
#define BV_DETAIL_W THUMB_W

typedef enum { BV_UP, BV_DIR, BV_FILE } bv_kind_t;
typedef struct {
    const char *name;
    bv_kind_t kind;
    uint32_t size;
} bv_entry_t;

#define BV_FACTS 4
typedef struct {
    char fact[BV_FACTS][64];    /* "" ends them */
    char warn[96];              /* or why it cannot be played */
} bv_info_t;

typedef struct {
    const char *path;           /* shown above the list */
    const bv_entry_t *(*entry)(int i);
    int count, sel, top;        /* top: the first row shown */
    const bv_info_t *info;      /* the chosen film's, NULL: not read yet */
    const thumb_t *thumb;
    const char *note;           /* the footer's line instead of the position */
    bool at_root;
} bv_t;

void bv_draw_list(const bv_t *v);
void bv_draw_detail(const bv_t *v);
void bv_draw_footer(const bv_t *v);
#define BV_LIST_RECT BV_LIST_X - 8, PAGE_HEADER_H + 4, BV_LIST_W + 20, PAGE_FOOTER_Y - PAGE_HEADER_H - 8
#define BV_DETAIL_RECT BV_DETAIL_X - 4, PAGE_HEADER_H + 4, 640 - BV_DETAIL_X + 4, PAGE_FOOTER_Y - PAGE_HEADER_H - 8
