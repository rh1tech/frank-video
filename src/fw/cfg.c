/*
 * frank-video — the firmware's own settings (see cfg.h): plain
 * key=value lines in frank-video.ini at the root of the SD card.
 *
 * The clocks: the CPU's is 504 MHz, always (a 640-pixel line of video takes
 * most of a line's time to make). The memories' start at the safe 66 MHz;
 * the settings' (the board's top speeds by default) are put to work here,
 * before the picture and the sound start, and the PSRAM is tested at them. A
 * clock that does not work must not lock the board out: while a start with
 * them is on trial, watchdog scratch 3 says so and the watchdog is short; the
 * menus coming up end the trial. A start that hangs or crashes before then
 * comes back with the mark set, and they go to their safe speeds, as after a
 * failed PSRAM test. DEL held at power-on (frank-sdk: DVI) puts the sound back
 * on the board's output and the clocks back to their defaults.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "cfg.h"

#include "ff.h"
#include "frank/audio.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/structs/qmi.h"
#include "hardware/vreg.h"
#include "hardware/watchdog.h"
#include "hardware/xip_cache.h"
#include "frank/psram.h"
#include "frank/video.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INI_PATH "/frank-video.ini"

cfg_t cfg;
bool clocks_reverted;

static bool guard_armed;
#define CPU FRANK_CPU_MHZ

static const char *const audio_names[AUDIO_COUNT] = {"auto", "hdmi", "speaker", "headphones", "hat"};

static const char *const size_names[3] = {"fit", "fill", "exact"};
static const char *const effect_names[VID_EFFECTS] = {"off", "scanlines", "grille", "vhs"};
static const char *const after_names[3] = {"stop", "next", "repeat"};

/* the settings: their names in the ini, their limits, their defaults; those
 * with names for their values */
static const struct { const char *name; int *var; int lo, hi, def; const char *const *names; } items[] = {
    {"psram_mhz", &cfg.psram_mhz, 0, 200, 0},
    {"flash_mhz", &cfg.flash_mhz, 0, 200, 0},
    {"size", &cfg.size, 0, 2, 0, size_names},
    {"auto_mode", &cfg.auto_mode, 0, 1, 1},
    {"smooth", &cfg.smooth, 0, 1, 1},
    {"effect", &cfg.look.effect, 0, VID_EFFECTS - 1, VID_PLAIN, effect_names},
    {"scanlines", &cfg.look.scanlines, 0, 10, 5},
    {"vhs_smear", &cfg.look.vhs.smear, 0, 10, 5},
    {"vhs_fade", &cfg.look.vhs.fade, 0, 10, 3},
    {"vhs_noise", &cfg.look.vhs.noise, 0, 10, 4},
    {"vhs_wobble", &cfg.look.vhs.wobble, 0, 10, 4},
    {"vhs_tracking", &cfg.look.vhs.tracking, 0, 10, 4},
    {"vhs_dropouts", &cfg.look.vhs.dropouts, 0, 10, 3},
    {"brightness", &cfg.brightness, 0, 20, 10},
    {"contrast", &cfg.contrast, 0, 20, 10},
    {"colour", &cfg.colour, 0, 20, 10},
    {"audio", &cfg.audio, 0, AUDIO_COUNT - 1, 0, audio_names},
    {"volume", &cfg.volume, 0, 10, 8},
    {"after", &cfg.after, 0, 2, 0, after_names},
    {"resume", &cfg.resume, 0, 1, 1},
    {"show_fps", &cfg.show_fps, 0, 1, 0},
    {"welcome", &cfg.welcome, 0, 1, 1},
    {"last_s", &cfg.last_s, 0, 1 << 24, 0},
};
#define ITEMS (sizeof items / sizeof items[0])

static void load(void) {
    for (unsigned k = 0; k < ITEMS; k++) *items[k].var = items[k].def;
    cfg_default_clocks();
    cfg.last[0] = 0;
    FIL f;
    if (f_open(&f, INI_PATH, FA_READ) != FR_OK) return;
    char line[320];
    while (f_gets(line, sizeof line, &f)) {
        char *v = strchr(line, '=');
        if (!v) continue;
        *v++ = 0;
        v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(line, "last")) snprintf(cfg.last, sizeof cfg.last, "%s", v);
        for (unsigned k = 0; k < ITEMS; k++) {
            if (strcmp(line, items[k].name)) continue;
            int n = atoi(v);
            if (items[k].names) {
                n = items[k].def;
                for (int i = items[k].lo; i <= items[k].hi; i++)
                    if (!strcmp(v, items[k].names[i])) n = i;
            }
            *items[k].var = n < items[k].lo ? items[k].lo : n > items[k].hi ? items[k].hi : n;
        }
    }
    f_close(&f);
}

static bool write(void) {
    FIL f;
    if (f_open(&f, INI_PATH, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    for (unsigned k = 0; k < ITEMS; k++) {
        const int v = *items[k].var;
        if (items[k].names) f_printf(&f, "%s=%s\n", items[k].name, items[k].names[v]);
        else f_printf(&f, "%s=%d\n", items[k].name, v);
    }
    f_printf(&f, "last=%s\n", cfg.last);
    return f_close(&f) == FR_OK;
}

bool cfg_save(void) { return write(); }

// the memories' tops: the board file's (its tuned speeds), 133 / 66 without
int cfg_psram_top(void) {
#ifdef FRANK_BOARD_PSRAM_MHZ
    return FRANK_BOARD_PSRAM_MHZ;
#else
    return 133;
#endif
}
int cfg_flash_top(void) {
#ifdef FRANK_BOARD_FLASH_MHZ
    return FRANK_BOARD_FLASH_MHZ;
#else
    return 66;
#endif
}

void cfg_default_clocks(void) {
    cfg.psram_mhz = cfg_psram_top();   // the stream and the big pictures live there
    cfg.flash_mhz = cfg_flash_top();
}

static void safe_clocks(void) {
    cfg.psram_mhz = cfg.flash_mhz = MEM_SAFE;
}

// frank-sdk sets voltage, flash timing and the clock in a safe order; the
// board file's flash read delay at its own clock and flash speed, the rule's
// at any other
static void set_clocks(int cpu, int psram, int flash) {
    const unsigned v = cpu >= 444 ? VREG_VOLTAGE_1_60 : VREG_VOLTAGE_1_50;
    int rx = -1;
#if defined(FRANK_BOARD_FLASH_RXDELAY) && defined(FRANK_BOARD_FLASH_MHZ)
    if (cpu == FRANK_BOARD_CPU_MHZ && flash >= FRANK_BOARD_FLASH_MHZ) rx = FRANK_BOARD_FLASH_RXDELAY;
#endif
    xip_cache_clean_all();   // nothing written back to the PSRAM at the new timing but new data
    if (!frank_clocks_apply((unsigned)cpu, v, (unsigned)flash, rx)) printf("clocks: %d MHz cannot be made\n", cpu);
    frank_psram_retime((unsigned)psram);
#if defined(FRANK_BOARD_PSRAM_RXDELAY) && defined(FRANK_BOARD_PSRAM_MHZ) && FRANK_CPU_MHZ != FRANK_BOARD_CPU_MHZ
    /* frank-sdk takes the board's own read delay at the board's own clock only;
     * cvbs runs at 501 MHz for its 504, and the rule's delay misreads there too */
    if (cpu * 100 >= FRANK_BOARD_CPU_MHZ * 99 && cpu <= FRANK_BOARD_CPU_MHZ && psram >= FRANK_BOARD_PSRAM_MHZ)
        hw_write_masked(&qmi_hw->m[1].timing, FRANK_BOARD_PSRAM_RXDELAY << QMI_M1_TIMING_RXDELAY_LSB, QMI_M1_TIMING_RXDELAY_BITS);
#endif
    frank_console_reclock();
}

// a pattern and its inverse over a block of the PSRAM, past the cache
#define TEST_BYTES (256u * 1024u)
static bool psram_test(void) {
    uint32_t *buf = frank_psram_malloc(TEST_BYTES);
    if (!buf) return true;   // nothing to test with
    volatile uint32_t *u = (volatile uint32_t *)((uintptr_t)buf - FRANK_PSRAM_BASE + FRANK_PSRAM_NOCACHE);
    bool ok = true;
    for (uint32_t inv = 0; inv < 2 && ok; inv++) {
        for (unsigned i = 0; i < TEST_BYTES / 4; i++) u[i] = (i * 0x9E3779B9u + 0x5A5A0F0Fu) ^ -inv;
        for (unsigned i = 0; i < TEST_BYTES / 4 && ok; i++) ok = u[i] == ((i * 0x9E3779B9u + 0x5A5A0F0Fu) ^ -inv);
    }
    xip_cache_invalidate_range((uintptr_t)buf - XIP_BASE, TEST_BYTES);
    free(buf);
    return ok;
}

// watchdog scratch 3 (frank-sdk keeps 0, 5 and 6): a start on trial
#define SCRATCH 3
#define TRYING 0x46560001u   // "FV"


// a restart that was asked for (the console's, picotool's by it) is no hang,
// whenever it comes (linked with --wrap)
void __real_frank_reboot_clean(bool bootsel);
void __wrap_frank_reboot_clean(bool bootsel) {
    watchdog_hw->scratch[SCRATCH] = 0;
    __real_frank_reboot_clean(bootsel);
}
// but one after an abort is: a PSRAM that misreads breaks malloc before its test
void cfg_crash_reboot(void) { __real_frank_reboot_clean(false); }

// "~C audio auto|hdmi|speaker|headphones|hat~": the sound output from the
// next start, saved (the bench)
static void cmd_audio(const char *args) {
    int k = 0;
    while (k < AUDIO_COUNT && strcmp(args, audio_names[k])) k++;
    if (!strcmp(args, "analog")) k = AUDIO_AUTO;
    if (k == AUDIO_COUNT) {
        printf("audio: %s (audio auto|hdmi|speaker|headphones|hat)\n", audio_names[cfg.audio]);
        return;
    }
    cfg.audio = k;
    printf("audio: %s from the next start, %s\n", audio_names[k], write() ? "saved" : "NOT saved");
}

// the bench, without a keyboard or a board that hangs: "~C dvi~" is DEL at
// power-on (frank-sdk's forced DVI); "~C hang~" restarts as a start that
// hung at the chosen clocks would
static void cmd_dvi(const char *a) {
    (void)a;
    frank_video_force_dvi();
}
static void cmd_hang(const char *a) {
    (void)a;
    printf("hang: restarting with the trial mark set\n");
    watchdog_hw->scratch[SCRATCH] = TRYING;
    __real_frank_reboot_clean(false);
}

/* "cfg NAME VALUE [save]": a setting as in the ini, now; saved with a restart */
static void cmd_cfg(const char *a) {
    char name[20], what[8] = "";
    int v;
    if (sscanf(a, "%19s %d %7s", name, &v, what) < 2) return;
    for (unsigned k = 0; k < ITEMS; k++)
        if (!strcmp(name, items[k].name)) *items[k].var = v < items[k].lo ? items[k].lo : v > items[k].hi ? items[k].hi : v;
    if (!strcmp(what, "save")) {
        write();
        frank_reboot_clean(false);
    }
}

bool cfg_boot(void) {
    const uint32_t mark = watchdog_hw->scratch[SCRATCH];
    watchdog_hw->scratch[SCRATCH] = 0;
    load();
    frank_console_add("cfg", cmd_cfg, "NAME VALUE [save]: a setting of frank-video.ini, now; saved, with a restart");
    frank_console_add("audio", cmd_audio, "auto|hdmi|speaker|headphones|hat: the sound output from the next start (saved)");
    frank_console_add("dvi", cmd_dvi, "as DEL held at power-on: DVI, the sound and clocks to their defaults (saved)");
    frank_console_add("hang", cmd_hang, "restart as a start that hung at the chosen clocks (the bench)");
    if (cfg.psram_mhz > cfg_psram_top()) cfg.psram_mhz = cfg_psram_top();
    if (cfg.flash_mhz > cfg_flash_top()) cfg.flash_mhz = cfg_flash_top();
    if (mark == TRYING) {
        printf("clocks: the last start at %d / %d / %d MHz did not finish: back to %d / %d / %d\n", CPU,
               cfg.psram_mhz, cfg.flash_mhz, CPU, MEM_SAFE, MEM_SAFE);
        safe_clocks();
        clocks_reverted = true;
        write();
    }
    watchdog_hw->scratch[SCRATCH] = TRYING;   // a hang from here: the safe clocks next time
    frank_watchdog_start(8000);
    guard_armed = true;
    set_clocks(CPU, cfg.psram_mhz, cfg.flash_mhz);
    if (!psram_test()) {
        printf("clocks: the PSRAM failed its test at %d MHz: back to %d / %d / %d\n", cfg.psram_mhz,
               CPU, MEM_SAFE, MEM_SAFE);
        set_clocks(CPU, MEM_SAFE, MEM_SAFE);
        safe_clocks();
        clocks_reverted = true;
        write();
    }
    printf("clocks: %lu / %d / %d MHz (CPU / PSRAM / flash at most)\n", (unsigned long)(clock_get_hz(clk_sys) / 1000000),
           cfg.psram_mhz, cfg.flash_mhz);
    return true;   // the SD card's SPI clock moved: mount it again
}

// DEL held at power-on (frank-sdk forced DVI): the sound on the board's
// output and the clocks at their defaults from the next start, saved, so the
// next boots start in DVI too
void cfg_dvi_check(void) {
    static bool done;
    if (done || !frank_video_dvi_forced()) return;
    done = true;
    cfg.audio = AUDIO_AUTO;
    cfg_default_clocks();
    printf("DEL at power-on: DVI, the sound on the board's output, the clocks %d / %d / %d MHz: %s\n", CPU,
           cfg.psram_mhz, cfg.flash_mhz, write() ? "saved" : "NOT saved");
}

void cfg_boot_ok(void) {
    frank_boot_ok();  // frank-sdk's boot guard: this boot counts as good
    if (!guard_armed) return;
    guard_armed = false;
    watchdog_hw->scratch[SCRATCH] = 0;   // the clocks work
    frank_watchdog_start(16000);  // the platform's period again
}
