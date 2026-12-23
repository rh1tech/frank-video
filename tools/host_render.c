/*
 * frank-video — the menu screens rendered on the desktop, through the same
 * drawing code as the firmware, to PPM files (tools/host_render.sh makes
 * PNGs of them). $SHOT: a picture, raw
 * yuv420p of 640x360, for the browser.
 *
 *   host_render OUT_DIR
 *
 * FN_PIO=1 shows the colours of the PIO output (the DC-balanced levels).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui/browser_view.h"
#include "ui/osd.h"
#include "ui/settings_ui.h"
#include "ui/ui_core.h"
#include "ui/welcome.h"

/* ---- ui_hal on the desktop ---- */

static uint8_t fb[UI_SCREEN_W * UI_SCREEN_H];
static uint32_t pal_shown[256];
static uint32_t ms;
static int pio;
static const char *out_dir;

/* a scripted run: buttons held over frames, the screen saved at others */
typedef struct {
    int frame;
    uint32_t buttons;   /* held from this frame on */
    const char *dump;   /* or the screen saved as this */
} step_t;
static const step_t *script;
static int frame;
static uint32_t held_now;

static void write_ppm(const char *name) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s%s.ppm", out_dir, name, pio ? "_pio" : "");
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", UI_SCREEN_W, UI_SCREEN_H);
    for (int i = 0; i < UI_SCREEN_W * UI_SCREEN_H; i++) {
        const uint32_t c = ui_hal_quantize(pal_shown[fb[i]]);
        fputc((int)(c >> 16 & 255), f), fputc((int)(c >> 8 & 255), f), fputc((int)(c & 255), f);
    }
    fclose(f);
    printf("%s\n", p);
}

uint8_t *ui_hal_fb(void) { return fb; }
void ui_hal_wait_vblank(void) {
    ms += 16;
    frame++;
    for (const step_t *st = script; st && st->frame >= 0; st++) {
        if (st->frame != frame) continue;
        if (st->dump) write_ppm(st->dump);
        else held_now = st->buttons;
    }
}
void ui_hal_pace(void) {}
void ui_hal_palette(const uint32_t *rgb) { memcpy(pal_shown, rgb, sizeof pal_shown); }
uint32_t ui_hal_ms(void) { return ms; }
uint32_t ui_hal_buttons(void) { return held_now; }
bool ui_hal_kbd_hints(void) { return getenv("KBD") != NULL; }
bool ui_hal_text_crisp(void) { return getenv("CVBS") != NULL; }
bool ui_hal_mouse(int *x, int *y, uint32_t *b) { return (void)x, (void)y, (void)b, false; }
void ui_hal_audio(const int16_t *s, int n) { (void)s, (void)n; }
int ui_hal_char(void) { return 0; }
int ui_hal_key_pressed(void) { return 0; }
bool ui_hal_key_held(uint8_t k) { (void)k; return false; }
uint32_t ui_hal_pad_raw(int d, int p) { (void)d, (void)p; return 0; }
uint32_t ui_hal_quantize(uint32_t c) {
    uint32_t out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int v = (c >> sh) & 255;
        v = pio ? ui_balanced_level(v) : v;
        out |= (uint32_t)v << sh;
    }
    return out;
}

static void run(const step_t *s) {
    script = s;
    frame = 0;
    held_now = 0;
}

/* ---- pages to look at (the firmware's are src/fw/'s) ---- */

static int v_size, v_smooth = 1, v_fps, v_b = 10, v_c = 10;
static const char *const size_opts[] = {"Whole", "Fill the screen", "Exact pixels"};
static const si_item_t picture[] = {
    {"Size", SI_RADIO, 0, 2, size_opts, .var = &v_size, .help = "Whole: all of the picture, as large as fits."},
    {"Smooth scaling", SI_BOOL, .var = &v_smooth, .help = "Small films: the pixels between are worked out."},
    {"Brightness", SI_INT, 0, 20, .var = &v_b, .help = "10: as recorded."},
    {"Contrast", SI_INT, 0, 20, .var = &v_c, .help = "10: as recorded."},
    {"FPS counter", SI_BOOL, .var = &v_fps, .help = "Pictures a second, top right."},
};
static const si_cat_t cats[] = {{"Picture", picture, 5, NULL}, {"Sound", picture, 2, NULL}, {"Playing", picture, 3, NULL}, {"System", picture, 1, NULL}};

static const bv_entry_t files[] = {
    {"..", BV_UP, 0}, {"cartoons", BV_DIR, 0}, {"old television", BV_DIR, 0}, {"castle_on_the_m2.mpg", BV_FILE, 2848768},
    {"sample.mpg", BV_FILE, 41231360}, {"A film with quite a long name (1936).mpg", BV_FILE, 1531231360}};
static const bv_entry_t *entry(int i) { return &files[i]; }

int main(int argc, char **argv) {
    out_dir = argc > 1 ? argv[1] : ".";
    pio = getenv("FN_PIO") != NULL;
    ui_init();
    ui_set_buffers(calloc(1, 640 * 480), calloc(1, 640 * 480));

    static const step_t s_welcome[] = {{40, 0, "welcome"}, {60, UI_BTN_A, NULL}, {-1, 0, NULL}};
    run(s_welcome);
    welcome_run("M2", "2.00", "504 / 168 / 126 MHz", NULL);

    static const step_t s_settings[] = {
        {30, UI_BTN_A, NULL}, {32, 0, NULL}, {34, UI_BTN_DOWN, NULL}, {36, 0, NULL}, {60, 0, "settings"},
        {62, UI_BTN_B, NULL}, {64, 0, NULL}, {66, UI_BTN_B, NULL}, {68, 0, NULL}, {-1, 0, NULL}};
    run(s_settings);
    static const settings_ui_ctx_t ctx = {.board = "M2", .version = "2.00", .cats = cats, .ncats = 4};
    settings_ui_run(&ctx, 0);

    static uint8_t yuv[640 * 360 * 3 / 2];
    static thumb_t th;
    FILE *f = getenv("SHOT") ? fopen(getenv("SHOT"), "rb") : NULL;
    if (f && fread(yuv, 1, sizeof yuv, f) == sizeof yuv) thumb_make(&th, yuv, yuv + 640 * 360, yuv + 640 * 360 * 5 / 4, 640, 640, 360, 1000);
    if (f) fclose(f);
    static const bv_info_t info = {{"0:07", "640 \xC3\x97 360, 29.97 pictures a second", "Stereo sound, 48 kHz, 224 kb/s", "3.0 Mb/s"}, ""};
    const bv_t v = {.path = "SD / video", .entry = entry, .count = 6, .sel = 3, .info = &info, .thumb = &th};
    theme_load_palette();
    for (int i = 0; i < 88; i++) pal_set(ART_BASE + i, th.rgb[i]);
    gfx_target(ui_back);
    page_draw("M2", "2.00");
    bv_draw_list(&v), bv_draw_detail(&v), bv_draw_footer(&v);
    ui_show(256);
    ui_present();
    write_ppm("browser");

    static uint8_t bar[48][320];
    uint32_t c[16];
    const osd_t o = {.at_s = 754, .length_s = 5025, .volume = 7, .name = "castle_on_the_m2.mpg"};
    osd_draw(&o, bar);
    osd_palette(c);
    pal_begin();
    memset(fb, 0, sizeof fb);
    for (int i = 0; i < 16; i++) pal_shown[i] = c[i];
    for (int y = 0; y < 48; y++)
        for (int x = 0; x < 640; x++) fb[(416 + y) * 640 + x] = x & 1 ? bar[y][x / 2] & 15 : bar[y][x / 2] >> 4;
    write_ppm("bar");
    return 0;
}
