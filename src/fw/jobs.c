/*
 * frank-video — the work shared by the cores (see jobs.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "jobs.h"

#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico/stdlib.h"
#include "vid.h"

#define HOT(f) __not_in_flash_func(f)

typedef struct {
    job_kind_t kind;
    const mpv_pic_t *pic;
    mpv_frame_t from, to;
    int mb_w;
    uint32_t gate, seq;
    int enough;
    volatile int n, next, done;
} job_t;
static job_t jobs[2];                   /* JOB_OUT, JOB_REF */
static spin_lock_t *lock;
volatile uint32_t job_busy_us[2], job_bad;

typedef uint32_t __attribute__((may_alias)) u32a;
static void HOT(copy)(uint8_t *d, const uint8_t *s, int n) {
    for (; n >= 16; n -= 16, d += 16, s += 16) {
        const uint32_t a = ((const u32a *)s)[0], b = ((const u32a *)s)[1], c = ((const u32a *)s)[2], e = ((const u32a *)s)[3];
        ((u32a *)d)[0] = a, ((u32a *)d)[1] = b, ((u32a *)d)[2] = c, ((u32a *)d)[3] = e;
    }
    for (; n > 0; n -= 4, d += 4, s += 4) *(u32a *)d = *(const u32a *)s;
}
/* each 2 x 2 of the picture into one: w source pixels, `rows` source rows */
static void HOT(halve)(uint8_t *d, int ds, const uint8_t *s, int ss, int w, int rows) {
    for (int y = 0; y < rows; y += 2, d += ds, s += 2 * ss) {
        const uint8_t *a = s, *b = s + ss;
        for (int x = 0; x < w; x += 8, a += 8, b += 8) {
            const uint32_t m = 0x00FF00FF;
            uint32_t p = *(const u32a *)a, q = *(const u32a *)b;
            uint32_t v = (p & m) + (p >> 8 & m) + (q & m) + (q >> 8 & m) + 0x00020002;
            uint32_t lo = (v >> 2 & 0xFF) | (v >> 10 & 0xFF00);
            p = *(const u32a *)(a + 4), q = *(const u32a *)(b + 4);
            v = (p & m) + (p >> 8 & m) + (q & m) + (q >> 8 & m) + 0x00020002;
            *(u32a *)(d + x / 2) = lo | (v >> 2 & 0xFF) << 16 | (v >> 18 & 0xFF) << 24;
        }
    }
}

/* the last picture row piece i writes. A slice may go on over several rows of
 * macroblocks: down to where the next one starts. */
static int HOT(last_row)(const job_t *j, int i) {
    if (j->kind == JOB_COPY) return i * 16 + 15;
    if (j->kind == JOB_HALVE) return i * 8 + 7;
    const int rows = i + 1 < j->n ? mpv_slice_row(j->pic, i + 1) + 1 : j->pic->seq->mb_h;
    return rows * 16 - 1;
}

static bool HOT(help)(job_t *j) {
    if (j->next >= j->n) return false;
    const uint32_t s = spin_lock_blocking(lock);
    const int i = j->next;                 /* (it all may have changed since the look above) */
    const bool mine = i < j->n && (!j->gate || vid_row_free(j->gate, last_row(j, i)));
    if (mine) j->next = i + 1;
    spin_unlock(lock, s);
    if (!mine) return false;
    const uint32_t t0 = timer_hw->timerawl;
    if (j->kind == JOB_DECODE) {
        if (!mpv_slice(j->pic, i)) job_bad++;
    } else {
        const int w = j->mb_w * 16;
        if (j->kind == JOB_COPY) {
            const int o = i * 16 * w, c = i * 8 * (w / 2);
            copy(j->to.y + o, j->from.y + o, 16 * w);
            copy(j->to.cb + c, j->from.cb + c, 8 * (w / 2));
            copy(j->to.cr + c, j->from.cr + c, 8 * (w / 2));
        } else {
            /* the halved picture's stride is a multiple of 16 */
            const int ds = (w / 2 + 15) & ~15;
            halve(j->to.y + i * 8 * ds, ds, j->from.y + i * 16 * w, w, w, 16);
            halve(j->to.cb + i * 4 * (ds / 2), ds / 2, j->from.cb + i * 8 * (w / 2), w / 2, w / 2, 8);
            halve(j->to.cr + i * 4 * (ds / 2), ds / 2, j->from.cr + i * 8 * (w / 2), w / 2, w / 2, 8);
        }
    }
    const uint32_t s2 = spin_lock_blocking(lock);
    __dmb();
    if (++j->done == j->enough && j->seq) vid_ready(j->seq);
    spin_unlock(lock, s2);
    job_busy_us[get_core_num()] += timer_hw->timerawl - t0;
    return true;
}

/* what goes to the screen first: it has a time */
bool HOT(job_help)(void) { return help(&jobs[JOB_OUT]) || help(&jobs[JOB_REF]); }

bool HOT(job_idle)(int lane) { return jobs[lane].done >= jobs[lane].n; }
bool HOT(job_done)(void) { return job_idle(JOB_OUT) && job_idle(JOB_REF); }
bool job_waits(void) {
    const job_t *j = &jobs[JOB_OUT];
    return j->next < j->n && j->gate && !vid_row_free(j->gate, last_row(j, j->next));
}

/* set up under the lock: core 1 is looking all the time */
static void start(job_t *j, job_kind_t kind, int n, uint32_t gate, uint32_t seq) {
    j->kind = kind, j->gate = gate, j->seq = seq;
    j->enough = gate ? n / 2 + 1 : n;
    j->next = j->done = 0;
    j->n = n;
}
void job_decode(int lane, const mpv_pic_t *pic, uint32_t gate, uint32_t seq) {
    job_t *j = &jobs[lane];
    const uint32_t s = spin_lock_blocking(lock);
    j->pic = pic;
    start(j, JOB_DECODE, pic->slices, gate, seq);
    spin_unlock(lock, s);
    if (!pic->slices && seq) vid_ready(seq);
}
void job_copy(job_kind_t kind, const mpv_frame_t *from, const mpv_frame_t *to, int mb_w, int mb_h, uint32_t gate, uint32_t seq) {
    job_t *j = &jobs[JOB_OUT];
    const uint32_t s = spin_lock_blocking(lock);
    j->from = *from, j->to = *to, j->mb_w = mb_w;
    start(j, kind, mb_h, gate, seq);
    spin_unlock(lock, s);
}
void job_drop(void) {
    const uint32_t s = spin_lock_blocking(lock);
    for (int i = 0; i < 2; i++) jobs[i].n = jobs[i].next;
    spin_unlock(lock, s);
    while (!job_done()) tight_loop_contents();
}

static void HOT(core1_idle)(void) {
    if (!job_help()) busy_wait_at_least_cycles(200);
}
void jobs_init(void) {
    lock = spin_lock_init((uint)spin_lock_claim_unused(true));
    vid_idle = core1_idle;
}
