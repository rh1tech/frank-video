/*
 * frank-video — the picture (see vid.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "vid.h"

#include <stdio.h>
#include <string.h>

#include "convert.h"
#include "font6x8.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "hardware/clocks.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico/stdlib.h"
#if VID_HSTX
#include "hardware/structs/bus_ctrl.h"
#include "hardware/structs/m33.h"
#include "psx_video.h"
#elif VID_TV
#include "hardware/structs/bus_ctrl.h"
#include "hardware/structs/m33.h"
#include "tv.h"
#endif

#define HOT(f) __not_in_flash_func(f)
#if VID_HSTX
#define MAX_W 720
typedef uint32_t px_t;      /* a pixel is a word, 8 bits a channel (convert.h) */
#elif VID_TV
#define MAX_W TV_W
#else
#define MAX_W FRANK_VIDEO_MAX_W
typedef uint16_t px_t;      /* 12-bit RGB */
#endif

uint8_t vid_arena[VID_ARENA] __attribute__((aligned(4)));
#if VID_HSTX || VID_TV
uint8_t vid_bar[VID_BAR_H][320] __attribute__((aligned(4)));
#else
uint8_t vid_bar[VID_BAR_H][320] __attribute__((aligned(4), section(".psram_bss.bar")));
#endif
void (*volatile vid_idle)(void);
volatile uint32_t vid_vsyncs, vid_shown, vid_dropped;
volatile int64_t vid_clock_off;
volatile bool vid_clock_runs;
static volatile int64_t frozen;

/* ---- the view ---- */

enum { SCALE_2, SCALE_1, SCALE_ANY };
typedef struct {
    int scale;
    int x, y, w, h;         /* on the screen */
    int sx, sy, sw, sh;     /* of the picture */
    uint32_t ystep;         /* SCALE_ANY: picture rows a screen line, 16.16 */
    bool steps;             /* SCALE_ANY: xmap has conv32_steps' */
    int effect;
    int out_w, out_h;       /* the mode's */
} view_t;
static view_t view, view_next;
static volatile bool view_new;
#if VID_TV
#define PAD 64                  /* a tape's rows start late: what is before the first sample */
#else
#define PAD 0
#endif
static uint16_t xmaps[2][PAD + MAX_W], *volatile xmap = xmaps[0] + PAD, *xmap_next = xmaps[1] + PAD;     /* (xmap_next: core 0's, but while view_new) */
#if VID_TV
static uint16_t ui_map[TV_W];           /* the menus' and the bar's pixel of each sample */
typedef struct { uint8_t y[256]; uint32_t c[256]; } tv_pal_t;
static tv_pal_t pal, pal_next;
static volatile bool pal_new;
static uint8_t bar_y[16];
static uint32_t bar_c[16];
#else
static uint32_t slots_old;              /* those with another view's edges, a bit each */
#if VID_HSTX
#define SLOT_W (MAX_W + 16)     /* a tape's rows may end late */
#else
#define SLOT_W MAX_W
static px_t black_line[MAX_W] __attribute__((aligned(4)));
static px_t rowbuf[MAX_W] __attribute__((aligned(4)));     /* SCALE_ANY: the row before it is stretched */
#endif
static px_t slots[4][SLOT_W] __attribute__((aligned(4)));

static px_t pal[256], pal_next[256];
static volatile bool pal_new;
#if VID_HSTX
static px_t bar_pal[16];
#else
static uint32_t bar_pairs[256];
#endif
#endif
static volatile bool smooth = true;
static volatile bool menus, blank = true, bar_on;
static volatile bool text_on;
static uint8_t text_bits[8][12];                              /* 16 characters of 6 dots, a bit each */
static int text_w;

/* ---- the queue: core 0 writes head, core 1 tail ---- */

#define QN 4
typedef struct {
    mpv_frame_t f;
    int stride;
    int64_t due;
    uint32_t seq;
    volatile bool ready;
} entry_t;
static entry_t q[QN];
static volatile uint32_t q_head, q_tail;
static uint32_t seq_next = 1;
static mpv_frame_t shown_f;
static int shown_stride;
static volatile bool have_frame;
static volatile uint32_t on_screen;         /* the number of the frame there */
static volatile uint32_t last_refresh;      /* the frame number in its last refresh, 0: none */
static volatile int beam_row;               /* picture rows the beam has read this refresh */
static int frame_stride;
static uint32_t refresh_us = 16667;

int64_t HOT(vid_now)(void) { return vid_clock_runs ? (int64_t)time_us_64() - vid_clock_off : frozen; }
void vid_set_now(int64_t t) {
    const uint32_t s = save_and_disable_interrupts();
    frozen = t;
    vid_clock_off = (int64_t)time_us_64() - t;
    restore_interrupts(s);
}
void vid_pause(bool on) {
    if (on) {
        frozen = vid_now();
        vid_clock_runs = false;
    } else {
        vid_set_now(frozen);
        vid_clock_runs = true;
    }
}

bool vid_queue_full(void) { return q_head - q_tail >= QN; }
uint32_t vid_queue(const mpv_frame_t *f, int64_t due, bool ready) {
    entry_t *e = &q[q_head % QN];
    e->f = *f;
    e->stride = frame_stride;
    e->due = due;
    e->seq = seq_next;
    e->ready = ready;
    __dmb();
    q_head++;
    return seq_next++;
}
void HOT(vid_ready)(uint32_t seq) {
    for (uint32_t i = q_tail; i != q_head; i++)
        if (q[i % QN].seq == seq) q[i % QN].ready = true;
}
static volatile bool flush_req;
void vid_flush(void) {
    flush_req = true;
    while (flush_req) tight_loop_contents();
}
bool HOT(vid_row_free)(uint32_t seq, int row) {
    if (seq > vid_shown) return false;
    if (seq != on_screen || !have_frame) return true;
    return last_refresh == seq && beam_row > row;
}

#if VID_HSTX
static void colours_reset(void);
static void colours_for(int r);
#endif
static void HOT(on_vsync)(void) {
    vid_vsyncs++;
#if VID_HSTX || VID_TV
    if (view.effect == VID_VHS) vhs_frame();
#endif
    if (pal_new) {
#if VID_TV
        for (int i = 0; i < 256; i++) ((volatile uint8_t *)pal.y)[i] = pal_next.y[i], ((volatile uint32_t *)pal.c)[i] = pal_next.c[i];
#else
        for (int i = 0; i < 256; i++) ((volatile px_t *)pal)[i] = pal_next[i];
#endif
        pal_new = false;
    }
    bool had_view = true;
    if (view_new) {
        view = view_next;
        uint16_t *const m = xmap;
        xmap = xmap_next, xmap_next = m;
#if !VID_TV
        slots_old = 15;
#endif
        had_view = false;
        view_new = false;
    }
    if (flush_req) {
        q_tail = q_head;
        vid_shown = seq_next - 1;           /* dealt with, all of them */
        flush_req = false;
        last_refresh = 0;
    }
    const int64_t now = vid_now();
    bool took = false;
    while (q_tail != q_head) {
        entry_t *e = &q[q_tail % QN];
        if (!e->ready || e->due > now + (int64_t)(refresh_us / 2)) break;
        if (took) vid_dropped++;
        shown_f = e->f, shown_stride = e->stride;
        have_frame = took = true;
        vid_shown = on_screen = e->seq;
        __dmb();
        q_tail++;
    }
    /* the one after it goes up at the next blank? then this refresh is its last */
    last_refresh = 0;
    if (q_tail != q_head && vid_clock_runs && q[q_tail % QN].due <= now + (int64_t)(refresh_us + refresh_us / 2)) last_refresh = on_screen;
    beam_row = 0;
#if VID_HSTX
    colours_reset();
    /* the first row's colours now: they are half a line's work */
    if (have_frame && !menus && !blank && had_view) colours_for(view.sy);
#else
    (void)had_view;
#endif
}

/* ---- a line ---- */

#if VID_HSTX
static inline void clear(px_t *d, int n) {
    for (volatile px_t *p = d; n > 0; n--) *p++ = 0;
}
/* the counter, its dots `z` pixels wide, right at `right` */
static void HOT(text_line)(uint32_t row, px_t *out, int right, int z) {
    px_t *d = out + right - text_w * z;
    const uint8_t *b = text_bits[row];
    for (int i = 0; i < text_w; i++) {
        const px_t c = b[i >> 3] & (0x80 >> (i & 7)) ? PX32(255, 255, 255) : 0;
        for (int k = 0; k < z; k++) *d++ = c;
    }
}
static uint32_t slot;
static px_t *HOT(next_slot)(void) {
    slot = (slot + 1) & 3;
    px_t *const d = slots[slot];
    if (slots_old >> slot & 1) {
        slots_old &= ~(1u << slot);
        clear(d, view.x), clear(d + view.x + view.w, SLOT_W - view.x - view.w);
    }
    return d;
}

/* The colours of a row (convert.h), and of the next ones that have others:
 * those are worked out ahead, so that no line has all of the work. */
static conv32_c_t colours[2][MAX_W / 2 + 4];
static int colours_of[2], colours_done[2];  /* the chroma rows there, and how much of each */
static int now_in;                          /* which has the row being made */
static uint32_t tape_state[2];
static int tape_sharp = 256;
static uint32_t noise[2 * VHS_NOISE];
static void HOT(colours_reset)(void) { colours_of[0] = colours_of[1] = -1; }
static int HOT(colours_n)(void) { return view.effect == VID_VHS ? view.sw >> 2 : view.sw >> 1; }
/* chroma row c in place k, up to `to` */
static void HOT(colours_make)(int k, int c, int to) {
    if (colours_of[k] != c) colours_of[k] = c, colours_done[k] = 0;
    const int from = colours_done[k];
    if (from >= to) return;
    const uint8_t *cb = shown_f.cb + c * (shown_stride >> 1) + (view.sx >> 1), *cr = shown_f.cr + c * (shown_stride >> 1) + (view.sx >> 1);
    if (view.effect == VID_VHS) conv32_colours_tape(cb + 2 * from, cr + 2 * from, to - from, colours[k] + from, tape_sharp, tape_state, !from);
    /* (a stretched picture with the grille: no time for all of them) */
    else if (view.effect == VID_GRILLE && view.scale == SCALE_ANY) conv32_colours_coarse(cb + from, cr + from, to - from, colours[k] + from);
    else conv32_colours(cb + from, cr + from, to - from, colours[k] + from);
    colours_done[k] = to;
}
static void HOT(colours_for)(int r) {
    const int c = r >> 1;
    if (colours_of[now_in] != c) now_in ^= 1;
    colours_make(now_in, c, colours_n());
}
static void HOT(colours_ahead)(int c, bool all) {
    if (2 * c >= view.sy + view.sh) return;
    const int k = now_in ^ 1, n = colours_n();
    colours_make(k, c, all || (colours_of[k] == c && colours_done[k]) ? n : (n >> 2) << 1);
}

/* a picture row, at its place in `out`; dark: a scanline */
static void HOT(row_to)(int r, px_t *out, bool dark) {
    const view_t *v = &view;
    const uint8_t *y = shown_f.y + r * shown_stride + v->sx;
    px_t *const o = out + v->x;
    const bool grille = v->effect == VID_GRILLE && !dark;       /* (as frank-nes: the lit lines have it) */
    colours_for(r);
    if (v->scale == SCALE_1) {
        if (grille) conv32_row_grille(y, colours[now_in], v->sw, o);
        else conv32_row(y, colours[now_in], v->sw, o, dark);
        return;
    }
    if (v->scale == SCALE_2) conv32_row2(y, colours[now_in], v->sw, o, smooth || v->effect, dark);
    else if (v->steps) {
        conv32_row_any(y, colours[now_in], v->sw, xmap, o, dark);
        o[v->w] = 0;
    } else {
        /* more than twice as wide: at the end of its place, then stretched from
         * the left (what is read is never behind what is written) */
        const px_t *const rowbuf = o + v->w - v->sw;
        conv32_row(y, colours[now_in], v->sw, o + v->w - v->sw, dark);
        px_t *d = o;
        const uint16_t *m = xmap;
        for (int i = 0; i < v->w; i += 4, m += 4, d += 4) {
            const px_t a = rowbuf[m[0]], b = rowbuf[m[1]], e = rowbuf[m[2]], f = rowbuf[m[3]];
            d[0] = a, d[1] = b, d[2] = e, d[3] = f;
        }
    }
    if (grille) conv32_grille(o, v->w);
}
/* the same from a tape; at: the line of the picture on the screen */
static void HOT(row_vhs)(int r, int at, px_t *out) {
    const view_t *v = &view;
    const uint8_t *y = shown_f.y + r * shown_stride + v->sx;
    vhs_row_t k;
    vhs_row(at, v->w, v->h, &k);
    px_t *const o = out + v->x, *const stop = o + v->w;
    if (v->scale == SCALE_ANY && !v->steps) {
        row_to(r, out, false);
        return;
    }
    colours_for(r);
    clear(o, k.right);
    px_t *e;
    if (v->scale == SCALE_2) e = conv32_tape2(y, colours[now_in], (v->sw - (k.right + 1) / 2) & ~3, k.noise, o + k.right);
    else if (v->scale == SCALE_1) e = conv32_tape(y, colours[now_in], (v->sw - k.right) & ~3, k.noise, o + k.right);
    else e = conv32_tape_any(y, colours[now_in], (v->sw - k.right) & ~3, k.noise, xmap, o + k.right);
    if (e < stop) clear(e, (int)(stop - e));
    if (k.drop_w) vhs_drop(&k, o);
}
static int HOT(row_at)(int at) {
    const view_t *v = &view;
    return v->sy + (v->scale == SCALE_2 ? at >> 1 : v->scale == SCALE_1 ? at : (int)((uint32_t)at * v->ystep >> 16));
}

/* the pixels of screen line L; NULL: black */
static const px_t *HOT(line_of)(uint32_t L) {
    static int built = -1;                  /* the picture row in *row */
    static const px_t *row, *below;
    const view_t *v = &view;
    if (menus) {
        const int y = (int)L - (v->out_h - 480) / 2;
        if (blank || (unsigned)y >= 480) return NULL;
        px_t *const line = next_slot(), *d = line + (v->out_w - 640) / 2;
        const uint32_t *s = (const uint32_t *)(vid_arena + y * 640);
        for (int i = 0; i < 160; i++, d += 4) {
            const uint32_t p = s[i];
            const px_t a = pal[p & 255], b = pal[p >> 8 & 255], c = pal[p >> 16 & 255], e = pal[p >> 24];
            d[0] = a, d[1] = b, d[2] = c, d[3] = e;
        }
        return line;
    }
    if (L == 0) built = -1;
    if (blank || !have_frame) return NULL;
    const int at = (int)L - v->y;
    const bool in = (unsigned)at < (unsigned)v->h;
    const int r = row_at(at);
    if (bar_on) {
        const int b = (int)L - (v->out_h - VID_BAR_H - 16);
        if ((unsigned)b < VID_BAR_H) {
            px_t *const line = next_slot(), *d = line + (v->out_w - 640) / 2;
            clear(line, (v->out_w - 640) / 2);
            clear(d + 640, (v->out_w - 640) / 2);
            const uint8_t *s = vid_bar[b];
            for (int i = 0; i < 320; i++, d += 2) d[0] = bar_pal[s[i] >> 4], d[1] = bar_pal[s[i] & 15];
            if (at >= 0) beam_row = in ? r + 1 : 1 << 16;
            built = -1;
            if (in) colours_for(r);                 /* for the line after the bar */
            return line;
        }
    }
    if (!in) {
        if (at >= v->h) beam_row = 1 << 16;
        else colours_for(v->sy);                    /* (made already, but for a new view) */
        return NULL;
    }
    const px_t *line;
    if (v->effect == VID_SCANLINES || v->effect == VID_GRILLE) {
        /* every line is made, each second one dark */
        px_t *const d = next_slot();
        row_to(r, d, L & 1);
        line = d;
        built = -1;
        beam_row = v->scale == SCALE_1 ? r + 1 : r;     /* (the next line may read it again) */
    } else if (v->effect == VID_VHS) {
        if (r != built) {
            px_t *const d = next_slot();
            row_vhs(r, at, d);
            row = below = d, built = r;
            beam_row = r + 1;
        }
        line = row;
    } else if (v->scale == SCALE_2 && smooth) {
        /* each line has one of two jobs, as neither time is there for both: an
         * even one makes the row after its own, an odd one the mean of the two */
        if (r != built) {                   /* the first */
            px_t *const d = next_slot();
            row_to(r, d, false);
            row = below = d, built = r;
            beam_row = r + 1;
        } else if (at & 1 && below != row) {
            px_t *const d = next_slot();
            conv32_mean(row, below, v->out_w, d);
            line = d;
            row = below, built = r + 1;
            goto made;
        } else if (r + 1 < v->sy + v->sh) {
            line = row;
            px_t *const d = next_slot();
            row_to(r + 1, d, false);
            below = d;
            beam_row = r + 2;
            if (at & 1) row = below, built = r + 1;
            goto made;
        }
        line = row;
    made:;
    } else {
        if (r != built) {
            px_t *const d = next_slot();
            row_to(r, d, false);
            row = below = d, built = r;
            beam_row = r + 1;               /* read, down to this one */
        }
        line = row;
    }
    /* the grille is on the lit lines: the dark ones have the time */
    const bool grille = v->effect == VID_GRILLE;
    if (v->scale != SCALE_2 && (!grille || L & 1)) colours_ahead((r >> 1) + 1, grille);
    if (text_on && L - 16 < 16) {
        if (v->scale == SCALE_2 && !v->effect) {
            /* on its own copy of the line: the row is averaged with the next one */
            px_t *const with = next_slot();
            for (int i = 0; i < v->out_w; i += 4) with[i] = line[i], with[i + 1] = line[i + 1], with[i + 2] = line[i + 2], with[i + 3] = line[i + 3];
            line = with;
        } else {
            /* (no time for a copy here) on the row, which is not used again then */
            built = -1;
            if (beam_row > r) beam_row = r;
        }
        text_line((L - 16) >> 1, (px_t *)line, v->out_w - 16, 2);
    }
    return line;
}
#elif VID_TV
static tv_line_t tv_l;
static uint8_t pal_white;
static int tape_sharp = 256;
static uint32_t dark_of = 256;
static uint32_t noise[2 * VHS_NOISE];
/* how long the lines take (the console's "lines") */
static volatile uint32_t line_most, line_most_at, line_sum, line_n;

static void HOT(text_over)(uint32_t row) {
    const uint8_t *b = text_bits[row];
    int x = TV_W - 32 - text_w * 3;
    for (int i = 0; i < text_w; i++)
        for (int k = 0; k < 3; k++, x++) {
            tv_l.y[x] = b[i >> 3] & (0x80 >> (i & 7)) ? pal_white : tv_black;
            tv_l.c[x >> 2] = 0;
        }
}

/* the line in tv_l; false: a black one */
static bool HOT(line_of)(uint32_t L) {
    const view_t *v = &view;
    if (blank) return false;
    if (menus) {
        const uint8_t *a = vid_arena + L * 640;
        tv_index(&tv_l, a, a + (TV_STEP - 1) * 640, ui_map, pal.y, pal.c);
        return true;
    }
    if (!have_frame) return false;
    const int at = (int)L - v->y;
    const bool in = (unsigned)at < (unsigned)v->h;
    int r = 0, r2 = 0;
    if (in) {
        r = v->sy + (int)((uint32_t)at * v->ystep >> 16);
        r2 = v->sy + (int)((uint32_t)(at + TV_STEP - 1) * v->ystep >> 16);
        if (r2 >= v->sy + v->sh) r2 = r;
    }
    const int b = (int)L - (v->out_h - VID_BAR_H - 16);
    if (bar_on && (unsigned)b < VID_BAR_H) {
        /* 4 bits a pixel: a byte each first */
        static uint8_t row[2][640];
        for (int k = 0; k < TV_STEP; k++) {
            const uint8_t *s = vid_bar[b + k];
            for (int i = 0; i < 320; i++) row[k][2 * i] = s[i] >> 4, row[k][2 * i + 1] = s[i] & 15;
        }
        tv_index(&tv_l, row[0], row[TV_STEP - 1], ui_map, bar_y, bar_c);
    } else if (in) {
        const int st = shown_stride, c = (r >> 1) * (st >> 1) + (v->sx >> 1);
        const uint8_t *const y = shown_f.y + r * st + v->sx;
        const bool tape = v->effect == VID_VHS;
        vhs_row_t k;
        if (tape) {
            vhs_row(at, v->w, v->h, &k);
            if (k.right > PAD) k.right = PAD;
        } else k.right = 0;
        tv_fill(&tv_l, 0, v->x);
        tv_film(&tv_l, v->x, v->w, y, r2 != r ? shown_f.y + r2 * st + v->sx : NULL, shown_f.cb + c, shown_f.cr + c, xmap - k.right, v->sw);
        if (tape) {
            tv_tape(&tv_l, v->x, v->w, k.noise, VHS_ROW_NOISE, tape_sharp);
            for (int i = 0; i < k.right; i++) ((volatile uint8_t *)tv_l.y)[v->x + i] = tv_black, tv_l.c[(v->x + i) >> 2] = 0;
            if (k.drop_w) tv_drop(&tv_l, v->x + k.drop_x, k.drop_w);
        } else if (v->effect) {
            /* the dark lines by twos of the 480: interlaced, one field would be
             * dark and flicker; cvbs has each two in one */
            if (L & 2) tv_dark(&tv_l, v->x, v->w, dark_of);
            else if (v->effect == VID_GRILLE) tv_grille(&tv_l, v->x, v->w);
        }
        tv_fill(&tv_l, v->x + v->w, TV_W - v->x - v->w);
    } else tv_fill(&tv_l, 0, TV_W);
    if (in) beam_row = r2 + 1;              /* read, down to this one */
    else if (at >= v->h) beam_row = 1 << 16;
    if (text_on && L - 16 < 32) text_over((L - 16) >> 2);
    return true;
}
bool HOT(vid_tv_line)(uint32_t L, bool neg, tv_out_t *out) {
    static uint32_t seed = 1;
    const uint32_t t0 = m33_hw->dwt_cyccnt;
    const bool some = line_of(L);
    seed = seed * 1664525u + 1013904223u;
    if (some) tv_modulate(&tv_l, neg, seed >> 3, out);
    const uint32_t dt = m33_hw->dwt_cyccnt - t0;
    if (dt > line_most) line_most = dt, line_most_at = L;
    line_sum += dt >> 4, line_n++;
    return some;
}
#else
static void HOT(bar_line)(uint32_t row, uint16_t *out, int w) {
    const uint8_t *s = vid_bar[row];
    uint32_t *d = (uint32_t *)(out + (w - 640) / 2);
    for (int i = 0; i < 320; i += 4, d += 4) {
        const uint32_t a = bar_pairs[s[i]], b = bar_pairs[s[i + 1]], c = bar_pairs[s[i + 2]], e = bar_pairs[s[i + 3]];
        d[0] = a, d[1] = b, d[2] = c, d[3] = e;
    }
}
/* the counter, its dots `z` pixels wide, right at `right` */
static void HOT(text_line)(uint32_t row, uint16_t *out, int right, int z) {
    uint16_t *d = out + right - text_w * z;
    const uint8_t *b = text_bits[row];
    for (int i = 0; i < text_w; i++) {
        const uint16_t c = b[i >> 3] & (0x80 >> (i & 7)) ? 0x7FFF : 0;
        for (int k = 0; k < z; k++) *d++ = c;
    }
}

/* the pixels of screen line L; *two: each is shown twice */
static const uint16_t *HOT(line_of)(uint32_t L, bool *two) {
    static uint32_t slot;
    static int built = -1;                  /* the picture row in slots[slot] */
    const view_t *v = &view;
    *two = false;
    if (menus) {
        uint32_t *d = (uint32_t *)slots[L & 3];
        const int out_w = v->out_w ? v->out_w : 640;
        const int y = (int)L - ((v->out_h ? v->out_h : 480) - 480) / 2;
        if (blank || (unsigned)y >= 480) return black_line;
        d += (out_w - 640) / 4;
        const uint32_t *s = (const uint32_t *)(vid_arena + y * 640);
        for (int i = 0; i < 160; i++, d += 2) {
            const uint32_t p = s[i];
            d[0] = pal[p & 255] | (uint32_t)pal[p >> 8 & 255] << 16;
            d[1] = pal[p >> 16 & 255] | (uint32_t)pal[p >> 24] << 16;
        }
        return slots[L & 3];
    }
    if (L == 0) built = -1;
    if (blank || !have_frame) return black_line;
    if (bar_on) {
        const int b = (int)L - (v->out_h - VID_BAR_H - 16);
        if ((unsigned)b < VID_BAR_H) {
            slot = (slot + 1) & 3;
            built = -1;
            for (int i = 0; i < (v->out_w - 640) / 4; i++) ((volatile uint32_t *)slots[slot])[i] = 0;
            for (int i = (v->out_w + 640) / 4; i < v->out_w / 2; i++) ((volatile uint32_t *)slots[slot])[i] = 0;
            bar_line((uint32_t)b, slots[slot], v->out_w);
            const int r = v->scale == SCALE_ANY ? (int)((uint32_t)((int)L - v->y) * v->ystep >> 16) : v->scale == SCALE_2 ? ((int)L - v->y) >> 1 : (int)L - v->y;
            if (r >= 0) beam_row = v->sy + r + 1;
            return slots[slot];
        }
    }
    const int at = (int)L - v->y;
    if ((unsigned)at >= (unsigned)v->h) {
        if (at >= v->h) beam_row = 1 << 16;
        return black_line;
    }
    const int r = v->sy + (v->scale == SCALE_2 ? at >> 1 : v->scale == SCALE_1 ? at : (int)((uint32_t)at * v->ystep >> 16));
    *two = v->scale == SCALE_2;
    if (r == built) return slots[slot];
    built = r;
    slot = (slot + 1) & 3;
    const int st = shown_stride, sx = v->sx;
    const uint8_t *y = shown_f.y + r * st + sx;
    const int c = (r >> 1) * (st >> 1) + (sx >> 1);
    if (v->scale == SCALE_ANY) {
        conv_row(y, shown_f.cb + c, shown_f.cr + c, v->sw, (uint32_t)r, rowbuf);
        uint32_t *d = (uint32_t *)(slots[slot] + v->x);
        const uint16_t *m = xmap;
        for (int i = 0; i < v->w; i += 4, m += 4, d += 2) {
            d[0] = rowbuf[m[0]] | (uint32_t)rowbuf[m[1]] << 16;
            d[1] = rowbuf[m[2]] | (uint32_t)rowbuf[m[3]] << 16;
        }
    } else conv_row(y, shown_f.cb + c, shown_f.cr + c, v->sw, (uint32_t)r, slots[slot] + v->x);
    beam_row = r + 1;                       /* read, down to this one */
    if (text_on) {
        const uint32_t t = (L - 16) >> 1;
        if (t < 8) text_line(t, slots[slot], v->scale == SCALE_2 ? v->out_w / 2 - 8 : v->out_w - 16, v->scale == SCALE_2 ? 1 : 2);
    }
    return slots[slot];
}

#endif

#if VID_HSTX
/* how long the lines take (the console's "lines") */
static volatile uint32_t line_most, line_most_at, line_sum, line_n;
static void HOT(on_line)(uint32_t L, psxv_line_t *ln) {
    const uint32_t t0 = m33_hw->dwt_cyccnt;
    const px_t *const px = line_of(L);
    if (px) ln->pixels = (const uint16_t *)px;      /* (it comes with a black line) */
    const uint32_t dt = m33_hw->dwt_cyccnt - t0;
    if (dt > line_most) line_most = dt, line_most_at = L;
    line_sum += dt >> 4, line_n++;
    ln->mode = PSXV_LINE_NATIVE;            /* (32-bit pixels: CMakeLists.txt, video_hstx32) */
}
#elif !VID_TV
#define BITS 4
static void HOT(on_line)(uint32_t row, uint32_t sub, frank_line_t *ln) {
    (void)sub;
    bool two;
    ln->px = line_of(row, &two);
    ln->pal = ln->pal_odd = NULL;
    ln->fmt = FRANK_PX_RGB444;
    ln->xscale = two ? 2 : 1;
    ln->w = (uint16_t)(two ? view.out_w / 2 : view.out_w);
    ln->flags = ln->pal_n = ln->mask = 0;
}
#endif

#if VID_TV
void vid_palette(const uint32_t *rgb) {
    while (pal_new) tight_loop_contents();
    for (int i = 0; i < 256; i++) tv_colour(rgb[i], &pal_next.y[i], &pal_next.c[i]);
    pal_new = true;
}
void vid_bar_palette(const uint32_t rgb[16]) {
    for (int i = 0; i < 16; i++) tv_colour(rgb[i], &bar_y[i], &bar_c[i]);
}
#else
static px_t pack(uint32_t c) {
#if VID_HSTX
    return PX32(c >> 16 & 255, c >> 8 & 255, c & 255);
#else
    return (uint16_t)((c >> 12 & 0xF00) | (c >> 8 & 0xF0) | (c >> 4 & 15));
#endif
}
void vid_palette(const uint32_t *rgb) {
    while (pal_new) tight_loop_contents();
    for (int i = 0; i < 256; i++) pal_next[i] = pack(rgb[i]);
    pal_new = true;
}
void vid_bar_palette(const uint32_t rgb[16]) {
#if VID_HSTX
    for (int i = 0; i < 16; i++) bar_pal[i] = pack(rgb[i]);
#else
    for (int i = 0; i < 256; i++) bar_pairs[i] = pack(rgb[i >> 4]) | (uint32_t)pack(rgb[i & 15]) << 16;
#endif
}
#endif
void vid_bar_show(bool on) { bar_on = on; }
static vid_look_t look;
void vid_look(const vid_look_t *l) { look = *l; }
void vid_colours(int brightness, int contrast, int colour) {
#if VID_HSTX
    const bool crt = look.effect == VID_SCANLINES || look.effect == VID_GRILLE, tape = look.effect == VID_VHS;
    /* scanlines: the lit ones a little brighter, so that the picture is about
     * as bright; a tape: its colours a little weaker */
    conv32_init(brightness, contrast, tape ? colour - colour * look.vhs.fade / 14 : colour, crt ? 256 + look.scanlines * 5 : 256,
                tape ? vhs_lift(&look.vhs) : 0, 256 - look.scanlines * 18);
    if (tape) {
        tape_sharp = vhs_sharp(&look.vhs);
        vhs_init(noise, &look.vhs);
    }
#elif VID_TV
    const bool crt = look.effect == VID_SCANLINES || look.effect == VID_GRILLE, tape = look.effect == VID_VHS;
    tv_colours(brightness, contrast, tape ? colour - colour * look.vhs.fade / 14 : colour, crt ? 256 + look.scanlines * 5 : 256,
               tape ? vhs_lift(&look.vhs) : 0);
    dark_of = 256 - (uint32_t)look.scanlines * 18;
    if (tape) {
        tape_sharp = vhs_sharp(&look.vhs);
        vhs_init(noise, &look.vhs);
    }
#else
    conv_init(BITS, brightness, contrast, colour);
#endif
}
void vid_smooth(bool on) { smooth = on; }

void vid_text(const char *s) {
    if (!s) {
        text_on = false;
        return;
    }
    uint8_t b[8][12] = {{0}};
    int n = 0;
    for (; s[n] && n < 16; n++) {
        const uint8_t *g = font6x8[s[n] >= 32 && s[n] < 127 ? s[n] - 32 : 0];
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 6; x++)
                if (g[y] & (0x80 >> x)) b[y][(n * 6 + x) >> 3] |= (uint8_t)(0x80 >> ((n * 6 + x) & 7));
    }
    memcpy(text_bits, b, sizeof b);
    text_w = n * 6;
    text_on = true;
}

/* ---- the screen's mode and the picture on it ---- */

#if VID_TV
static void take_view(const view_t *v) {
    while (view_new) tight_loop_contents();
    view_next = *v;
    __dmb();
    view_new = true;
    const uint32_t n = vid_vsyncs;
    while (view_new && vid_vsyncs - n < 4) tight_loop_contents();
}
#else
static int mode_now = FRANK_MODE_640x480_60;
static frank_timing_t timing_now;
static bool select_mode(int m) {
#if VID_HSTX
    /* not frank_video_select_mode(): that puts the SDK's own line builder
     * (12-bit colour) in place of on_line for good */
    frank_timing_t t;
    if (!frank_video_timing(m, FRANK_VB_HSTX, clock_get_hz(clk_sys) / 1000000, &t) || !psxv_set_timing(&t)) return false;
    timing_now = t;
    return true;
#else
    if (!frank_video_select_mode(m)) return false;
    timing_now = *frank_video_cur_timing();
    return true;
#endif
}
static void set_mode(int m) {
    if (m == mode_now) return;
    if (!select_mode(m)) {
        printf("video: no %s here\n", frank_mode_name(m));
        return;
    }
    mode_now = m;
}
static void take_view(const view_t *v) {
    while (view_new) tight_loop_contents();
    view_next = *v;
#if !VID_HSTX
    frank_window_t w = {.w = (int16_t)v->out_w, .h = (int16_t)v->out_h, .yscale = 1};
    frank_video_set_window(&w);
#endif
    __dmb();
    view_new = true;
    const uint32_t n = vid_vsyncs;
    while (view_new && vid_vsyncs - n < 4) tight_loop_contents();
}
#endif

static char view_words[48];
const char *vid_view_text(void) { return view_words; }

void vid_view(const vid_view_t *in) {
    view_t v = {0};
    const int w = in->w & ~1, h = in->h & ~1;
#if VID_TV
    /* one mode, of 480 lines; its samples are narrower than they are high */
    const int screen_sar = 640 * 1000 / TV_W;
    frame_stride = (in->w + 15) & ~15;
    v.out_w = TV_W, v.out_h = 480;
#else
    int m = FRANK_MODE_640x480_60;
    int screen_sar = 1000;                              /* a screen pixel's width / height */
    if (in->auto_mode && w > 340 && w <= 360) {         /* Video CD and DVD sizes: twice, exactly */
        if (h == 288) m = FRANK_MODE_720x576_50, screen_sar = 1067;
        if (h == 240) m = FRANK_MODE_720x480_60, screen_sar = 889;
    }
    frame_stride = (in->w + 15) & ~15;
    set_mode(m);
    if (mode_now != m) screen_sar = 1000;
    if (!timing_now.v_active) timing_now = *frank_video_cur_timing();
    const frank_timing_t *t = &timing_now;
    v.out_w = t->h_active, v.out_h = t->v_active;
    refresh_us = 1000000000u / frank_timing_refresh_mhz(t);
#endif
    /* the picture's shape in screen pixels, as wide as the screen */
    const int sar = in->sar_1000 * 1000 / screen_sar;
    int64_t dw = v.out_w, dh = dw * h * 1000 / ((int64_t)w * sar);
    if (in->size == VID_FILL ? dh < v.out_h : dh > v.out_h) dh = v.out_h, dw = dh * w * sar / (h * 1000);
#define NEAR(a, b) ((a) * 100 >= (b) * 95 && (a) * 100 <= (b) * 105)
    int z = 0;
#if !VID_TV                                             /* (samples are no pixels) */
    if (in->size == VID_EXACT) z = w * 2 <= v.out_w && h * 2 <= v.out_h ? 2 : w <= v.out_w + 8 && h <= v.out_h ? 1 : 0;
    else if (NEAR(dw, w * 2) && NEAR(dh, h * 2)) z = 2;
    else if (NEAR(dw, w) && NEAR(dh, h)) z = 1;
#endif
    if (z) {                                            /* pixel for pixel, or each 2 x 2 */
        v.scale = z == 2 ? SCALE_2 : SCALE_1;
        const int cw = v.out_w / z, ch = v.out_h / z;   /* the screen in picture pixels */
        v.sw = w < cw ? w : cw, v.sh = h < ch ? h : ch;
        v.x = ((cw - v.sw) / 2) & ~1;                   /* in the slot's pixels */
#if VID_HSTX
        v.x *= z;                                       /* (the screen's) */
#endif
        v.h = v.sh * z;
        v.w = v.sw * z;
    } else {
        v.scale = SCALE_ANY;
        v.sw = w, v.sh = h;
        if (dw > v.out_w) v.sw = (int)((int64_t)w * v.out_w / dw) & ~3, dw = v.out_w;
        if (dh > v.out_h) v.sh = (int)((int64_t)h * v.out_h / dh) & ~1, dh = v.out_h;
        v.w = (int)dw & ~3, v.h = (int)dh & ~1;
        v.x = ((v.out_w - v.w) / 2) & (VID_TV ? ~3 : ~1);
        v.ystep = (uint32_t)(((uint64_t)v.sh << 16) / (uint32_t)v.h);
#if VID_HSTX
        v.steps = conv32_steps(xmap_next, v.sw, v.w);
        if (!v.steps)
#endif
        for (int i = 0; i < MAX_W; i++) xmap_next[i] = (uint16_t)(i < v.w ? (i * 2 + 1) * v.sw / (v.w * 2) : 0);
    }
    v.sx = ((w - v.sw) / 2) & ~1, v.sy = ((h - v.sh) / 2) & ~1;
    v.y = (v.out_h - v.h) / 2;
#if VID_TV
    v.y &= ~1;                                          /* (cvbs shows them two in one) */
#endif
    v.effect = look.effect;
    take_view(&v);
    snprintf(view_words, sizeof view_words, "%d\xC3\x97%d on %d\xC3\x97%d", VID_TV ? v.w * 640 / v.out_w : v.w, v.h, VID_TV ? 640 : v.out_w, v.out_h);
}

void vid_menus(bool on) {
    if (on) {
        blank = true;
        vid_wait_vsync();
#if !VID_TV
        set_mode(FRANK_MODE_640x480_60);
#endif
        const view_t v = {.out_w = 640, .out_h = 480};
        menus = true;
        take_view(&v);
        blank = false;
    } else {
        blank = true;
        vid_wait_vsync();
        menus = false;
        have_frame = false;
        vid_wait_vsync();
    }
}
void vid_black(bool on) { blank = on; }

void vid_wait_vsync(void) {
    const uint32_t v = vid_vsyncs;
    const uint64_t t0 = time_us_64();
    while (vid_vsyncs == v && time_us_64() - t0 < 60000) tight_loop_contents();
}

/* ---- the start ---- */

#if FRANK_VIDEO_HDMI_LUT
/* the LUT's lines are built by the CPU, ahead of the beam: from a timer's
 * interrupt, as core 1's own work has steps longer than a line */
static uint pump_alarm;
static void HOT(pump_irq)(void) {
    timer_hw->intr = 1u << pump_alarm;
    while (frank_video_pump()) {}
    timer_hw->alarm[pump_alarm] = timer_hw->timerawl + 12;
}
static void pump_start(void) {
    pump_alarm = (uint)hardware_alarm_claim_unused(true);
    const uint irq = TIMER_ALARM_IRQ_NUM(timer_hw, pump_alarm);
    irq_set_exclusive_handler(irq, pump_irq);
    irq_set_priority(irq, PICO_LOWEST_IRQ_PRIORITY);
    hw_set_bits(&timer_hw->inte, 1u << pump_alarm);
    irq_set_enabled(irq, true);
    timer_hw->alarm[pump_alarm] = timer_hw->timerawl + 12;
}
#endif

#if VID_TV
static void cmd_lines(const char *a) {
    (void)a;
    const uint32_t mhz = clock_get_hz(clk_sys) / 1000000, n = line_n;
    printf("lines: %lu.%lu us at most (line %lu), %lu.%lu on average; %s\n",
           (unsigned long)(line_most / mhz), (unsigned long)(line_most * 10 / mhz % 10), (unsigned long)line_most_at,
           (unsigned long)(n ? line_sum / n * 16 / mhz : 0), (unsigned long)(n ? line_sum / n * 160 / mhz % 10 : 0), view_words);
    line_most = line_sum = line_n = 0;
}
#endif
#if VID_HSTX
/* "lines": how long the picture's lines took since the last look, and the
 * part of core 1 the whole output takes */
static void cmd_lines(const char *a) {
    (void)a;
    extern volatile uint32_t psxv_irq_us, psxv_late, psxv_resyncs;
    static uint32_t was_us, was_t, was_late;
    const uint32_t now = time_us_32(), us = psxv_irq_us, late = psxv_late, mhz = clock_get_hz(clk_sys) / 1000000, n = line_n;
    printf("lines: %lu.%lu us at most (line %lu), %lu.%lu on average; the output takes %lu%% of core 1; %lu late, %lu resyncs in all; effect %d, %s\n",
           (unsigned long)(line_most / mhz), (unsigned long)(line_most * 10 / mhz % 10), (unsigned long)line_most_at,
           (unsigned long)(n ? line_sum / n * 16 / mhz : 0), (unsigned long)(n ? line_sum / n * 160 / mhz % 10 : 0),
           (unsigned long)((uint64_t)(us - was_us) * 100 / (now - was_t)), (unsigned long)(late - was_late),
           (unsigned long)psxv_resyncs, view.effect, view_words);
    was_us = us, was_t = now, was_late = late;
    line_most = line_sum = line_n = 0;
}
#endif

static void HOT(core1_main)(void) {
#if VID_HSTX || VID_TV
    m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
    m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
#endif
    frank_video_start();
#if VID_HSTX || VID_TV
    /* a line has its time, the decoder on the other core has not: this core
     * first where both want the same bank */
    hw_set_bits(&bus_ctrl_hw->priority, BUSCTRL_BUS_PRIORITY_PROC1_BITS);
#endif
#if FRANK_VIDEO_HDMI_LUT
    pump_start();
#endif
    for (;;) {
        void (*const f)(void) = vid_idle;
        if (f) f();
        else __wfe();
    }
}

void vid_init(void) {
#if VID_TV
    tv_init(clock_get_hz(clk_sys));
    uint32_t c;
    tv_colour(0xFFFFFF, &pal_white, &c);
    for (int i = 0; i < 256; i++) tv_colour(0, &pal.y[i], &pal.c[i]);
    for (int i = 0; i < TV_W; i++) ui_map[i] = (uint16_t)((i * 2 + 1) * 640 / (TV_W * 2));
#endif
    vid_colours(0, 10, 10);
    frank_video_init();
    frank_video_set_vsync_callback(on_vsync);
#if VID_HSTX
    psxv_set_line_callback(on_line);        /* its own lines: 24-bit colour (the SDK's line builder has 12) */
#elif !VID_TV
    if (!frank_video_set_line_callback(on_line)) printf("video: %s takes no lines\n", frank_video_backend());
#endif
    view = (view_t){.out_w = 640, .out_h = 480};
    menus = true;
#if VID_HSTX || VID_TV
    frank_console_add("lines", cmd_lines, "how long the picture's lines take to make");
#endif
    frank_launch_core1(core1_main);
    vid_wait_vsync();
}
