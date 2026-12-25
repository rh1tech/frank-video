/*
 * frank-video — the firmware's flow (see fw_ui.h): the welcome screen, then the
 * files and a film in turn, the settings over either.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "fw_ui.h"

#include <stdio.h>
#include <string.h>

#include "browser.h"
#include "cfg.h"
#include "frank/audio.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "hardware/clocks.h"
#include "hardware/structs/qmi.h"
#include "jobs.h"
#include "osd.h"
#include "pico/stdlib.h"
#include "player.h"
#include "settings_ui.h"
#include "sound.h"
#include "ui_core.h"
#include "vid.h"
#include "welcome.h"

#define BOARD VIDEO_BOARD      /* CMakeLists.txt: its name */
#define COUNT(a) ((int)(sizeof(a) / sizeof(a)[0]))

void fw_poll(void) {
    frank_watchdog_feed();
    frank_crumb_tick();
    frank_console_poll(NULL, NULL);
    frank_prof_dump_if_done();
}

/* ---- the console ---- */

static char wanted[600];
static bool playing_now;
static void c_play(const char *a) { snprintf(wanted, sizeof wanted, "%s", a), player_flat_out = false; }
static void c_flat(const char *a) { c_play(a), player_flat_out = true; }
static void c_stats(const char *a) { (void)a, player_stats(); }
static void c_seek(const char *a) {
    int s = 0;
    if (sscanf(a, "%d", &s) == 1) player_seek(s * 1000000ll);
}
static void c_fx(const char *a) {
    int e;
    if (sscanf(a, "%d", &e) == 1 && e >= 0 && e < VID_EFFECTS) cfg.look.effect = e;
    if (playing_now) player_view();
}
bool fw_wanted(char *path, size_t n) {
    if (!wanted[0]) return false;
    snprintf(path, n, "%s", wanted);
    wanted[0] = 0;
    return true;
}

/* ---- the settings ---- */

static const char *clocks_text(void) {
    static char buf[48];
    const unsigned sys = (unsigned)(clock_get_hz(clk_sys) / 1000000);
    const unsigned m1 = (qmi_hw->m[1].timing & QMI_M1_TIMING_CLKDIV_BITS) >> QMI_M1_TIMING_CLKDIV_LSB;
    const unsigned m0 = (qmi_hw->m[0].timing & QMI_M0_TIMING_CLKDIV_BITS) >> QMI_M0_TIMING_CLKDIV_LSB;
    snprintf(buf, sizeof buf, "%u / %u / %u MHz", sys, m1 ? sys / m1 : 0, m0 ? sys / m0 : 0);
    return buf;
}
static const char *version_text(void) { return "v" FRANK_VERSION "  \xC2\xB7  " BOARD; }

/* the outputs this board has. The HAT by its board file, not by asking the
 * bus: its I2C pins may be the PS/2 port (Z0), probed while it runs. */
static bool audio_ok(int v) {
    switch (v) {
    case AUDIO_AUTO: return true;
    case AUDIO_HDMI: return !VID_TV && frank_audio_available(FRANK_AUDIO_HDMI);
    case AUDIO_SPEAKER: return frank_audio_available(FRANK_AUDIO_SPEAKER);
    case AUDIO_HEADPHONES: return frank_audio_available(FRANK_AUDIO_HEADPHONES);
#ifdef FRANK_HAS_AUDIO_HAT
    case AUDIO_HAT: return true;
#endif
    default: return false;
    }
}
static int get_audio(void) { return audio_ok(cfg.audio) ? cfg.audio : AUDIO_AUTO; }
static void set_audio(int v) { cfg.audio = v; }

static const int mem_mhz[] = {66, 84, 100, 126, 168};
static int mem_index(int mhz) {
    int i = COUNT(mem_mhz) - 1;
    while (i > 0 && mem_mhz[i] > mhz) i--;
    return i;
}
static int get_psram(void) { return mem_index(cfg.psram_mhz); }
static int get_flash(void) { return mem_index(cfg.flash_mhz); }
static void set_psram(int i) { cfg.psram_mhz = mem_mhz[i]; }
static void set_flash(int i) { cfg.flash_mhz = mem_mhz[i]; }
static bool psram_ok(int i) { return mem_mhz[i] <= cfg_psram_top() || !i; }
static bool flash_ok(int i) { return mem_mhz[i] <= cfg_flash_top() || !i; }

static const char *const size_opts[] = {"Whole", "Fill the screen", "Exact pixels"};
#if VID_HSTX || VID_TV
static const char *const effect_opts[] = {"Off", "Scanlines", "Scanlines + grille", "VHS tape"};
#endif
static const char *const audio_opts[] = {"Board", "HDMI", "Speaker", "Headphones", "HAT"};
static const char *const after_opts[] = {"Stop", "Next film", "Again"};
static const char *const mem_opts[] = {"66 MHz", "84 MHz", "100 MHz", "126 MHz", "168 MHz"};
#define CLOCK_HELP " From the next start; one that hangs comes back at the safe clocks."

static const si_item_t picture[] = {
#if VID_TV
    {"Size", SI_RADIO, 0, 1, size_opts, .var = &cfg.size,
     .help = "Whole: all of the picture, as large as fits. Fill: no black edges, its sides are cut."},
#else
    {"Size", SI_RADIO, 0, 2, size_opts, .var = &cfg.size,
     .help = "Whole: all of the picture, as large as fits. Fill: no black edges, its sides are cut. Exact: its pixels as they are, or twice."},
#endif
#if VID_HSTX
    {"Smooth scaling", SI_BOOL, .var = &cfg.smooth, .help = "Films shown at twice their size: the pixels between are worked out, so that no steps show."},
#endif
#if !VID_TV
    {"Video CD modes", SI_BOOL, .var = &cfg.auto_mode,
     .help = "Video CD films in 720 \xC3\x97 576 at 50 Hz or 720 \xC3\x97 480: exact pixels, and even movement. Off: always 640 \xC3\x97 480 at 60 Hz."},
#endif
    {"Brightness", SI_INT, 0, 20, .var = &cfg.brightness, .help = "10: as recorded."},
    {"Contrast", SI_INT, 0, 20, .var = &cfg.contrast, .help = "10: as recorded."},
    {"Colour", SI_INT, 0, 20, .var = &cfg.colour, .help = "10: as recorded; 0: black and white."},
    {"FPS counter", SI_BOOL, .var = &cfg.show_fps, .help = "Pictures shown a second, top right."},
};
#if VID_HSTX || VID_TV
static bool on_crt(void) { return cfg.look.effect == VID_SCANLINES || cfg.look.effect == VID_GRILLE; }
static bool on_vhs(void) { return cfg.look.effect == VID_VHS; }
static const si_item_t effects[] = {
    {"Effect", SI_RADIO, 0, VID_EFFECTS - 1, effect_opts, .var = &cfg.look.effect,
     .help = "An old television: dark lines, with coloured columns too. Or a worn tape, with settings of its own."},
    {"Scanlines", SI_INT, 0, 10, .visible = on_crt, .var = &cfg.look.scanlines, .help = "How dark they are."},
    {"Colour smear", SI_INT, 0, 10, .visible = on_vhs, .var = &cfg.look.vhs.smear, .help = "How far the colours run to the right."},
    {"Faded colours", SI_INT, 0, 10, .visible = on_vhs, .var = &cfg.look.vhs.fade, .help = "0: as recorded."},
    {"Noise", SI_INT, 0, 10, .visible = on_vhs, .var = &cfg.look.vhs.noise, .help = "The grain over all of the picture."},
    {"Wobble", SI_INT, 0, 10, .visible = on_vhs, .var = &cfg.look.vhs.wobble, .help = "Lines that do not start one under the other."},
    {"Tracking errors", SI_INT, 0, 10, .visible = on_vhs, .var = &cfg.look.vhs.tracking,
     .help = "The band that climbs now and then, and the torn lines at the bottom. More: stronger, and more often."},
    {"Dropouts", SI_INT, 0, 10, .visible = on_vhs, .var = &cfg.look.vhs.dropouts, .help = "White dashes, where the tape has lost its coating."},
};
#endif
static const si_item_t sound[] = {
    {"Output", SI_RADIO, 0, AUDIO_COUNT - 1, audio_opts, NULL, audio_ok, .get = get_audio, .set = set_audio,
     .help = "Board: its own sound output, or a sound HAT if there is one. HDMI: through the picture's cable."},
    {"Volume", SI_INT, 0, 10, .var = &cfg.volume, .help = "Up and Down change it while a film plays."},
};
static const si_item_t playing[] = {
    {"After a film", SI_RADIO, 0, 2, after_opts, .var = &cfg.after, .help = "Next film: the one after it in its folder."},
    {"Go on where left", SI_BOOL, .var = &cfg.resume, .help = "The last film starts from where it was stopped."},
};
static void default_clocks(void) { cfg_default_clocks(); }
static const si_item_t system_items[] = {
    {"PSRAM", SI_RADIO, 0, COUNT(mem_mhz) - 1, mem_opts, NULL, psram_ok, .get = get_psram, .set = set_psram,
     .help = "Large films need it fast." CLOCK_HELP},
    {"Flash", SI_RADIO, 0, COUNT(mem_mhz) - 1, mem_opts, NULL, flash_ok, .get = get_flash, .set = set_flash,
     .help = "Little depends on it." CLOCK_HELP},
    {"Default clocks", SI_ACTION, .run = default_clocks, .help = "The board's own memory speeds, from the next start."},
    {"Welcome screen", SI_BOOL, .var = &cfg.welcome, .help = "The test card at power-on."},
    {"Clocks now", SI_INFO, .text = clocks_text, .help = "The processor, the PSRAM and the flash."},
    {"Version", SI_INFO, .text = version_text},
};
static const si_cat_t cats[] = {
    {"Picture", picture, COUNT(picture), NULL},
#if VID_HSTX || VID_TV
    {"Effects", effects, COUNT(effects), NULL},
#endif
    {"Sound", sound, COUNT(sound), NULL},
    {"Playing", playing, COUNT(playing), NULL},
    {"System", system_items, COUNT(system_items), NULL},
};

static void run_settings(void) {
    static const settings_ui_ctx_t ctx = {.board = BOARD, .version = FRANK_VERSION, .cats = cats, .ncats = COUNT(cats)};
    const int psram = cfg.psram_mhz, flash = cfg.flash_mhz;
    settings_ui_run(&ctx, 0);
    printf("settings: %s\n", cfg_save() ? "saved" : "NOT saved");
    snd_reopen();
    if (cfg.psram_mhz != psram || cfg.flash_mhz != flash) {
        printf("settings: new clocks, restarting\n");
        stdio_flush();
        frank_reboot_clean(false);
    }
}

/* ---- a film ---- */

#define BAR_MS 3000
#define SEEK_MS 250             /* several presses, one jump */

/* Until its end or B. NULL, or why it cannot be played. *next: path is the
 * next film to play. */
static const char *play(char *path, size_t n, bool *next) {
    *next = false;
    int64_t from = 0;
    if (cfg.resume && !strcmp(path, cfg.last) && cfg.last_s > 5) from = cfg.last_s * 1000000ll;
    vid_menus(false);
    const char *bad = player_open(path, from);
    if (bad) {
        printf("%s: %s\n", path, bad);
        vid_menus(true);
        return bad;
    }
    vid_black(false);
    playing_now = true;
    uint32_t colours[16];
    osd_palette(colours);
    vid_bar_palette(colours);
    const char *slash = strrchr(path, '/');
    osd_t o = {.name = slash ? slash + 1 : path, .length_s = (int)(player_movie()->length_us / 1000000)};
    osd_t shown = {0};
    ui_input_flush();
    uint32_t bar_until = ui_hal_ms() + BAR_MS, looked = 0, seek_at = 0, counted = 0;
    int64_t target = -1;        /* where a seek goes, before it is made */
    bool ended = false;
    char other[600];
    for (;;) {
        fw_poll();
        const pl_state_t s = player_step();
        const uint32_t now = ui_hal_ms();
        if (s == PL_ENDED) {
            ended = true;
            break;
        }
        if (now - looked < 10) continue;
        looked = now;
        if (fw_wanted(other, sizeof other)) {
            snprintf(path, n, "%s", other);
            *next = true;
            break;
        }
        uint32_t in = ui_input(NULL);
        if (ui_hal_char() == ' ') in |= UI_BTN_A;
        if (in & ~UI_BTN_MOUSE) bar_until = now + BAR_MS;
        if (in & UI_BTN_B) break;
        if (in & (UI_BTN_A | UI_BTN_START)) player_pause(!player_paused());
        if (in & UI_BTN_UP && cfg.volume < 10) cfg.volume++;
        if (in & UI_BTN_DOWN && cfg.volume > 0) cfg.volume--;
        const int by = (in & UI_BTN_RIGHT ? 10 : 0) - (in & UI_BTN_LEFT ? 10 : 0) + (in & UI_BTN_R ? 60 : 0) - (in & UI_BTN_L ? 60 : 0);
        if (by) {
            if (target < 0) target = player_at();
            target += by * 1000000ll;
            if (target < 0) target = 0;
            if (player_movie()->length_us && target > player_movie()->length_us) target = player_movie()->length_us;
            seek_at = now + SEEK_MS;
        }
        if (target >= 0 && (int32_t)(now - seek_at) >= 0) {
            player_seek(target);
            target = -1;
        }
        if (in & UI_BTN_MENU) {
            vid_bar_show(false);
            vid_text(NULL);
            player_park();
            vid_menus(true);
            run_settings();
            vid_menus(false);
            player_unpark();
            ui_input_flush();
            memset(&shown, 0, sizeof shown);
            continue;
        }
        /* the bar: a moment after each key, and while it stands still */
        const bool bar = player_paused() || target >= 0 || (int32_t)(bar_until - now) > 0;
        if (bar) {
            o.at_s = (int)((target >= 0 ? target : player_at()) / 1000000);
            o.volume = cfg.volume, o.paused = player_paused(), o.seeking = target >= 0;
            if (memcmp(&o, &shown, sizeof o)) osd_draw(&o, vid_bar), shown = o;
        }
        vid_bar_show(bar);
        if (now - counted >= 500) {
            counted = now;
            int fps;
            uint32_t lost;
            char t[16];
            player_rates(&fps, &lost);
            snprintf(t, sizeof t, "%d.%d", fps / 10, fps % 10);
            vid_text(cfg.show_fps ? t : NULL);
        }
    }
    vid_bar_show(false);
    vid_text(NULL);
    playing_now = false;
    const int at = (int)(player_at() / 1000000);
    player_close();
    vid_menus(true);
    if (!*next) {
        snprintf(cfg.last, sizeof cfg.last, "%.255s", path);
        cfg.last_s = ended ? 0 : at;
        if (ended && cfg.after == AFTER_REPEAT) *next = true;
        if (ended && cfg.after == AFTER_NEXT) *next = browser_next(path, n);
        cfg_save();
    }
    return NULL;
}

/* ---- */

void fw_ui_run(bool card) {
    static uint8_t bg[GFX_W * GFX_H] UI_PSRAM_BSS, back[GFX_W * GFX_H] UI_PSRAM_BSS;
    frank_console_add("play", c_play, "FILE: play it");
    frank_console_add("flat", c_flat, "FILE: play it as fast as it goes");
    frank_console_add("st", c_stats, "the player's counters");
    frank_console_add("fx", c_fx, "[0..3]: the effect (off, scanlines, grille, VHS); with cfg scanlines, vhs_...: how it looks, taken now");
    frank_console_add("seek", c_seek, "SECONDS: go there");
    fw_inject_init();
    ui_set_buffers(bg, back);
    ui_init();
    theme_load_palette();
    vid_menus(true);
    cfg_boot_ok();
    const char *notice = clocks_reverted ? "The clocks chosen did not work: back to the safe ones" : NULL;
    if ((cfg.welcome || notice) && welcome_run(BOARD, FRANK_VERSION, clocks_text(), notice)) run_settings();

    static char path[600];
    snprintf(path, sizeof path, "%s", cfg.last);
    const char *note = card ? NULL : "No SD card: put one in and restart";
    for (;;) {
        if (browser_run(BOARD, FRANK_VERSION, path, sizeof path, note) == BROWSER_MENU) {
            run_settings();
            note = NULL;
            continue;
        }
        bool next;
        do note = play(path, sizeof path, &next);
        while (!note && next);
    }
}
