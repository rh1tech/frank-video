/*
 * frank-video — a picture's work in rows, shared by both cores: its slices
 * decoded, or a finished picture copied (or halved) to where it is shown.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "mpv.h"

typedef enum { JOB_DECODE, JOB_COPY, JOB_HALVE } job_kind_t;

void jobs_init(void);              /* core 1 helps from here on */
/* Two at a time: what goes to the screen (it may have to wait for the beam),
 * and the next picture that others are made from, which waits for nothing. */
enum { JOB_OUT, JOB_REF };
/* gate: the frame number whose memory it writes over
 * (vid_row_free), 0: free memory. seq: the queued frame it makes, 0: none; it
 * is ready with its last row, or, written behind the beam, with half of them. */
void job_decode(int lane, const mpv_pic_t *pic, uint32_t gate, uint32_t seq);
void job_copy(job_kind_t kind, const mpv_frame_t *from, const mpv_frame_t *to, int mb_w, int mb_h, uint32_t gate, uint32_t seq);
bool job_help(void);               /* one step of it on this core; false: none to be had now */
bool job_idle(int lane);           /* it is made */
bool job_done(void);               /* both */
bool job_waits(void);              /* JOB_OUT, for the beam */
void job_drop(void);               /* what is left of it is not done; returns when both cores are out */
extern volatile uint32_t job_busy_us[2];   /* what the cores spent */
extern volatile uint32_t job_bad;          /* broken slices */
