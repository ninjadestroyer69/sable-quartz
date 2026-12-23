/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The rendering interface (game/gfx.h) on the PC: the backend chosen at gfx_init (Vulkan, or null with Headless=1)
 * and what both answer alike. docs/PORTING_PC.md, "Rendering (step C)".
 *
 * The PC's fixed answers, the game's way (port.h, PC column):
 *   - no GPU memory budget: gfx_mem_room is always 1 and gfx_mem_free the GPU's own figure;
 *   - render targets work as the game uses them: 2D into a target lands right side up (row 0 at v = 0), with depth,
 *     scissor and clear (gfx_target_check 2, gfx_target_flip 0); single-level textures sample right (level mode 0);
 *   - matrices: the products of OpenGL's glTranslate / glRotate / glScale / glMultMatrix in C.
 */
#include "gfx_pc.h"

#include "display.h"
#include "glview.h"
#include "image.h"
#include "plat.h"
#include "port.h"

#include "../platform/pc.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

static const GfxBackend *G = &gfx_null_backend;

/* ---- the backend ---- */

/* Config.ini's display keys read over by rfpc.ini or the command line (spec_pc_video 7.2): main.c has read Config.ini
   (display_load) before it opens the display, and nothing has used these keys yet; they are written into the common
   code's structure here, before the renderer and the zone take them. Config.ini itself is never written. */
static void display_keys_over(void) {
    static const struct {
        const char *key;
        size_t off;
    } k[] = {
        {"WidescreenUI", offsetof(DisplayKeys, widescreen_ui)}, {"FSAA", offsetof(DisplayKeys, fsaa)},
        {"VSync", offsetof(DisplayKeys, vsync)},                {"SubViews", offsetof(DisplayKeys, sub_views)},
        {"ShaderLevel", offsetof(DisplayKeys, shader_level)},
    };
    DisplayKeys *keys = (DisplayKeys *)display_keys();
    char line[300];
    size_t n = 0, i;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        int *v = (int *)((char *)keys + k[i].off);
        if (!pc_setting_given(k[i].key)) continue;
        n += (size_t)snprintf(line + n, n < sizeof(line) ? sizeof(line) - n : 0, "%s%s %d (Config.ini: %d)", n ? ", " : "", k[i].key,
                              pc_setting_int(k[i].key, *v), *v);
        *v = pc_setting_int(k[i].key, *v);
    }
    if (n) pc_log("rfpc: rfpc.ini over Config.ini: %s", line);
    /* Option FovBelow34: the common code's port choice ~FOV Below 34 (Vertical FOV Angle read from 1 degree). */
    if (pc_setting_int("FovBelow34", 0)) port_override(PORT_FOV_BELOW_34, 1.0f);
    /* Option FullColorUI: the port choice ~Full Color UI (Low Detail UI of the player file ignored). */
    if (pc_setting_int("FullColorUI", 0)) port_override(PORT_FULL_COLOR_UI, 1.0f);
    pc_log("rfpc: options (off by default but ControllerHotPlug, docs/PORTING_PC.md): ExclusiveFullscreen %d, Tearing %d, NoFocusPause %d, ControllerHotPlug %d, "
           "FovBelow34 %d, FullColorUI %d, UseConfigVideoMode %d, FFBRecord %d",
           pc_setting_int("ExclusiveFullscreen", 0), pc_setting_int("Tearing", 0), pc_setting_int("NoFocusPause", 0),
           pc_setting_int("ControllerHotPlug", 1), pc_setting_int("FovBelow34", 0), pc_setting_int("FullColorUI", 0),
           pc_setting_int("UseConfigVideoMode", 0), pc_setting_int("FFBRecord", 0));
}

int gfx_init(void) {
    /* main.c gave its writer to glview (glview_set_log) just before: the platform's lines go to log.txt from now on,
       those kept since the start first. */
    pc_log_attach(glview_log);
    display_keys_over();
    G = pc_setting_int("Headless", 0) ? &gfx_null_backend : &gfx_vk_backend;
    if (!G->init()) {
        if (G != &gfx_null_backend) pc_fatal("Open-rFactor", "Vulkan could not be initialised (see run/log.txt).");
        return 0;
    }
    return 1;
}

/* The screen the frames are drawn at: the surface's size in pixels, taken between two frames (Vulkan), or the size a
   window would have (Headless). display.c lays the interface's zone out on it. */
void gfx_screen_size(int *w, int *h) {
    G->screen_size(w, h);
}

/* Every function a backend answers. */
void gfx_shutdown(void) { G->shutdown(); }
void gfx_frame_begin(void) { G->frame_begin(); }
void gfx_frame_end(int system_dialog) { G->frame_end(system_dialog); }
unsigned gfx_frame_number(void) { return G->frame_number(); }
void gfx_mark(const char *what, int car) { G->mark(what, car); }
void gfx_mark_clock(float seconds) { G->mark_clock(seconds); }
unsigned gfx_targets_epoch(void) { return G->targets_epoch(); }
void gfx_finish(void) { G->finish(); }
void gfx_target_bind(const GlTarget *t) { G->target_bind(t); }
int gfx_target_create(GlTarget *t, int w, int h, int with_depth) { return G->target_create(t, w, h, with_depth); }
void gfx_target_free(GlTarget *t) { G->target_free(t); }
void gfx_viewport(int x, int y, int w, int h) { G->viewport(x, y, w, h); }
void gfx_scissor(int on, int x, int y, int w, int h) { G->scissor(on, x, y, w, h); }
void gfx_clear(unsigned what, const float rgba[4]) { G->clear(what, rgba); }
void gfx_view_3d(const GfxView3D *v) { G->view_3d(v); }
void gfx_view_frustum(const float frustum[6]) { G->view_frustum(frustum); }
void gfx_view_2d(int w, int h, float left, float right, float bottom, float top) { G->view_2d(w, h, left, right, bottom, top); }
void gfx_state(const GfxState *s) { G->state(s); }
void gfx_blend(int on) { G->blend(on); }
void gfx_blend_func(int src, int dst) { G->blend_func(src, dst); }
void gfx_depth_test(int on) { G->depth_test(on); }
void gfx_depth_write(int on) { G->depth_write(on); }
void gfx_depth_func(int func) { G->depth_func(func); }
void gfx_cull(int on) { G->cull(on); }
void gfx_front_flip(int on) { G->front_flip(on); }
void gfx_depth_bias(int bias) { G->depth_bias(bias); }
GlTex gfx_tex_rgba(const uint8_t *rgba, int w, int h, int repeat) {
    /* Wrapping textures belong to 3D scenes and get their mips; 2D art is drawn 1:1 and keeps a single level. */
    return G->tex_rgba_mips(rgba, w, h, repeat, repeat);
}
GlTex gfx_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips) { return G->tex_rgba_mips(rgba, w, h, repeat, mips); }
GlTex gfx_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key) {
    return G->tex_file(name, data, size, repeat, mip_mode, skip, plain, key);
}
GlTex gfx_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key) {
    return G->tex_stage(name, data, size, skip, mip_mode, key);
}
GlTex gfx_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip) { return G->tex_stage_rgba(name, rgba, w, h, skip); }
unsigned gfx_tex_cube(const uint8_t *data, size_t size) { return G->tex_cube(data, size); }
unsigned gfx_cube_from_targets(unsigned cube, const GlTarget faces[6], int n) { return G->cube_from_targets(cube, faces, n); }
GlTex gfx_tex_face(const uint8_t *rgba, int w, int h) { return G->tex_face(rgba, w, h); }
int gfx_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1) {
    return G->tex_write_rect(tex, w, h, rgba, x0, y0, x1, y1);
}
void gfx_tex_repeat(unsigned tex, int repeat) { G->tex_repeat(tex, repeat); }
void gfx_tex_free(unsigned tex) { G->tex_free(tex); }
uint32_t gfx_tex_texel(unsigned tex, int w, int x, int y) { return G->tex_texel(tex, w, x, y); }
unsigned gfx_buf_new(void) { return G->buf_new(); }
int gfx_buf_data(unsigned buf, int kind, size_t bytes, const void *data, int dynamic, const char *what) {
    return G->buf_data(buf, kind, bytes, data, dynamic, what);
}
void gfx_buf_free(unsigned *buf) { G->buf_free(buf); }
const void *gfx_buf_peek(int kind, unsigned buf) { return G->buf_peek(kind, buf); }
void gfx_buf_block(int kind, unsigned buf, const void *block) { G->buf_block(kind, buf, block); }
void gfx_bind_vertices(unsigned buf) { G->bind_vertices(buf); }
void gfx_bind_indices(unsigned buf) { G->bind_indices(buf); }
void gfx_basic_arrays_on(unsigned arrays) { G->basic_arrays_on(arrays); }
void gfx_basic_arrays_off(unsigned arrays) { G->basic_arrays_off(arrays); }
void gfx_basic_pointers(int stride, size_t pos, int pos_dims, long nrm, long uv) { G->basic_pointers(stride, pos, pos_dims, nrm, uv); }
void gfx_basic_client(const float *xyz, const float *uv) { G->basic_client(xyz, uv); }
void gfx_basic_texture(int on) { G->basic_texture(on); }
void gfx_basic_bind(unsigned tex) { G->basic_bind(tex); }
void gfx_basic_bias(float bias) { G->basic_bias(bias); }
void gfx_basic_color(float r, float g, float b, float a) { G->basic_color(r, g, b, a); }
void gfx_basic_alpha_test(int func, float ref) { G->basic_alpha_test(func, ref); }
void gfx_basic_lighting(int on) { G->basic_lighting(on); }
int gfx_basic_lit(void) { return G->basic_lit(); }
void gfx_basic_light(const float dir[3], const float view[16]) { G->basic_light(dir, view); }
void gfx_basic_fog(int mode, float start, float end, float density, const float color[3]) { G->basic_fog(mode, start, end, density, color); }
void gfx_basic_modelview(const float mv[16]) { G->basic_modelview(mv); }
GfxProg *gfx_prog_make(const GfxProgDesc *d, const char *what) { return G->prog_make(d, what); }
GfxProg *gfx_prog_make_mod(const struct HlslShader *s) { return G->prog_make_mod(s); }
void gfx_prog_free(GfxProg *p) { G->prog_free(p); }
void gfx_prog_use(GfxProg *p) { G->prog_use(p); }
void gfx_prog_frame(GfxProg *p, const GfxFrameParams *f) { G->prog_frame(p, f); }
void gfx_prog_material(GfxProg *p, const GfxMatParams *m) { G->prog_material(p, m); }
void gfx_prog_projector(GfxProg *p, const GfxProjParams *pp) { G->prog_projector(p, pp); }
void gfx_prog_shadow(GfxProg *p, const GfxShadowParams *sp) { G->prog_shadow(p, sp); }
void gfx_prog_sky(GfxProg *p, const GfxSkyParams *sp) { G->prog_sky(p, sp); }
int gfx_sun_shadow_make(int side, int n) { return G->sun_shadow_make(side, n); }
int gfx_sun_cascade_begin(int k, const float proj[16], int keep) { return G->sun_cascade_begin(k, proj, keep); }
void gfx_sun_cascade_clear(const int *rects, int n) { G->sun_cascade_clear(rects, n); }
void gfx_sun_cascade_scissor(const int *rect) { G->sun_cascade_scissor(rect); }
void gfx_sun_cascade_end(void) { G->sun_cascade_end(); }
void gfx_sun_shadow_set(const GfxSunShadow *s) { G->sun_shadow_set(s); }
void gfx_car_wet_pass(int on) { G->car_wet_pass(on); }
void gfx_scene_light_set(const GfxSceneLight *l) { G->scene_light_set(l); }
int gfx_car_cover_make(int k, int side) { return G->car_cover_make(k, side); }
void gfx_car_cover_begin(int k, const float proj[16]) { G->car_cover_begin(k, proj); }
void gfx_car_cover_end(void) { G->car_cover_end(); }
unsigned gfx_car_cover_tex(int k) { return G->car_cover_tex(k); }
void gfx_rain_car(const GfxRainCar *car) { G->rain_car(car); }
void gfx_rain_part(unsigned tex, int first, int cls) { G->rain_part(tex, first, cls); }
void gfx_rain_part_cover(unsigned map, int uv, float ref) { G->rain_part_cover(map, uv, ref); }
void gfx_rain_maps(const GfxRainMaps *m) { G->rain_maps(m); }
int gfx_rain_able(void) { return G->rain_able(); }
void gfx_rain_glass(const GfxRainGlass *g) { G->rain_glass(g); }
void gfx_rain_glass_part(unsigned tex, int first, int flags, unsigned copy) { G->rain_glass_part(tex, first, flags, copy); }
unsigned gfx_rain_glass_copy(void) { return G->rain_glass_copy(); }
int gfx_rain_glass_escaped(float *out, int cap) { return G->rain_glass_escaped(out, cap); }
unsigned gfx_target_copy(void) { return G->target_copy(); }
unsigned gfx_screen_copy(void) { return G->screen_copy(); }
unsigned gfx_screen_depth_copy(void) { return G->screen_depth_copy(); }
unsigned gfx_target_depth_copy(void) { return G->target_depth_copy(); }
void gfx_world(int on, int x, int y, int w, int h) { G->world(on, x, y, w, h); }
void gfx_post(const GfxPost *p) { G->post(p); }
void gfx_prog_modelview(GfxProg *p, const float mv[16]) { G->prog_modelview(p, mv); }
void gfx_prog_reg(GfxProg *p, int pixel, int reg, const float *v, int regs) { G->prog_reg(p, pixel, reg, v, regs); }
void gfx_prog_maps(const int *unit, const unsigned *tex, const float *bias, const uint8_t *addr, int n) { G->prog_maps(unit, tex, bias, addr, n); }
unsigned gfx_prog_default_map(int which) { return G->prog_default_map(which); }
void gfx_prog_arrays(GfxProg *p, const GfxLayout *l) { G->prog_arrays(p, l); }
void gfx_prog_bones(GfxProg *p, const float *rows, int n) { G->prog_bones(p, rows, n); }
void gfx_prog_unbind(int was_used) { G->prog_unbind(was_used); }
void gfx_prog_status(char *out, size_t cap) { G->prog_status(out, cap); }
int gfx_prog_cache_hits(void) { return G->prog_cache_hits(); }
void gfx_prog_limits(char *out, size_t cap) { G->prog_limits(out, cap); }
void gfx_draw_indexed(int first, int count) { G->draw_indexed(first, count); }
void gfx_draw_indexed_client(const uint16_t *idx, int count) { G->draw_indexed_client(idx, count); }
void gfx_draw_2d(unsigned tex, const Gfx2DVert *v, int count) { G->draw_2d(tex, v, count); }
int gfx_read_pixels(int x, int y, int w, int h, uint8_t *rgba) { return G->read_pixels(x, y, w, h, rgba); }
uint64_t gfx_mem_free(void) { return G->mem_free(); }
void gfx_mem_heaps(char *out, size_t cap) { G->mem_heaps(out, cap); }
void gfx_stats_lines(void (*log)(const char *line)) { G->stats_lines(log); }
void gfx_stats_tail(char *out, size_t cap) { G->stats_tail(out, cap); }
int gfx_gpu_zone(int zone) { return G->gpu_zone(zone); }
void gfx_gpu_take(GfxGpuTimes *t) { G->gpu_take(t); }
void gfx_wet_stats(GfxWetStats *out) { G->wet_stats(out); }
int gfx_prog_reads_wet(const GfxProgDesc *k) { return G->prog_reads_wet(k); }
int gfx_prog_reads_rain(const GfxProgDesc *k) { return G->prog_reads_rain(k); }

/* ---- render targets: the game's way on the PC ---- */

void gfx_target_selftest(int run) {
    /* The start-up check of 2D targets is the Vita's (vitaGL's targets could not be trusted there): nothing to find
       out on the PC. */
    (void)run;
}

const char *gfx_target_report(void) {
    return G->report();
}

int gfx_target_check(void) {
    return 2;
}

int gfx_target_flip(void) {
    return 0;
}

int gfx_target_basic_flipped(void) {
    return 0;
}

int gfx_face_level_mode(void) {
    return 0;
}

void gfx_target_begin2d(const GlTarget *t) {
    /* As the rear view's scene opens its target: the 2D of the faces over a cleared depth (with_depth targets). */
    glview_target_bind(t, 0);
    glview_ortho();
    if (t && t->depth) {
        gfx_scissor(1, 0, 0, t->w, t->h);
        gfx_clear(GFX_CLEAR_DEPTH, 0);
        gfx_scissor(0, 0, 0, 0, 0);
    }
}

/* ---- matrices: OpenGL's, column-major ---- */

void gfx_mat_identity(float m[16]) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

void gfx_mat_mul(float out[16], const float a[16], const float b[16]) {
    float r[16];
    int c, k;
    for (c = 0; c < 4; c++) {
        for (k = 0; k < 4; k++) {
            r[c * 4 + k] = a[0 * 4 + k] * b[c * 4 + 0] + a[1 * 4 + k] * b[c * 4 + 1] + a[2 * 4 + k] * b[c * 4 + 2] + a[3 * 4 + k] * b[c * 4 + 3];
        }
    }
    memcpy(out, r, sizeof(r));
}

void gfx_mat_translate(float m[16], float x, float y, float z) {
    float t[16];
    gfx_mat_identity(t);
    t[12] = x;
    t[13] = y;
    t[14] = z;
    gfx_mat_mul(m, m, t);
}

void gfx_mat_scale(float m[16], float x, float y, float z) {
    float s[16];
    gfx_mat_identity(s);
    s[0] = x;
    s[5] = y;
    s[10] = z;
    gfx_mat_mul(m, m, s);
}

void gfx_mat_rotate(float m[16], float degrees, float x, float y, float z) {
    float r[16], rad = (float)((double)degrees * 0.017453292519943295), s = sinf(rad), c = cosf(rad), omc = 1.0f - c, len, ox, oy, oz;
    len = sqrtf(x * x + y * y + z * z);
    if (len > 0.0f) {
        x /= len;
        y /= len;
        z /= len;
    }
    ox = omc * x;
    oy = omc * y;
    oz = omc * z;
    gfx_mat_identity(r);
    /* glRotate's matrix, column by column. */
    r[0] = c + x * ox;
    r[1] = z * s + ox * y;
    r[2] = ox * z - y * s;
    r[4] = x * oy - z * s;
    r[5] = c + y * oy;
    r[6] = x * s + oy * z;
    r[8] = y * s + x * oz;
    r[9] = y * oz - x * s;
    r[10] = c + z * oz;
    gfx_mat_mul(m, m, r);
}

/* ---- textures: what both backends read from the files alike ---- */

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

size_t gfx_pc_level_bytes(int w, int h, int block, int bits) {
    if (block) {
        size_t bw = (size_t)((w + 3) / 4), bh = (size_t)((h + 3) / 4);
        return (bw ? bw : 1) * (bh ? bh : 1) * (size_t)block;
    }
    return (size_t)w * (size_t)h * (size_t)(bits / 8);
}

int gfx_pc_dds(const uint8_t *data, size_t size, GfxDds *out) {
    memset(out, 0, sizeof(*out));
    if (size < 128 || memcmp(data, "DDS ", 4) != 0) return 0;
    out->fourcc = image_dds_format(data, size);
    if (out->fourcc == DDS_NONE) return 0;
    out->h = (int)le32(data + 12);
    out->w = (int)le32(data + 16);
    out->levels = (le32(data + 8) & 0x20000u) ? (int)le32(data + 28) : 1;
    if (out->levels < 1) out->levels = 1;
    out->cube = (le32(data + 112) & 0x200u) != 0;
    out->data = data + 128;
    out->size = size - 128;
    return out->w > 0 && out->h > 0 && out->w <= 16384 && out->h <= 16384;
}

int gfx_tex_file_has_chain(const uint8_t *data, size_t size) {
    /* Every DDS keeps the levels it stores on the PC (BC1 to BC3 as they are, the others as RGBA8 level by level). */
    GfxDds d;
    return gfx_pc_dds(data, size, &d) && !d.cube && d.levels >= 2;
}

unsigned gfx_tex_estimate(const char *name, const uint8_t *head, size_t head_size, size_t file_size, int stage, int mips, int skip, int cap) {
    const char *dot = name ? strrchr(name, '.') : 0;
    int w = 0, h = 0, levels = 1, block = 0, k;
    uint64_t sum = 0;
    (void)stage;
    if (head_size >= 128 && memcmp(head, "DDS ", 4) == 0) {
        int fmt = image_dds_format(head, head_size);
        h = (int)le32(head + 12);
        w = (int)le32(head + 16);
        if (le32(head + 8) & 0x20000u) levels = (int)le32(head + 28);
        if (levels < 1) levels = 1;
        block = fmt == DDS_DXT1 ? 8 : (fmt >= DDS_DXT2 && fmt <= DDS_DXT5) ? 16 : 0;
        for (; cap > 0 && (w > cap || h > cap) && levels > 1; levels--) {
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
        for (k = 0; k < skip && w > 16 && h > 16 && levels > 1; k++, levels--) {
            w /= 2;
            h /= 2;
        }
        if (le32(head + 112) & 0x200u) {
            for (k = 0; k < levels; k++) sum += 6u * gfx_pc_level_bytes(w >> k ? w >> k : 1, h >> k ? h >> k : 1, block ? block : 0, 32);
            return (unsigned)sum;
        }
        if (!(mips & 1)) levels = 1;
        for (k = 0; k < levels; k++) sum += gfx_pc_level_bytes(w >> k ? w >> k : 1, h >> k ? h >> k : 1, block, 32);
        return (unsigned)sum;
    }
    if (dot && strcasecmp(dot, ".tga") == 0 && head_size >= 18) {
        w = head[12] | (head[13] << 8);
        h = head[14] | (head[15] << 8);
    } else if (dot && strcasecmp(dot, ".bmp") == 0 && head_size >= 26 && head[0] == 'B' && head[1] == 'M') {
        int32_t bh = (int32_t)le32(head + 22);
        w = (int)le32(head + 18);
        h = bh < 0 ? -bh : bh;
    }
    for (; cap > 0 && (w > cap || h > cap) && w > 16 && h > 16;) {
        w /= 2;
        h /= 2;
    }
    for (k = 0; k < skip && w > 16 && h > 16; k++) {
        w /= 2;
        h /= 2;
    }
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return (unsigned)file_size;
    sum = (uint64_t)w * (uint64_t)h * 4u;
    return (unsigned)((mips & 2) ? sum * 4u / 3u : sum);
}

const void *gfx_tex_data(unsigned tex) {
    /* The textures live in the GPU's memory: no storage on the CPU side (the Vita's figure of the heap's pages). */
    (void)tex;
    return 0;
}

const void *gfx_buf_storage(unsigned buf) {
    (void)buf;
    return 0;
}

/* ---- blocks the CPU writes and the draws read in place ---- */

void *gfx_block_alloc(size_t bytes, const char *what) {
    void *p;
    (void)what;
    if (!bytes) return 0;
    p = G->block_new(bytes);
    if (p) glview_mem_block(p, bytes);
    return p;
}

void *gfx_block_new(size_t bytes) {
    return bytes ? G->block_new(bytes) : 0;
}

void gfx_block_free(void *block) {
    if (!block) return;
    glview_mem_block(block, 0);
    G->block_free(block);
}

/* ---- memory: no budget on the PC ---- */

int gfx_mem_room(size_t bytes) {
    (void)bytes;
    return 1;
}

unsigned gfx_mem_free_kib(void) {
    uint64_t f = G->mem_free() / 1024u;
    return f > 0xFFFFFFFFu ? 0xFFFFFFFFu : (unsigned)f;
}

void gfx_mem_probes(char *out, size_t cap) {
    snprintf(out, cap, "no GPU memory budget on the PC");
}

void gfx_mem_chains(char *out, size_t cap) {
    snprintf(out, cap, "every DDS keeps its stored levels");
}

int gfx_mem_extra(void) {
    return 0;
}

/* The Vita3K vertex ring and vitaGL's streams do not exist here. */
void gfx_note_streams(int streams) {
    (void)streams;
}

void gfx_note_fetch(size_t bytes) {
    (void)bytes;
}

void gfx_note_fetch_again(void) {
}

int gfx_fetch_room(size_t bytes) {
    (void)bytes;
    return 1;
}

/* Index buffers checked against their vertices (the "mem index buffers" line), as on the Vita. */
static struct {
    unsigned buffers, vmax, imax, bad;
} g_ib;

void gfx_note_indices(const uint16_t *idx, int count, int vcount) {
    int i;
    g_ib.buffers++;
    if ((unsigned)vcount > g_ib.vmax) g_ib.vmax = (unsigned)vcount;
    if ((unsigned)count > g_ib.imax) g_ib.imax = (unsigned)count;
    for (i = 0; idx && i < count; i++) {
        if ((int)idx[i] >= vcount) g_ib.bad++;
    }
}

int gfx_mem_index_line(char *out, size_t cap) {
    if (!g_ib.buffers) return 0;
    snprintf(out, cap, "mem index buffers: %u checked since the last line (largest %u vertices, %u indices), indices outside their vertices %u",
             g_ib.buffers, g_ib.vmax, g_ib.imax, g_ib.bad);
    memset(&g_ib, 0, sizeof(g_ib));
    return 1;
}

/* ---- captures ---- */

static void be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static int png_chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n) {
    uint8_t head[8], tail[4];
    uLong crc = crc32(0L, Z_NULL, 0);
    be32(head, n);
    memcpy(head + 4, type, 4);
    crc = crc32(crc, head + 4, 4);
    if (n) crc = crc32(crc, data, n);
    be32(tail, (uint32_t)crc);
    return fwrite(head, 1, 8, f) == 8 && (!n || fwrite(data, 1, n, f) == n) && fwrite(tail, 1, 4, f) == 4;
}

int gfx_pc_write_png(const char *path, const uint8_t *rgba, int w, int h) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    size_t row = (size_t)w * 4 + 1, raw_n = row * (size_t)h;
    uLongf packed_n = compressBound((uLong)raw_n);
    uint8_t *raw = malloc(raw_n), *packed = malloc(packed_n), ihdr[13];
    FILE *f;
    int y, ok = 0;
    if (!raw || !packed || w <= 0 || h <= 0) {
        free(raw);
        free(packed);
        return 0;
    }
    for (y = 0; y < h; y++) {
        raw[(size_t)y * row] = 0;
        memcpy(raw + (size_t)y * row + 1, rgba + (size_t)y * (size_t)w * 4, (size_t)w * 4);
    }
    if (compress2(packed, &packed_n, raw, (uLong)raw_n, 6) == Z_OK && (f = fopen(path, "wb")) != 0) {
        be32(ihdr, (uint32_t)w);
        be32(ihdr + 4, (uint32_t)h);
        ihdr[8] = 8;  /* bits */
        ihdr[9] = 6;  /* RGBA */
        ihdr[10] = 0;
        ihdr[11] = 0;
        ihdr[12] = 0;
        ok = fwrite(sig, 1, 8, f) == 8 && png_chunk(f, "IHDR", ihdr, 13) && png_chunk(f, "IDAT", packed, (uint32_t)packed_n) &&
             png_chunk(f, "IEND", 0, 0);
        ok = fclose(f) == 0 && ok;
    }
    free(raw);
    free(packed);
    return ok;
}
