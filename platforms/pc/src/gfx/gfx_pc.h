/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/*
 * The PC's renderers behind the rendering interface (game/gfx.h; docs/PORTING_PC.md "Rendering (step C)"). Two
 * backends live in rfpc.exe and one is chosen at gfx_init:
 *   - Vulkan (platforms/pc/src/vulkan): the game drawn in a window;
 *   - null (gfx_null.c): everything gfx.h asks without drawing anything, for Headless=1 (tests without a window).
 * gfx_pc.c defines every gfx_* function: those both backends answer alike (matrices, the PC's fixed answers, the
 * memory figures' text) itself, the others by calling the backend chosen (GfxBackend). Each backend fills a table of
 * its own functions, named by GFX_BACKEND_API.
 */

#include "gfx.h"

#include <stddef.h>
#include <stdint.h>

/* The functions a backend gives: (return type, name, parameters, arguments). */
#define GFX_BACKEND_API(X) \
    X(int, init, (void), ()) \
    X(void, shutdown, (void), ()) \
    X(const char *, report, (void), ()) \
    X(void, screen_size, (int *w, int *h), (w, h)) \
    X(void, frame_begin, (void), ()) \
    X(void, frame_end, (int system_dialog), (system_dialog)) \
    X(unsigned, frame_number, (void), ()) \
    X(void, finish, (void), ()) \
    X(void, target_bind, (const GlTarget *t), (t)) \
    X(int, target_create, (GlTarget *t, int w, int h, int with_depth), (t, w, h, with_depth)) \
    X(void, target_free, (GlTarget *t), (t)) \
    X(void, viewport, (int x, int y, int w, int h), (x, y, w, h)) \
    X(void, scissor, (int on, int x, int y, int w, int h), (on, x, y, w, h)) \
    X(void, clear, (unsigned what, const float rgba[4]), (what, rgba)) \
    X(void, view_3d, (const GfxView3D *v), (v)) \
    X(void, view_frustum, (const float frustum[6]), (frustum)) \
    X(void, view_2d, (int w, int h, float left, float right, float bottom, float top), (w, h, left, right, bottom, top)) \
    X(void, state, (const GfxState *s), (s)) \
    X(void, blend, (int on), (on)) \
    X(void, blend_func, (int src, int dst), (src, dst)) \
    X(void, depth_test, (int on), (on)) \
    X(void, depth_write, (int on), (on)) \
    X(void, depth_func, (int func), (func)) \
    X(void, cull, (int on), (on)) \
    X(void, front_flip, (int on), (on)) \
    X(void, depth_bias, (int bias), (bias)) \
    X(GlTex, tex_rgba_mips, (const uint8_t *rgba, int w, int h, int repeat, int mips), (rgba, w, h, repeat, mips)) \
    X(GlTex, tex_file, (const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key), \
      (name, data, size, repeat, mip_mode, skip, plain, key)) \
    X(GlTex, tex_stage, (const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key), \
      (name, data, size, skip, mip_mode, key)) \
    X(GlTex, tex_stage_rgba, (const char *name, uint8_t **rgba, int w, int h, int skip), (name, rgba, w, h, skip)) \
    X(unsigned, tex_cube, (const uint8_t *data, size_t size), (data, size)) \
    X(unsigned, cube_from_targets, (unsigned cube, const GlTarget faces[6], int n), (cube, faces, n)) \
    X(GlTex, tex_face, (const uint8_t *rgba, int w, int h), (rgba, w, h)) \
    X(int, tex_write_rect, (unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1), \
      (tex, w, h, rgba, x0, y0, x1, y1)) \
    X(void, tex_repeat, (unsigned tex, int repeat), (tex, repeat)) \
    X(void, tex_free, (unsigned tex), (tex)) \
    X(uint32_t, tex_texel, (unsigned tex, int w, int x, int y), (tex, w, x, y)) \
    X(unsigned, buf_new, (void), ()) \
    X(int, buf_data, (unsigned buf, int kind, size_t bytes, const void *data, int dynamic, const char *what), \
      (buf, kind, bytes, data, dynamic, what)) \
    X(void, buf_free, (unsigned *buf), (buf)) \
    X(const void *, buf_peek, (int kind, unsigned buf), (kind, buf)) \
    X(void *, block_new, (size_t bytes), (bytes)) \
    X(void, block_free, (void *block), (block)) \
    X(void, buf_block, (int kind, unsigned buf, const void *block), (kind, buf, block)) \
    X(void, bind_vertices, (unsigned buf), (buf)) \
    X(void, bind_indices, (unsigned buf), (buf)) \
    X(void, basic_arrays_on, (unsigned arrays), (arrays)) \
    X(void, basic_arrays_off, (unsigned arrays), (arrays)) \
    X(void, basic_pointers, (int stride, size_t pos, int pos_dims, long nrm, long uv), (stride, pos, pos_dims, nrm, uv)) \
    X(void, basic_client, (const float *xyz, const float *uv), (xyz, uv)) \
    X(void, basic_texture, (int on), (on)) \
    X(void, basic_bind, (unsigned tex), (tex)) \
    X(void, basic_bias, (float bias), (bias)) \
    X(void, basic_color, (float r, float g, float b, float a), (r, g, b, a)) \
    X(void, basic_alpha_test, (int func, float ref), (func, ref)) \
    X(void, basic_lighting, (int on), (on)) \
    X(int, basic_lit, (void), ()) \
    X(void, basic_light, (const float dir[3], const float view[16]), (dir, view)) \
    X(void, basic_fog, (int mode, float start, float end, float density, const float color[3]), (mode, start, end, density, color)) \
    X(void, basic_modelview, (const float mv[16]), (mv)) \
    X(GfxProg *, prog_make, (const GfxProgDesc *d, const char *what), (d, what)) \
    X(GfxProg *, prog_make_mod, (const struct HlslShader *s), (s))     X(void, prog_free, (GfxProg *p), (p)) \
    X(void, prog_use, (GfxProg *p), (p)) \
    X(void, prog_frame, (GfxProg *p, const GfxFrameParams *f), (p, f)) \
    X(void, prog_material, (GfxProg *p, const GfxMatParams *m), (p, m)) \
    X(void, prog_projector, (GfxProg *p, const GfxProjParams *pp), (p, pp)) \
    X(void, prog_shadow, (GfxProg *p, const GfxShadowParams *sp), (p, sp)) \
    X(void, prog_sky, (GfxProg *p, const GfxSkyParams *sp), (p, sp)) \
    X(int, sun_shadow_make, (int side, int n), (side, n)) \
    X(int, sun_cascade_begin, (int k, const float proj[16], int keep), (k, proj, keep)) \
    X(void, sun_cascade_clear, (const int *rects, int n), (rects, n)) \
    X(void, sun_cascade_scissor, (const int *rect), (rect)) \
    X(void, sun_cascade_end, (void), ()) \
    X(void, sun_shadow_set, (const GfxSunShadow *s), (s)) \
    X(void, car_wet_pass, (int on), (on)) \
    X(void, scene_light_set, (const GfxSceneLight *l), (l)) \
    X(int, car_cover_make, (int k, int side), (k, side)) \
    X(void, car_cover_begin, (int k, const float proj[16]), (k, proj)) \
    X(void, car_cover_end, (void), ()) \
    X(unsigned, car_cover_tex, (int k), (k)) \
    X(void, rain_car, (const GfxRainCar *car), (car)) \
    X(void, rain_part, (unsigned tex, int first, int cls), (tex, first, cls)) \
    X(void, rain_part_cover, (unsigned map, int uv, float ref), (map, uv, ref)) \
    X(void, rain_maps, (const GfxRainMaps *m), (m)) \
    X(int, rain_able, (void), ()) \
    X(void, rain_glass, (const GfxRainGlass *g), (g)) \
    X(void, rain_glass_part, (unsigned tex, int first, int flags, unsigned copy), (tex, first, flags, copy)) \
    X(unsigned, rain_glass_copy, (void), ()) \
    X(int, rain_glass_escaped, (float *out, int cap), (out, cap)) \
    X(unsigned, screen_copy, (void), ()) \
    X(unsigned, target_copy, (void), ()) \
    X(unsigned, screen_depth_copy, (void), ()) \
    X(unsigned, target_depth_copy, (void), ()) \
    X(void, world, (int on, int x, int y, int w, int h), (on, x, y, w, h)) \
    X(void, post, (const GfxPost *p), (p)) \
    X(void, prog_modelview, (GfxProg *p, const float mv[16]), (p, mv)) \
    X(void, prog_reg, (GfxProg *p, int pixel, int reg, const float *v, int regs), (p, pixel, reg, v, regs)) \
    X(void, prog_maps, (const int *unit, const unsigned *tex, const float *bias, const uint8_t *addr, int n), (unit, tex, bias, addr, n)) \
    X(unsigned, prog_default_map, (int which), (which)) \
    X(void, prog_arrays, (GfxProg *p, const GfxLayout *l), (p, l)) \
    X(void, prog_bones, (GfxProg *p, const float *rows, int n), (p, rows, n)) \
    X(void, prog_unbind, (int was_used), (was_used)) \
    X(void, prog_status, (char *out, size_t cap), (out, cap)) \
    X(int, prog_cache_hits, (void), ()) \
    X(void, prog_limits, (char *out, size_t cap), (out, cap)) \
    X(void, draw_indexed, (int first, int count), (first, count)) \
    X(void, draw_indexed_client, (const uint16_t *idx, int count), (idx, count)) \
    X(void, draw_2d, (unsigned tex, const Gfx2DVert *v, int count), (tex, v, count)) \
    X(int, read_pixels, (int x, int y, int w, int h, uint8_t *rgba), (x, y, w, h, rgba)) \
    X(uint64_t, mem_free, (void), ()) \
    X(void, mem_heaps, (char *out, size_t cap), (out, cap)) \
    X(void, stats_lines, (void (*log)(const char *line)), (log)) \
    X(void, stats_tail, (char *out, size_t cap), (out, cap)) \
    X(int, gpu_zone, (int zone), (zone)) \
    X(void, gpu_take, (GfxGpuTimes *t), (t)) \
    X(void, wet_stats, (GfxWetStats *out), (out)) \
    X(int, prog_reads_wet, (const GfxProgDesc *k), (k)) \
    X(int, prog_reads_rain, (const GfxProgDesc *k), (k)) \
    X(void, mark, (const char *what, int car), (what, car)) \
    X(void, mark_clock, (float seconds), (seconds)) \
    X(unsigned, targets_epoch, (void), ())

typedef struct GfxBackend {
    const char *name;
#define GFX_FIELD(ret, name, params, args) ret(*name) params;
    GFX_BACKEND_API(GFX_FIELD)
#undef GFX_FIELD
} GfxBackend;

extern const GfxBackend gfx_null_backend;
extern const GfxBackend gfx_vk_backend;

/* A texture's file stored by its own levels (DDS, gfx_pc.c): what the Vulkan backend keeps as it is. */
typedef struct GfxDds {
    int w, h, levels;  /* sides of the first level kept, levels kept */
    int fourcc;        /* DDS_DXT1..DDS_DXT5, DDS_RAW (image.h) */
    int cube;          /* six faces */
    const uint8_t *data; /* first byte of the first level kept */
    size_t size;       /* bytes from there to the end of the file */
} GfxDds;

/* The DDS header's numbers; 0 when the file is not a DDS the port reads. */
int gfx_pc_dds(const uint8_t *data, size_t size, GfxDds *out);
/* Bytes of one level of a block-compressed DDS (block: 8 or 16) or of an uncompressed one (block 0, bits per texel). */
size_t gfx_pc_level_bytes(int w, int h, int block, int bits);

/* The PNG writer of the captures (RGBA8, row 0 at the top). 1 when written. */
int gfx_pc_write_png(const char *path, const uint8_t *rgba, int w, int h);
