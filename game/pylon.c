/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The number pylon of a track (pylon.h; spec_circuits 11.1). Own code after the behaviour read in the exe. */
#include "pylon.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "common.h"
#include "fsutil.h"
#include "glview.h"
#include "hud.h"
#include "image.h"
#include "plat.h"
#include "track.h"

typedef struct PylonFont {
    uint8_t *px; /* RGBA, the key colours transparent */
    int w, h, cell_w, cell_h, cols, count;
    unsigned char advance[224];
} PylonFont;

static struct {
    int on;                 /* the background's picture is known (the scene may still have no such texture) */
    char key[64];           /* its name without extension, upper case */
    char font_name[64], bkg_name[64];
    int max_entries;
    float start[2], inc[2], scale[2];
    PylonFont font;
    uint8_t *bkg;           /* the background's picture, RGBA */
    uint8_t *work;          /* the picture made */
    int w, h;
    unsigned tex[2];        /* two faces written in turn (the GPU may still read the one shown) */
    unsigned shown_frame[2];
    int cur;                /* the face the scene shows, -1 none */
    uint64_t last_us;       /* the real time of the last frame (the game's countdown runs on the frame's real time) */
    float countdown;
    int draws, cars;
    float ms;               /* time of the last picture */
} g_py;

static void key_of(const char *name, char *out, size_t cap) {
    char *dot, *u;
    str_copy(out, cap, name);
    dot = strrchr(out, '.');
    if (dot) *dot = 0;
    for (u = out; *u; u++) *u = (char)toupper((unsigned char)*u);
}

static uint32_t rgb_at(const Image *img, int x, int y) {
    const uint8_t *p = img->rgba + ((size_t)y * img->width + x) * 4;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
}

/* A picture of the scene's window, tried as the track's loader tries a plain texture: the name's own extension, then
   .dds, .tga, .bmp. */
static int read_picture(int (*read)(const char *, uint8_t **, size_t *), const char *name, int plain, Image *out) {
    static const char *const exts[4] = {0, ".dds", ".tga", ".bmp"};
    char base[64], file[80];
    const char *dot;
    int t;
    str_copy(base, sizeof(base), name);
    dot = strrchr(name, '.');
    if (strrchr(base, '.')) *strrchr(base, '.') = 0;
    for (t = 0; t < 4; t++) {
        uint8_t *data = 0;
        size_t size = 0;
        int ok;
        if (t == 0 && !dot) continue;
        snprintf(file, sizeof(file), "%s%s", base, t == 0 ? dot : exts[t]);
        if (!read(file, &data, &size) || !data) continue;
        memset(out, 0, sizeof(*out));
        if (image_dds_format(data, size) != DDS_NONE) ok = image_dds_decode(data, size, 0, out);
        else ok = plain ? image_decode_plain(file, data, size, out) : image_decode(file, data, size, out);
        free(data);
        if (ok && out->rgba) return 1;
        image_free(out);
    }
    return 0;
}

/* An ISI font sheet (PORTING "Cockpit fonts (ISI bitmap)"): key colours on the second row from the bottom (grid line,
   background, end-of-glyph marker) become transparent; the cell sizes count the one-pixel grid line. */
static int font_load(int (*read)(const char *, uint8_t **, size_t *), const char *name, PylonFont *f) {
    Image img;
    uint32_t grid, back, mark;
    int x, y, g;
    memset(f, 0, sizeof(*f));
    if (!read_picture(read, name, 1, &img)) return 0;
    if (img.width < 8 || img.height < 8) {
        image_free(&img);
        return 0;
    }
    grid = rgb_at(&img, img.width - 1, img.height - 2);
    back = rgb_at(&img, img.width - 2, img.height - 2);
    mark = rgb_at(&img, img.width - 3, img.height - 2);
    for (x = 1; x < img.width && rgb_at(&img, x, 1) != grid; x++) {}
    for (y = 1; y < img.height && rgb_at(&img, 1, y) != grid; y++) {}
    f->cell_w = x;
    f->cell_h = y;
    if (f->cell_w < 2 || f->cell_h < 2 || f->cell_w >= img.width || f->cell_h >= img.height) {
        image_free(&img);
        return 0;
    }
    f->cols = img.width / f->cell_w;
    f->count = f->cols * (img.height / f->cell_h);
    if (f->count > 224) f->count = 224;
    for (g = 0; g < f->count; g++) {
        int ox = (g % f->cols) * f->cell_w + 1, oy = (g / f->cols) * f->cell_h + 1;
        f->advance[g] = (unsigned char)(f->cell_w - 1);
        for (x = 0; x < f->cell_w - 1; x++) {
            if (rgb_at(&img, ox + x, oy) == mark) {
                f->advance[g] = (unsigned char)x;
                break;
            }
        }
    }
    for (y = 0; y < img.height; y++) {
        for (x = 0; x < img.width; x++) {
            uint32_t c = rgb_at(&img, x, y);
            uint8_t *p = img.rgba + ((size_t)y * img.width + x) * 4;
            if (c == grid || c == back || c == mark) p[0] = p[1] = p[2] = p[3] = 0;
            else p[3] = 255;
        }
    }
    f->px = img.rgba;
    f->w = img.width;
    f->h = img.height;
    img.rgba = 0;
    image_free(&img);
    return 1;
}

void pylon_unload(void) {
    int k;
    free(g_py.font.px);
    free(g_py.bkg);
    free(g_py.work);
    for (k = 0; k < 2; k++) {
        if (g_py.tex[k]) glview_free_tex(g_py.tex[k]);
    }
    memset(&g_py, 0, sizeof(g_py));
    g_py.cur = -1;
}

void pylon_load(int (*read)(const char *name, uint8_t **data, size_t *size)) {
    char v[64];
    Image img;
    pylon_unload();
    if (!read) return;
    /* The GDB's keys and the game's defaults (sub_4BAF80): names upper case. */
    str_copy(g_py.font_name, sizeof(g_py.font_name), "SCOREBOARDFONT.BMP");
    str_copy(g_py.bkg_name, sizeof(g_py.bkg_name), "SCOREBOARDBKG.BMP");
    if (track_gdb_text("ScoreboardFont", v, sizeof(v))) str_copy(g_py.font_name, sizeof(g_py.font_name), str_trim(v));
    if (track_gdb_text("ScoreboardBackground", v, sizeof(v))) str_copy(g_py.bkg_name, sizeof(g_py.bkg_name), str_trim(v));
    {
        char *u;
        for (u = g_py.font_name; *u; u++) *u = (char)toupper((unsigned char)*u);
        for (u = g_py.bkg_name; *u; u++) *u = (char)toupper((unsigned char)*u);
    }
    g_py.max_entries = 32;
    if (track_gdb_text("ScoreboardMaxEntries", v, sizeof(v))) g_py.max_entries = atoi(str_trim(v));
    g_py.start[0] = track_gdb_value("ScoreboardStartX", 0.0f);
    g_py.inc[0] = track_gdb_value("ScoreboardIncX", 0.0f);
    g_py.start[1] = track_gdb_value("ScoreboardStartY", 10.0f);
    g_py.inc[1] = track_gdb_value("ScoreboardIncY", 16.0f);
    g_py.scale[0] = track_gdb_value("ScoreboardScaleX", 1.0f);
    g_py.scale[1] = track_gdb_value("ScoreboardScaleY", 1.0f);
    key_of(g_py.bkg_name, g_py.key, sizeof(g_py.key));
    if (!font_load(read, g_py.font_name, &g_py.font)) {
        g_py.key[0] = 0;
        return;
    }
    /* The picture the texture is put back to at each redraw (the system copy the game refreshes it from). */
    if (!read_picture(read, g_py.bkg_name, 0, &img) || img.width < 4 || img.height < 4 || img.width > 2048 || img.height > 2048) {
        if (img.rgba) image_free(&img);
        free(g_py.font.px);
        g_py.font.px = 0;
        g_py.key[0] = 0;
        return;
    }
    g_py.w = img.width;
    g_py.h = img.height;
    g_py.bkg = img.rgba;
    img.rgba = 0;
    image_free(&img);
    g_py.work = malloc((size_t)g_py.w * (size_t)g_py.h * 4);
    if (!g_py.work) {
        pylon_unload();
        return;
    }
    g_py.on = 1;
    g_py.countdown = 0.0f;
    g_py.cur = -1;
}

const char *pylon_key(void) {
    return g_py.on ? g_py.key : "";
}

int pylon_due(void) {
    uint64_t now = thread_now_us();
    float dt = g_py.last_us ? (float)(now - g_py.last_us) * 1e-6f : 0.0f;
    g_py.last_us = now;
    if (!g_py.on) return 0;
    /* A countdown of the frame's real time, 1 s again once it is below 0 (sub_4B7670). */
    g_py.countdown -= dt;
    if (g_py.countdown < 0.0f) {
        g_py.countdown = 1.0f;
        return 1;
    }
    return 0;
}

/* Bilinear texel of the font sheet, clamped to the sheet (texel centres at i + 0.5). */
static void font_sample(const PylonFont *f, float tu, float tv, float out[4]) {
    int x0 = (int)floorf(tu), y0 = (int)floorf(tv), k, dx, dy;
    float fx = tu - (float)x0, fy = tv - (float)y0;
    for (k = 0; k < 4; k++) out[k] = 0.0f;
    for (dy = 0; dy < 2; dy++) {
        for (dx = 0; dx < 2; dx++) {
            int x = x0 + dx, y = y0 + dy;
            float wgt = (dx ? fx : 1.0f - fx) * (dy ? fy : 1.0f - fy);
            const uint8_t *p;
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            if (x >= f->w) x = f->w - 1;
            if (y >= f->h) y = f->h - 1;
            p = f->px + ((size_t)y * f->w + x) * 4;
            for (k = 0; k < 4; k++) out[k] += wgt * (float)p[k];
        }
    }
}

/* One glyph as the game's quad (sub_5E2980): its whole cell times the scale with its corner at (pen + 0.5) x scale, the
   cell's texels from its pixel 1 (the grid line left out), white times the sheet, mixed by its alpha. Direct3D 9 samples
   a pixel at its integer corner. */
static void put_glyph(int g, float x0, float y0) {
    const PylonFont *f = &g_py.font;
    float cw = (float)f->cell_w * g_py.scale[0], ch = (float)f->cell_h * g_py.scale[1];
    float x1 = x0 + cw, y1 = y0 + ch;
    int cx = (g % f->cols) * f->cell_w, cy = (g / f->cols) * f->cell_h;
    float u0 = (float)(cx + 1), v0 = (float)(cy + 1), u1 = (float)(cx + f->cell_w), v1 = (float)(cy + f->cell_h);
    int px0 = (int)ceilf(x0), py0 = (int)ceilf(y0), px, py;
    if (cw <= 0.0f || ch <= 0.0f) return;
    for (py = py0 < 0 ? 0 : py0; (float)py < y1 && py < g_py.h; py++) {
        float t = ((float)py - y0) / ch, tv = v0 + t * (v1 - v0) - 0.5f;
        for (px = px0 < 0 ? 0 : px0; (float)px < x1 && px < g_py.w; px++) {
            float s = ((float)px - x0) / cw, tu = u0 + s * (u1 - u0) - 0.5f, c[4], a;
            uint8_t *d = g_py.work + ((size_t)py * g_py.w + px) * 4;
            int k;
            font_sample(f, tu, tv, c);
            a = c[3] / 255.0f;
            if (a <= 0.0f) continue;
            for (k = 0; k < 3; k++) d[k] = (uint8_t)(c[k] * a + (float)d[k] * (1.0f - a) + 0.5f);
            d[3] = (uint8_t)(255.0f * a + (float)d[3] * (1.0f - a) + 0.5f);
        }
    }
}

void pylon_draw(const char *const *numbers, int n) {
    uint64_t t0 = thread_now_us();
    unsigned frame = glview_frame_number();
    int i, next;
    if (!g_py.on || !g_py.work) return;
    if (n > g_py.max_entries) n = g_py.max_entries;
    if (n < 0) n = 0;
    /* The texture back to its picture ("texture refresh"), then the numbers of places 1 to n. */
    memcpy(g_py.work, g_py.bkg, (size_t)g_py.w * (size_t)g_py.h * 4);
    for (i = 0; i < n; i++) {
        const char *s = numbers[i] ? numbers[i] : "";
        float pen = (float)lrintf((g_py.inc[0] * (float)i + g_py.start[0]) / g_py.scale[0]);
        float pen_y = (float)lrintf((g_py.inc[1] * (float)i + g_py.start[1]) / g_py.scale[1]);
        for (; *s; s++) {
            int g = hud_glyph((unsigned char)*s, g_py.font.count);
            if (g < 0) continue;
            if (*s != ' ') put_glyph(g, (pen + 0.5f) * g_py.scale[0], (pen_y + 0.5f) * g_py.scale[1]);
            pen += (float)g_py.font.advance[g];
        }
    }
    /* Into the face the scene does not show (the GPU reads the shown one for a few frames still). */
    next = g_py.cur < 0 ? 0 : 1 - g_py.cur;
    if (g_py.tex[next] && frame - g_py.shown_frame[next] < 3u) return;
    if (!g_py.tex[next]) g_py.tex[next] = glview_upload_face(g_py.work, g_py.w, g_py.h).tex;
    else glview_write_rect(g_py.tex[next], g_py.w, g_py.h, g_py.work, 0, 0, g_py.w, g_py.h);
    if (!g_py.tex[next]) return;
    if (g_py.cur >= 0) g_py.shown_frame[g_py.cur] = frame;
    g_py.cur = next;
    g_py.draws++;
    g_py.cars = n;
    g_py.ms = (float)(thread_now_us() - t0) * 1e-3f;
}

unsigned pylon_texture(void) {
    return g_py.on && g_py.cur >= 0 ? g_py.tex[g_py.cur] : 0;
}

void pylon_number_of(const char *veh_path, char *out, size_t cap) {
    uint8_t *text = 0;
    size_t size = 0;
    const char *p;
    if (cap) out[0] = 0;
    if (!veh_path || !veh_path[0] || !read_file(veh_path, &text, &size) || !text) return;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (p = (const char *)text; p && *p;) {
        const char *line = p, *eol = strchr(p, '\n');
        p = eol ? eol + 1 : 0;
        while (*line == ' ' || *line == '\t') line++;
        if (strncasecmp(line, "Number", 6) == 0) {
            const char *q = line + 6;
            char v[32];
            size_t k = 0;
            while (*q == ' ' || *q == '\t') q++;
            if (*q != '=') continue;
            q++;
            while (*q == ' ' || *q == '\t' || *q == '"') q++;
            while (*q && *q != '"' && *q != '\r' && *q != '\n' && *q != '/' && k + 1 < sizeof(v)) v[k++] = *q++;
            while (k > 0 && (v[k - 1] == ' ' || v[k - 1] == '\t')) k--;
            v[k] = 0;
            /* The game keeps 7 characters of it (sub_47F890). */
            if (k > 7) v[7] = 0;
            str_copy(out, cap, v);
            break;
        }
    }
    free(text);
}

void pylon_report(char *out, size_t cap) {
    if (!g_py.on) {
        snprintf(out, cap, "pylon: none (font %s, background %s)", g_py.font_name[0] ? g_py.font_name : "-",
                 g_py.bkg_name[0] ? g_py.bkg_name : "-");
        return;
    }
    snprintf(out, cap, "pylon: %s %dx%d, font %s cells %dx%d, %d places, start (%.1f, %.1f) inc (%.1f, %.1f) scale (%.2f, %.2f); %d pictures, last %d cars %.2f ms",
             g_py.bkg_name, g_py.w, g_py.h, g_py.font_name, g_py.font.cell_w, g_py.font.cell_h, g_py.max_entries, g_py.start[0],
             g_py.start[1], g_py.inc[0], g_py.inc[1], g_py.scale[0], g_py.scale[1], g_py.draws, g_py.cars, g_py.ms);
}
