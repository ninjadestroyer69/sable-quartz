/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The null renderer (Headless=1; docs/PORTING_PC.md "Rendering (step C)"): all of gfx.h without drawing anything, so
 * that the game's logic runs as fast as the machine goes (tests without a window). It answers what the logic needs and
 * no more: a texture is a name and the size its picture has at the level asked (read from its header, never decoded; 0
 * for a file that is not a picture, as the Vulkan backend); render targets, buffers and programs are names; blocks the
 * CPU writes are real memory; nothing is ever refused for want of GPU memory.
 */
#include "gfx_pc.h"

#include "glview.h"
#include "image.h"
#include "plat.h"

#include "../platform/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct GfxProg {
    int mod;
};

static unsigned g_names = 0x40000000u;
static unsigned g_frame;
static int g_lit;
static unsigned g_draws, g_tris;

static unsigned new_name(void) {
    return ++g_names;
}

static GlTex tex_of(int w, int h) {
    GlTex t = {0, 0, 0};
    if (w > 0 && h > 0) {
        t.tex = new_name();
        t.w = w;
        t.h = h;
    }
    return t;
}

/* ---- the machine and the frame ---- */

static int n_init(void) {
    return 1;
}

static void n_shutdown(void) {
}

static const char *n_report(void) {
    return "render: PC, null renderer (Headless: no window, nothing drawn, no frame pacing)";
}

/* The screen of a window that does not exist: Width x Height, else 1280 x 720 (plat_surface_size gives the same). */
static void n_screen_size(int *w, int *h) {
    pc_surface_default(w, h);
}

static void n_frame_begin(void) {
}

static void n_frame_end(int system_dialog) {
    (void)system_dialog;
    g_frame++;
}

static unsigned n_frame_number(void) {
    return g_frame;
}

static void n_finish(void) {
}

/* ---- passes and views ---- */

static void n_target_bind(const GlTarget *t) {
    (void)t;
}

static int n_target_create(GlTarget *t, int w, int h, int with_depth) {
    memset(t, 0, sizeof(*t));
    if (w < 1 || h < 1) return 0;
    t->w = w;
    t->h = h;
    t->tex = new_name();
    t->fbo = new_name();
    t->depth = with_depth ? new_name() : 0;
    return 1;
}

static void n_target_free(GlTarget *t) {
    memset(t, 0, sizeof(*t));
}

static void n_viewport(int x, int y, int w, int h) {
    (void)x, (void)y, (void)w, (void)h;
}

static void n_scissor(int on, int x, int y, int w, int h) {
    (void)on, (void)x, (void)y, (void)w, (void)h;
}

static void n_clear(unsigned what, const float rgba[4]) {
    (void)what, (void)rgba;
}

static void n_view_3d(const GfxView3D *v) {
    (void)v;
    g_lit = 1;
}

static void n_view_frustum(const float frustum[6]) {
    (void)frustum;
}

static void n_view_2d(int w, int h, float left, float right, float bottom, float top) {
    (void)w, (void)h, (void)left, (void)right, (void)bottom, (void)top;
    g_lit = 0;
}

/* ---- states ---- */

static void n_state(const GfxState *s) {
    (void)s;
}

static void n_blend(int on) {
    (void)on;
}

static void n_blend_func(int src, int dst) {
    (void)src, (void)dst;
}

static void n_depth_test(int on) {
    (void)on;
}

static void n_depth_write(int on) {
    (void)on;
}

static void n_depth_func(int func) {
    (void)func;
}

static void n_cull(int on) {
    (void)on;
}

static void n_front_flip(int on) {
    (void)on;
}

static void n_depth_bias(int bias) {
    (void)bias;
}

/* ---- textures ---- */

static GlTex n_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips) {
    (void)rgba, (void)repeat, (void)mips;
    return tex_of(w, h);
}

/* The sides of a picture file at `skip` levels down: a DDS's stored level (while its sides stay above 16), a BMP /
   TGA / JPEG as image_decode_level halves it. */
static void file_size(const char *name, const uint8_t *data, size_t size, int skip, int *w, int *h) {
    *w = *h = 0;
    if (size >= 4 && memcmp(data, "DDS ", 4) == 0) {
        size_t off = 0;
        int mips = 0;
        if (skip > 0 && image_dds_cut_plan(data, size, skip, 0, &off, w, h, &mips) > 0) return;
        image_dds_size(data, size, w, h);
        return;
    }
    image_level_size(name ? name : "x.tga", data, size, skip, 0, w, h);
}

static GlTex n_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key) {
    int w, h;
    (void)repeat, (void)mip_mode, (void)plain, (void)key;
    file_size(name, data, size, skip, &w, &h);
    return tex_of(w, h);
}

static GlTex n_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key) {
    return n_tex_file(name, data, size, 1, mip_mode, skip, 1, key);
}

static GlTex n_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip) {
    Image img;
    GlTex out = {0, 0, 0};
    (void)name;
    img.width = w;
    img.height = h;
    img.rgba = *rgba;
    *rgba = 0;
    if (image_reduce(&img, skip, 0)) {
        out = tex_of(img.width, img.height);
        image_free(&img);
    }
    return out;
}

static unsigned n_tex_cube(const uint8_t *data, size_t size) {
    /* A DDS whose caps2 say "cube map" (0x200). */
    if (size < 128 || memcmp(data, "DDS ", 4) != 0 || !(data[113] & 0x02)) return 0;
    return new_name();
}

static unsigned n_cube_from_targets(unsigned cube, const GlTarget faces[6], int n) {
    (void)faces, (void)n;
    return cube ? cube : new_name();
}

static GlTex n_tex_face(const uint8_t *rgba, int w, int h) {
    return n_tex_rgba_mips(rgba, w, h, 1, 0);
}

static int n_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1) {
    (void)w, (void)h, (void)rgba;
    return tex && x1 > x0 && y1 > y0;
}

static void n_tex_repeat(unsigned tex, int repeat) {
    (void)tex, (void)repeat;
}

static void n_tex_free(unsigned tex) {
    (void)tex;
}

static uint32_t n_tex_texel(unsigned tex, int w, int x, int y) {
    (void)tex, (void)w, (void)x, (void)y;
    return 0;
}

/* ---- buffers ---- */

static unsigned n_buf_new(void) {
    return new_name();
}

static int n_buf_data(unsigned buf, int kind, size_t bytes, const void *data, int dynamic, const char *what) {
    (void)buf, (void)kind, (void)bytes, (void)data, (void)dynamic, (void)what;
    return 1;
}

static void n_buf_free(unsigned *buf) {
    if (buf) *buf = 0;
}

static const void *n_buf_peek(int kind, unsigned buf) {
    (void)kind, (void)buf;
    return 0;
}

static void *n_block_new(size_t bytes) {
    return malloc(bytes ? bytes : 1);
}

static void n_block_free(void *block) {
    free(block);
}

static void n_buf_block(int kind, unsigned buf, const void *block) {
    (void)kind, (void)buf, (void)block;
}

static void n_bind_vertices(unsigned buf) {
    (void)buf;
}

static void n_bind_indices(unsigned buf) {
    (void)buf;
}

/* ---- the basic program ---- */

static void n_basic_arrays_on(unsigned arrays) {
    (void)arrays;
}

static void n_basic_arrays_off(unsigned arrays) {
    (void)arrays;
}

static void n_basic_pointers(int stride, size_t pos, int pos_dims, long nrm, long uv) {
    (void)stride, (void)pos, (void)pos_dims, (void)nrm, (void)uv;
}

static void n_basic_client(const float *xyz, const float *uv) {
    (void)xyz, (void)uv;
}

static void n_basic_texture(int on) {
    (void)on;
}

static void n_basic_bind(unsigned tex) {
    (void)tex;
}

static void n_basic_bias(float bias) {
    (void)bias;
}

static void n_basic_color(float r, float g, float b, float a) {
    (void)r, (void)g, (void)b, (void)a;
}

static void n_basic_alpha_test(int func, float ref) {
    (void)func, (void)ref;
}

static void n_basic_lighting(int on) {
    g_lit = on;
}

static int n_basic_lit(void) {
    return g_lit;
}

static void n_basic_light(const float dir[3], const float view[16]) {
    (void)dir, (void)view;
}

static void n_basic_fog(int mode, float start, float end, float density, const float color[3]) {
    (void)mode, (void)start, (void)end, (void)density, (void)color;
}

static void n_basic_modelview(const float mv[16]) {
    (void)mv;
}

/* ---- programs ---- */

static GfxProg *n_prog_make(const GfxProgDesc *d, const char *what) {
    GfxProg *p = calloc(1, sizeof(*p));
    (void)d, (void)what;
    return p;
}

static GfxProg *n_prog_make_mod(const struct HlslShader *s) {
    GfxProg *p = calloc(1, sizeof(*p));
    (void)s;
    if (p) p->mod = 1;
    return p;
}

static void n_prog_free(GfxProg *p) {
    free(p);
}

static void n_prog_use(GfxProg *p) {
    (void)p;
}

static void n_prog_frame(GfxProg *p, const GfxFrameParams *f) {
    (void)p, (void)f;
}

static void n_prog_material(GfxProg *p, const GfxMatParams *m) {
    (void)p, (void)m;
}

static void n_prog_projector(GfxProg *p, const GfxProjParams *pp) {
    (void)p, (void)pp;
}

static void n_prog_shadow(GfxProg *p, const GfxShadowParams *sp) {
    (void)p, (void)sp;
}

static void n_prog_sky(GfxProg *p, const GfxSkyParams *sp) {
    (void)p, (void)sp;
}

/* The port's sun cascades and the screen's copy: none without a screen (Headless). */
static int n_sun_shadow_make(int side, int n) {
    (void)side, (void)n;
    return 0;
}

static int n_sun_cascade_begin(int k, const float proj[16], int keep) {
    (void)k, (void)proj, (void)keep;
    return 0;
}

static void n_sun_cascade_clear(const int *rects, int n) {
    (void)rects, (void)n;
}

static void n_sun_cascade_scissor(const int *rect) {
    (void)rect;
}

static void n_sun_cascade_end(void) {
}

static void n_sun_shadow_set(const GfxSunShadow *s) {
    (void)s;
}

static void n_scene_light_set(const GfxSceneLight *l) {
    (void)l;
}

/* The cars' cover map (~Rain Car Shelter): none either. */
static int n_car_cover_make(int k, int side) {
    (void)k;
    (void)side;
    return 0;
}

static void n_car_cover_begin(int k, const float proj[16]) {
    (void)k;
    (void)proj;
}

static void n_car_cover_end(void) {
}

static void n_rain_car(const GfxRainCar *car) {
    (void)car;
}
static void n_rain_part(unsigned tex, int first, int cls) {
    (void)tex;
    (void)first;
    (void)cls;
}
static void n_rain_part_cover(unsigned map, int uv, float ref) {
    (void)map;
    (void)uv;
    (void)ref;
}
static void n_rain_maps(const GfxRainMaps *m) {
    (void)m;
}

/* Nothing drawn: no model's exposure made. */
static int n_rain_able(void) {
    return 0;
}

static void n_rain_glass(const GfxRainGlass *g) {
    (void)g;
}
static void n_rain_glass_part(unsigned tex, int first, int flags, unsigned copy) {
    (void)tex;
    (void)first;
    (void)flags;
    (void)copy;
}
static unsigned n_rain_glass_copy(void) {
    return 0;
}

static unsigned n_car_cover_tex(int k) {
    (void)k;
    return 0;
}

static void n_car_wet_pass(int on) {
    (void)on;
}

static unsigned n_screen_copy(void) {
    return 0;
}

static unsigned n_target_copy(void) {
    return 0;
}

static int n_rain_glass_escaped(float *out, int cap) {
    (void)out;
    (void)cap;
    return 0;
}

static unsigned n_screen_depth_copy(void) {
    return 0;
}

static unsigned n_target_depth_copy(void) {
    return 0;
}

static void n_world(int on, int x, int y, int w, int h) {
    (void)on, (void)x, (void)y, (void)w, (void)h;
}

static void n_post(const GfxPost *p) {
    (void)p;
}

static void n_prog_modelview(GfxProg *p, const float mv[16]) {
    (void)p, (void)mv;
}

static void n_prog_reg(GfxProg *p, int pixel, int reg, const float *v, int regs) {
    (void)p, (void)pixel, (void)reg, (void)v, (void)regs;
}

static void n_prog_maps(const int *unit, const unsigned *tex, const float *bias, const uint8_t *addr, int n) {
    (void)unit, (void)tex, (void)bias, (void)addr, (void)n;
}

static unsigned n_prog_default_map(int which) {
    static unsigned maps[3];
    if (which < 0 || which > 2) which = 0;
    if (!maps[which]) maps[which] = new_name();
    return maps[which];
}

static void n_prog_arrays(GfxProg *p, const GfxLayout *l) {
    (void)p, (void)l;
}

static void n_prog_bones(GfxProg *p, const float *rows, int n) {
    (void)p, (void)rows, (void)n;
}

static void n_prog_unbind(int was_used) {
    (void)was_used;
}

static void n_prog_status(char *out, size_t cap) {
    snprintf(out, cap, "null renderer, nothing compiled");
}

static int n_prog_cache_hits(void) {
    return 0;
}

static void n_prog_limits(char *out, size_t cap) {
    snprintf(out, cap, "shaders: PC null renderer (Headless), no texture units");
}

/* ---- draws ---- */

static void n_draw_indexed(int first, int count) {
    (void)first;
    g_draws++;
    g_tris += (unsigned)(count > 0 ? count / 3 : 0);
}

static void n_draw_indexed_client(const uint16_t *idx, int count) {
    (void)idx;
    g_draws++;
    g_tris += (unsigned)(count > 0 ? count / 3 : 0);
}

static void n_draw_2d(unsigned tex, const Gfx2DVert *v, int count) {
    (void)tex, (void)v;
    g_draws++;
    g_tris += (unsigned)(count > 0 ? count / 3 : 0);
}

static int n_read_pixels(int x, int y, int w, int h, uint8_t *rgba) {
    (void)x, (void)y, (void)w, (void)h, (void)rgba;
    return 0;
}

/* ---- memory and counts ---- */

static uint64_t n_mem_free(void) {
    return (uint64_t)1 << 40;
}

static void n_mem_heaps(char *out, size_t cap) {
    snprintf(out, cap, "gpu: none (null renderer)");
}

static void n_stats_lines(void (*log)(const char *line)) {
    char line[160];
    snprintf(line, sizeof(line), "prof null: %u draws, %u triangles asked since the last line, nothing drawn", g_draws, g_tris);
    if (log) log(line);
    g_draws = g_tris = 0;
}

static void n_stats_tail(char *out, size_t cap) {
    snprintf(out, cap, "null renderer");
}

/* Nothing drawn: no zone, no time (the "perf" lines say "not timed"). */
static int n_gpu_zone(int zone) {
    (void)zone;
    return GFX_ZONE_OTHER;
}

static void n_gpu_take(GfxGpuTimes *t) {
    memset(t, 0, sizeof(*t));
}

/* Nothing drawn: no wet look, no probe. */
static void n_wet_stats(GfxWetStats *out) {
    memset(out, 0, sizeof(*out));
}

static int n_prog_reads_wet(const GfxProgDesc *k) {
    (void)k;
    return 0;
}

static int n_prog_reads_rain(const GfxProgDesc *k) {
    (void)k;
    return 0;
}

static void n_mark(const char *what, int car) {
    (void)what, (void)car;
}

static void n_mark_clock(float seconds) {
    (void)seconds;
}

static unsigned n_targets_epoch(void) {
    return 0;
}

const GfxBackend gfx_null_backend = {
    "null",
#define GFX_ENTRY(ret, name, params, args) n_##name,
    GFX_BACKEND_API(GFX_ENTRY)
#undef GFX_ENTRY
};
