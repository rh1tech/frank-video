/*
 * frank-video — the file browser (see browser.h; browser_view.h draws it).
 * A film's picture and facts are read once the choice has rested on it.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "browser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "browser_view.h"
#include "ff.h"
#include "fw_ui.h"
#include "player.h"
#include "ui_core.h"
#include "vid.h"

#define MAX_ENTRIES 2048
#define POOL_BYTES (96 * 1024)
#define REST_MS 150

typedef struct { uint32_t name, size; uint8_t kind; } ent_t;
static ent_t ents[MAX_ENTRIES] UI_PSRAM_BSS;
static char pool[POOL_BYTES] UI_PSRAM_BSS;
static int nent, sel, top;
static uint32_t pool_used;
static char dir[256] UI_PSRAM_BSS, crumbs[300] UI_PSRAM_BSS;
static bv_info_t info UI_PSRAM_BSS;
static thumb_t thumb UI_PSRAM_BSS;
static bool have_info;
static const char *note;

static const char *name_of(int i) { return pool + ents[i].name; }
static const bv_entry_t *entry_at(int i) {
    static bv_entry_t e;
    e = (bv_entry_t){name_of(i), (bv_kind_t)ents[i].kind, ents[i].size};
    return &e;
}

static bool is_film(const char *name) {
    static const char *const ext[] = {".mpg", ".mpeg", ".m1v", ".m2v", ".vob"};
    const char *dot = strrchr(name, '.');
    for (unsigned i = 0; dot && i < sizeof ext / sizeof ext[0]; i++)
        if (!strcasecmp(dot, ext[i])) return true;
    return false;
}
static int by_name(const void *a, const void *b) {
    const ent_t *x = a, *y = b;
    if (x->kind != y->kind) return x->kind - y->kind;
    return strcasecmp(pool + x->name, pool + y->name);
}
static void add(const char *name, bv_kind_t kind, uint32_t size) {
    const size_t l = strlen(name) + 1;
    if (nent >= MAX_ENTRIES || pool_used + l > POOL_BYTES) return;
    memcpy(pool + pool_used, name, l);
    ents[nent++] = (ent_t){pool_used, size, (uint8_t)kind};
    pool_used += (uint32_t)l;
}
static bool load_dir(const char *path) {
    FFDIR d;
    if (f_opendir(&d, path) != FR_OK) return false;
    nent = 0, pool_used = 0, sel = top = 0;
    if (path != dir) snprintf(dir, sizeof dir, "%s", path);
    if (strcmp(dir, "/")) add("..", BV_UP, 0);
    FILINFO fi;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fname[0] == '.' || fi.fattrib & (AM_HID | AM_SYS)) continue;     /* hidden; macOS's ._ files too */
        if (fi.fattrib & AM_DIR) add(fi.fname, BV_DIR, 0);
        else if (is_film(fi.fname)) add(fi.fname, BV_FILE, (uint32_t)fi.fsize);
    }
    f_closedir(&d);
    qsort(ents, (size_t)nent, sizeof *ents, by_name);
    /* "SD / video / cartoons" */
    snprintf(crumbs, sizeof crumbs, "SD");
    for (const char *p = dir; *p;) {
        while (*p == '/') p++;
        const int l = (int)strcspn(p, "/");
        const size_t at = strlen(crumbs);
        if (l) snprintf(crumbs + at, sizeof crumbs - at, " / %.*s", l, p);
        p += l;
    }
    return true;
}
static int find_name(const char *name) {
    for (int i = 0; i < nent; i++)
        if (!strcasecmp(name_of(i), name)) return i;
    return -1;
}
static void child(char *out, size_t n, int i) { snprintf(out, n, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", name_of(i)); }
static void keep_in_view(void) {
    if (sel < top) top = sel;
    if (sel >= top + BV_ROWS) top = sel - BV_ROWS + 1;
    if (top > nent - BV_ROWS) top = nent - BV_ROWS;
    if (top < 0) top = 0;
}
/* the folder of path, standing on its last name */
static bool go_to(const char *path) {
    char p[300];
    snprintf(p, sizeof p, "%s", path);
    char *slash = strrchr(p, '/');
    if (!slash) return false;
    *slash = 0;
    if (!load_dir(p[0] ? p : "/")) return false;
    const int i = find_name(slash + 1);
    if (i >= 0) sel = i;
    keep_in_view();
    return true;
}

bool browser_next(char *path, size_t n) {
    if (!go_to(path)) return false;
    if (sel + 1 >= nent || ents[sel + 1].kind != BV_FILE || ents[sel].kind != BV_FILE) return false;
    child(path, n, sel + 1);
    return true;
}

/* ---- the chosen film ---- */

static void read_info(int i) {
    char path[600];
    child(path, sizeof path, i);
    memset(&info, 0, sizeof info);
    thumb.w = 0;
    movie_t m;
    mpv_frame_t f;
    int stride = 0;
    const char *bad = movie_read(path, &m, &f, &stride);
    have_info = true;
    if (bad) {
        snprintf(info.warn, sizeof info.warn, "%s", bad);
        if (!stride) return;
    }
    thumb_make(&thumb, f.y, f.cb, f.cr, stride, m.w, m.h, m.sar_1000);
    int k = 0;
    const int s = (int)(m.length_us / 1000000);
    if (s >= 3600) snprintf(info.fact[k++], 64, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else if (s) snprintf(info.fact[k++], 64, "%d:%02d", s / 60, s % 60);
    const int r = (m.fps_1000 + 5) / 10;
    if (r % 100) snprintf(info.fact[k++], 64, "%d \xC3\x97 %d, %d.%02d pictures a second", m.w, m.h, r / 100, r % 100);
    else snprintf(info.fact[k++], 64, "%d \xC3\x97 %d, %d pictures a second", m.w, m.h, r / 100);
    if (m.audio_rate) snprintf(info.fact[k++], 64, "%s sound, %s kHz, %d kb/s", m.audio_channels > 1 ? "Stereo" : "Mono", m.audio_rate == 44100 ? "44.1" : m.audio_rate == 32000 ? "32" : "48", m.audio_kbps);
    else snprintf(info.fact[k++], 64, "No sound");
    if (player_halves(m.w, m.h))
#if FRANK_VIDEO_HDMI_LUT
        snprintf(info.warn, sizeof info.warn, "Wider than 384: shown at half its size on this board.");
#else
        snprintf(info.warn, sizeof info.warn, "Larger than 640 \xC3\x97 360: shown at half its size, and not every picture.");
#endif
    else if (s) snprintf(info.fact[k++], 64, "%d kb/s in all", (int)((int64_t)m.size * 8 / 1000 / s));
}

/* ---- the loop ---- */

static bv_t view(void) {
    return (bv_t){.path = crumbs, .entry = entry_at, .count = nent, .sel = sel, .top = top, .info = have_info ? &info : NULL,
                  .thumb = &thumb, .note = note, .at_root = !strcmp(dir, "/")};
}
static void draw_left(void) {
    ui_back_restore(BV_LIST_RECT);
    ui_back_restore(PAGE_FOOTER_RECT);
    const bv_t v = view();
    gfx_target(ui_back);
    bv_draw_list(&v), bv_draw_footer(&v);
    gfx_target(NULL);
}
static void draw_right(void) {
    if (have_info && thumb.w)
        for (int i = 0; i < ART_COLORS; i++) pal_set(ART_BASE + i, thumb.rgb[i]);
    ui_back_restore(BV_DETAIL_RECT);
    const bv_t v = view();
    gfx_target(ui_back);
    bv_draw_detail(&v);
    gfx_target(NULL);
}

browser_result_t browser_run(const char *board, const char *version, char *path, size_t n, const char *first_note) {
    note = first_note;
    if (!path[0] || !go_to(path))
        if (!load_dir("/video") && !load_dir("/")) nent = 0, dir[0] = 0;
    theme_load_palette();
    gfx_target(ui_bg);
    page_draw(board, version);
    gfx_target(NULL);
    ui_restore();
    have_info = false;
    draw_left(), draw_right();
    ui_mouse_show(true);
    ui_show(0);
    ui_present();
    ui_fade_in(8);
    ui_input_flush();

    uint32_t moved = ui_hal_ms(), typed_at = 0;
    char typed[16] = "";
    browser_result_t result;
    for (;;) {
        uint32_t held;
        uint32_t in = ui_input(&held);
        const uint32_t now = ui_hal_ms();
        const int was = sel;
        bool left = ui_hints_stale(), new_dir = false;
        if (fw_wanted(path, n)) {
            result = BROWSER_PLAY;
            break;
        }
        if (in & UI_BTN_UP) sel--;
        if (in & UI_BTN_DOWN) sel++;
        if (in & (UI_BTN_UP | UI_BTN_DOWN)) sel = sel < 0 ? nent - 1 : sel >= nent ? 0 : sel;   /* round the ends */
        if (in & (UI_BTN_L | UI_BTN_LEFT)) sel -= BV_ROWS;
        if (in & (UI_BTN_R | UI_BTN_RIGHT)) sel += BV_ROWS;
        if (in & UI_BTN_MOUSE && ui_clicked)
            for (int r = 0; r < BV_ROWS && top + r < nent; r++)
                if (ui_mouse_in(BV_LIST_X - 8, BV_LIST_Y + r * BV_ROW_H, BV_LIST_W + 16, BV_ROW_H)) {
                    if (sel == top + r) in |= UI_BTN_A;         /* the chosen one again: open it */
                    sel = top + r;
                }
        /* typing: the first name that starts so */
        const int ch = ui_hal_char();
        if (ch) {
            if (now - typed_at > 1000) typed[0] = 0;
            typed_at = now;
            const size_t l = strlen(typed);
            if (l + 1 < sizeof typed) typed[l] = (char)ch, typed[l + 1] = 0;
            for (int i = 0; i < nent; i++)
                if (ents[i].kind != BV_UP && !strncasecmp(name_of(i), typed, strlen(typed))) {
                    sel = i;
                    break;
                }
        }
        if (sel >= nent) sel = nent - 1;
        if (sel < 0) sel = 0;

        if (in & UI_BTN_MENU) {
            if (nent) child(path, n, sel);                      /* back to the same place */
            result = BROWSER_MENU;
            break;
        }
        const bool open = in & UI_BTN_A && nent;
        if (open && ents[sel].kind == BV_FILE) {
            child(path, n, sel);
            result = BROWSER_PLAY;
            break;
        }
        if ((in & UI_BTN_B && strcmp(dir, "/") && dir[0]) || (open && ents[sel].kind == BV_UP)) {
            char here[256];
            snprintf(here, sizeof here, "%s", dir);
            new_dir = go_to(here);                              /* stands on the folder left */
        } else if (open) {
            char next[600];
            child(next, sizeof next, sel);
            new_dir = load_dir(next);
            if (!new_dir) note = "The folder cannot be read", left = true;
        }
        bool right = false;
        if (sel != was || new_dir) {
            note = NULL;
            keep_in_view();
            moved = now;
            left = true;
            right = have_info;                                  /* the old film's go */
            have_info = false;
            if (new_dir) right = true;
        } else if (!have_info && nent && ents[sel].kind == BV_FILE && now - moved >= REST_MS && !(held & (UI_BTN_UP | UI_BTN_DOWN))) {
            read_info(sel);
            right = true;
        }
        if (left) draw_left();
        if (right) draw_right();
        ui_hal_wait_vblank();
        if (left) ui_copy_rect(BV_LIST_RECT), ui_copy_rect(PAGE_FOOTER_RECT);
        if (right) {
            if (have_info) pal_show();
            ui_copy_rect(BV_DETAIL_RECT);
        }
    }
    ui_fade_out(8);
    return result;
}
