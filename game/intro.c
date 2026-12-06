/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "intro.h"

#include "common.h"
#include "display.h"
#include "fsutil.h"
#include "gfx.h"
#include "glview.h"
#include "image.h"
#include "movie.h"
#include "plat.h"
#include "rfm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game's pictures of the start and its gamma fades (intro.h; spec_pc_video 1.7, 4.7, 9.9). Written from the spec's
   prose: the sub_ numbers are landmarks only. */

/* Test word "introshots" (autotest.txt, never on the console's own): the fades' frames measured (the screen's centre
   read back) and four of them written as TGA pictures into the port's folder (intro_fade_N.tga). */
static int g_test, g_test_shots;
static void (*g_test_log)(const char *line);
static float g_test_next = 0.25f, g_test_sample;
static char g_test_line[400];
static size_t g_test_len;

void intro_test(int on) {
    g_test = on;
}

static void test_frame(float level) {
    int w = (int)display_screen_w(), h = (int)display_screen_h();
    uint8_t px[4];
    glview_flush();
    /* The centre pixel at each tenth of the fade. */
    if (level >= g_test_sample && gfx_read_pixels(w / 2, h / 2, 1, 1, px) && g_test_len < sizeof(g_test_line) - 40) {
        g_test_len += (size_t)snprintf(g_test_line + g_test_len, sizeof(g_test_line) - g_test_len, " %.2f:%d,%d,%d", (double)level, px[0], px[1], px[2]);
        while (g_test_sample <= level) g_test_sample += 0.1f;
    }
    if (g_test_shots < 4 && level >= g_test_next) {
        uint8_t *rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u + 18u);
        if (rgba && gfx_read_pixels(0, 0, w, h, rgba + 18)) {
            /* A TGA of 32 bits, rows from the bottom (as read back), BGRA. */
            char path[PATH_CAP];
            size_t i, n = (size_t)w * (size_t)h;
            memset(rgba, 0, 18);
            rgba[2] = 2;
            rgba[12] = (uint8_t)w, rgba[13] = (uint8_t)(w >> 8), rgba[14] = (uint8_t)h, rgba[15] = (uint8_t)(h >> 8);
            rgba[16] = 32, rgba[17] = 8;
            for (i = 0; i < n; i++) {
                uint8_t *p = rgba + 18 + i * 4, t = p[0];
                p[0] = p[2], p[2] = t;
            }
            snprintf(path, sizeof(path), "%s/intro_fade_%d.tga", plat_port_dir(), g_test_shots);
            write_file(path, rgba, n * 4u + 18u);
            if (g_test_len < sizeof(g_test_line) - 40)
                g_test_len += (size_t)snprintf(g_test_line + g_test_len, sizeof(g_test_line) - g_test_len, " [picture %d at %.2f]", g_test_shots, (double)level);
        }
        free(rgba);
        g_test_shots++;
        g_test_next = g_test_shots < 3 ? 0.25f * (float)(g_test_shots + 1) : 1.0f;
    }
}

/* The level of a gamma table as a multiplier: 0 black, 2 identity; the others are never faded to (spec 1.7). */
static float table_level(int table) {
    return table == 0 ? 0.0f : 1.0f;
}

/* One frame of the picture at ramp level `level` (0 black .. 1 as drawn). */
static void fade_frame(void (*draw)(void *ctx), void *ctx, float level) {
    glview_begin();
    if (draw) draw(ctx);
    if (level < 1.0f) {
        /* The ramp's level over the whole screen: the picture times `level` (black over it at 1 - level). */
        int a = (int)((1.0f - (level < 0.0f ? 0.0f : level)) * 255.0f + 0.5f);
        glview_rect(0.0f, 0.0f, display_screen_w(), display_screen_h(), RGBA8(0, 0, 0, a));
    }
    if (g_test) test_frame(level);
    glview_swap();
}

void intro_fade(int from, int to, float seconds, void (*draw)(void *ctx), void *ctx) {
    float a = table_level(from), b = table_level(to);
    uint64_t t0;
    int frames = 0;
    /* A window: the game changes no ramp (sub_604420). */
    if (display_keys()->windowed) return;
    t0 = thread_now_us();
    g_test_sample = 0.0f;
    g_test_len = 0;
    if (seconds > 0.0f) {
        while (1) {
            /* Each entry of the ramp at a + (b - a) x t / seconds (sub_604420), its last one the target; nothing is read
               meanwhile (the game's loop only sets the ramp). */
            float t = (float)(thread_now_us() - t0) * 1e-6f;
            if (t >= seconds) break;
            fade_frame(draw, ctx, a + (b - a) * (t / seconds));
            frames++;
        }
    }
    fade_frame(draw, ctx, b);
    if (g_test && g_test_log) {
        char line[480];
        snprintf(line, sizeof(line), "introshots: fade %d->%d in %.2f s, %d frames; centre pixel (level:r,g,b)%s", from, to, (double)seconds, frames + 1,
                 g_test_line);
        g_test_log(line);
    }
}

void intro_picture(unsigned tex, int img_w, int img_h) {
    /* sub_510830 (spec_affichage_restes 1.3): the picture's top left corner, 1024 pixels at most each way, copied into
       the 1024 x 1024 texture SBUF, drawn over the zone (Xz, Yz, Wz, Hz) with the texture's coordinates 0 .. (w - 0.5) /
       1024 and (h - 0.5) / 1024, white. Direct3D 9's corners at Xz - 0.5 are the pixels' edges: the port's edges are
       at the integers. The port keeps the picture in its own texture: the same texels, the same coordinates. */
    const UiZone *z = display_zone();
    float w = (float)(img_w < 1024 ? img_w : 1024), h = (float)(img_h < 1024 ? img_h : 1024);
    if (!tex || img_w <= 0 || img_h <= 0) return;
    glview_draw_sub(tex, (float)z->x, (float)z->y, (float)z->w, (float)z->h, 0.0f, 0.0f, (w - 0.5f) / (float)img_w, (h - 0.5f) / (float)img_h,
                    0xFFFFFFFFu);
}

typedef struct Still {
    unsigned tex;
    int w, h;
} Still;

static void still_draw(void *ctx) {
    const Still *s = (const Still *)ctx;
    intro_picture(s->tex, s->w, s->h);
}

static int any_key(void) {
    unsigned char down[256];
    int k;
    plat_keys(down);
    for (k = 1; k < 256; k++)
        if (down[k]) return 1;
    return 0;
}

int intro_still(const char *root, const char *name, float seconds, int skippable) {
    char path[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    Image im;
    Still s;
    GlTex tex;
    uint64_t t0;
    int k, found = root && find_ci(root, name, path, sizeof(path));
    if (!found && root) {
        /* The name as given (the game folder), then OptionsDir + the name (sub_510510 twice). */
        char rel[128], dir[PATH_CAP];
        size_t n;
        rfm_config_value(root, "OptionsDir", "UIData\\", rel, sizeof(rel));
        n = strlen(rel);
        while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
        found = resolve_from(root, rel, dir, sizeof(dir)) && find_ci(dir, name, path, sizeof(path));
    }
    if (!found || !read_file(path, &data, &size)) return 0;
    memset(&im, 0, sizeof(im));
    if (!image_decode(path, data, size, &im)) {
        free(data);
        return 0;
    }
    free(data);
    tex = glview_upload_rgba(im.rgba, im.width, im.height, 0);
    s.w = im.width, s.h = im.height;
    image_free(&im);
    if (!tex.tex) return 0;
    /* Over the interface's zone, stretched, as the game draws a full picture (intro_picture). */
    s.tex = tex.tex;
    /* The ramp at black at once, the picture drawn and presented twice under it (both of the display's pictures), then
       the fade from black in 0.25 s; in a window none of that darkens. */
    for (k = 0; k < 2; k++) {
        display_limit_screen();
        fade_frame(still_draw, &s, display_keys()->windowed ? 1.0f : 0.0f);
    }
    intro_fade(0, 2, 0.25f, still_draw, &s);
    /* Then the picture's own time from the fade's end (the game reads the keyboard all along when it may be cut). */
    t0 = thread_now_us();
    while ((float)(thread_now_us() - t0) * 1e-6f < seconds) {
        if (skippable) {
            PlatPad pad;
            memset(&pad, 0, sizeof(pad));
            plat_pad_read(&pad);
            if (any_key()) break;
        }
        thread_sleep_us(10000);
    }
    glview_free_tex(tex.tex);
    return 1;
}

void intro_start(const char *root, void (*log)(const char *line)) {
    static int read_once;
    uint64_t t0 = thread_now_us();
    int legal = 0, title;
    char line[160];
    g_test_log = log;
    if (!read_once) {
        /* The start's videos first (ISILogo.bik, then the rFm's own or PreGame.bik: movie.c), whatever Play Movies. */
        movie_init(root, log);
        movie_intro();
        legal = intro_still(root, "LegalNotice.jpg", 0.1f, 1);
        read_once = 1;
    }
    /* The game's title at each reading of the menus (sub_510C10, spec_affichage_restes 2): 0 s when the publisher's check
       of the installation, made once a run, says it is checked, 4.5 s otherwise. The port has no such check and runs on
       the player's own installation: the checked case, 0 s. None is installed. */
    title = intro_still(root, "Gametitle.jpg", INTRO_TITLE_SECONDS_CHECKED, 0);
    if (log) {
        snprintf(line, sizeof(line), "intro: LegalNotice.jpg %s, Gametitle.jpg %s, %.2f s (fades %s)",
                 legal ? "shown" : "absent", title ? "shown" : "absent", (double)(thread_now_us() - t0) * 1e-6,
                 display_keys()->windowed ? "none: WindowedMode=1" : "from black in 0.25 s");
        log(line);
    }
}
