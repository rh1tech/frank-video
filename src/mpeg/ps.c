/*
 * frank-video — the MPEG program stream (see ps.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ps.h"

static int64_t stamp(const uint8_t *p) {
    return (int64_t)(p[0] >> 1 & 7) << 30 | (uint32_t)p[1] << 22 | (uint32_t)(p[2] >> 1) << 15 | (uint32_t)p[3] << 7 | p[4] >> 1;
}

/* the next start code from i on; n: none */
static size_t next_code(const uint8_t *p, size_t i, size_t n) {
    while (i + 3 < n) {
        const uint8_t c = p[i + 2];
        if (c > 1) i += 3;
        else if (c == 1 && !p[i] && !p[i + 1]) return i;
        else i++;
    }
    return n;
}

int ps_probe(const uint8_t *p, size_t n) {
    size_t i = 0;
    for (int k = 0; k < 64 && (i = next_code(p, i, n)) < n; k++, i += 4) {
        if (p[i + 3] == 0xBA || p[i + 3] == 0xBB) return 1;
        if (p[i + 3] == 0xB3) return 2;
    }
    return 0;
}

/* a packet's header (p: its start code; len: with the start code and the
 * length): where its data begins, 0: broken */
static size_t packet_data(const uint8_t *p, size_t len, int64_t *pts) {
    size_t i = 6;
    *pts = PS_NO_PTS;
    if (i < len && (p[i] & 0xC0) == 0x80) {                     /* as MPEG-2 writes it */
        if (len < 9) return 0;
        if (p[7] & 0x80 && len >= 14) *pts = stamp(p + 9);
        i = 9 + p[8];
        return i <= len ? i : 0;
    }
    while (i < len && p[i] == 0xFF) i++;                        /* stuffing */
    if (i < len && (p[i] & 0xC0) == 0x40) i += 2;               /* the buffer's size */
    if (i >= len) return 0;
    if ((p[i] & 0xF0) == 0x20) *pts = i + 5 <= len ? stamp(p + i) : PS_NO_PTS, i += 5;
    else if ((p[i] & 0xF0) == 0x30) *pts = i + 5 <= len ? stamp(p + i) : PS_NO_PTS, i += 10;
    else i++;
    return i <= len ? i : 0;
}

size_t ps_feed(ps_t *s, const uint8_t *p, size_t n, bool end) {
    if (s->bare) {
        if (n) s->video(s->user, p, n, PS_NO_PTS);
        return n;
    }
    size_t i = 0;
    for (;;) {
        const size_t at = next_code(p, i, n);
        if (at == n) return end || n < 3 ? (end ? n : i) : (i > n - 3 ? i : n - 3);
        const uint8_t id = p[at + 3];
        if (id == 0xBA) {                                       /* a pack: MPEG-1's 12 bytes, MPEG-2's 14 and more */
            i = at + 4;
            continue;
        }
        if (id < 0xBB) {                                        /* not a packet: lost, look on */
            i = at + 3;
            continue;
        }
        if (at + 6 > n) return end ? n : at;
        const size_t len = 6 + ((size_t)p[at + 4] << 8 | p[at + 5]);
        if (at + len > n) {
            if (!end) return at;
            return n;
        }
        if (id == 0xE0 || (id & 0xE0) == 0xC0) {
            int64_t pts;
            const size_t d = packet_data(p + at, len, &pts);
            if (d) {
                s->packets++;
                if (id == 0xE0) s->video(s->user, p + at + d, len - d, pts);
                else {
                    if (!s->audio_id) s->audio_id = id;
                    if (id == s->audio_id) s->audio(s->user, p + at + d, len - d, pts);
                }
            }
        }
        i = at + len;
    }
}

int64_t ps_find_pts(const uint8_t *p, size_t n, int stream, bool last) {
    int64_t found = PS_NO_PTS;
    for (size_t i = 0; (i = next_code(p, i, n)) + 20 < n;) {
        const uint8_t id = p[i + 3];
        if (id >= 0xBB) {
            const size_t len = 6 + ((size_t)p[i + 4] << 8 | p[i + 5]);
            int64_t pts = PS_NO_PTS;
            if (id == stream) packet_data(p + i, i + len > n ? n - i : len, &pts);
            if (pts != PS_NO_PTS) {
                found = pts;
                if (!last) return found;
            }
            i += len;
        } else i += 4;
    }
    return found;
}
