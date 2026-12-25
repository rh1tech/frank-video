/*
 * frank-video — the start: the settings, the picture, the card, then the
 * menus (fw_ui.c) for good.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <string.h>

#include "cfg.h"
#include "ff.h"
#include "diskio.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "frank/storage.h"
#include "frank/video.h"
#include "fw_ui.h"
#include "jobs.h"
#include "pico/stdlib.h"
#include "vid.h"

void _exit(int code) {
    printf("exit %d\n", code);
    stdio_flush();
    cfg_crash_reboot();     /* (clocks on trial: the safe ones next) */
    for (;;) {}
}

bool card_in(void) { return !(disk_initialize(0) & STA_NOINIT); }

int main(void) {
    frank_init("FRANK Video", FRANK_VERSION);
    /* the card first: the settings may change the clocks, which has to
     * happen before the picture and the sound start */
    FRESULT fr = card_in() ? frank_sd_mount() : FR_NOT_READY;
    if (cfg_boot() && fr == FR_OK) {
        f_unmount("");
        fr = frank_sd_mount();
    }
    if (!frank_psram_size()) {
        printf("no PSRAM answered: the player needs it\n");
        for (;;) {
            frank_watchdog_feed();
            frank_console_poll(NULL, NULL);
            sleep_ms(10);
        }
    }
    vid_init();
    frank_video_set_dvi(cfg.audio != AUDIO_HDMI);
    jobs_init();
    frank_input_init();   /* USB, PS/2 and the NES pads: polled by ui_hal_buttons() */
    fw_ui_run(fr == FR_OK);
}
