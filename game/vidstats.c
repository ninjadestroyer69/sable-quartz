/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "vidstats.h"

#include "display.h"
#include "gfx.h"
#include "glview.h"
#include "plat.h"
#include "race.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game's frame counter and texture memory gauge (vidstats.h; spec_affichage_restes 5). Written from the spec's
   prose: the sub_ numbers are landmarks only. */

/* The counter's font: ARIAL.TTF 12 points, weight 800, white on black, the characters 32 .. 57 only (flag 0x80000: a
   picture of 256 x 64, a quarter of the 256 x 256 of a font of 20 points at most). */
#define FONT_POINTS 12
#define FONT_WEIGHT 800
#define FONT_LAST 58
#define FONT_W 256
#define FONT_H 64

static struct {
    /* The counter (sub_48D840): made (0 until the first frame of a scene), its mode (0 hidden, 2 the frames a second;
       1 and 3 exist in the game but nothing chooses them), its frames, its clock, its text, its place. */
    int made, mode, frames;
    uint64_t t0;
    char text[16];
    int x, y;
    float lo, hi; /* the least and the most frames of a second, kept, never shown */
    /* Ctrl+F: the count of states, the gauge shown, the keys at the last frame. */
    int e, gauge;
    unsigned char was_f;
    /* The gauge: the memory the GPU could give at the start, the textures and buffers made seen so far. */
    uint64_t m0;
    unsigned made_seen;
    /* The font: its texture (made at the first text drawn on a machine that has the system's text). */
    int font_tried;
    GlTex font;
    PlatTtfAtlas cells;
    float last_clock;
    int presses;
} g_vs;

void vidstats_init(void) {
    memset(&g_vs, 0, sizeof(g_vs));
    g_vs.m0 = gfx_mem_free();
    g_vs.made_seen = glview_made_count();
}

void vidstats_scene_start(void) {
    g_vs.made = 0;
}

void vidstats_restart(void) {
    g_vs.e = 0;
}

/* The counter's mode (sub_48D990): its clock started again, its least and most set back, its frames to 0; mode 2 at
   x = trunc(Xz + Wz / 1024 x 992) (modes 1 and 3: x 900). Its text stays as it was. */
static void set_mode(int mode) {
    const UiZone *z = display_zone();
    double sx = (double)z->w * 0.0009765625;
    g_vs.mode = mode;
    g_vs.t0 = thread_now_us();
    g_vs.lo = 1073741800.0f;
    g_vs.hi = 0.0f;
    g_vs.frames = 0;
    if (mode == 2) g_vs.x = (int)(sx * 992.0 + (double)z->x);
    else if (mode == 1 || mode == 3) g_vs.x = (int)(sx * 900.0 + (double)z->x);
}

/* The font's texture (sub_5E2160): each texel of the system's picture of the characters: the background's colour
   (black) transparent black, the text's colour (white) opaque white, any other (a smoothed edge) its colour with the
   alpha 0.59 G + 0.30 R + 0.11 B. */
static void make_font(void) {
    uint8_t *rgba;
    int i, n;
    g_vs.font_tried = 1;
    if (!plat_ttf_atlas("ARIAL", FONT_POINTS, FONT_WEIGHT, FONT_W, FONT_H, FONT_LAST, &g_vs.cells)) return;
    n = g_vs.cells.w * g_vs.cells.h;
    rgba = (uint8_t *)malloc((size_t)n * 4u);
    if (rgba) {
        for (i = 0; i < n; i++) {
            const uint8_t *p = g_vs.cells.bgrx + (size_t)i * 4u;
            uint8_t *q = rgba + (size_t)i * 4u;
            unsigned b = p[0], g = p[1], r = p[2];
            q[0] = (uint8_t)r, q[1] = (uint8_t)g, q[2] = (uint8_t)b;
            if (!r && !g && !b) q[3] = 0;
            else if (r == 255 && g == 255 && b == 255) q[3] = 255;
            else {
                double a = (double)g * (double)0.59f + (double)r * (double)0.3f + (double)b * 0.11;
                q[3] = (uint8_t)(a > 255.0 ? 255 : (int)a);
            }
        }
        g_vs.font = glview_upload_rgba(rgba, g_vs.cells.w, g_vs.cells.h, 0);
        free(rgba);
    }
    free(g_vs.cells.bgrx);
    g_vs.cells.bgrx = 0;
}

/* The text (sub_5E3FF0 with the place in pixels): each character's cell from (x + 0.5, y + 0.5) of Direct3D 9, the
   pixels' edge one pixel on in the port, its size times (Wz / 1024, Hz / 768), white; the pen on by trunc(cell's width x
   Wz / 1024). Characters outside 32 .. 57 draw nothing. */
static void draw_text(const char *s, int x, int y) {
    const UiZone *z = display_zone();
    float sx = (float)z->w * 0.0009765625f, sy = (float)z->h * 0.0013020834f;
    int pen = x;
    if (!g_vs.font_tried) make_font();
    if (!g_vs.font.tex) return;
    for (; *s; s++) {
        int c = (unsigned char)*s;
        float u0, v0, w, h;
        if (c < 32 || c >= g_vs.cells.last) continue;
        w = (float)g_vs.cells.cell[c].w;
        h = (float)g_vs.cells.cell[c].h;
        u0 = (float)g_vs.cells.cell[c].x / (float)g_vs.cells.w;
        v0 = (float)g_vs.cells.cell[c].y / (float)g_vs.cells.h;
        glview_draw_sub(g_vs.font.tex, (float)pen + 1.0f, (float)y + 1.0f, w * sx, h * sy, u0, v0, u0 + w / (float)g_vs.cells.w,
                        v0 + h / (float)g_vs.cells.h, 0xFFFFFFFFu);
        pen += (int)(w * sx);
    }
}

/* The gauge (sub_602890, sub_5FF5E0): four rectangles cleared on the screen W x H from its origin, with the place's
   fractions 0.004 and 0.005: black (trunc(0.004 W), trunc(0.005 H), trunc(0.0834 W), trunc(0.02 H)), white (trunc(0.006
   W), trunc(0.007 H), trunc(0.08 W), trunc(0.01 H)), the bar over the white one's height from its left, trunc(m / m0 x
   0.08 x W) long, green while the engine never emptied its textures (the port never does: yellow after one, red after
   two in the game), and red (left of the white, trunc(0.0178 H), its width, trunc(0.004 H)) when a texture or a buffer
   was made since the last frame. Single floats times doubles, truncated toward zero. */
static void gauge(void) {
    double w = display_screen_w(), h = display_screen_h();
    double fx = (double)0.004f, fy = (double)0.005f;
    int l1 = (int)(w * fx), t1 = (int)(h * fy);
    int r1 = l1 + (int)(w * (double)0.0834f), b1 = t1 + (int)(h * (double)0.02f);
    int l2 = (int)((fx + (double)0.002f) * w), t2 = (int)((fy + (double)0.002f) * h);
    int r2 = l2 + (int)(w * (double)0.08f), b2 = t2 + (int)(h * (double)0.01f);
    int t4 = (int)((fy + (double)0.0128f) * h), b4 = t4 + (int)(h * (double)0.004f);
    uint64_t m = gfx_mem_free();
    unsigned made = glview_made_count();
    int r3 = l2 + (int)(g_vs.m0 ? (double)m / (double)g_vs.m0 * (double)0.08f * w : 0.0);
    glview_rect((float)l1, (float)t1, (float)(r1 - l1), (float)(b1 - t1), RGBA8(0, 0, 0, 255));
    glview_rect((float)l2, (float)t2, (float)(r2 - l2), (float)(b2 - t2), RGBA8(255, 255, 255, 255));
    if (r3 > l2) glview_rect((float)l2, (float)t2, (float)(r3 - l2), (float)(b2 - t2), RGBA8(0, 255, 0, 255));
    if (made != g_vs.made_seen) glview_rect((float)l2, (float)t4, (float)(r2 - l2), (float)(b4 - t4), RGBA8(255, 0, 0, 255));
    g_vs.made_seen = made;
}

void vidstats_frame(void) {
    unsigned char down[256];
    float clock = race_clock();
    /* A session (re)started: its clock back to 0 (Game::Restart). */
    if (clock < g_vs.last_clock) vidstats_restart();
    g_vs.last_clock = clock;
    /* Ctrl+F (DIK 0x1D held, 0x21 pressed this frame). */
    plat_keys(down);
    if (down[0x1D] && down[0x21] && !g_vs.was_f) {
        if (g_vs.made) set_mode(g_vs.mode != 0 ? 0 : 2);
        g_vs.e = (g_vs.e + 1) % 4;
        g_vs.gauge = g_vs.e == 2 || g_vs.e == 3;
        g_vs.presses++;
        {
            /* log.txt: what the press shows (tests). */
            char line[200];
            vidstats_report(line, sizeof(line));
            glview_log(line);
        }
    }
    g_vs.was_f = down[0x21];
    /* The counter (sub_48DA40): a frame more; at a second or more, the frames kept (and, shown, written), counted again. */
    if (g_vs.made) {
        g_vs.frames++;
        if ((float)(thread_now_us() - g_vs.t0) * 1e-6f >= 1.0f) {
            if ((float)g_vs.frames < g_vs.lo) g_vs.lo = (float)g_vs.frames;
            if ((float)g_vs.frames > g_vs.hi) g_vs.hi = (float)g_vs.frames;
            if (g_vs.mode == 2) snprintf(g_vs.text, sizeof(g_vs.text), "%d", g_vs.frames);
            g_vs.t0 = thread_now_us();
            g_vs.frames = 0;
        }
        if (g_vs.mode == 2) draw_text(g_vs.text, g_vs.x, g_vs.y);
    }
    /* Made at the first frame of each scene: at (Xz + 2, Yz + 2), "- - ", hidden. */
    if (!g_vs.made) {
        const UiZone *z = display_zone();
        g_vs.made = 1;
        g_vs.x = z->x + 2;
        g_vs.y = z->y + 2;
        snprintf(g_vs.text, sizeof(g_vs.text), "- - ");
        set_mode(0);
    }
    if (g_vs.gauge) gauge();
}

void vidstats_report(char *out, unsigned cap) {
    if (!cap) return;
    snprintf(out, cap, "vidstats: Ctrl+F %d times, counter %s (\"%s\" at %d,%d), gauge %s, state %d, font %s", g_vs.presses,
             g_vs.mode ? "shown" : "hidden", g_vs.text, g_vs.x, g_vs.y, g_vs.gauge ? "shown" : "hidden", g_vs.e,
             g_vs.font.tex ? "ARIAL 12 bold (the system's)" : g_vs.font_tried ? "none (no system text)" : "not made yet");
}
