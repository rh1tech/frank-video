/*
 * frank-video — the player (see player.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "ff.h"
#include "frank/platform.h"
#include "hardware/xip_cache.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "jobs.h"
#include "mpa.h"
#include "mpv.h"
#include "pico/stdlib.h"
#include "ps.h"
#include "sound.h"
#include "vid.h"

#define CHUNK 16384u
#define IN_SIZE (CHUNK * 6)
#define V_SIZE (1536u * 1024u)
#define A_SIZE (256u * 1024u)
#define V_AHEAD (768u * 1024u)
#define PSRAM_BSS __attribute__((aligned(16), section(".psram_bss.player")))
#define US(pts) ((pts) * 100 / 9)

/* a stream's bytes in one piece; positions count from the last reset */
typedef struct {
    uint8_t *mem;
    uint32_t size, base, r, w;          /* base: the position of mem[0]; r <= w: positions */
    struct { uint32_t at; int64_t us; } mark[64];
    uint32_t mark_r, mark_w;
} es_t;
static uint8_t v_mem[V_SIZE + MPV_SLACK] PSRAM_BSS, a_mem[A_SIZE + 2048] PSRAM_BSS, in_mem[IN_SIZE] PSRAM_BSS;
#define PIC_SIZE (256 * 1024)
static uint8_t pic_mem[2][PIC_SIZE + MPV_SLACK] PSRAM_BSS;
static uint8_t ref_mem[3][MPV_FRAME_SIZE(45, 36)] PSRAM_BSS, b_mem[MPV_FRAME_SIZE(45, 36)] PSRAM_BSS;
static es_t ves = {.mem = v_mem, .size = V_SIZE}, aes = {.mem = a_mem, .size = A_SIZE};
#define AT(e, pos) ((e)->mem + ((pos) - (e)->base))

static void es_reset(es_t *e) { e->base = e->r = e->w = e->mark_r = e->mark_w = 0; }
static uint32_t es_room(const es_t *e) { return e->size - (e->w - e->r); }
static void es_put(es_t *e, const uint8_t *p, size_t n, int64_t pts) {
    if (e->w - e->base + n > e->size) {
        memmove(e->mem, AT(e, e->r), e->w - e->r);
        e->base = e->r;
        if (e->w - e->base + n > e->size) return;       /* (the reader leaves room) */
    }
    if (pts != PS_NO_PTS && e->mark_w - e->mark_r < 64) {
        e->mark[e->mark_w % 64].at = e->w;
        e->mark[e->mark_w % 64].us = US(pts);
        e->mark_w++;
    }
    memcpy(AT(e, e->w), p, n);
    e->w += (uint32_t)n;
}
/* the time of what starts at pos, or PS_NO_PTS */
static int64_t es_time(es_t *e, uint32_t pos) {
    int64_t t = PS_NO_PTS;
    for (; e->mark_r != e->mark_w && e->mark[e->mark_r % 64].at <= pos; e->mark_r++) t = e->mark[e->mark_r % 64].us;
    return t;
}
static void on_video(void *u, const uint8_t *p, size_t n, int64_t pts) { (void)u, es_put(&ves, p, n, pts); }
static void on_audio(void *u, const uint8_t *p, size_t n, int64_t pts) { (void)u, es_put(&aes, p, n, pts); }

/* ---- the file ---- */

static FIL file;
static bool file_open, file_end;
static ps_t demux;
static uint32_t in_have;
static uint32_t file_us, file_bytes;    /* the stats */

static bool read_more(void) {
    UINT got = 0;
    const uint32_t t0 = time_us_32();
    if (f_read(&file, in_mem + in_have, CHUNK, &got) != FR_OK) got = 0;
    file_us += time_us_32() - t0, file_bytes += got;
    in_have += got;
    if (got < CHUNK) file_end = true;
    const uint32_t used = (uint32_t)ps_feed(&demux, in_mem, in_have, file_end);
    in_have -= used;
    if (in_have && used) memmove(in_mem, in_mem + used, in_have);
    if (in_have > IN_SIZE - CHUNK) in_have = 0;         /* a packet that never ends: garbage */
    return got > 0;
}
static void restart_at(uint32_t pos) {
    f_lseek(&file, pos & ~511u);
    file_end = false;
    in_have = 0;
    es_reset(&ves), es_reset(&aes);
}

/* ---- pictures out of the stream ---- */

static mpv_seq_t seq;
static struct {
    uint32_t scan;                      /* looked at up to here */
    uint32_t start;                     /* the piece being gathered */
    int kind;                           /* its start code, -1: none */
    bool new_group;
} find;
static void find_reset(void) { find.scan = find.start = 0, find.kind = -1, find.new_group = false; }

static uint32_t next_code(uint32_t pos) {
    const uint8_t *const b = AT(&ves, 0), *p = b + pos, *const e = b + ves.w;
    while (p + 3 < e) {
        const uint8_t c = p[2];
        if (c > 1) p += 3;
        else if (c == 1 && !p[0] && !p[1]) return (uint32_t)(p - b);
        else p++;
    }
    return UINT32_MAX;
}

/* The next whole picture: its bytes at *at, *n. false: more of the file first.
 * Sequence headers on the way are taken. */
static bool find_picture(uint32_t *at, uint32_t *n) {
    for (;;) {
        const uint32_t c = next_code(find.scan);
        int code = -1;
        uint32_t end = ves.w;
        if (c != UINT32_MAX) code = *AT(&ves, c + 3), end = c;
        else if (!file_end) {
            if (ves.w - find.scan > 3) find.scan = ves.w - 3;
            return false;
        } else if (find.kind < 0) return false;
        const bool border = code < 0 || code == 0 || code >= 0xB3;
        if (find.kind == 0 && border && code != 0xB5) {
            *at = find.start, *n = end - find.start;
            find.kind = -1;                              /* (the code itself is looked at again) */
            find.scan = end;
            return true;
        }
        if (find.kind == 0xB3 && (border || code == 0xB2)) {
            mpv_sequence(&seq, AT(&ves, find.start), end - find.start);
            find.kind = -1;
        }
        if (code < 0) return false;
        if (code == 0 || code == 0xB3) {
            find.kind = code, find.start = c;
            if (code == 0) ves.r = c;                    /* what is before it can go */
        }
        if (code == 0xB8) find.new_group = true;
        find.scan = c + 4;
    }
}

/* ---- playing ---- */

static movie_t mv;
static pl_state_t state;
static bool paused;
bool player_flat_out;
static mpv_pic_t pic, made[2];          /* the one read last; what the two jobs work from */
static uint32_t frame_us;

/* the frames. Small pictures: all three in SRAM. Others: the references in
 * PSRAM and `slots` places to show from in SRAM; `half`: shown at half size. */
static struct {
    bool direct, half;
    int slots;
    mpv_frame_t f[3];                   /* direct: the pictures; else the places */
    uint32_t seq[3];                    /* the last frame number each was queued as */
    int show_mb_w, show_mb_h;
    mpv_frame_t ref[3], b;
} fr;

static struct {
    int refs;                           /* how many there are: 0, 1, 2 */
    int older, newer;                   /* of fr.f (direct) or fr.ref */
    bool waiting;                       /* the newer one is not queued yet */
    int64_t waiting_due;
    int64_t group_us, last_us;          /* temporal reference 0's time; the latest picture's */
    bool timed;
    enum { V_NEXT, V_OUT, V_PLACE, V_SHOW_B } step;
    bool making;                        /* the newer one is still being made (JOB_REF) */
    int out_a, out_b;                   /* what JOB_OUT reads of them, -1: none */
    bool have;                          /* pic is to be decoded */
    int to;
    int64_t due;
    uint32_t pic_at;
    bool all_queued;
    uint32_t last_seq;
} v;
static int64_t start_us;                /* the first picture's time after a seek */
static bool start_known;

static mpa_t mpa;                       /* in SRAM: four times as fast */
static struct {
    bool aligned, over;
    int64_t base_us;                    /* the time of the ring's first frame */
} a;

static struct {
    uint32_t pics, skipped, audio_us, audio_n;
    uint32_t t_rate, shown_at, dropped_at;
    int shown_10;
    uint32_t lost, seq_at;
} st;

/* A picture into PSRAM: written by the uncached address, four times as fast as
 * through the cache (which reads each line before it is written). What the
 * cache still holds of the picture before there is stale then: thrown away
 * once the picture is made, before anything reads it. */
#define UNCACHED(p) ((uint8_t *)((uintptr_t)(p) + (XIP_NOCACHE_NOALLOC_BASE - XIP_BASE)))
static const uint8_t *in_psram;
static void aim_at(const mpv_frame_t *f, bool psram) {
    pic.to = *f;
    pic.apart = psram;
    in_psram = psram ? f->y : NULL;
    if (psram) pic.to.y = UNCACHED(f->y), pic.to.cb = UNCACHED(f->cb), pic.to.cr = UNCACHED(f->cr);
}
static void settle(void) {
    if (in_psram) xip_cache_invalidate_range((uintptr_t)in_psram - XIP_BASE, (uint32_t)MPV_FRAME_SIZE(seq.mb_w, seq.mb_h));
    in_psram = NULL;
}

bool player_halves(int w, int h) {
#if FRANK_VIDEO_HDMI_LUT
    if (w > 384) return true;           /* no time for more in each line there */
#endif
    return MPV_FRAME_SIZE((w + 15) / 16, (h + 15) / 16) > VID_ARENA;
}

static void frames_set(void) {
    const uint32_t size = (uint32_t)MPV_FRAME_SIZE(seq.mb_w, seq.mb_h);
    memset(&fr, 0, sizeof fr);
    fr.direct = size * 3 <= VID_ARENA;
    fr.half = player_halves(seq.width, seq.height);
    fr.show_mb_w = fr.half ? (seq.mb_w + 1) / 2 : seq.mb_w, fr.show_mb_h = fr.half ? (seq.mb_h + 1) / 2 : seq.mb_h;
    const uint32_t shown = (uint32_t)MPV_FRAME_SIZE(fr.show_mb_w, fr.show_mb_h);
    fr.slots = (int)(VID_ARENA / shown);
    if (fr.slots > 3) fr.slots = 3;
    for (int i = 0; i < fr.slots; i++) mpv_frame_at(&fr.f[i], vid_arena + (uint32_t)i * shown, fr.show_mb_w, fr.show_mb_h);
    for (int i = 0; i < 3; i++) mpv_frame_at(&fr.ref[i], ref_mem[i], seq.mb_w, seq.mb_h);
    mpv_frame_at(&fr.b, b_mem, seq.mb_w, seq.mb_h);
    xip_cache_clean_all();              /* nothing old may be written back over them */
}

void player_view(void) {
    if (!seq.ready) return;
    const vid_view_t w = {.w = fr.half ? seq.width / 2 : seq.width, .h = fr.half ? seq.height / 2 : seq.height,
                          .sar_1000 = mv.sar_1000, .size = cfg.size, .auto_mode = cfg.auto_mode};
    vid_look(&cfg.look);
    vid_colours(cfg.brightness - 10, cfg.contrast, cfg.colour);
    vid_smooth(cfg.smooth);
    vid_view(&w);
}

static int sar_of(const mpv_seq_t *s) {
    /* the header's pixel height / width, MPEG-1's table */
    static const uint16_t par[16] = {0, 10000, 6735, 7031, 7615, 8055, 8437, 8935, 9157, 9815, 10255, 10695, 10950, 11575, 12015, 0};
    const int p = par[s->aspect & 15];
    return p ? 10000000 / p : 1000;
}

/* reset all but the file */
static void rewind_state(void) {
    job_drop();
    settle();
    vid_flush();
    snd_pause(true);
    snd_flush();
    find_reset();
    memset(&v, 0, sizeof v);
    a.aligned = a.over = false;
    start_known = false;
    mpa_reset(&mpa);
    state = PL_FILLING;
    vid_clock_runs = false;
}

/* a place to put a picture: one of n not `not1`, `not2`, off the screen;
 * -1: none yet. chase: the one whose frame is on the screen or in the queue
 * will do (written behind the beam) */
static int place(int n, int not1, int not2, bool chase, uint32_t *gate) {
    int best = -1;
    for (int i = 0; i < n; i++) {
        if (i == not1 || i == not2) continue;
        if (!fr.seq[i] || (fr.seq[i] <= vid_shown && vid_row_free(fr.seq[i], 1 << 20))) {
            *gate = 0;
            return i;
        }
        if (best < 0 || fr.seq[i] < fr.seq[best]) best = i;
    }
    if (!chase || best < 0) return -1;
    /* the one place there is, and nothing plays: over what is seen */
    *gate = n == 1 && state == PL_FILLING ? 0 : fr.seq[best];
    return best;
}

/* one picture's header: its time, and whether it is decoded at all */
typedef enum { TOOK, TOOK_NOT, TOOK_NONE } take_t;
static take_t take_picture(void) {
    uint32_t at, n;
    if (v.all_queued || !find_picture(&at, &n)) return TOOK_NONE;
    const int64_t stamp = es_time(&ves, at);
    if (!seq.ready || seq.mb_w != (mv.w + 15) / 16 || seq.mb_h != (mv.h + 15) / 16) return TOOK_NOT;
    if (!mpv_picture(&pic, AT(&ves, at), n)) return TOOK_NOT;
    v.pic_at = at;
    if (find.new_group || pic.type == MPV_I) {
        if (find.new_group && v.timed) v.group_us = v.last_us + frame_us;
        find.new_group = false;
    }
    if (stamp != PS_NO_PTS) v.group_us = stamp - (int64_t)pic.temporal * frame_us;
    else if (!v.timed && v.refs == 0 && pic.type != MPV_I) return TOOK_NOT;
    v.timed = true;
    v.due = v.group_us + (int64_t)pic.temporal * frame_us;
    if (v.due > v.last_us) v.last_us = v.due;
    if (pic.type != MPV_I && v.refs < (pic.type == MPV_B ? 2 : 1)) return TOOK_NOT;    /* its references are before the start */
    if (!start_known) {
        start_known = true;
        start_us = v.due;
        vid_set_now(start_us);
    }
    if (state == PL_PLAYING && !player_flat_out) {
        const int64_t late = vid_now() - v.due;
        if ((pic.type == MPV_B && late > (int64_t)frame_us) || (pic.type == MPV_P && late > 700000)) {
            if (pic.type == MPV_P) v.refs = 0, v.waiting = false;    /* on to the next I */
            st.skipped++;
            return TOOK_NOT;
        }
    }
    pic.seq = &seq;
    st.pics++;
    v.have = true;
    return TOOK;
}

static void queue_shown(int at, int64_t due, bool ready) {
    fr.seq[at] = v.last_seq = vid_queue(&fr.f[at], player_flat_out ? 0 : due, ready);
}

/* The job has its own copy of the picture's bytes: in the stream's buffer they
 * would hold it up, and a picture that waits for the beam waits for the clock,
 * the clock for the sound, and the sound for room in that buffer. */
static void decode(int lane, uint32_t gate, uint32_t seq_no) {
    const uint32_t n = (pic.bits + 7) / 8;
    if (n > PIC_SIZE) pic.slices = 0, job_bad++;        /* (no real film has one) */
    else {
        memcpy(pic_mem[lane], AT(&ves, v.pic_at), n);
        memset(pic_mem[lane] + n, 0, MPV_SLACK);        /* the last slice ends at 0s */
    }
    pic.data = pic_mem[lane];
    made[lane] = pic;
    job_decode(lane, &made[lane], gate, seq_no);
}
static bool refs_made(void) {
    if (!v.making) return true;
    if (!job_idle(JOB_REF)) return false;
    settle();
    v.making = false;
    return true;
}

/* The video's next step; false: nothing can begin now.
 * A picture others are made from is decoded (JOB_REF) while the one before it
 * is still written behind the beam (JOB_OUT): with one place to show from,
 * most of a picture's time is spent waiting there. */
static bool video_begin(void) {
    uint32_t gate = 0;
    switch (v.step) {
    case V_NEXT:
        if (vid_queue_full()) return false;
        if (!v.have) {
            const take_t t = take_picture();
            if (t == TOOK_NOT) return true;
            if (t == TOOK_NONE) {
                if (!file_end) return false;
                if (!v.waiting) {
                    const bool news = !v.all_queued;
                    v.all_queued = true;
                    return news;
                }
                v.step = V_OUT;                 /* the last one */
                return true;
            }
        }
        /* a reference goes out once the next one comes */
        v.step = v.waiting && pic.type != MPV_B ? V_OUT : V_PLACE;
        return true;
    case V_OUT:
        if (vid_queue_full() || !refs_made()) return false;
        if (fr.direct) queue_shown(v.newer, v.waiting_due, true);
        else {
            if (!job_idle(JOB_OUT) || (v.to = place(fr.slots, -1, -1, fr.slots == 1, &gate)) < 0) return false;
            v.out_a = v.newer, v.out_b = -1;
            queue_shown(v.to, v.waiting_due, false);
            job_copy(fr.half ? JOB_HALVE : JOB_COPY, &fr.ref[v.newer], &fr.f[v.to], seq.mb_w, seq.mb_h, gate, v.last_seq);
        }
        v.waiting = false;
        v.step = v.have ? V_PLACE : V_NEXT;
        return true;
    case V_PLACE:
        if (!refs_made() || (fr.direct && !job_done())) return false;
        if (pic.type == MPV_B) {
            if (!job_idle(JOB_OUT)) return false;
            pic.fwd = fr.direct ? fr.f[v.older] : fr.ref[v.older];
            pic.bwd = fr.direct ? fr.f[v.newer] : fr.ref[v.newer];
            if (fr.half) {                      /* decoded apart, then halved */
                aim_at(&fr.b, true);
                v.making = true;
                decode(JOB_REF, 0, 0);
                v.step = V_SHOW_B;
            } else {
                v.to = fr.direct ? place(3, v.older, v.newer, true, &gate) : place(fr.slots, -1, -1, fr.slots == 1, &gate);
                if (v.to < 0) return false;
                pic.to = fr.f[v.to], pic.apart = false;
                v.out_a = v.older, v.out_b = v.newer;
                queue_shown(v.to, v.due, false);
                decode(JOB_OUT, gate, v.last_seq);
                v.step = V_NEXT;
            }
            v.have = false;
            return true;
        }
        int to;
        if (fr.direct) {
            if ((to = place(3, v.refs ? v.newer : -1, -1, false, &gate)) < 0) return false;
            aim_at(&fr.f[to], false);
            pic.fwd = pic.bwd = fr.f[v.newer];
        } else {
            const bool reads = !job_idle(JOB_OUT);
            for (to = 0; to < 3 && ((v.refs && to == v.newer) || (reads && (to == v.out_a || to == v.out_b))); to++) {}
            if (to == 3) return false;
            aim_at(&fr.ref[to], true);
            pic.fwd = pic.bwd = fr.ref[v.newer];
        }
        v.older = v.refs ? v.newer : to;
        v.newer = to;
        if (v.refs < 2) v.refs++;
        v.waiting = v.making = true;
        v.waiting_due = v.due;
        v.have = false;
        decode(JOB_REF, 0, 0);
        v.step = V_NEXT;
        return true;
    case V_SHOW_B:
        if (vid_queue_full() || !refs_made() || !job_idle(JOB_OUT)) return false;
        if ((v.to = place(fr.slots, -1, -1, fr.slots == 1, &gate)) < 0) return false;
        v.out_a = v.out_b = -1;
        queue_shown(v.to, v.due, false);
        job_copy(JOB_HALVE, &fr.b, &fr.f[v.to], seq.mb_w, seq.mb_h, gate, v.last_seq);
        v.step = V_NEXT;
        return true;
    }
    return false;
}
static bool video_step(void) { return video_begin() || job_help(); }

/* a frame of sound; false: none to be had, or no room */
static bool audio_step(void) {
    if (!mv.audio_rate || a.over || !start_known) return false;
    unsigned room;
    uint32_t *out = snd_at(&room);
    if (snd_room() < MPA_SAMPLES * 2) return false;
    for (;;) {
        mpa_info_t h;
        const uint8_t *p = AT(&aes, aes.r);
        const uint32_t n = aes.w - aes.r;
        if (n < 4 || (mpa_header(&h, p) && (uint32_t)h.bytes > n)) {
            if (file_end) a.over = true;
            return false;
        }
        if (!h.bytes || !mpa_header(&h, p)) {
            aes.r++;
            continue;
        }
        const int64_t t = es_time(&aes, aes.r);
        aes.r += (uint32_t)h.bytes;
        if (h.rate != mv.audio_rate) continue;
        if (!a.aligned) {
            if (t == PS_NO_PTS && !mv.bare && aes.r > 65536) a.base_us = start_us;
            else if (t == PS_NO_PTS) continue;
            else {
                if (t < start_us - 20000) {     /* before the picture's start */
                    static uint32_t skip[MPA_SAMPLES] PSRAM_BSS;
                    mpa_decode(&mpa, p, skip);
                    continue;
                }
                a.base_us = t;
            }
            a.aligned = true;
            /* a late start: silence before it */
            const int64_t gap = a.base_us - start_us;
            if (gap > 20000 && gap < 400000) {
                unsigned k = (unsigned)(gap * mv.audio_rate / 1000000);
                a.base_us = start_us;
                memset(out, 0, k * 4);
                snd_add(k);
                out = snd_at(&room);
            }
        }
        const uint32_t t0 = time_us_32();
        if (room >= MPA_SAMPLES) {
            mpa_decode(&mpa, p, out);
            snd_add(MPA_SAMPLES);
        } else {
            static uint32_t one[MPA_SAMPLES] PSRAM_BSS;
            mpa_decode(&mpa, p, one);
            for (unsigned done = 0; done < MPA_SAMPLES;) {
                unsigned k;
                uint32_t *o = snd_at(&k);
                if (k > MPA_SAMPLES - done) k = MPA_SAMPLES - done;
                memcpy(o, one + done, k * 4);
                snd_add(k);
                done += k;
            }
        }
        st.audio_us += time_us_32() - t0, st.audio_n++;
        return true;
    }
}

/* the clock follows the sound */
static void keep_time(void) {
    static uint32_t last;
    const uint32_t now = time_us_32();
    if (now - last < 20000) return;
    last = now;
    if (!mv.audio_rate || !a.aligned || paused || player_flat_out) return;
    if (a.over && !snd_filled()) return;
    const int64_t heard = a.base_us + (int64_t)snd_heard() * 1000000 / mv.audio_rate;
    const int64_t off = heard - vid_now();
    if (off > 150000 || off < -150000) vid_set_now(heard);
    else {
        const uint32_t s = save_and_disable_interrupts();
        vid_clock_off -= off / 16;
        restore_interrupts(s);
    }
}

static void clock_go(bool on) {
    if (on == vid_clock_runs) return;
    vid_pause(!on);
    snd_pause(!on);
}

pl_state_t player_step(void) {
    if (state != PL_FILLING && state != PL_PLAYING) return state;
    bool busy = false;
    for (int i = 0; i < 8 && video_step(); i++) busy = true;
    if (audio_step()) busy = true;
    const uint32_t buffered = ves.w - ves.r;
    if (!file_end && buffered < V_AHEAD && es_room(&ves) > 2 * IN_SIZE && es_room(&aes) > IN_SIZE)
        read_more(), busy = true;
    if (state == PL_FILLING) {
        const bool sound = !mv.audio_rate || a.over || snd_filled() > (unsigned)mv.audio_rate / 5;
        const bool pictures = start_known && (vid_queue_full() || job_waits() || v.all_queued || (!busy && v.last_seq > 1));
        if (pictures && (sound || file_end || es_room(&aes) <= IN_SIZE)) {
            state = PL_PLAYING;
            st.t_rate = time_us_32(), st.shown_at = vid_shown, st.dropped_at = vid_dropped;
            if (!paused) clock_go(true);
        }
    } else {
        keep_time();
        if (v.all_queued && v.step == V_NEXT && vid_shown >= v.last_seq && vid_now() > v.last_us + frame_us) {
            clock_go(false);
            state = PL_ENDED;
        }
    }
    const uint32_t now = time_us_32();
    if (now - st.t_rate >= 1000000) {
        const uint32_t d = vid_dropped - st.dropped_at, n = vid_shown - st.shown_at - d;
        st.shown_10 = (int)((uint64_t)n * 10000000 / (now - st.t_rate));
        st.lost += d;
        st.t_rate = now, st.shown_at = vid_shown, st.dropped_at = vid_dropped;
    }
    if (!busy) __wfe();
    return state;
}

/* ---- opening ---- */

static const char *open_file(const char *path, movie_t *m) {
    if (file_open) f_close(&file);
    file_open = false;
    if (f_open(&file, path, FA_READ) != FR_OK) return "The file cannot be opened";
    file_open = true;
    memset(m, 0, sizeof *m);
    m->size = (uint32_t)f_size(&file);
    UINT got = 0;
    f_read(&file, in_mem, 65536, &got);
    const int what = ps_probe(in_mem, got);
    if (!what) return "Not an MPEG-1 file: tools/convert_video.sh makes one";
    memset(&demux, 0, sizeof demux);
    demux.video = on_video, demux.audio = on_audio;
    demux.bare = m->bare = what == 2;
    memset(&seq, 0, sizeof seq);
    int64_t first = what == 1 ? ps_find_pts(in_mem, got, 0xE0, false) : PS_NO_PTS, last = PS_NO_PTS;
    if (what == 1)      /* the last picture's time: from the end */
        for (uint32_t back = 65536; back <= 65536 * 8 && last == PS_NO_PTS; back += 61440) {
            f_lseek(&file, m->size > back ? m->size - back : 0);
            f_read(&file, in_mem, 65536, &got);
            last = ps_find_pts(in_mem, got, 0xE0, true);
        }
    m->first_us = first == PS_NO_PTS ? 0 : US(first);
    if (first != PS_NO_PTS && last > first) m->length_us = US(last - first);
    /* the headers: read until both streams have shown theirs */
    restart_at(0);
    find_reset();
    uint32_t at, n;
    for (int k = 0; k < 40 && !file_end; k++) {
        read_more();
        if (!seq.ready) find_picture(&at, &n);
        if (!m->audio_rate) {
            mpa_info_t h, h2;
            for (uint32_t i = aes.r; i + 4 < aes.w && !m->audio_rate; i++) {
                const uint8_t *p = AT(&aes, i);
                if (!mpa_header(&h, p) || i + (uint32_t)h.bytes + 4 > aes.w || !mpa_header(&h2, p + h.bytes) || h2.rate != h.rate) continue;
                m->audio_rate = h.rate, m->audio_channels = h.channels, m->audio_kbps = h.kbps;
            }
        }
        if (seq.ready && (m->audio_rate || m->bare || k > 12)) break;
    }
    if (!seq.ready || !seq.fps_1000) return "Not MPEG-1 video";
    if (seq.width > 720 || seq.height > 576) return "Bigger than 720 x 576";
    m->w = seq.width, m->h = seq.height, m->fps_1000 = seq.fps_1000, m->sar_1000 = sar_of(&seq);
    if (m->length_us) m->length_us += 1000000000 / m->fps_1000;
    return NULL;
}

const char *movie_read(const char *path, movie_t *m, mpv_frame_t *frame, int *stride) {
    player_close();
    const char *bad = open_file(path, m);
    if (bad || !frame) {
        player_close();
        return bad;
    }
    /* the first I picture past a tenth of the film: the start is often black */
    const uint32_t from = m->size / 10;
    restart_at(from);
    find_reset();
    uint32_t at, n;
    bool found = false;
    for (int k = 0; k < 48 && !found; k++) {
        while (!found && find_picture(&at, &n)) {
            if (!mpv_picture(&pic, AT(&ves, at), n) || pic.type != MPV_I) continue;
            pic.seq = &seq;
            mpv_frame_at(&fr.b, b_mem, seq.mb_w, seq.mb_h);
            pic.fwd = pic.bwd = fr.b;
            aim_at(&fr.b, true);
            job_decode(JOB_REF, &pic, 0, 0);
            while (!job_done()) job_help();
            settle();
            *frame = fr.b;
            *stride = seq.mb_w * 16;
            found = true;
        }
        if (!found && !file_end) read_more();
        else if (!found) break;
    }
    player_close();
    return found ? NULL : "No picture in it";
}

const char *player_open(const char *path, int64_t from_us) {
    player_close();
    const char *bad = open_file(path, &mv);
    if (bad) {
        player_close();
        return bad;
    }
    frame_us = (uint32_t)(1000000000 / mv.fps_1000);
    memset(&st, 0, sizeof st);
    paused = false;
    frames_set();
    player_view();
    if (mv.audio_rate) snd_open(mv.audio_rate);
    rewind_state();
    if (from_us > 0) player_seek(from_us);
    else restart_at(0);
    printf("play: %s: %dx%d, %d.%03d fps, %d s, sound %d Hz x%d; %s, %s\n", path, mv.w, mv.h, mv.fps_1000 / 1000, mv.fps_1000 % 1000,
           (int)(mv.length_us / 1000000), mv.audio_rate, mv.audio_channels,
           fr.direct ? "pictures in SRAM" : fr.half ? "references in PSRAM, shown at half size" : "references in PSRAM", vid_view_text());
    return NULL;
}

void player_close(void) {
    if (state == PL_FILLING || state == PL_PLAYING || state == PL_ENDED) {
        job_drop();
        vid_flush();
        snd_pause(true);
        snd_flush();
        vid_clock_runs = false;
    }
    if (file_open) f_close(&file);
    file_open = false;
    state = PL_CLOSED;
}

void player_seek(int64_t us) {
    if (!file_open) return;
    if (us < 0) us = 0;
    if (mv.length_us && us > mv.length_us - 1000000) us = mv.length_us - 1000000;
    uint32_t pos = 0;
    if (us > 0 && mv.length_us > 0) {
        /* by the time stamps: three looks, each nearer */
        uint32_t lo = 0, hi = mv.size;
        int64_t tlo = 0, thi = mv.length_us;
        pos = (uint32_t)(us * mv.size / mv.length_us);
        for (int k = 0; k < 4; k++) {
            UINT got = 0;
            f_lseek(&file, pos & ~511u);
            f_read(&file, in_mem, 65536, &got);
            const int64_t p = ps_find_pts(in_mem, got, 0xE0, false);
            if (p == PS_NO_PTS) break;
            const int64_t t = US(p) - mv.first_us;
            if (t <= us && us - t < 400000) break;
            if (t > us) hi = pos, thi = t;
            else lo = pos, tlo = t;
            if (thi <= tlo || hi <= lo) break;
            int64_t next = lo + (us - 200000 - tlo) * (int64_t)(hi - lo) / (thi - tlo);
            if (next < lo) next = lo;
            if (next > hi) next = hi;
            pos = (uint32_t)next;
        }
    } else if (us > 0 && mv.fps_1000) {          /* no stamps: by the pictures so far */
        const int64_t so_far = player_at();
        const uint32_t used = (uint32_t)f_tell(&file) - (ves.w - ves.r);
        if (so_far > 500000) pos = (uint32_t)((int64_t)used * us / so_far);
        if (pos > mv.size) pos = mv.size - 65536;
    }
    const int64_t guess = us;
    rewind_state();
    restart_at(pos);
    if (mv.bare) v.group_us = guess, v.last_us = guess - frame_us, v.timed = true;
}

void player_pause(bool on) {
    paused = on;
    if (state == PL_PLAYING) clock_go(!on);
}
bool player_paused(void) { return paused; }
int64_t player_at(void) {
    const int64_t t = (start_known ? vid_now() : 0) - mv.first_us;
    return t < 0 ? 0 : mv.length_us && t > mv.length_us ? mv.length_us : t;
}
const movie_t *player_movie(void) { return &mv; }

/* ---- the menus in between ---- */

void player_park(void) {
    if (state == PL_CLOSED || state == PL_FAILED) return;
    clock_go(false);
    /* a picture waiting for the beam would wait for ever: it is made now, unseen */
    vid_black(true);
    vid_wait_vsync();
    vid_flush();
    job_drop();
}
void player_unpark(void) {
    if (state == PL_CLOSED || state == PL_FAILED) return;
    /* the queue is gone: on from this place */
    const int64_t at = player_at();
    player_view();
    player_seek(at);
    vid_black(false);
}

void player_rates(int *shown_10, uint32_t *lost) { *shown_10 = st.shown_10, *lost = st.lost + st.skipped; }

void player_stats(void) {
    printf("player: state %d, %lu pictures, %lu skipped, %lu dropped, %lu broken slices; core 0 %lu ms, core 1 %lu ms;\n"
           "  %d.%d fps shown; sound %lu us a frame, ring %u, starved %lu; file %lu KB/s, video ahead %lu KB, sound %lu KB, end %d\n",
           state, (unsigned long)st.pics, (unsigned long)st.skipped, (unsigned long)vid_dropped, (unsigned long)job_bad,
           (unsigned long)(job_busy_us[0] / 1000), (unsigned long)(job_busy_us[1] / 1000), st.shown_10 / 10, st.shown_10 % 10,
           (unsigned long)(st.audio_n ? st.audio_us / st.audio_n : 0), snd_filled(), (unsigned long)snd_starved,
           (unsigned long)(file_us ? (uint64_t)file_bytes * 1000 / file_us : 0), (unsigned long)((ves.w - ves.r) / 1024),
           (unsigned long)((aes.w - aes.r) / 1024), file_end);
    st.audio_us = st.audio_n = 0;
    file_us = file_bytes = 0;
    job_busy_us[0] = job_busy_us[1] = 0;
    snd_starved = 0;
}
