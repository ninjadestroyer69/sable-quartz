/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/*
 * The rendering interface (PORTING "Rendering interface", step A2 of the PC version).
 *
 * Everything the game draws goes through these functions: frames, views (the main view, the rear view, the cockpit's
 * faces), render targets, textures in the game's formats, vertex and index buffers, the game's programs and the basic
 * program, render states, indexed draws, the 2D of the HUD and menus, read-back for the tests and the memory figures.
 * The game's logic (what is drawn, in which order, LOD, culling, sorting, which program a material takes) is common
 * code and calls these; each machine has its own implementation:
 *   - gfx_vitagl.c (states, targets, textures, buffers, draws, 2D, matrices, memory) and gfx_vitagl_prog.c (the CG
 *     programs) on the Vita, over vitaGL;
 *   - the Vulkan one on the PC (platforms/pc/src/vulkan).
 *
 * Written so that Vulkan can implement it:
 *   - the state of a draw is entirely given through this interface: GfxState (blend, depth, faces, bias), the program
 *     bound with its parameter blocks (GfxFrameParams, GfxMatParams, the model-view) or the basic program with its
 *     own (texture, colour, alpha test, light, fog, model-view), the vertex layout and the buffers. The setters change
 *     one field of the current state; the implementation groups them at the draw (Vulkan: pipeline = state + program +
 *     layout + pass, from a cache, or dynamic state). Nothing is read back from the machine's state, and no state
 *     comes from elsewhere (no matrix stack: matrices are values, gfx_mat_*);
 *   - parameters go in blocks: once a frame (GfxFrameParams), once a material (GfxMatParams), once a draw (the
 *     model-view);
 *   - the frame has an explicit end (gfx_frame_end), and a render target's pass is opened and closed by name
 *     (gfx_target_bind, the views).
 *
 * The interface imposes none of the Vita's choices: a backend stores a texture as it can (the Vita lays DXT chains out
 * itself, compresses the other stages' RGBA maps, resamples cube maps as longitude / latitude maps, has no
 * anisotropy), renders at its own size. The port's choices that change what is drawn are lines of port.h, read by the
 * common code (the cap of three maps, the faces composed by the CPU, the smaller rear view, the packed vertices...).
 *
 * Conventions: matrices are column-major float[16] (OpenGL's order); colours are 0..1 floats or RGBA8 words with red
 * in the low byte; textures and buffers are handles (0 none); blend factors use the game's D3DBLEND numbers.
 */

#include <stddef.h>
#include <stdint.h>

/* ---- handles ---- */

/* A texture made by the backend, with the size it was kept at (smaller than asked when the GPU's memory was short). */
typedef struct GlTex {
    unsigned tex;
    int w;
    int h;
} GlTex;

/* A render target: its colour texture (sampled like any texture, row 0 at v = 0), the backend's own handles (frame
   buffer, depth), its size. */
typedef struct GlTarget {
    unsigned fbo, tex, depth;
    int w, h;
} GlTarget;

/* ---- the machine and the frame ---- */

/* Opens the display and the GPU (the Vita: 960 x 544, its pools and heaps). 1 when it can draw. */
int gfx_init(void);
void gfx_shutdown(void);
/* The screen's size in pixels (the 2D of the HUD and menus is laid out on 960 x 544 and scaled by the caller). */
void gfx_screen_size(int *w, int *h);
/* A frame's start: the screen cleared (colour black, depth). */
void gfx_frame_begin(void);
/* A frame's end: the picture handed to the display (system_dialog: the system's dialog drawn over it). Explicit:
   nothing is drawn into this frame after it. */
void gfx_frame_end(int system_dialog);
/* Frames ended so far (a resource last used n frames ago, n >= 3, is no longer read by the GPU). */
unsigned gfx_frame_number(void);
/* Waits until the GPU has drawn everything asked so far (tests, read-back). */
void gfx_finish(void);
/* Counts the times every render target lost its picture: the PC's device made again after a loss, its targets made
   again and cleared as the game's Reset clears its target textures (spec_finitions_pc 6.3); 0 on the console, where it
   never happens. What the common code draws into a target only when that target's picture changes (the cockpit's
   faces, a still reflection mapper's faces, the fixed shadows, the studio's thumbnails: the game draws its faces every
   frame) is drawn again when this count moves. */
unsigned gfx_targets_epoch(void);
/* A diagnostic's labels, no effect on the drawing: the object the next draws are of (`what`, copied at once, 0 none;
   `car`: 0 the player's car, 1 + n the AI car n, -2 the safety car, -1 none) and the session's clock of this frame (s).
   The PC's renderer keeps them with each draw while its diagnostic option Checkpoints is on, to name the draws in
   flight at a device's loss (docs/PORTING_PC.md "The crashes of 25 November"); elsewhere they do nothing. */
void gfx_mark(const char *what, int car);
void gfx_mark_clock(float seconds);

/* ---- passes and views ---- */

/* The pass's target: a render target, or the screen (0). The viewport covers it. */
void gfx_target_bind(const GlTarget *t);
/* w x h colour target (2048 at most), with a depth buffer or not. 0 when the GPU's memory has no room (logged).
   with_depth: GFX_TARGET_DEPTH, and GFX_TARGET_WORLD for a target the 3D world is drawn into and shown in the world
   (the rear view): a backend that draws the world into a picture of floating point (the PC's ~Tone Mapping, gfx_world)
   makes it so too; the others ignore it. */
enum { GFX_TARGET_DEPTH = 1, GFX_TARGET_WORLD = 2 };
int gfx_target_create(GlTarget *t, int w, int h, int with_depth);
void gfx_target_free(GlTarget *t);
/* Viewport and scissor in the target's pixels, y from the bottom row of the target as stored. */
void gfx_viewport(int x, int y, int w, int h);
void gfx_scissor(int on, int x, int y, int w, int h);
enum { GFX_CLEAR_COLOR = 1, GFX_CLEAR_DEPTH = 2 };
/* Clears the scissored part of the target (rgba: the colour, with GFX_CLEAR_COLOR). */
void gfx_clear(unsigned what, const float rgba[4]);

/* 2D drawn into a target (the cockpit's faces, PORTING "Composition of the cockpit faces"). The backend's own check of
   it, run at start on request: gfx_target_selftest(run) (the report: gfx_target_report); gfx_target_check what it found
   (-1 not run, 0 nothing lands, 1 a plain target works, 2 one opened like the rear view's scene: depth, scissor,
   clear), gfx_target_flip whether a target's 2D must be turned upside down so that row 0 is v = 0, and
   gfx_face_level_mode how a single-level texture must be made to be sampled right when minified (0 as made, 1 with a
   one-level mip count, 2 neither: a new texture with its mips at each change). gfx_target_begin2d opens a target for
   2D the way the check found to work. */
void gfx_target_selftest(int run);
const char *gfx_target_report(void);
int gfx_target_check(void);
int gfx_target_flip(void);
/* 1 when a 3D view drawn into a target with the basic program comes out upside down for the programs that read the
   target (vitaGL: its fixed pipeline turns a target's rows over; seen in Vita3K with the shadow maps, whose shadows
   appeared once their maps were read upside down), 0 when it reads the way it was drawn (Vulkan). */
int gfx_target_basic_flipped(void);
int gfx_face_level_mode(void);
void gfx_target_begin2d(const GlTarget *t);

/* A 3D view in the bound target: viewport and scissor, depth cleared, depth test "<=", no culling, no blending, the
   projection of the frustum (planes left, right, bottom, top, near, far), front faces counter-clockwise or not (a
   flipped target turns them), and the basic program's light (ambient, sun colour; its direction: gfx_basic_light). */
typedef struct GfxView3D {
    int x, y, w, h;
    float frustum[6];
    int front_ccw;
    float ambient[3];
    float light_color[3];
} GfxView3D;
void gfx_view_3d(const GfxView3D *v);
/* The open 3D view's projection with other planes (the sky's planes). */
void gfx_view_frustum(const float frustum[6]);
/* 2D over the bound target: the whole target, no depth, no light, no culling, blending SRC_ALPHA / INV_SRC_ALPHA,
   an orthographic projection from (left, top) to (right, bottom) in pixels. */
void gfx_view_2d(int w, int h, float left, float right, float bottom, float top);

/* ---- matrices (values, column-major; each backend computes them its own way: the Vita as vitaGL did) ---- */

void gfx_mat_identity(float m[16]);
/* out = a x b (out may be a or b). */
void gfx_mat_mul(float out[16], const float a[16], const float b[16]);
/* m = m x T, m x R, m x S (glTranslate, glRotate in degrees about an axis, glScale). */
void gfx_mat_translate(float m[16], float x, float y, float z);
void gfx_mat_rotate(float m[16], float degrees, float x, float y, float z);
void gfx_mat_scale(float m[16], float x, float y, float z);

/* ---- render states ---- */

/* Blend factors: the game's D3DBLEND numbers. */
enum {
    GFX_ZERO = 1, GFX_ONE = 2, GFX_SRC_COLOR = 3, GFX_INV_SRC_COLOR = 4, GFX_SRC_ALPHA = 5, GFX_INV_SRC_ALPHA = 6,
    GFX_DST_ALPHA = 7, GFX_INV_DST_ALPHA = 8, GFX_DST_COLOR = 9, GFX_INV_DST_COLOR = 10, GFX_SRC_ALPHA_SAT = 11
};
/* Depth comparisons (and the basic program's alpha test). */
enum { GFX_NEVER, GFX_LESS, GFX_EQUAL, GFX_LEQUAL, GFX_GREATER, GFX_NOTEQUAL, GFX_GEQUAL, GFX_ALWAYS };

/* The states of a draw that a pipeline holds. */
typedef struct GfxState {
    uint8_t blend;       /* blending on */
    uint8_t src, dst;    /* its factors (GFX_ZERO...) */
    uint8_t depth_test;  /* depth tested */
    uint8_t depth_write; /* depth written */
    uint8_t depth_func;  /* GFX_LESS, GFX_LEQUAL... */
    uint8_t cull;        /* back faces removed (the front ones are the view's, gfx_view_3d) */
    uint8_t bias;        /* depth bias: the game's Overlay Z Bias, 0 none */
} GfxState;
/* The whole state at once. */
void gfx_state(const GfxState *s);
/* One field of the current state. */
void gfx_blend(int on);
void gfx_blend_func(int src, int dst);
void gfx_depth_test(int on);
void gfx_depth_write(int on);
void gfx_depth_func(int func);
void gfx_cull(int on);
/* The draws that follow take the other winding as their front faces (1), or the view's again (0): a copy drawn through a
   reflection (spec_scene_reflets 5.2: the game's culling "inverse" for the reflected copy). gfx_view_3d resets it. */
void gfx_front_flip(int on);
void gfx_depth_bias(int bias);

/* ---- textures ----
   Made from the game's own files and formats; the backend keeps them as it can. "repeat" wraps the coordinates (3D
   maps), else they are clamped (2D art). A texture no GPU heap can hold is made one level smaller, as Texture Detail
   would, and logged (glview.h). The upload name for the log: glview_upload_name. */

/* RGBA8 texels (row 0 first). The 2D art keeps one level; a 3D map (repeat) its mips. */
GlTex gfx_tex_rgba(const uint8_t *rgba, int w, int h, int repeat);
/* Same, the mips chosen apart (a power-of-two picture only). */
GlTex gfx_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips);
/* A picture file of the game (DDS: DXT1 / BC1, DXT3 / BC2, DXT5 / BC3, uncompressed; TGA, BMP, JPEG). mip_mode: 0 base
   level only, 1 the stored mips sampled at the nearest level (Texture Filter "Bilinear"), 2 blended levels
   ("Trilinear"), 3..6 blended levels with the anisotropy X2..X16 of the anisotropic filters (the Vita has none: as 2);
   skip: that many stored levels dropped first (the game's detail skip, while the sides stay above 16). A picture
   (not a DDS) is decoded by glview_decode_fit with plain and key: plain 0 image_decode's magenta (2D art, blots),
   plain 1 a material stage's map with the game's colour keys `key` (image.h). */
GlTex gfx_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key);
/* 1 when such a DDS keeps the chain it stores with mip_mode 1 or more (the Vita: DXT1 / DXT5, power-of-two sides, two
   levels or more). */
int gfx_tex_file_has_chain(const uint8_t *data, size_t size);
/* A map of a material's other stages (specular, bump, detail): repeated, mips as gfx_tex_file; a picture takes the
   game's colour keys `key` of its stage (gfx_tex_file with plain 1). */
GlTex gfx_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key);
/* The same map from RGBA texels (malloc'd, they become the function's), halved `skip` times first. */
GlTex gfx_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip);
/* A DDS cube map (six faces): the texture the programs' reflection reads; 0 when the file is not a cube map. */
unsigned gfx_tex_cube(const uint8_t *data, size_t size);
/* A cube map made from six faces drawn into n x n targets (the reflection mappers' CUBIC maps, spec_scene_reflets
   5.4): faces[i] holds the face +x, -x, +y, -y, +z, -z (Direct3D's order and orientation; row 0 at v = 0, as any
   target's). cube 0 makes the map, else the one made before is written again; the map is the one the programs'
   reflection reads, as gfx_tex_cube's (the Vita: its longitude / latitude resample, made by the CPU once the GPU has
   drawn the faces). faces 0 (with cube 0): a blank map of that side, made at the load. 0 when it cannot be made. */
unsigned gfx_cube_from_targets(unsigned cube, const GlTarget faces[6], int n);
/* A cockpit face the CPU writes in place: one level, repeated (spec_aiguilles 1.1). */
GlTex gfx_tex_face(const uint8_t *rgba, int w, int h);
/* Columns x0..x1-1 of rows y0..y1-1 of a w x h RGBA picture written into the same place of such a face. The caller
   makes sure the GPU no longer reads it (gfx_frame_number). */
int gfx_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1);
/* The texture's wrap mode changed (a target sampled by a scene). */
void gfx_tex_repeat(unsigned tex, int repeat);
void gfx_tex_free(unsigned tex);
/* GPU bytes a texture file will take once made (an estimate for the budget, from its first bytes): see glview.h. */
unsigned gfx_tex_estimate(const char *name, const uint8_t *head, size_t head_size, size_t file_size, int stage, int mips, int skip,
                          int cap);
/* Tests (the start-up check of 2D targets): the texel (x, y) of a texture of width w as stored, RGBA8; 0 when the
   backend cannot read it back. */
uint32_t gfx_tex_texel(unsigned tex, int w, int x, int y);
/* The texture's storage on the CPU side, 0 when the backend has none (the Vita: the texture cache's page counts). */
const void *gfx_tex_data(unsigned tex);

/* ---- buffers ----
   Vertex and index buffers. A static buffer is written once; a dynamic one again (gfx_buf_data). Without room in the
   GPU's memory the data is not stored (logged) and the buffer must not be drawn. Blocks are GPU memory the CPU writes
   and the draws read in place (the effects' vertices). */
enum { GFX_VERTICES, GFX_INDICES };
unsigned gfx_buf_new(void);
/* The buffer's data (bytes copied), static or dynamic. 0 when there is no room (nothing stored). */
int gfx_buf_data(unsigned buf, int kind, size_t bytes, const void *data, int dynamic, const char *what);
void gfx_buf_free(unsigned *buf);
/* Tests (the occlusion's reference picture): where the backend keeps a buffer's bytes, 0 when it cannot say;
   gfx_buf_storage the same without binding it (the memory counts of the cars' loads). */
const void *gfx_buf_peek(int kind, unsigned buf);
const void *gfx_buf_storage(unsigned buf);
/* A block of GPU memory the CPU writes (uncached), 0 when none can hold it (logged; counted by the budget, glview.h);
   gfx_block_new the same without the budget's check nor count. The buffer takes it as its storage, without a copy
   (buf 0: the buffer bound now). */
void *gfx_block_alloc(size_t bytes, const char *what);
void *gfx_block_new(size_t bytes);
void gfx_block_free(void *block);
void gfx_buf_block(int kind, unsigned buf, const void *block);
/* The buffers of the next draws (0: none, client memory). */
void gfx_bind_vertices(unsigned buf);
void gfx_bind_indices(unsigned buf);

/* ---- the basic program ----
   The fixed function of old: a base map times a colour, lit by the view's sun or not, the scene's fog, an alpha test.
   It draws the materials without a program of their own (the "noshaders" test, a program that failed), the shadow
   quads, and the 2D (the headlights' beams are a program of their own, f.proj). Its vertices: position (3 floats, 2 in
   2D), normal (3 floats), uv (2 floats), colour
   (RGBA8), each array switched on and pointed at apart. */
enum { GFX_ARR_POS = 1, GFX_ARR_NRM = 2, GFX_ARR_UV = 4, GFX_ARR_COL = 8 };
void gfx_basic_arrays_on(unsigned arrays);
void gfx_basic_arrays_off(unsigned arrays);
/* Pointers into the bound vertex buffer (byte offsets), or into client memory with no buffer bound: position (dims 2
   or 3), normal and uv may be -1 (left as they are). */
void gfx_basic_pointers(int stride, size_t pos, int pos_dims, long nrm, long uv);
/* The same into client memory: 3D positions and uvs (tight), for small quads. */
void gfx_basic_client(const float *xyz, const float *uv);
void gfx_basic_texture(int on);
void gfx_basic_bind(unsigned tex);
/* The level bias the basic program samples its bound texture with, from the next draw (a material's base stage, as
   gfx_prog_maps; 0 none). The 2D and the port's own quads keep 0. */
void gfx_basic_bias(float bias);
void gfx_basic_color(float r, float g, float b, float a);
/* Alpha test: func GFX_GEQUAL / GFX_GREATER against ref, GFX_ALWAYS (or 0) off. */
void gfx_basic_alpha_test(int func, float ref);
/* Lighting by the view's sun (honoured unless the emulator's "nolight"); gfx_basic_lit: what the last call left. */
void gfx_basic_lighting(int on);
int gfx_basic_lit(void);
/* The sun's direction (towards the scene, world space) seen from `view`. */
void gfx_basic_light(const float dir[3], const float view[16]);
/* The scene's fog: mode 0 off, 1 linear, 2 exp, 3 exp2. */
void gfx_basic_fog(int mode, float start, float end, float density, const float color[3]);
/* The model-view of the next basic draws. */
void gfx_basic_modelview(const float mv[16]);

/* ---- the game's programs ----
   A program draws a material of the game: the family of its shader (spec_shaders 4.2, 4.3), the maps it reads and the
   uv pair of each, the vertex it takes, the alpha test. shaders.c finds the description from the material and the
   game's rules (level, downgrades, the port's cap of maps); each backend writes the program from the description alone
   (the Vita: CG compiled by the console, gfx_vitagl_prog.c; the PC: GLSL made into SPIR-V). What each family computes:
   PORTING "Rendering interface", part 3. A mod's HLSL shader is read and analysed by hlsl.c (HlslShader) and translated
   by the backend. */

/* The maps a program may read: up to four diffuse maps, the specular map, the bump map, the cube map. */
enum { RS_T0, RS_T1, RS_T2, RS_T3, RS_SPEC, RS_BUMP, RS_CUBE, RS_COUNT };

/* The output formula of a program (spec_shaders_restes 4: what the game's shader file computes with the defines of its
   block). c is the diffuse maps' combination (GfxProgFeat.combo), D the light on four components (D.a = sat(Camb.a +
   O.a)), S the specular term (alpha 0), E the reflection (alpha 1 in DX9), V the vertex colour (lit per vertex in DX7),
   k the blend stage's percentage, t1 / t4 the second diffuse map / the specular map. shaders.c writes each one as the
   program's text (shader_pixel_body), once for both machines. */
enum {
    SH_UNLIT,       /* c x V (DX7: V lit per vertex, its specular added after with vspec) */
    SH_NOV,         /* c: no vertex colour (TexMod) */
    SH_LIT,         /* D x c x V */
    SH_SPEC,        /* (D x c + S) x V */
    SH_C_LERPK,     /* lerp(c D, E D, k) x V */
    SH_C_ADDK,      /* (c D + E D k) x V */
    SH_C_ADD_CA,    /* (c D + E D c.a) x V */
    SH_C_ADD_T1A,   /* (c D + E D t1.a) x V */
    SH_C_ADD_T1C,   /* (c D + E D t1) x V */
    SH_C_ADD_T1G,   /* (c D + E D dot(t1, (0.30, 0.59, 0.11, 1))) x V */
    SH_C_LERP_CA,   /* lerp(c D, E D, c.a) x V */
    SH_CS_LERPK,    /* lerp(c D + S, E D, k) x V */
    SH_CS_ADD,      /* c D + E D + S V */
    SH_CS_ADD_CA,   /* c D + E D c.a + S V */
    SH_CSM_ADD_SG,  /* (c D + S + E dot(t4, (0.30, 0.59, 0.11, 0)) D) x V */
    SH_CSM_SWAP,    /* (c D + S + E t4 D) x V, S weighted by c.a */
    SH_BS,          /* bump specular map: Dd = D x c (Dd.a = lerp(t1.a, 1, Camb.a) with matalpha); (Dd + S - Dd S O.a) x V */
    SH_BC_LERPK,    /* lerp(c, E, k) x D x V */
    SH_BC_ADD_CA,   /* (c + E c.a) x D x V */
    SH_BC_ADD_T1A,  /* (c D + E t1.a) x V */
    SH_BCS_ADD_CA,  /* (c D + S + E D c.a) x V */
    SH_BCS_ADD_SA,  /* (c D + S + E D t4.a) x V */
    SH_BCS_ADDK,    /* (c D + S + E D k) x V; with matalpha D.a = lerp(t1.a, 1, Camb.a), E.rgb x (1 - D.a) */
    SH_SPEC_DA,     /* DX8 T0T1 / T0xT1 specular: rgb sat(D c + S), alpha D.a; x V */
    SH_8C_LERPK,    /* DX8: sat(lerp(c, E, k)) x D x V */
    SH_8C_ADDK,     /* DX8: sat(c + E k) x D x V */
    SH_8C_LERPK_R,  /* DX8 T0T1: sat(lerp(E, c, k)) x D x V */
    SH_8C_ADD_BAG,  /* DX8: (sat(t0.rgb + grey(E) t0.a), t0.a) x D x V */
    SH_8C_ADD_T1A,  /* DX8: sat((E.rgb, 1) t1.a + t0) x D x V */
    SH_8C_LERP_BAG, /* DX8: sat(lerp((t0.rgb D, t0.a), grey(E) (D, 1), t0.a)) x V */
    SH_8CS_LERPK,   /* DX8: sat(lerp(t0 D, E D, k)), rgb + S, x V */
    SH_8CS_ADD,     /* DX8: (sat(sat(t0.rgb + E.rgb) D.rgb + S), t0.a) x V */
    SH_8CS_MAP,     /* DX8: sat(sat(lerp(t0, E, k)) D + S) x V */
    SH_FORMS
};

/* The family's features (shaders.c: from the shader's GFX block, its files and defines; from its name for a block the
   port does not know). */
typedef struct GfxProgFeat {
    uint8_t light;    /* 0 none, 1 per vertex (DX7), 2 per pixel */
    uint8_t form;     /* SH_* */
    char combo[14];   /* the diffuse maps' combination: digits 0..3 for t0..t3, '+', '*', '(', ')', 's' for saturate(, 'v' for
                         lerp(t1, t0, V.a), 'k' for lerp(t0, t1, k), 'm' for (t0.rgb x lerp(t1.rgb, 1, Camb.a), t0.a), 'a'
                         for t0 + t1 V.a, 'u' for t0 x t1 V.a, 'w' for the DX7 lerp(t0, t1, V.a) */
    uint8_t spec;     /* 0 none, 1 colour, 2 map (t4) */
    uint8_t specsat;  /* the specular term: 0 sat(p^n x Cspec + O) (x the map); 1 sat(p^n + O) x Cspec (x the map, or x c.a
                         with SH_CSM_SWAP); 2 sat(H.N) x the map (DX8, no power) */
    uint8_t bump;     /* 0 none; 1 tangent frame, its light normalized per pixel; 2 tangent frame, its light as interpolated
                         and the power of the clamped H.N (bump specular map); 3 world frame (the map's normal turned by the
                         interpolated frame, not normalized) */
    uint8_t cube;     /* a cube map is read (E) */
    uint8_t dx8;      /* DX8: the normal as interpolated (not normalized), specular per vertex half vector */
    uint8_t vspec;    /* DX7: the specular colour per vertex, added after the maps (Direct3D's fixed specular) */
    uint8_t vcube;    /* DX7: the reflection vector per vertex */
    uint8_t ambonly;  /* DX7 non-directional: V x sat(Camb + Cdir) per vertex */
    uint8_t fogz;     /* Direct3D's fixed fog: per vertex on the eye depth |z|, with the scene's mode (GfxFrameParams.sun[3]) */
    uint8_t lerp2;    /* two map sets mixed by GfxMatParams.kz: t1 the second base, t2 the second specular map, t3 the second
                         bump map */
    uint8_t matalpha; /* MulT1MatAlpha: c = 'm', and D.a = lerp(t1.a, 1, Camb.a) */
    uint8_t ehalf;    /* the reflection by the normalized eye vector (else the vertex's, as interpolated) */
    uint8_t proj;     /* the headlights' projection (spec_phares 6.5): T0 the receiver's base map at uv pair 0, T1 the
                         projected map at the coordinates of GfxProjParams.tex; c = sqrt(max(0, N.l)); out = T1 x c x T0,
                         alpha x GfxProjParams.alpha; no fog, no vertex colour; the alpha test (test) on T0's alpha.
                         2: the beam as a light (port choice ~Beam Light, shader_proj_light_text): the same maps, the
                         eye-space point, normal and fog fraction given to the pixel, which adds T0 x the material's
                         diffuse x the light of the car's two lamps (GfxProjParams.lamp, lamp2, up, col; T1 the
                         stencil); a backend with the wet look (~Wet Track Look) adds the light the water reflects of
                         each lamp */
    uint8_t shadow;   /* a shadow's projection (spec_ombres 6.4, 6.5), its block GfxShadowParams: T0 the shadow map
                         (alpha = coverage), read at q.xy / q.w (q = tex x eye-space point, divided per vertex) clamped
                         to rect; out = the fog's colour x (1 - f) with alpha = coverage x k.x (f the scene's fog
                         fraction, per vertex). 2: with the fixed blot T1 read at the coordinates of amb, b = T1 x k.y:
                         rgb = b.rgb under the fog, alpha = sat(coverage x k.x x (1 - b.a) + b.a). Only the position
                         of the vertex is read. */
    uint8_t blur;     /* the shadow map read as the mean of 5 readings in a cross, k.zw apart (Shadow Blur) */
    /* The scene's omni lights (spec_eclairage 3, 4; GfxMatParams.op / oc / on): 0 none; 1 the DX9 and DX8 programs' term
       O, per vertex (sum over the lights of f(N.l) x colour x (1 - d x 1/range) when d^2 < range^2 and N.l > 0, held to
       0..1), added to the light before it is held (D = sat(... + O)); 3 the DX7 one: added to the lit vertex colour,
       which is then held, its alpha the vertex's own. */
    uint8_t omni;
    uint8_t omni_sqrt; /* f = sqrt (DX9, DX8), else N.l (DX7) */
    uint8_t omni_half; /* O x 0.5 after the sum (the vertex shaders of the specular families) */
    uint8_t omni_spec; /* the specular with O: 1 sat(sp x Cspec + O) (x the map), 2 sat(sp + O) x Cspec (x the map) */
    uint8_t omni_smooth; /* BumpSpecMap: O.a = 1 with a light in the list; rgb = D + S - D x S x O.a ("add smooth") */
    uint8_t omni_vcol; /* the DX8 pixel shaders that add the vertex colour in place of O (their v0 for v1) */
    /* The port's dynamic sky (a port feature, not the game's: ~Dynamic Sky, sky.c; PORTING "Dynamic sky, clouds,
       weathers and storms (the port's own)"), drawn on the mesh of the scene's SKY instance in place of its textures.
       1: only the position of a vertex is read; the pixel computes the sky of its direction (the atmosphere, the sun,
       the moon, the stars, the clouds marched through the noise atlas T0, the lightning), from the block GfxSkyParams
       and the frame's fog. Never a material of the game. 2: the clouds' shadow map (~Cloud Shadows): drawn on a quad over
       a render target (its position is the target's -1..1), each texel the share of the sun that reaches the ground's
       point under it through the same clouds (the block's rows 22 and 23 place it). 3: the drops on the screen
       (~Raindrops On Screen): a quad over the screen, the picture's copy (T0, gfx_screen_copy) seen through the drops
       the block's rows 22 and 23 describe. 4: the rain in the air (~Rain Streaks): a cylinder about the eye drawn with
       the model-view, its point given to the pixel, streaks on it as rows 0, 22 and 23 say (rows 1 to 19: the lamps
       lighting them, ~Headlights In Rain). 5: the splashes and the spray (~Rain Splashes, splash.h): quads turned to the
       eye drawn with the model-view, four uv pairs (the corner and the splash's numbers), the normal (its time, code
       and drop) and the colour (its light) given to the pixel. 6: the beams in the air (~Beam In Air, lights.h): a quad
       over the main view (its position -1..1), T0 the scene's depth (gfx_screen_depth_copy), the lamps and the medium in
       the block's rows (lights_air_text). 7: the splashes' veil (~Rain Splash Veil, splash.h): a quad over the main view,
       T0 its depth just copied (read at the pixel), the splashes' tables, the lamps and the view in the block's rows. 8:
       the light sky (~Light Sky, sky.c sky_lite_params): drawn as 1, the pixel reads its direction's sky in the table on
       T0 and adds the sun's and the moon's discs, the frame's fog (the block's rows 0 to 6); no march: the console's. 9:
       the drops on the camera's lens (~Rain Lens Drops, rainfx.h): a quad a drop over the main view (its position the
       view's -1..1 and the drop's water height, its normal the drop's centre and radius, its uv the corner in the drop,
       given to the pixel), T0 the scene's copy bent and blurred under it, the view in the block's rows 0 and 1. 10: the
       drops on the rear view's mirror (~Rain Mirror Drops, rainfx.h): a quad over the mirror's map (its corners -1..1),
       T0 the map's copy (gfx_target_copy), the fall and the light in the rows 0 to 2. 11: the drops leaving the cars
       (~Rain Car Drips, rainfx.h): quads in the world (the modelview the view's), their numbers in the normal and the
       colour's bytes, the uv their corner, T0 the sky's noise atlas, the light in the rows 0 to 3. */
    uint8_t sky;
} GfxProgFeat;

/* What a program is made for: the features, the uv pair each sampler reads (-1 unused), the vertex layout (uv pairs,
   tangents, skin), the alpha test, a mod's shader (its index among the GFX definitions, -1 the port's own). Compared
   whole (memcmp) to find a program already made: zeroed before it is filled. skin (the port's animated pit crew,
   crew.h; never a material of the game): the vertex also carries its joints and their weights (GfxLayout arrays 9 and
   10), and the position and the normal are first carried by the palette of gfx_prog_bones (shader_skin_body). */
typedef struct GfxProgDesc {
    GfxProgFeat f;
    int8_t uv[RS_COUNT];
    uint8_t uv_sets, tangents, test, skin;
    uint8_t has_tex[RS_COUNT];
    int16_t mod;
} GfxProgDesc;

/* What the vertex program of a description gives the pixel program, and the parameters each reads (shaders.c
   shader_prog_needs): the backends declare these, the shared text (shader_vertex_body, shader_pixel_body) uses them. */
typedef struct GfxProgNeeds {
    uint8_t e;       /* vE: the eye-space position (eye -> point) */
    uint8_t tframe;  /* vT, vBn: the tangent and binormal turned (world-frame bump) */
    uint8_t tlight;  /* vL: the light in the tangent frame */
    uint8_t et;      /* vEt: the eye in the tangent frame (DX9 bump specular map), or the DX8 tangent half vector */
    uint8_t vh;      /* vH: the DX8 half vector per vertex */
    uint8_t vs;      /* vS: the DX7 specular per vertex */
    uint8_t vr;      /* vR: the DX7 reflection vector per vertex */
    uint8_t famb, fdif, fsun, fspc, fkk, fkz, fw; /* pixel parameters read */
    uint8_t vsun, vamb, vdif, vspc;               /* vertex parameters read */
} GfxProgNeeds;
void shader_prog_needs(const GfxProgDesc *k, GfxProgNeeds *n);
/* The shared text of a program (CG syntax: float2/3/4, saturate, lerp, rsqrt; the PC maps them to GLSL). The vertex
   body reads pe (the eye-space position, float4), nr (the normal turned, not normalized), tg / bn (tangent and binormal
   turned, when the layout has them), col (the vertex colour) and the vertex parameters; it writes oCol, oN (normal and
   fog fraction in .w), oE, o5, o6 (the varyings GfxProgNeeds names, slot 5: vT / vL / vH / vS, slot 6: vBn / vEt / vR)
   and oO (omni). The pixel body, part 0: the maps t0..t5 (float4, the backend reads them or puts white / a flat bump),
   the varyings and the pixel parameters, up to Rw (the reflection's world direction) when the program reads a cube
   map; the backend then reads E (float4) from it; part 1 ends with float4 o, before what Direct3D does after the pixel
   shader (the clamp, the fog, the port's tint, the alpha test), which the backend writes. Returns the length. */
size_t shader_vertex_body(const GfxProgDesc *k, char *out, size_t cap);
size_t shader_pixel_body(const GfxProgDesc *k, int part, char *out, size_t cap);
/* The pixel body of the beam as a light (GfxProgFeat.proj 2), the same text for both machines: it reads t0 (the base
   map), t1 (the stencil), vP (the eye-space point), vN (the normal, not normalized), vF (the scene's fog fraction, 1
   none) and fLamp, fLamp2, fUp, fFwd, fCol, fAlb (float4) and fA (GfxProjParams' lamp, lamp2, up, fwd, col, dif and
   alpha); it declares, for each lamp i (0 lamp, 1 lamp2), float3 bLi (toward the lamp, unit) and float3 bEi (its light
   there per unit of N.l, before the eye's response), and writes float4 o (the light added, rgb; alpha: the base map's x
   fA). Returns the length. */
size_t shader_proj_light_text(char *out, size_t cap);
/* The skinning of a description with skin, the same text for both machines: from aPos and aNrm (the mesh's bind space),
   the joints aJnt (4 normalized bytes: the palette's index / 255) and their weights aWgt (4 normalized bytes), it
   declares sp and sn, the position and the normal in the model's space, which the backend then turns by the
   model-view in place of aPos and aNrm. The backend declares the palette vBone (GFX_SKIN_BONES x 3 rows) and the macro
   SKIN_ROW(j), the first row of joint j (a float holding a whole number) as an index of vBone. Returns the length. */
size_t shader_skin_body(char *out, size_t cap);
/* The port's dynamic shadows (~Dynamic Shadows, a backend that reads gfx_sun_shadow_set): the colour of a DX7 program lit
   per vertex (light 1, not ambonly) without the sun's term, its ambient and omni lights only, written after
   shader_vertex_body into oColS from colIn (the colour before it, which the backend keeps); the pixel then takes
   lerp(oColS, oCol, the sun's share). 0 (nothing) for another program. */
size_t shader_vertex_shade_body(const GfxProgDesc *k, char *out, size_t cap);
/* The term of the sun's light a lit pixel program (light 2) takes the cosine of (its "nl": the light's direction on the
   normal, in eye space or the tangent frame by its bump), the text shader_pixel_body writes in its D. */
const char *shader_pixel_nl(const GfxProgFeat *f);

/* A program made by the backend. */
typedef struct GfxProg GfxProg;
struct HlslShader;
/* The port's program of a description, 0 when it cannot be made (logged in shaders.txt). Its samplers take the
   texture units in the order RS_T0..RS_CUBE of those it reads (shaders.c prog_units). */
GfxProg *gfx_prog_make(const GfxProgDesc *d, const char *what);
/* A mod's shader as hlsl.c analysed it, 0 when the backend cannot take it (logged): its sampler sN reads unit N. */
GfxProg *gfx_prog_make_mod(const struct HlslShader *s);
/* A program given back (port choice ~Series Refresh: the shaders of the series left, shaders.c shaders_series_reset):
   no draw uses it from this call on, and the backend lets it go once the frames already drawn with it are done (the
   PC: with its pipelines; the Vita: at the next frame's start, the GPU idle). 0 does nothing. */
void gfx_prog_free(GfxProg *p);
/* The program of the next draws (0: none, the basic program). */
void gfx_prog_use(GfxProg *p);
/* The parameters of a program, in blocks. Once a frame (or when the projection or the fog change): the projection,
   the fog (in, out, density, mode; mode 0 off), the sun in eye space (towards it; .w the scene's own fog mode 0..3 for
   Direct3D's fixed fog, GfxProgFeat.fogz), the fog's colour, the rows of the eye -> world rotation (the reflection's
   lookup). */
typedef struct GfxFrameParams {
    float proj[16];
    float fog[4];
    float sun[4];
    float fog_color[4];
    float w[3][4];
} GfxFrameParams;
/* Once a material: Camb (scene ambient x material ambient + emissive; .a the material's ambient alpha), Cdir (sun x
   diffuse), Cspec (sun x specular; .a the power), the stage's percentage, the alpha reference, the tint (rgba, the
   result's factor), kz the bump stage's own float (pixel c4.z: the mix of the two sets, GfxProgFeat.lerp2). A program
   with omni lights (GfxProgFeat.omni) also reads its object's list (spec_eclairage 3.2): `on` lights (0..6), op[i] the
   light's position in eye space and its range squared, oc[i] its colour x Intensity^2 and 1 / range; the others zero.
   car: 1 when the draw is a car's (~Rain Car Shelter: its surfaces take the rain only where the cars' cover map,
   GfxSunShadow.cover, has nothing over them, and never the ground's standing water), 0 any other draw. */
#define GFX_OMNI_MAX 6
typedef struct GfxMatParams {
    float amb[4], dif[4], spc[4];
    float kk, ref, kz;
    float tint[4];
    float op[GFX_OMNI_MAX][4], oc[GFX_OMNI_MAX][4];
    float on;
    float car;
    /* 1: a road of the track (a material the TDF's paved blocks name: Sound=dry, wet or rumble, track.c g_mat_road):
       the wet look takes it as asphalt or concrete whatever its colour (~Wet Track Look); 0 any other surface */
    float road;
    /* The scene's ambient's part of amb (the material's ambient x the scene's x its intensity, held to amb), its rest
       being the material's own glow (emissive, a backlit instrument's least): the part ~Directional Light turns by the
       surface's direction (GfxSceneLight) and ~Ambient Occlusion darkens; a = 1. 0 for an unlit material. */
    float la[4];
} GfxMatParams;
void gfx_prog_frame(GfxProg *p, const GfxFrameParams *f);
void gfx_prog_material(GfxProg *p, const GfxMatParams *m);
/* A projection program's own block, in place of GfxMatParams (f.proj): tex maps an eye-space point p to
   q = tex x p, its texture coordinates being q.xy / q.w, divided per vertex as the game's vertex shader does; dir
   points to the projector's lamp, eye space (the facing term); alpha the receiver's ambient alpha; ref the alpha
   reference of a tested receiver. The beam as a light (GfxProgFeat.proj 2, ~Beam Light) also reads: lamp and lamp2,
   the places of the car's two lamps (each side's) in eye space, in lamp.w the tangent of the hot spot's drop under
   their horizontal, in lamp2.w 1 when the projected map is ~Beam Light's stencil (its brightness already held), 0 the
   picture itself; up, the car's up axis in eye space and in w the share of the peak left above the cut-off; fwd, the
   car's forward on its level in eye space (no light behind each lamp); col, one lamp's colour x its peak intensity (cd)
   x the eye's exposure (scene light per lux), so that the light of a lamp at a point is col x stencil x profile x N.l /
   d^2; in fwd.w and col.w the first lamp's offset from the pair's middle in the projected map's coordinates (u, v: its
   stencil read there moved by it, the second lamp's by the opposite); dif, the receiver's material diffuse (0..1); car 1
   when the receiver is a car's surface (the wet look's rule for a car: wet only where the cars' cover map leaves it
   open, never the ground's water; ~Rain Car Shelter), 0 the track's; spc, the receiver's material specular colour
   (0..1; 0 when its program has no specular) and in w its power: the gloss of the lamps' light, x its specular map
   (the program's SPEC map: white without one) read at the receiver's uv pair spec_uv (0..3). */
typedef struct GfxProjParams {
    float tex[16];
    float dir[4];
    float alpha, ref;
    float lamp[4], up[4], fwd[4], col[4], dif[4], lamp2[4];
    float car;
    float spc[4];
    float spec_uv;
} GfxProjParams;
void gfx_prog_projector(GfxProg *p, const GfxProjParams *pp);
/* A shadow program's own block, in place of GfxMatParams (f.shadow): tex maps an eye-space point to the shadow map's
   coordinates (its cell of the texture included), amb to the blot's; rect the cell (u0, v0, u1, v1, half a texel
   inside) the readings are clamped to; k = strength, the blot's intensity, the blur's step in u and in v; dir and
   centre: the receiver's tests. */
typedef struct GfxShadowParams {
    float tex[16];
    float amb[16];
    float rect[4];
    float k[4];
    float dir[4];    /* towards the light, eye space; w 1: the tests of a fixed receiver (spec_ombres 6.2), per pixel
                        on the triangle's own plane (its normal n from the derivatives of the eye-space position, turned
                        to the eye): drawn only where n.dir >= -0.087156 |n|, n.(centre - p) >= 0 and the point lies
                        from 2.5 R before the centre to 150 R after it along the light; w 0: no test (a moveable
                        receiver) */
    float centre[4]; /* the shadow's centre, eye space; w its radius R */
} GfxShadowParams;
void gfx_prog_shadow(GfxProg *p, const GfxShadowParams *sp);
/* The dynamic sky's own block, in place of GfxMatParams (f.sky; sky.c fills it, sky_program_text says what each row
   means to the program). World directions are unit vectors, y up; colours are linear radiances before the exposure. */
#define GFX_SKY_ROWS 48
typedef struct GfxSkyParams {
    float v[GFX_SKY_ROWS][4];
} GfxSkyParams;
void gfx_prog_sky(GfxProg *p, const GfxSkyParams *sp);
/* Once a draw (when it changes): the model-view. */
void gfx_prog_modelview(GfxProg *p, const float mv[16]);
/* A mod's register (c0..: `regs` vec4 rows of v; pixel 1 for the pixel shader's). */
void gfx_prog_reg(GfxProg *p, int pixel, int reg, const float *v, int regs);
/* The maps of a material: tex[i] on unit[i], in that order, sampled with the level bias bias[i] (bias 0: none). The
   bias is Direct3D's D3DSAMP_MIPMAPLODBIAS, added to the level the GPU computes before it picks the level(s) read: the
   game gives each sampler the bias of the material's stage it reads (spec_materiaux_textures 5; GmtStage.mip_bias).
   A machine bounds it to what its GPU takes (the Vita: -3.875 .. +4 in eighths, PORT_VITA_LOD_BIAS_RANGE). addr[i]
   (addr 0: all 0): 0 the texture's own addressing, else GFX_ADDR_SET with Direct3D's D3DSAMP_ADDRESSU, V and W of the
   sampler (two bits each: GFX_ADDR_WRAP, GFX_ADDR_CLAMP, GFX_ADDR_MIRROR), the GFX block's SamplerState for the stage
   the sampler reads (spec_shaders 1.3, point 5). */
#define GFX_ADDR_SET 0x80u
enum { GFX_ADDR_WRAP, GFX_ADDR_CLAMP, GFX_ADDR_MIRROR };
#define GFX_ADDR_U(a) ((unsigned)(a)&3u)
#define GFX_ADDR_V(a) (((unsigned)(a) >> 2) & 3u)
#define GFX_ADDR_W(a) (((unsigned)(a) >> 4) & 3u)
void gfx_prog_maps(const int *unit, const unsigned *tex, const float *bias, const uint8_t *addr, int n);
/* The maps a program reads where the material has none: white (diffuse), flat (bump), black (reflection). */
enum { GFX_MAP_WHITE, GFX_MAP_FLAT, GFX_MAP_BLACK };
unsigned gfx_prog_default_map(int which);
/* The vertex of the bound buffer: byte offsets of position (3 floats), normal, colour (4 bytes, b g r a), uv pairs 0-3
   (2 floats each), tangent and binormal; normal, tangent and binormal are 3 signed bytes each when `packed` (the port's
   choice PORT_PACKED_VERTICES), else 3 floats; then, for a program with skin, the joints and their weights (4 unsigned
   bytes each, read normalized); bit k of `present` when the vertex has array k (in that order). */
enum { GFX_LAYOUT_ARRAYS = 11 };
typedef struct GfxLayout {
    int stride;
    int packed;
    unsigned present;
    size_t off[GFX_LAYOUT_ARRAYS];
} GfxLayout;
void gfx_prog_arrays(GfxProg *p, const GfxLayout *l);
/* The palette of the next draws of a program with skin: n matrices (GFX_SKIN_BONES at most), each 3 rows of 4 floats,
   the affine map from the mesh's bind space to the model's space acting on column vectors (row r: x' = r.x x + r.y y +
   r.z z + r.w). Joint j of a vertex is matrix j. */
#define GFX_SKIN_BONES 64
void gfx_prog_bones(GfxProg *p, const float *rows, int n);
/* Back to the basic program: the units and arrays let go (was_used: a program was in use). */
void gfx_prog_unbind(int was_used);
/* The backend's part of the load's summary ("cache N read, N compiled, N kept"), and the programs it read from its own
   cache so far. */
void gfx_prog_status(char *out, size_t cap);
int gfx_prog_cache_hits(void);
/* A line for shaders.txt: the texture units the backend can bind. */
void gfx_prog_limits(char *out, size_t cap);

/* ---- the port's dynamic sun shadows (~Dynamic Shadows, ~Cloud Shadows; a function of the port, not of the game:
   PORTING "Dynamic sun shadows, cloud shadows and raindrops (the port's own)") ----
   Cascades of depth maps drawn from the sun (orthographic: sky.c and track.c choose them, race.c gives the cars), read
   by the lit programs of the main view: the sun's light (Cdir and Cspec of a program lit per pixel, the sun's part of
   a DX7 program's colour lit per vertex) times the share of the sun the cascades and the clouds' map let through. The
   Vita's backend has none (gfx_sun_shadow_make 0): its programs never read them. */
#define GFX_SUN_CASCADES 5
#define GFX_LAMPS 8
/* The cascades' maps (side x side texels, n of them, n <= GFX_SUN_CASCADES) made, or made again at another size: 1 when
   the backend has them, 0 never on this machine. */
int gfx_sun_shadow_make(int side, int n);
/* Cascade k's map opened, proj its orthographic projection with OpenGL's conventions (as a view's): until
   gfx_sun_cascade_end every draw, a program's or the basic program's, writes the depth only, from the model-views given
   as for any view (the sun's camera's), the alpha-tested materials cut by their base map's alpha, both faces, with a
   slope-scaled depth bias. Its depth cleared, or, when `keep` asks for it, what it holds kept: 1 when it was kept, 0
   cleared (asked so, never drawn, or made again since its last pass). No other pass may be open; the bound target is
   the same after. In the open pass: gfx_sun_cascade_clear clears the depth of n rectangles of texels (x0, y0, x1, y1
   each, x1 and y1 past their last; row 0 the map's v = 0), gfx_sun_cascade_scissor keeps the draws that follow in one
   such rectangle (0: the whole map, as at the pass's start). */
int gfx_sun_cascade_begin(int k, const float proj[16], int keep);
void gfx_sun_cascade_clear(const int *rects, int n);
void gfx_sun_cascade_scissor(const int *rect);
void gfx_sun_cascade_end(void);
/* ~Rain Car Shelter (a port feature, not the game's: PORTING "Puddles, reflections, lamps in the rain and splashes (the
   port's own)"): the cars' cover maps, GFX_COVER_MAPS depth maps k of side x side texels drawn from straight above (the
   eye's own and the rings about it). gfx_car_cover_make: map k made (again at another size), 1 when the backend has
   it, 0 never on this machine; gfx_car_cover_begin: map k opened (its depth cleared to 1, nothing above), proj its
   orthographic projection with OpenGL's conventions, the draws until gfx_car_cover_end writing the depth only as into
   a cascade (gfx_sun_cascade_begin), every face, no bias; map k is then the texture gfx_car_cover_tex(k) gives (its
   depth read as a value: 0 the top of the projection, 1 its bottom). */
#define GFX_COVER_MAPS 3
int gfx_car_cover_make(int k, int side);
void gfx_car_cover_begin(int k, const float proj[16]);
void gfx_car_cover_end(void);
unsigned gfx_car_cover_tex(int k);
/* The port's rain on the cars (rainfx.h; ~Rain Car Wetness, ~Rain Car Drops; not the game's: PORTING "Rain on the cars
   (the port's own, after a clean-room spec)"). gfx_rain_car: the car the next draws are parts of (0: none), its block
   as the lit programs read it (the backend keeps a copy for the frame and fills tx); gfx_rain_part: the next draws'
   vertices' exposure and heat, texture tex (rainfx_expo_model: 1024 vertices a row) from its vertex first, their
   surface's class cls (GFX_RAIN_*: GFX_RAIN_LIGHT a lamp's glow or a part blended over by adding its light, which takes
   no water); tex 0: none (the part stays dry). gfx_rain_part_cover, after it: the share of the part's surface its
   material draws, for the rain the backend draws over a program that does not read it (gfx_prog_reads_rain 2): its base
   map (0 none: all of it) at its uv pair uv, read as its alpha, the alpha test's reference (negative: none). The
   backends without them draw the cars dry. */
enum { GFX_RAIN_PAINT, GFX_RAIN_GLASS, GFX_RAIN_ROUGH, GFX_RAIN_LIGHT };
typedef struct GfxRainCar {
    float w2c[12];      /* world -> the car's frame, 3 rows (x y z w) */
    float box[4];       /* its wetness map in the car's frame: x0, z0, 1 / width, 1 / length */
    float k[4];         /* x: the wetness's mean, y: the heat's share now, z: 2 the map read, 1 the mean, w: E */
    float d[4];         /* x: I, y: the drops' strength (0 none), z: 1 seen from inside it, w: the two turns' blend */
    float rot[4];       /* the drops' two turns with the speed: cos, sin of each */
    uint32_t tx[4];     /* the backend's: the drops' map, the streaks' map, the fixed drops */
    uint32_t map[256];  /* the 32 x 32 wetness map, a byte a cell, row by row along z (0..255) */
    float g[4];         /* the backend's (~Rain Windscreen, gfx_rain_glass): x the glass's scale s, y the weather's
                           factor sqrt(1 - D), z I, w the sun's highlight's share */
    uint32_t gx[4];     /* the backend's: the windscreen's final map, its film and fog, its wipers' traces (0 none) */
    /* ~Rain Wipers: its wipers (rainfx.h RainWiper; none where r1 is 0), each: its turn's centre and r0; its axis and
       r1; the blade's way at the sweep's start and the sweep; its phase (0..1), its cycle (s; negative: the game's even
       speed), how long it has stood parked (s), the glass's reach off its plane (m); then wp[32 + k]: wiper k's blade's
       line off its centre (x, m: rainfx.h RainWiper off), 0 0 0 */
    float wp[40][4];    /* up to 8 (rainfx.h RAIN_WIPERS) */
} GfxRainCar;
void gfx_rain_car(const GfxRainCar *car);
void gfx_rain_part(unsigned tex, int first, int cls);
void gfx_rain_part_cover(unsigned map, int uv, float ref);
/* The tiled maps the cars' drops are read from (~Rain Car Drops; the backend's: vk_rain.c), once a frame before the
   views: `updates` steps of 60 Hz this frame (0: the maps stay as they are), the streaks' fading steps (0.02 each),
   the drops landing and the runs passing this frame (8 floats each: x, y in -1..1 over the map, size, turn; seed,
   value, aspect x, aspect y), the fixed drops' texture. The cars' blocks drawn after it read them (GfxRainCar.tx). */
typedef struct GfxRainMaps {
    int updates;
    float streak_steps;
    const float *drops;
    int ndrops;
    const float *runs;
    int nruns;
    unsigned fixed;
} GfxRainMaps;
void gfx_rain_maps(const GfxRainMaps *m);
/* 1 when the backend draws the rain on the cars (the PC's Vulkan), 0 never (the null renderer, the Vita): without
   it no model's exposure is made (rainfx_expo_model). */
int gfx_rain_able(void);
/* ~Rain Windscreen (rainfx.h rainfx_glass_frame; the backend's: vk_glass.c): the water on the glass of the car the camera
   follows, simulated in its glass's unwrap (the atlas, 0..1 both ways), once a frame before the views. maps: the
   glass's five fixed maps (rainfx_glass_maps; maps[0] 0: no glass, the backend lets its pictures go); reset: a new
   glass, its water cleared. The drops are particles on the graphics card (40,960 places, the spec's 40,000), emitted
   from `emit` candidates a frame (places taken in turn from `ring`), moved by the forces given in the car's frame. The
   backend fills the car blocks' g and gx (GfxRainCar) for the parts drawn with gfx_rain_glass_part. */
typedef struct GfxRainGlass {
    unsigned maps[5];
    int reset;
    float s;              /* the glass's scale (rainfx_glass_model) */
    float kmean;          /* metres a unit of the atlas */
    float dt;             /* the frame's step on the sky's clock (s, 0: paused) */
    float t;              /* that clock (s, wrapped) */
    float steps[4];       /* the timers' steps of 0.01 this frame: at 40, 5, 2.5 and 0.5 Hz */
    float I, W, D, q;     /* the weather (rainfx.h RainFxNow) */
    float lo[3], hi[3];   /* the glass's box (car space; maps 0 and 1 span it) */
    int emit;             /* candidates this frame */
    int ring;             /* the first place they take */
    float A;              /* the emission's strength (2c / (c + 1)) E */
    float p_land, p_speed, p_fresh; /* the chance a candidate lands, that it is the speed's, that it is a fresh one */
    float budget;         /* the places past this one age ten times faster */
    float rain[4];        /* the rain's way in the car's frame (unit, toward where it goes), w its fall (m/s) */
    float force[4];       /* the force on the water (g, car space: the gravity, the car's accelerations, the air) */
    float air[4];         /* the air's velocity about the car (m/s, car space), w its speed */
    float up[4];          /* the car's up in its frame (0 1 0) and w the spray's strength from the car ahead (0..1) */
    float mouth[4];       /* the breath (~Rain Breath Fog): the mouth's place (car space), w its amount (0..1) */
    float open;           /* the open sky over the car (~Rain Shelter's map, 0..1; 1 without it) */
    int open_cockpit;     /* its glass has open zones (an open cockpit): the drops that leave them are listed
                             (gfx_rain_glass_escaped, ~Rain Car Drips) */
    float seed;           /* a new number each frame (the port's own sequence) */
    const float *spray;   /* the spray's parcels over the glass (~Spray Drops), 8 floats each: x, z (car space), y, the
                             radius (m); vx, vy, vz (m/s, car space), the amount (0..1) */
    int nspray;
    /* the wipers (~Rain Wipers, rainfx.h RainWiper), each: its turn's centre and r0; its axis and r1; the blade's way at
       the sweep's start and the sweep; its angle at the last frame and now (from the sweep's start, rad), the blade's
       half width, the glass's reach off its plane (m) */
    float wipe[8][4][4];  /* up to 8 (rainfx.h RAIN_WIPERS) */
    float wipe_line[8][4]; /* each one's blade's line off its centre (x, m: rainfx.h RainWiper off), 0 0 0 */
    int nwipe;
    int wipe_moving;      /* one of them turned since the last frame */
} GfxRainGlass;
void gfx_rain_glass(const GfxRainGlass *g);
/* The next draws are the active glass's (after gfx_rain_part): its vertices' places in the atlas, texture tex
   (rainfx_glass_uv_tex: 1024 vertices a row) from first; flags 1 its water drawn over each of them (the backend's own
   program, whatever the material's), 2 what is behind bent through the water (copy: gfx_rain_glass_copy's texture,
   taken before the glass). tex 0: none. */
void gfx_rain_glass_part(unsigned tex, int first, int flags, unsigned copy);
/* The screen as drawn so far copied for the glass's bending (~Rain Glass Refraction), its handle (0: none): a copy of
   its own, so that the copies of gfx_screen_copy (the wet look's last frame) stay as they are. */
unsigned gfx_rain_glass_copy(void);
/* ~Rain Car Drips: the active glass's drops that reached an open edge (the spec's 12.1, step 7: an open cockpit's) in
   the frames the graphics card has finished since the last call, read back without waiting for it: 8 floats each into
   out (their place and velocity in the car's frame, m and m/s; their volume; 0), at most cap; their count (0: none, or a
   backend that cannot). */
int gfx_rain_glass_escaped(float *out, int cap);
/* What the lit programs of the next views read (set before a view's frame, shader_frame); 0: no sun shadow (the rear
   view, the reflections' views). */
typedef struct GfxSunShadow {
    float m[GFX_SUN_CASCADES][16]; /* eye space -> cascade k: x, y its map's coordinates (0..1), z its depth (0..1), w 1 */
    float radius[GFX_SUN_CASCADES]; /* each cascade's reach about the eye (m): its map spans 2 x radius x filt.z / filt.y */
    float depth[GFX_SUN_CASCADES];  /* each cascade's depth range (m) */
    float filt[4];       /* x: the smallest filter's radius about a point (texels of its cascade, ~Dynamic Shadow
                            Filter); y: the texels a cascade's reach spans (its texel 2 x radius / y); z: the texels of
                            its map's side (the map spans 2 x radius x z / y about its centre: the reach and a margin) */
    float k[4];          /* x: the cascades read (1) or not (0); y: the sun's angular diameter (rad; the penumbra); z: the
                            shadow's strength (0..1); w: the share of the last reach where the shadow fades out */
    float cloud[16];     /* eye space -> the clouds' shadow map's coordinates (x, y), along the sun to the ground */
    float cl[4];         /* x: the clouds' map read (1); y: a multiplied map read at another uv pair than the base map
                            (a lightmap) fades toward white where the sun is hidden (its share, 0..1); z: the factor of
                            the scene's sun colour that a mod's shader reads as the light of the day in its c1 (sky.h
                            sky_day_scale: its reflections, its night lamps; the share at the pixel left to the sun's
                            own light) */
    float wet[4];        /* ~Wet Track Look: x the ground's wetness (0..1), y the rain's strength (0..1), z a clock (s),
                            w 1: read (a lit surface facing up darker and glossy, the rain's impacts on it) */
    float cam[4];        /* the eye's place in the world */
    float sunc[4];       /* the scene's sun colour */
    float iproj[16];     /* the view's projection inverted (clip -> eye space, OpenGL's conventions): a mod's shader finds
                            its pixel's point from its depth (~Mod Shader Shadows) */
    unsigned cloud_tex;  /* the clouds' map: a render target's texture (0 none) */
    /* ~Wet Reflections: the wet ground mirrors the last frame's main view (its picture and depth, gfx_screen_copy and
       gfx_screen_depth_copy): reproj takes a point of this view's eye space to that view's clip space (OpenGL's);
       refl: x 1 when read, y and z that view's projection's [10] and [14] (its depth to a distance), w the strength;
       rview: that view's place in the copies (u0, v0 from the top, du, dv). */
    float reproj[16];
    float refl[4];
    float rview[4];
    unsigned hist_color, hist_depth;
    /* ~Wet Mirror View: the wet ground's own view of what it mirrors, drawn this frame before this view (track.c
       track_wet_view: the main camera mirrored in the plane of the ground it looks at; its picture and its depth,
       gfx_target_depth_copy): mirror takes a point of this view's eye space to that view's clip space (OpenGL's, its
       target's turn of the rows included); mref: x 1 when read, y and z its projection's [10] and [14] (its depth to a
       distance), w the share of its picture's half side over which its edges fade. */
    float mirror[16];
    float mref[4];
    unsigned mirror_color, mirror_depth;
    /* ~Puddles (the water of ~Standing Water's map, water.h): x 1 when read, y the road's texture depth (mm: the water
       over it is a puddle, under it it wets the texture), z the edges' noise (mm, either way), w its size (m); sky.c
       sky_puddle_at gives the same on the processor. The map's textures (track.c water_gpu_params): water_tex[0] the
       table, a texel a tile (R, G the low bytes of its slot's column and row in the atlas, B their high nibbles, A 255
       when the tile exists), water_tex[1] the atlas of the tiles' slots (WATER_SLOT texels a side: the tile's cells and
       a border; R the depth in tenths of a millimetre, G 255 where the ground holds water, B and A the roof's code,
       below); wmap: the grid's corner x0, z0 (m), 1 / its cell, the atlas's slots a row; wmap2: the atlas's width and
       height, the table's width and height (tiles). */
    float puddle[4];
    float wmap[4], wmap2[4];
    unsigned water_tex[2];
    /* ~Rain Shelter (the same textures): x 1 when the roofs are read, y the codes' base height (m, water_roof_base), z
       the roofs' unit (m): a roof's height is y + (B x 256 + A - 1) z of the atlas's texel (unfiltered), none at 0; w
       the ponds' unit (m, water.h WATER_LEVEL_STEP; 0 none): from B x 256 + A = 0x8000 the texel's pond's level is y +
       (B x 256 + A - 0x8000) w (~Puddles: drawn over a surface no higher than it). The programs of the rain (sky.h
       SKY_SHELTER) and of the wet ground read it. */
    float wroof[4];
    /* The lamps of the cars whose headlights are shown, the nearest first (~Wet Reflections: their glints on the wet
       ground): lamp eye-space position and reach (m), lampc colour and kind (w 1 a headlamp lighting a cone along lampd,
       0 a tail lamp lighting its half space), lampd direction (eye space) and the cone's cosine; lamp2 the place of the
       pair's second lamp (eye space; w 1 a pair, each lamp lampc's colour, 0 one lamp at lamp). */
    int lamps;
    float lamp[GFX_LAMPS][4], lampc[GFX_LAMPS][4], lampd[GFX_LAMPS][4];
    float lamp2[GFX_LAMPS][4];
    /* ~Rain Car Shelter: the cars' cover maps (gfx_car_cover_tex(k); cover_tex[k] 0 none), map k read at a world point
       p: u = 0.5 + (p.x - cover[k][0]) cover[k][2], v = 0.5 - (p.z - cover[k][1]) cover[k][2]; the highest car surface
       over it at the height cover_y[k][0] - depth x cover_y[k][1]; cover_y[k][2] the map's texel (m), [3] its side; a
       point reads the first map whose box (its square, from cover_y[k][0] down to cover_y[k][0] - cover_y[k][1]) holds
       it. The lit programs of a car's draw
       (GfxMatParams.car), the rain's streaks and the splashes' veil (sky.h SKY_SHELTER) read it. */
    float cover[GFX_COVER_MAPS][4], cover_y[GFX_COVER_MAPS][4];
    unsigned cover_tex[GFX_COVER_MAPS];
    /* ~Dry Line (water.h): the wet look reads each point's wetness from the surface's atlas (dry_tex, the same slots as
       water_tex[1], through the table water_tex[0]: R the wetness x 255, A 255 where a cell of the map, bilinear) in
       place of wet[0]; dry: x 1 when read, y the wetness off the map (the game's w_off). */
    float dry[4];
    unsigned dry_tex;
} GfxSunShadow;
void gfx_sun_shadow_set(const GfxSunShadow *s);
void gfx_car_wet_pass(int on);
/* ~Directional Light (game/sky.h sky_dir_light): the light every view's lit programs take from it (the port's families,
   not a mod's shader), set before a view is drawn. on: its weight (0 the game's light exactly: the night, the choice
   off; 1 the port's; between, at dawn and dusk, the mix of the two). sun: the factor of the sun's light in linear light
   (rgb, >= 1: the sun's light on level ground kept the game's where its sum in the display's values made it white
   sooner). cube: the sky's light by the world normal's direction (+x, -x, +y, -y, +z, -z; rgb in linear light, the
   scene's ambient on level ground 1): a pixel's sky light is the material's ambient's scene part (GfxMatParams.la) in
   linear light times n.x^2 C(+-x) + n.y^2 C(+-y) + n.z^2 C(+-z). The light in linear light is lin(x) = x^2.2 of the
   game's values, brought back by x^(1 / 2.2). */
typedef struct GfxSceneLight {
    float on;
    float sun[3];
    float cube[6][4];
} GfxSceneLight;
void gfx_scene_light_set(const GfxSceneLight *l);
/* The screen as drawn so far, copied into a texture (the port's drops on the screen read it, ~Raindrops On Screen): its
   handle, 0 when the backend cannot. The screen's pass is closed; the next draws open it again over what it holds. */
unsigned gfx_screen_copy(void);
/* The render target bound now (glview_target_bind; not the screen), as drawn so far, copied into a texture of its own
   (the port's drops on the mirrors read it, ~Rain Mirror Drops): its handle, 0 when the backend cannot or the screen is
   bound. Its pass is closed; the next draws open it again over what it holds. */
unsigned gfx_target_copy(void);
/* The screen's depth as drawn so far (after gfx_screen_copy: the same moment), copied into a texture the programs read
   (~Wet Reflections): its handle, 0 when the backend cannot. Its values are the depth buffer's (0 near .. 1 far). */
unsigned gfx_screen_depth_copy(void);
/* The bound render target's depth as drawn so far (not the screen's), copied into a texture of its own the programs
   read (~Wet Mirror View: the wet ground's own view, track.c track_wet_view): its handle, 0 when the backend cannot,
   the screen is bound or the target has no depth. Its values are the depth buffer's (0 near .. 1 far). Its pass is
   closed; the target's picture is sampled from then on, as at its pass's end. */
unsigned gfx_target_depth_copy(void);
/* The port's tone mapping (the PC's ~Tone Mapping; docs/PORTING_PC.md "Tone mapping (port choice)"): on 1 or 2, the
   draws on the screen that follow are the 3D world's (its views, their sky, rain, lamps and copies, the virtual
   mirrors), drawn into the backend's picture of floating point, the rectangle x, y, w, h (the screen's pixels, y from
   its bottom row) added to what the world covers this frame: 1 its views fill it (a race's), 2 a view drawn over the
   page without filling it (the showroom: the page stays where the view writes no depth); on 0, the interface's again:
   before the next draw of the interface (or the frame's end, a read-back) the world's picture is brought to the screen
   by the tone curve over that rectangle.
   The render targets keep their own pictures. A backend without it (the Vita, the null renderer, the choice off) does
   nothing: the world is drawn on the screen as before. */
void gfx_world(int on, int x, int y, int w, int h);
/* The sky's effects over the world's picture (the PC's ~Sky Haze, ~Sun Shafts, ~Lens Flare, ~Auto Exposure, ~Sky
   Grading; docs/PORTING.md "The sky's effects (port choices)"): what the backend's pass of the world (gfx_world, with
   ~Tone Mapping) adds to it, given by sky.c sky_post_frame once a frame before the world's part ends, read by that
   frame's next pass of the world (the air and the flare by that one only, the exposure and the grade by every one of
   the frame). Light in the picture's linear light (its values decoded from sRGB), the scene's scale (a white card
   facing the sun reads its sun). A backend without it (the Vita, the null renderer, ~Tone Mapping off) does nothing. */
#define GFX_POST_VIEWS 3
#define GFX_POST_GHOSTS 30
/* The colour grading's inputs of the frame (game/grade.h grade_inputs; docs/PORTING.md "The colour grading, bloom and
   glare"): the sun's height and its ramps, the scene's light index and its seven weights, the weather, the camera. */
typedef struct GfxGradeIn {
    float h;                 /* the sun's height (degrees) */
    float w_sun, w_day, w_twi; /* 0 to 1: the sun lights (0 to 15 degrees), the day (-12 to -3), out of the twilight
                                  (-9 to 9) */
    float x;                 /* the scene's light index X: 0.03 the clear full day, larger as the scene is darker */
    float w[7];              /* its weights A, N, J, V, S, L, T (grade.h GRADE_A...) */
    float cover, rain, shade; /* the clouds' cover O, the rain, the sun's share hidden at the camera C (0..1) */
    float inside;            /* the camera in the car (1) or not */
} GfxGradeIn;
/* What the backend draws of the colour grading (game/grade.c grade_frame), once a frame: the tone curve's table holds
   ~Grade Curve's relative curve R (the screen's value through it, after GT7's curve) and ~Grade Saturation's
   colourfulness by tone (in place of ~Sky Grading's one factor), baked again when they change. */
#define GFX_GRADE_RN 64
typedef struct GfxGrade {
    int curve;               /* ~Grade Curve: R drawn (1) or not */
    float r[GFX_GRADE_RN];   /* R at the screen's values (j / 63)^2 (sRGB, 0..1), j = 0..63 */
    int sat;                 /* ~Grade Saturation: the colourfulness by tone (1) or not */
    float sat_p[5];          /* kappa (the table's input to the mod's exposed value), the threshold and the colourfulness
                                now (2 sqrt(Seuil), Sat with the Hunt factor), the same on the clear day of reference */
    int sun;                 /* ~Grade Sun: the facing of the sun drawn after the table (the effects' pass) */
    float sun_p[3];          /* its contrast's k_half - 1, the curve's log slope at the grey, the sun's height's share */
    int bloom;               /* ~Bloom: the eye's scattered light about the bright points (the effects' pass, the main
                                views' first world pass) */
    float bloom_p[3];        /* its threshold (the exposed light, the game's white 1), each level's share, the cap of a
                                pixel's light (before the exposure) */
    int glare;               /* ~Glare: the streaks about the brightest points (with the bloom's pyramid) */
    float glare_p[4];        /* its threshold (exposed), its strength, its rays' lengths (shares of the picture's width:
                                the first passes', the last's) */
} GfxGrade;
typedef struct GfxPost {
    int haze, shafts, flare, expo, grade;   /* each effect on (1) or not */
    int views;                              /* the main view's pictures (1, or 3 with SubViews), the centre first */
    float rect[GFX_POST_VIEWS][4];          /* each one's rectangle: x, y (from the screen's bottom row), w, h (pixels) */
    float proj[GFX_POST_VIEWS][6];          /* its projection's P0, P5, P8, P9, P10, P14 (OpenGL's) */
    float e2w[GFX_POST_VIEWS][9];           /* its eye space's directions to the world's (row r: world axis r) */
    float e2c[GFX_POST_VIEWS][9];           /* its eye space to the centre's (the sun's cascades' eye space) */
    float eye_h;                            /* the eye above the ground (m) */
    float sun[3];                           /* toward the sun (world) */
    float sun_air[3];                       /* the sun's irradiance the air scatters (pi x the scene's sun, clear of clouds) */
    float sun_seen;                         /* its share through the clouds at the camera (read without the clouds' map) */
    float sky_air[3];                       /* the sky's and the ground's radiance the air scatters (isotropic) */
    float beta_r[3], beta_m, ext_m;         /* the air at the ground (per m): Rayleigh's, Mie's scattering and extinction */
    float h_r, h_m, g;                      /* their scale heights (m), Mie's asymmetry */
    float cloud_base, reach;                /* the clouds' base over the ground; a sky pixel's longest path under them (m) */
    float aerial;                           /* the dome's air in front of its clouds: their aerial distance (m) */
    float sun_ndc[2], sun_on, sun_rad;      /* the sun in the centre picture (-1..1; it may pass the edge), its light may
                                               enter the lens (1: in front, in the field or within the hood's reach), its
                                               angular radius (rad) */
    float sun_eye[3];                       /* toward the sun in the centre picture's eye space (unit) */
    float sun_lens[3];                      /* the sun's irradiance into the lens: pi x the scene's sun x the clouds' share x
                                               the hood's (the share of its disc the scenery leaves is the backend's) */
    float glare[3];                         /* the lens's glare spread function about the sun: A, theta0^2, its bound (rad):
                                               a radiance E A (1 - (theta / bound)^2)^2 / (theta^2 + theta0^2) */
    float vis_tau;                          /* the time constant of the sun's seen share (s) */
    int ghosts;
    float ghost[GFX_POST_GHOSTS][4];        /* each ghost: its centre's factor, radius (rad), its radiance per irradiance
                                               into the lens (1/sr), channel (0 red, 1 green, 2 blue) */
    float expo_target;                      /* log2 of the mean the picture is to have (the scene's 18 % grey) */
    float expo_k, expo_range;               /* the share of the difference the eye takes back, its bound (EV either way) */
    float expo_bright, expo_dark;           /* the adaptation's time constants toward the light and the dark (s) */
    float dt;                               /* the frame's time (s) */
    float cat[3], chroma;                   /* the grade: CAT02's cone gains (the surfaces'), the colourfulness's factor */
    GfxGradeIn gin;                         /* the colour grading's inputs (every frame with the effects) */
    GfxGrade gr;                            /* and what it draws */
} GfxPost;
void gfx_post(const GfxPost *p);

/* ---- draws ---- */

/* Triangles: `count` 16-bit indices of the bound index buffer from index `first`. */
void gfx_draw_indexed(int first, int count);
/* Triangles from client memory (no buffer bound): 16-bit indices. */
void gfx_draw_indexed_client(const uint16_t *idx, int count);
/* The 2D: `count` vertices (x, y, u, v, RGBA8 colour: 20 bytes each) as triangles, sampling tex, with the basic
   program and the 2D view. */
typedef struct Gfx2DVert {
    float x, y, u, v;
    uint32_t c;
} Gfx2DVert;
void gfx_draw_2d(unsigned tex, const Gfx2DVert *v, int count);

/* ---- read-back (tests) ---- */

/* w x h RGBA8 pixels of the screen from (x, y), y from the bottom row; after gfx_finish. 0 when the backend cannot. */
int gfx_read_pixels(int x, int y, int w, int h, uint8_t *rgba);

/* ---- memory ---- */

/* 1 when one of the GPU's heaps can hold `bytes` now. */
int gfx_mem_room(size_t bytes);
/* What the GPU's heaps can still give, bytes (probed where the machine's own figure is wrong). */
uint64_t gfx_mem_free(void);
/* The machine's own figure for all of them, KiB, as the log lines give it. */
unsigned gfx_mem_free_kib(void);
/* The backend's part of the "mem" lines of log.txt: its heaps (free / total), what it can still give, the mip chains
   it laid out. */
void gfx_mem_heaps(char *out, size_t cap);
void gfx_mem_probes(char *out, size_t cap);
void gfx_mem_chains(char *out, size_t cap);
/* 1 when the backend may take its memory from the C heap once its own is full (a test of vitaGL's default): the
   budget then lets everything through. */
int gfx_mem_extra(void);
/* The backend's own lines of the drawing's counts, written with the "prof gpu:" line (the Vita: "prof vgl:",
   "prof vita3k:", "prof patcher:", "prof pace:"). */
void gfx_stats_lines(void (*log)(const char *line));
/* The backend's part of the "prof gpu:" line (the Vita: its mip chains). */
void gfx_stats_tail(char *out, size_t cap);
/* Port tool, the graphics card's time of the "perf" lines of log.txt (main.c, PC manual "The performance lines of the
   journal"): every frame's time, and the frame's work in zones, the GPU's time of each told apart where the zone
   changes on a sample of the frames (the PC: a Vulkan timestamp written there on one frame each 250 ms at most, read
   once the frame's slot comes back, never waited for; the Vita, the null renderer: not timed). The cascades' zones
   (GFX_ZONE_CASCADE0 + k, each cascade's pass) and GFX_ZONE_COVER (the cars' cover maps' passes) are the backend's
   own; GFX_ZONE_VIEW is the main view's 3D (track.c track_draw: the scenery, the cars, the effects, the programs'
   reading of the sun's cascades), its sky the sky's, GFX_ZONE_PREPASS its depth prepass (the backend's: the depth of
   its opaque draws drawn first, so that a covered fragment leaves the cascades unread), GFX_ZONE_SUN_READ the probe of
   the shadows' reading (the backend's: every 2 s, a pass of its own reads the cascades once for each pixel the
   prepass holds, as the lit programs do; its time is given apart, read_ns / reads, and left out of the others);
   GFX_ZONE_TONE the pass of the tone curve (the backend's, ~Tone Mapping: gfx_world), GFX_ZONE_AO the main view's
   ambient occlusion (the backend's, after its depth prepass: ~Ambient Occlusion), GFX_ZONE_RAIN the rain on the cars'
   tiled maps (the backend's: gfx_rain_maps) and the drops on the lens (rainfx_lens.c), GFX_ZONE_REFLECTIONS the
   reflection mappers' maps and the wet ground's own view (~Wet Mirror View, track.c), GFX_ZONE_AIR the air's pass
   over the world (the backend's: ~Sky Haze, ~Sun Shafts, gfx_post), GFX_ZONE_EXPOSURE the picture's measure (its
   luminances, their histogram, the eye's adaptation: ~Auto Exposure, ~Lens Flare, ~Grade Sun), GFX_ZONE_BLOOM the
   bloom's pyramid and the glare's streaks (the backend's: ~Bloom, ~Glare). */
enum {
    GFX_ZONE_OTHER,
    GFX_ZONE_CASCADE0,
    GFX_ZONE_COVER = GFX_ZONE_CASCADE0 + GFX_SUN_CASCADES,
    GFX_ZONE_VIEW,
    GFX_ZONE_PREPASS,
    GFX_ZONE_SUN_READ,
    GFX_ZONE_SKY,
    GFX_ZONE_MIRROR,
    GFX_ZONE_REFLECTIONS,
    GFX_ZONE_TONE,
    GFX_ZONE_AO,
    GFX_ZONE_RAIN,
    GFX_ZONE_AIR,
    GFX_ZONE_EXPOSURE,
    GFX_ZONE_BLOOM,
    GFX_ZONES
};
/* The zone of the commands that follow; returns the zone before, to be given back. */
int gfx_gpu_zone(int zone);
typedef struct GfxGpuTimes {
    unsigned frames;              /* frames timed (0: the backend does not time them) */
    uint64_t ns, ns_max;          /* their time on the GPU, the longest frame's */
    unsigned zone_frames;         /* the frames of the sample timed by zone */
    uint64_t zone_ns[GFX_ZONES];  /* their time by zone */
    uint64_t wait_us;             /* the processor's time waiting for the card (a frame's slot, a flush; 0 not measured) */
    uint64_t read_ns;             /* the probes of the sun shadows' reading (GFX_ZONE_SUN_READ): their time, their count */
    unsigned reads;
} GfxGpuTimes;
/* What was timed since the last call; the totals start again. */
void gfx_gpu_take(GfxGpuTimes *t);
/* Port tool, the wet look's probe (the "wet:" lines of log.txt, race.c: PORTING "Puddles, reflections, lamps in the
   rain and splashes (the port's own)"): every 2 s while the main view reads the wet look (GfxSunShadow.wet[3]), on one
   frame, a sample of the screen's pixels (every 16th pixel of every 16th row, coarser on a large screen: 4,096 at most)
   keeps what the nearest fragment the wet look drew there found (those the depth prepass shows covered left out):
   samples, of them unread (no program with the wet look drew there: the sky, a mod's own shader, an unlit material),
   vertical (a surface not facing up), dry (facing up, under a roof or a car), pixels (wet: the others), of them in a
   puddle, on a road of the track's TDF (GfxMatParams.road); found[k]: the march's hit in the last picture, the
   picture's sky in the ray's direction, beyond the picture the far scene along the ray's azimuth, the nearest thing
   there, the horizon's light (nothing of it in the picture), no copy of the last picture, and found[6] the wet ground's
   own view's hit where the march in the last picture found nothing (~Wet Mirror View); fallback: those neither hit,
   nor in the picture's own direction, nor in the ground's own view (found[2..5]); march[m]: how the wet pixels' march
   in the last picture ended (0
   none traced: the ray not toward the sky, no copy; 1 a hit; 2 out of the picture, past its edges or behind the eye,
   in front of everything it crossed; 3 after it passed behind something of the picture and found nothing it could
   take; 4 its steps run in front of everything); mirror[m]: how their march in the wet ground's own view ended (0 not
   traced: no such view, or the last picture's march found the reflection; 1 a hit; 2 nothing beyond the point in it:
   the sky, the scene past its far plane; 3 out of its picture; 4 the point hidden from its eye: something between them,
   a ground lower than its plane seen from above; 5 passed behind something; 6 its steps run out); the sums of the
   luminances (Rec. 709, the picture's 0..1). The PC's
   Vulkan backend counts (with the device's pixel stores; never waited for: a frame's words read once its slot comes
   back); the Vita and the null renderer have none (frames 0). What was counted since the last
   call; the totals start again. */
typedef struct GfxWetStats {
    unsigned frames;
    unsigned samples, unread, vertical, dry;
    unsigned pixels, puddle, road;
    unsigned found[7];
    unsigned march[5];
    unsigned mirror[7];
    unsigned fallback;
    double lum_surface, lum_mirror, lum_fallback, lum_reflected; /* sums over the wet pixels: the surface before the wet
                                                                    look, what it mirrors, what the fallback pixels
                                                                    mirror (over those), the light the water reflects */
} GfxWetStats;
void gfx_wet_stats(GfxWetStats *out);
/* 1 when the backend's program of this description reads the wet look (~Wet Track Look: the PC's programs of a
   material lit by the sun, not a mod's own shader), 0 never (the Vita, the null renderer). */
int gfx_prog_reads_wet(const GfxProgDesc *k);
/* ~Rain Car Wetness (PORTING "Rain on the cars (the port's own, after a clean-room spec)") and the program of this
   description (0: the basic program, no program of the material's): 1 its own pixel program reads the rain on the cars
   (the PC's lit programs of the port's); 2 the backend draws it over each of the program's draws of a car's part (a
   mod's own shader, a program of the port's lit by no light); 0 the part stays dry (the choice off, the basic program,
   the Vita, the null renderer). */
int gfx_prog_reads_rain(const GfxProgDesc *k);
/* Port tools of the emulator's vertex ring ("prof vita3k:"): see glview.h. */
void gfx_note_streams(int streams);
void gfx_note_fetch(size_t bytes);
void gfx_note_fetch_again(void);
int gfx_fetch_room(size_t bytes);
/* An index buffer just stored: its indices against its vertices, and a refusal of the GPU (counted). The "mem index
   buffers" line of what was counted since the last one (0 when nothing was). */
void gfx_note_indices(const uint16_t *idx, int count, int vcount);
int gfx_mem_index_line(char *out, size_t cap);
