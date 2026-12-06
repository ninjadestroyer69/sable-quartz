/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "loadbar.h"

#include "common.h"
#include "display.h"
#include "fsutil.h"
#include "gfx.h"
#include "glview.h"
#include "image.h"
#include "intro.h"
#include "plat.h"
#include "rfm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game's loading screen (loadbar.h; spec_affichage_restes 1). Written from the spec's prose: the sub_ numbers are
   landmarks only. */

static struct {
    int on;               /* between loadbar_begin and loadbar_end */
    char scn[PATH_CAP];   /* the scene file */
    int total;            /* N: the scene's MeshFile lines */
    int files, meshes;    /* the scene files opened, the meshes loaded: c = files + meshes */
    int scene;            /* the scene's callback is set (sub_5E8B00) */
    uint64_t last;        /* the callback's clock: started at the first picture and at each one after */
    unsigned color;       /* Loading Bar Color, 0xRRGGBB */
    GlTex tex;            /* the picture, kept until loadbar_end (see loadbar_port_frame) */
    int img_w, img_h;
    int have;             /* the game holds the picture (0 once let go at 1) */
    int vehicles, vehicle;/* n, k */
    float shown;          /* the fraction of the last picture presented, < 0 none */
    /* What the load showed (log.txt). */
    int pictures, port_frames;
    char file[96];
} g_lb;

/* Test word "loadshots" (autotest.txt, never on the console's own): each picture of the game written as a TGA into the
   port's folder (loadbar_NN.tga), the first 16 of a run. */
static int g_test, g_test_n;

void loadbar_test(int on) {
    g_test = on;
}

static void test_shot(void) {
    int w = (int)display_screen_w(), h = (int)display_screen_h();
    uint8_t *rgba;
    if (!g_test || g_test_n >= 16 || w <= 0 || h <= 0) return;
    glview_flush();
    rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u + 18u);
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
        snprintf(path, sizeof(path), "%s/loadbar_%02d.tga", plat_port_dir(), g_test_n);
        write_file(path, rgba, n * 4u + 18u);
    }
    free(rgba);
    g_test_n++;
}

static int (*g_theme_draw)(float fraction);

void loadbar_set_theme(int (*draw_fn)(float fraction)) {
    g_theme_draw = draw_fn;
}

int loadbar_picture(unsigned *tex, int *w, int *h) {
    *tex = g_lb.tex.tex;
    *w = g_lb.img_w;
    *h = g_lb.img_h;
    return g_lb.on && g_lb.tex.tex != 0;
}

void loadbar_begin(void) {
    memset(&g_lb, 0, sizeof(g_lb));
    g_lb.on = 1;
    g_lb.shown = -1.0f;
    g_lb.color = 0xFF9900u;
}

void loadbar_end(void) {
    if (g_lb.tex.tex) glview_free_tex(g_lb.tex.tex);
    g_lb.tex.tex = 0;
    g_lb.have = 0;
    g_lb.on = 0;
}

/* The picture of the scene: its file's path in capitals cut at its last '.', then _LOADING and .JPG, .BMP, .TGA in that
   order; the first that loads (the folders of the card are without case: find_ci). */
static void load_picture(void) {
    static const char *const ext[3] = {".JPG", ".BMP", ".TGA"};
    char base[PATH_CAP], dir[PATH_CAP], name[PATH_CAP], path[PATH_CAP];
    const char *slash;
    char *dot;
    int k;
    if (g_lb.tex.tex) glview_free_tex(g_lb.tex.tex);
    g_lb.tex.tex = 0;
    g_lb.have = 0;
    g_lb.file[0] = 0;
    str_copy(base, sizeof(base), g_lb.scn);
    dot = strrchr(base, '.');
    if (dot) *dot = 0;
    slash = strrchr(base, '/');
    if (!slash) slash = strrchr(base, '\\');
    if (!slash) return;
    parent_of(g_lb.scn, dir, sizeof(dir));
    for (k = 0; k < 3; k++) {
        uint8_t *data = 0;
        size_t size = 0;
        Image im;
        snprintf(name, sizeof(name), "%s_LOADING%s", slash + 1, ext[k]);
        if (!find_ci(dir, name, path, sizeof(path)) || !read_file(path, &data, &size)) continue;
        memset(&im, 0, sizeof(im));
        if (image_decode_plain(path, data, size, &im)) {
            /* Interface memory (the GPU budget of the console holds it apart from the track's). */
            int was = glview_mem_category(GLM_UI);
            g_lb.tex = glview_upload_rgba(im.rgba, im.width, im.height, 0);
            glview_mem_category(was);
            g_lb.img_w = im.width;
            g_lb.img_h = im.height;
            image_free(&im);
        }
        free(data);
        if (g_lb.tex.tex) {
            const char *s = strrchr(path, '/');
            str_copy(g_lb.file, sizeof(g_lb.file), s ? s + 1 : path);
            g_lb.have = 1;
            return;
        }
    }
}

/* The picture at fraction f: the picture over the zone, a white frame, the bar. x0 = Xz + trunc(0.05 Wz), y0 = Yz +
   trunc(0.92 Hz), its length trunc(0.9 Wz), its height trunc(0.02 Hz), filled over trunc(length x f). */
static void paint(float f) {
    const UiZone *z = display_zone();
    int x0 = z->x + (int)(0.05 * (double)z->w), y0 = z->y + (int)(0.92 * (double)z->h);
    int l = (int)((double)z->w * 0.9), h = (int)((double)z->h * 0.02);
    int fill = (int)((double)l * (double)f);
    unsigned white = RGBA8(255, 255, 255, 255);
    unsigned bar = RGBA8((g_lb.color >> 16) & 0xFF, (g_lb.color >> 8) & 0xFF, g_lb.color & 0xFF, 255);
    float a = (float)(x0 - 3), b = (float)(y0 - 3), x1 = (float)(x0 + l + 2), y1 = (float)(y0 + h + 2);
    intro_picture(g_lb.tex.tex, g_lb.img_w, g_lb.img_h);
    /* Four white segments on the pixels' centres, each lighting its first pixel and not its last (Direct3D 9's lines):
       the outline of one pixel of the rectangle (a, b) .. (x1, y1), corners included. */
    glview_rect(a, b, x1 - a + 1.0f, 1.0f, white);
    glview_rect(a, y1, x1 - a + 1.0f, 1.0f, white);
    glview_rect(a, b, 1.0f, y1 - b + 1.0f, white);
    glview_rect(x1, b, 1.0f, y1 - b + 1.0f, white);
    /* The bar: the rectangle cleared to the colour as it is (no blend). */
    if (fill > 0 && h > 0) glview_rect((float)x0, (float)y0, (float)fill, (float)h, bar);
}

/* One picture of the load (sub_48FC10): painted and presented through Max Framerate; nothing without a picture. Then,
   below 1, a turn of the window's messages with the loop's sleep; at 1 the picture is let go (its texture kept for the
   port's frames until loadbar_end). */
static void draw(float f) {
    if (g_theme_draw) {
        /* A menu theme draws the load's screen (loadbar_set_theme); one that fails gives the game's picture back. */
        int themed;
        glview_begin();
        themed = g_theme_draw(f);
        if (!themed && g_lb.have) paint(f);
        test_shot();
        display_limit_screen();
        glview_swap();
        g_lb.shown = f;
        g_lb.pictures++;
    } else if (g_lb.have) {
        glview_begin();
        paint(f);
        test_shot();
        display_limit_screen();
        glview_swap();
        g_lb.shown = f;
        g_lb.pictures++;
    }
    if (f < 1.0f) {
        /* The input read (at no time step) and a turn of the window's messages with the loop's sleep. */
        PlatPad pad;
        memset(&pad, 0, sizeof(pad));
        plat_pad_read(&pad);
        display_loop_sleep(plat_focus());
    } else {
        g_lb.have = 0;
    }
}

void loadbar_scene_start(const char *scn_path, int meshfiles) {
    if (!g_lb.on) return;
    str_copy(g_lb.scn, sizeof(g_lb.scn), scn_path ? scn_path : "");
    g_lb.total = meshfiles;
    g_lb.files = g_lb.meshes = 0;
    g_lb.scene = 1;
}

/* The callback's fraction (sub_5C95F0): min(0.8 x c / N, 0.8); N = 0 gives 0.8. */
static float scene_fraction(void) {
    int c = g_lb.files + g_lb.meshes;
    double f = g_lb.total > 0 ? (double)c / (double)g_lb.total * (double)0.8f : 1e30;
    return f > (double)0.8f ? 0.8f : (float)f;
}

void loadbar_scene_file(void) {
    const Rfm *rfm = rfm_current();
    if (!g_lb.on || !g_lb.scene) return;
    g_lb.files++;
    /* The colour from the rFm in use (atol of the value), 0xFF9900 without the key; then the picture. */
    g_lb.color = rfm && rfm->has_loading_bar_color ? (unsigned)rfm->loading_bar_color & 0xFFFFFFu : 0xFF9900u;
    load_picture();
    g_lb.last = thread_now_us();
    draw(scene_fraction());
}

void loadbar_scene_meshes(int loaded) {
    uint64_t now;
    if (!g_lb.on || !g_lb.scene || loaded <= g_lb.meshes) return;
    g_lb.meshes = loaded;
    /* A picture only when more than a second has passed since the last (1 / the callback's rate, 1 a second). */
    now = thread_now_us();
    if (now - g_lb.last <= 1000000u) return;
    g_lb.last = now;
    draw(scene_fraction());
}

void loadbar_scene_end(void) {
    if (!g_lb.on) return;
    g_lb.scene = 0;
    draw(0.8f);
}

void loadbar_vehicles_start(int n) {
    if (!g_lb.on) return;
    g_lb.vehicles = n;
    g_lb.vehicle = 0;
    draw(0.8f);
}

void loadbar_vehicle(void) {
    double f;
    if (!g_lb.on || g_lb.vehicles <= 0) return;
    g_lb.vehicle++;
    /* k / n x 0.19999998807907104 + 0.800000011920929 (the game's single floats): exactly 1 at k = n. */
    f = (double)g_lb.vehicle / (double)g_lb.vehicles * (double)0.19999998807907104f + (double)0.800000011920929f;
    draw((float)f);
}

void loadbar_finish(void) {
    if (!g_lb.on) return;
    g_lb.vehicles = 0;
    draw(1.0f);
}

void loadbar_port_frame(void) {
    if (!g_lb.on) return;
    glview_begin();
    /* The last picture again: the one the game's screen still shows (a menu theme's own, when one draws the load). */
    if (g_theme_draw && g_lb.shown >= 0.0f && g_theme_draw(g_lb.shown)) {
    } else if (g_lb.tex.tex && g_lb.shown >= 0.0f) paint(g_lb.shown);
    display_limit_screen();
    glview_swap();
    g_lb.port_frames++;
}

void loadbar_report(char *out, unsigned cap) {
    if (!cap) return;
    snprintf(out, cap, "loadbar: %s, colour 0x%06X, %d MeshFile lines, %d scene files, %d meshes, %d cars, %d pictures, %d frames of the port",
             g_lb.file[0] ? g_lb.file : "no picture (nothing drawn, as the game)", g_lb.color, g_lb.total, g_lb.files, g_lb.meshes,
             g_lb.vehicle, g_lb.pictures, g_lb.port_frames);
}
