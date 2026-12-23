/*
 * frank-video — the MPEG-1 Layer II sound decoder: a frame in, 1152 samples out.
 *
 * Copyright (c) 2019 Dominic Szablewski (pl_mpeg)
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MPA_SAMPLES 1152
#define MPA_MAX_FRAME 1729

typedef struct {
    int bytes;              /* of the frame, its header with it */
    int rate, channels, kbps;
    int bitrate_index, rate_index, mode, mode_ext, crc;
} mpa_info_t;

struct plm_quantizer_spec_t;
typedef struct {
    int samplerate_index, bitrate_index, mode, bound, v_pos;
    const uint8_t *data;
    int pos;
    const struct plm_quantizer_spec_t *allocation[2][32];
    uint8_t scale_factor_info[2][32];
    int scale_factor[2][32][3];
    int sample[2][32][3];
    float D[1024];
    float V[2][1024];
} mpa_t;

/* A frame's header (4 bytes): its length, 0: none here */
int mpa_header(mpa_info_t *h, const uint8_t *p);
void mpa_reset(mpa_t *m);
/* out: MPA_SAMPLES frames, left in the low half */
bool mpa_decode(mpa_t *m, const uint8_t *p, uint32_t *out);
