/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/*
 * The drawing's common layer, over the rendering interface (gfx.h): the screen and its targets as the game uses them,
 * the 3D scenes' projection, the 2D of the HUD and menus (quads batched, recorded and replayed, clipped, the debug
 * font), the budget of the GPU's memory, the counts of the "prof gpu:" line, the memory lines and the test words of
 * vita3k.txt. Common code: no call to the machine's graphics library (those are in the backend, gfx_vitagl.c on the
 * Vita).
 */

#include "common.h"
#include "gfx.h"

#define RGBA8(r, g, b, a) ((((a) & 0xFF) << 24) | (((b) & 0xFF) << 16) | (((g) & 0xFF) << 8) | ((r) & 0xFF))

int glview_init(void);
unsigned glview_compat_flags(void);
/* Bits of glview_compat_flags: words of vita3k.txt (the emulator's copy only, never on the console). The first ones
   are the backend's (vitaGL's fixed function in Vita3K, PORTING "Vita3K"): "nolight", "nofog", "nocolormat",
   "nonormalize" turn those capabilities off; "noshaders" draws every material with the basic program; "tex4" lifts
   the cap of three maps; "rgbdbg" a diagnostic colour; the file exists (the emulator); "cpufaces" / "gpufaces";
   "nomips" (compressed maps keep their base level only); "fbotest" (the start-up check of 2D targets); "notwin";
   "facemips" (a CPU face takes a new texture with its mips at each change). */
#define GLVIEW_COMPAT_LIGHTING 1u
#define GLVIEW_COMPAT_FOG 2u
#define GLVIEW_COMPAT_COLOR_MATERIAL 4u
#define GLVIEW_COMPAT_NORMALIZE 8u
#define GLVIEW_COMPAT_SHADERS 16u
#define GLVIEW_COMPAT_TEX4 32u
#define GLVIEW_COMPAT_RGBDBG 64u
#define GLVIEW_COMPAT_EMULATOR 128u
#define GLVIEW_COMPAT_CPUFACES 256u
#define GLVIEW_COMPAT_NOMIPS 512u
#define GLVIEW_COMPAT_GPUFACES 1024u
#define GLVIEW_COMPAT_FBOTEST 2048u
#define GLVIEW_COMPAT_NOTWIN 4096u
#define GLVIEW_COMPAT_FACEMIPS 8192u
/* Test words of vita3k.txt (the emulator's copy only, never on the console) that take a part of the scene away, to find
   which one shows a rendering fault: "nomerge" draws every lot of the track alone from buffers of its own (no merged
   lots, no shared chunks), "nocars" leaves the opponents out, "nomirror" leaves the rear view's scene empty. */
#define GLVIEW_TEST_NOMERGE 16384u
#define GLVIEW_TEST_NOCARS 32768u
#define GLVIEW_TEST_NOMIRROR 65536u
/* "gpusync": the CPU waits at each swap until the GPU has drawn everything (glFinish). */
#define GLVIEW_TEST_GPUSYNC 131072u
/* "norun": the track's merged lots never use the per-frame index lists (side-by-side stretches from the chunks). */
#define GLVIEW_TEST_NORUN 262144u
/* "nocpt": an opponent's COCKPIT instance is not drawn (spin.c). */
#define GLVIEW_TEST_NOCPT 524288u
/* "key=N" of vita3k.txt (tests only), def without it. */
int glview_compat_value(const char *key, int def);
/* A bare word of vita3k.txt (tests only). */
int glview_compat_word(const char *word);
/* A word of autotest.txt that the tests read as one of vita3k.txt (tests only, on any machine): "nopieces". */
void glview_compat_add(const char *word);
/* 1 in the emulator's copy of the data (vita3k.txt exists), 0 on the console. */
int glview_emulator(void);
void glview_shutdown(void);
void glview_begin(void);
void glview_swap(void);
/* While a system dialog runs (the IME keyboard, textinput.c), each swap also updates it over the frame. */
void glview_common_dialog(int on);
void glview_ortho(void);
/* Textures from the game's files (gfx.h): the names the callers have always used. */
static inline GlTex glview_upload_rgba(const uint8_t *rgba, int w, int h, int repeat) {
    return gfx_tex_rgba(rgba, w, h, repeat);
}
/* Same, with the mip chain chosen apart from the wrap mode (a power-of-two image only). */
static inline GlTex glview_upload_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips) {
    return gfx_tex_rgba_mips(rgba, w, h, repeat, mips);
}
static inline GlTex glview_upload_encoded(const char *name, const uint8_t *data, size_t size, int repeat) {
    return gfx_tex_file(name, data, size, repeat, 0, 0, 0, 0);
}
/* Same; a DXT1 / DXT5 DDS with power-of-two sides keeps the mip chain its file stores (mip_mode 1 nearest level, 2
   blended levels; 0 base level only, as glview_upload_encoded). */
static inline GlTex glview_upload_encoded_mips(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode) {
    return gfx_tex_file(name, data, size, repeat, mip_mode, 0, 0, 0);
}
/* Same, `skip` levels smaller (the game's detail skip, spec_cameras 5.2.4, while the sides stay above 16): a DDS's
   own stored level, another image halved. */
static inline GlTex glview_upload_encoded_skip(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip) {
    return gfx_tex_file(name, data, size, repeat, mip_mode, skip, 0, 0);
}
/* A material stage's base map (glview_upload_encoded_skip, repeated): a picture takes the game's colour keys of the
   stage instead of the magenta of image_decode (key: image.h, spec_materiaux_textures 9). */
static inline GlTex glview_upload_map(const char *name, const uint8_t *data, size_t size, int mip_mode, int skip, uint32_t key) {
    return gfx_tex_file(name, data, size, 1, mip_mode, skip, 1, key);
}
/* 1 when such a DDS can keep its stored chain (DXT1 / DXT5, power-of-two sides, two levels or more). */
static inline int glview_dds_has_chain(const uint8_t *data, size_t size) {
    return gfx_tex_file_has_chain(data, size);
}
void glview_free_tex(unsigned tex);
void glview_draw_tex(unsigned tex, float x, float y, float w, float h);
void glview_draw_sub(unsigned tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1, unsigned color);
void glview_draw_quad(unsigned tex, const float xy[8], const float uv[8], unsigned color);
/* g7: the same quad without texture (one colour). */
void glview_draw_quad_flat(const float xy[8], unsigned color);
/* Draws the 2D quads batched so far (before a blend or test change). */
void glview_flush(void);
/* 2D drawing noted instead of drawn (on 1, off 0), then drawn in the same order (see glview.c): the HUD reads the race
   before the frame's steps start and is drawn over the view while they run. */
void glview_record_2d(int on);
void glview_replay_2d(void);
void glview_clip(float x, float y, float w, float h);
void glview_unclip(void);
void glview_rect(float x, float y, float w, float h, unsigned color);
void glview_text(float x, float y, unsigned color, const char *text);
typedef struct GlviewScene {
    float fov_x;       /* degrees; 0 follows the viewport aspect */
    float fov_y;
    float near_plane;
    float far_plane;
    float ambient[3];
    float light_dir[3];
    float light_color[3];
} GlviewScene;

/* Every render target of the game's code (rear view, cockpit faces, shadow maps) is made and freed here: counted for
   the "mem" lines (made, freed, alive and their texels; PORTING "Second loading of a track in Vita3K"). */
int glview_target_create(GlTarget *t, int w, int h, int with_depth);
void glview_target_free(GlTarget *t);
/* 0 binds the screen back. mirror_x flips scenes left-right (rear-view mirrors). */
void glview_target_bind(const GlTarget *t, int mirror_x);
/* A target that stands for the screen (the menu themes' pictures at any size, theme.c): binding the screen binds it, until
   0 gives the screen back. */
void glview_base_target(const GlTarget *t);
/* The path of the cockpit faces: 0 the CPU composes them (the default, on the console too), 1 or 2 GPU targets (2:
   opened like the rear view's scene, with depth, scissor and clear). GPU only on explicit request ("gpufaces" in
   vita3k.txt), or from the start-up check of 2D targets, which runs only with "fbotest" or "gpufaces". The report
   (the path chosen) goes to log.txt. */
int glview_target_mode(void);
static inline const char *glview_target_report(void) {
    return gfx_target_report();
}
/* How a single-level texture must be set to be sampled right when minified: 0 as uploaded, 1 with a one-level mip
   count (GL_LINEAR_MIPMAP_NEAREST), 2 neither (keep a mip chain: a new texture with its mips at each change, the path
   the console has shown right). 2 unless the start-up check ran and found otherwise. */
static inline int glview_single_level_mode(void) {
    return gfx_face_level_mode();
}
/* Opens a target for 2D drawing the way the check found to work (x right, y = texture row). */
static inline void glview_target_begin2d(const GlTarget *t) {
    gfx_target_begin2d(t);
}
/* A face texture the CPU writes in place: one level, repeated, set up as the check found right. */
static inline GlTex glview_upload_face(const uint8_t *rgba, int w, int h) {
    return gfx_tex_face(rgba, w, h);
}
/* Columns x0..x1-1 of rows y0..y1-1 of a w x h RGBA picture written into a linear texture of the same size. */
static inline int glview_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1) {
    return gfx_tex_write_rect(tex, w, h, rgba, x0, y0, x1, y1);
}
/* The backend's frame number (one per swap): a texture last shown 3 frames ago or more is no longer read by the GPU. */
static inline unsigned glview_frame_number(void) {
    return gfx_frame_number();
}

/* Port tool, the "prof gpu:" line of log.txt: draw calls with their triangles (3D on screen, 3D into a target such as
   the rear view, 2D), fixed-pipeline draws, state changes and a few times; glview_stats_line gives the means per frame
   and resets them. Counts made inside a 3D scene drawn into a target (the rear view) are kept apart: the line gives
   the track's lots and draws and the car parts drawn and culled for the main view and for the rear view. The cockpit's
   CPU faces: GLT_FACES their whole time, GLT_FACE_COMPOSE the composing alone (pixels drawn by the needles' and the
   readouts' rasterisers, GLC_FACE_DRAWN; pixels of the picture put back, GLC_FACE_COPIED), GLT_FACE_WRITE the writes
   into their textures (GLC_FACE_BYTES), GLT_FACE_INK finding what changed in the readouts (the items' inks, of which
   GLC_FACE_SCANS had to read their picture). GLC_TRACK_TRIS: the track's triangles sent (the cars' are the rest of the
   view's); GLC_PIECE_TRIS: those of visible batches left out because their piece lies outside the view (track.c). */
enum { GLC_PROG, GLC_TEX, GLC_MAT, GLC_MAT_KEPT, GLC_MV, GLC_LOTS, GLC_LOT_DRAWS, GLC_CULLED, GLC_FACES, GLC_PARTS,
       GLC_FACE_BYTES, GLC_FACE_DRAWN, GLC_FACE_COPIED, GLC_FACE_SCANS, GLC_TRACK_TRIS, GLC_PIECE_TRIS, GLC_COUNT };
enum { GLT_TRACK, GLT_FLUSH, GLT_FACES, GLT_FACE_WRITE, GLT_FACE_COMPOSE, GLT_FACE_INK, GLT_COUNT };
void glview_count_draw(int tris, int ffp);
/* Port tool: vertex bytes a draw can reach, from vertex 0 to its highest index ("prof vgl:"). */
static inline void glview_count_fetch(size_t bytes) {
    gfx_note_fetch(bytes);
}
/* GXM streams of the draws counted next (one for each attribute with vitaGL, 1 when the port puts them on one), and
   the last counted draw sent once more ("prof vita3k:"). */
static inline void glview_fetch_streams(int streams) {
    gfx_note_streams(streams);
}
static inline void glview_count_fetch_again(void) {
    gfx_note_fetch_again();
}
/* Emulator only (always 1 on the console): Vita3K copies a draw's vertices into a ring of 128 MiB a frame, so each
   draw the port adds to a mesh (the stretches of a car's part, occl.h) copies them once more. 1 when `bytes` more
   still fit: what the last frame's draws took without such additions, plus this frame's additions, stays under
   112 MiB. */
static inline int glview_fetch_room(size_t bytes) {
    return gfx_fetch_room(bytes);
}
void glview_count(int which, int n);
void glview_time(int which, uint64_t us);
uint64_t glview_now(void);
void glview_stats_line(char *out, size_t cap, int frames);
/* The draw calls since the last call, for the "perf" lines (main.c): apart from those of glview_stats_line. */
unsigned long glview_draws_take(void);

/* Port tool, log.txt: main.c gives its line writer; glview and the loaders write through it. glview_upload_name names
   the texture of the next uploads (0 when done) for the lines below. A texture no GPU heap can hold (vitaGL tries
   VRAM, then RAM, then the others) is taken one level smaller, as Texture Detail / Opponent Detail would, and logged
   ("texture NAME: GPU memory full ..."); a render target is not made and logged. */
void glview_set_log(void (*fn)(const char *line));
void glview_log(const char *line);
void glview_upload_name(const char *name);
/* "mem WHAT: ..." : free and total of each vitaGL heap, the newlib heap in use and its peak, textures made smaller. */
void glview_mem_line(char *out, size_t cap, const char *what);
void glview_mem_log(const char *what);
/* Port tool: a line of log.txt when the newlib heap's top has risen by 1 MiB or more since the last call, with what
   the caller was doing ("heap: top N KiB (+D) WHERE"). */
void glview_heap_watch(const char *where);
/* newlib heap (port; PORTING "The newlib heap, decoding and raising the textures"). glview_heap_room: a block of
   `bytes` can be had now, in one piece, and the heap then keeps its floor (4 MiB) for what must be had.
   glview_note_heap: a texture taken one level smaller (ok 1) or left out (0) for want of heap: counted for the budget's
   report under the category being loaded, and written to the log (name 0: the file named by glview_upload_name).
   glview_decode_fit: a BMP / TGA decoded at its level (image_decode_level), or at the first smaller one the heap has
   room for (noted); 0 when even that does not fit or the file is not a picture.
   glview_budget_heap_line: the heap's state in the log ("budget: heap ..."), with the refusals so far. */
int glview_heap_room(size_t bytes);
void glview_note_heap(const char *name, int w, int h, int ok);
struct Image;
int glview_decode_fit(const char *name, const uint8_t *data, size_t size, int plain, uint32_t key, int skip, int max_side, struct Image *img);
void glview_budget_heap_line(const char *when);
/* A material's map that was not loaded (port, log.txt; PORTING "Every texture file the game reads"): not found
   (found 0: the name asked), or found and not read (found: the file, whose first `got` bytes of `full` are in head; its
   kind in a few words, image_describe, given back in kind when it is not 0). One line a file for the whole run, with
   its owner ("car X.veh", "track Y"). Called where the maps are made (one thread). */
void glview_tex_not_loaded(const char *owner, const char *asked, const char *found, const uint8_t *head, size_t got, size_t full, char *kind,
                           size_t kind_cap);
/* Compressed Textures of the PLR (spec_materiaux_textures 6), for a material stage's texture made from a file: the DXT
   DDS the game's Direct3D makes of it when the option is on (1 by default), the stage is not exempt (flags 0x1, 0x8000,
   a render target 0x2; cube maps never come here) and the file is a picture (a DDS, compressed or not, keeps its own
   format: spec_materiaux_textures 12): the picture decoded at its level as the caller would (plain, key:
   glview_decode_fit; opaque: alpha 255), DXT5 for A8R8G8B8 / X8R8G8B8 / A4R4G4B4 files else DXT1
   (image_auto_dxt_format), its whole
   chain when mips (else one level), encoded by image_dxt_dds. 0 when the rule does not apply (under 16 pixels a side
   once reduced, a file the port does not read, no room): the caller makes the texture from the file as before. A DDS
   given back holds the reduction (the caller's skip is then 0). glview_auto_dxt_note: a line of log.txt per map made
   so, with the time taken (the first 24, then a count). */
uint8_t *glview_auto_dxt(const char *name, const uint8_t *data, size_t size, unsigned stage_flags, int plain, uint32_t key, int opaque,
                         int skip, int max_side, int mips, size_t *out_size);
/* The texture the game makes of a material stage's picture file keeps an alpha channel (spec_materiaux_textures 9):
   the texture of the file's own format has one (format_alpha: image_format_alpha, a 24-bit file made A8R8G8B8
   included), or Compressed Textures makes it DXT (the option, a stage not exempt, a file
   image_auto_dxt_format gives a DXT for, w x h its sides once reduced at least 16). Otherwise its keyed texels end
   opaque black (image_opaque, IMAGE_KEY_OPAQUE). */
int glview_stage_keeps_alpha(int format_alpha, int dxt_format, unsigned stage_flags, int w, int h);
/* The colour keys (image.h) a stage's file is made a texture with when it is made from the file itself, not by
   Compressed Textures: key, with IMAGE_KEY_OPAQUE for a picture that keeps no alpha (glview_stage_keeps_alpha, its
   sides `skip` levels down). A DDS is never keyed: key as it is. */
uint32_t glview_file_key(const char *name, const uint8_t *data, size_t size, unsigned stage_flags, uint32_t key, int skip);
/* The same from RGBA texels already at their level (the texture cache's), freed by the caller. */
uint8_t *glview_auto_dxt_rgba(const char *name, const uint8_t *rgba, int w, int h, int format, unsigned stage_flags, int mips,
                              size_t *out_size);
/* Totals of glview_auto_dxt so far: maps made DXT, texels encoded, microseconds. */
void glview_auto_dxt_totals(unsigned *maps, uint64_t *texels, uint64_t *us);
/* Test (autotest "updig"): a line of log.txt for each texture handed to vitaGL, with the CRC of its bytes. */
void glview_upload_digest(int on);
/* Uploads asked exactly (on 1): a texture that finds no room at the size asked is not made at all, instead of one
   level smaller, and nothing is counted or logged. For a map loaded again at a better level while the old one is
   still there (track_textures_finish). */
void glview_upload_exact(int on);
/* A few frames of the loading screen now (the function given to glview_budget_settle), for vitaGL to give back what
   was freed or sent through; the uploads do it by themselves every 6 MiB sent during a race load. */
void glview_breathe_now(void);
/* Port tool: an index buffer just given to vitaGL (glBufferData) with its vertex count. Counts the indices past the
   vertices and a GL_OUT_OF_MEMORY (buffer refused); glview_mem_log reports them after its line ("mem index buffers"). */
static inline void glview_check_indices(const uint16_t *idx, int count, int vcount) {
    gfx_note_indices(idx, count, vcount);
}
/* GPU memory full (glview.c): vitaGL's GPU data stays in its own heaps (never the cached newlib heap). 1 when one of
   them can hold `bytes` now. */
int glview_gpu_room(size_t bytes);
/* 1 when the open scene's front faces are counter-clockwise on its target (glview_begin_scene). */
int glview_front_ccw(void);
/* The scenes begun from now take the other winding as their front faces (1), or their own again (0): a culling turned
   over without turning the picture (a PLANAR reflection mapper without a plane, spec_scene_reflets 14.3). */
void glview_scene_flip(int on);

/* ---- GPU memory budget (port; PORTING.md, "GPU memory budget") ----
   The console's GPU heaps (about 160 MiB once vitaGL's pools are cut down) cannot hold a heavy mod at the game's own
   detail levels: RallyWorld's GT ONE alone has 67 MiB of maps, Nuerburg 37 MiB of vertices. Everything the port sends
   to the GPU is counted under a category, and a race load (glview_budget_begin .. glview_budget_end) shares the room:
   1. the essentials are held back first and always load: HUD, fonts, cockpit faces and dials, the rear view's target
      (GLM_RESERVE_ESSENTIAL), and the pictures of the menu pages a session shows (GLM_RESERVE_UI); the effects (maps,
      vertices, indices: GLM_EFFECTS) from the moment the track's TDF is read, at their size at Special FX 4;
   2. the track's geometry is sent whole before any of its textures;
   3. the geometry of the player's car and of each opponent model is held back (GLM_RESERVE_*_GEO);
   4. the textures of the track, then of the player's car, then of each opponent model get an allowance; when the
      sizes of their files say they do not fit at the game's level (Texture Detail, Player Detail, Opponent Detail and
      the overrides), glview_budget_level gives the levels to add for the whole category, 1 to 3, before any of them
      is loaded. With room for everything it gives 0 and the game's settings alone decide.
   The last resort stays: a texture that still finds no room is taken one level smaller on its own, a buffer is not
   stored, and log.txt names both. */
enum { GLM_UI, GLM_ESSENTIAL, GLM_TRACK_GEO, GLM_TRACK_TEX, GLM_PLAYER_GEO, GLM_PLAYER_TEX, GLM_OPP_GEO, GLM_OPP_TEX,
       GLM_OPP_LIVERY, GLM_SHOWROOM, GLM_EFFECTS, GLM_COUNT };
/* GLM_EFFECTS (spec_effets 19.5): the maps of every reaction of the track's TDF, the effects' vertex blocks and their
   indices. Held back from the moment the TDF is read at their size at Special FX 4 whatever the setting
   (glview_budget_hold), so that the level can change without asking for more, and never reduced. */
void glview_budget_hold(int cat, size_t bytes);
/* A block of the GPU heaps the CPU writes (gfx_block_alloc), counted under the current category, 0 when none can hold
   it (and a log line); glview_block_free gives it back. The drawing reads it in place (gfx_buf_block): no copy at the
   draw. */
static inline void *glview_block_alloc(size_t bytes, const char *what) {
    return gfx_block_alloc(bytes, what);
}
static inline void glview_block_free(void *block) {
    gfx_block_free(block);
}
/* Held back at the start of a race load, bytes. Essentials measured in Vita3K (RallyWorld GT ONE at Nuerburg): HUD
   atlas, damage maps and fonts, the rear view's target (2048 x 128 with its depth), the cockpit's faces and dials,
   then also the effects' maps (5.8 MiB in all, 3.4 of them made before the load begins; the effects have their own
   category since 14 November, GLM_EFFECTS: 4.3 MiB of essentials measured then). Geometry: the GT ONE with its cockpit
   is 3.3 MiB of pieces (the heaviest player car measured); RallyWorld's opponent models 2.0 to 7.4 MiB (3.9 on
   average, held for 4 each). Geometry is never to be left out: it may also take from the 8 MiB floor the textures
   leave to vitaGL (down to 2 MiB). */
#define GLM_RESERVE_ESSENTIAL (6u << 20)
#define GLM_RESERVE_PLAYER_GEO (5u << 20)
#define GLM_RESERVE_OPP_GEO (4u << 20)
/* The pages the menu shows during a session (monitor, garage, the Escape menu) load their pictures after the race
   load: 6.5 MiB measured with RallyWorld's interface. */
#define GLM_RESERVE_UI (8u << 20)
/* An opponent's livery maps are made when the car is first drawn, after the load: 256 px RGBA with its mips for each
   generic slot its model has (body, windows, driver, helmet...). Held back for each car of the field. */
#define GLM_RESERVE_OPP_LIVERY (768u << 10)
/* The safety car's model is loaded at the first tick of a race, after the load: held back with the liveries when the
   field has opponents (RallyWorld's: 9.6 MiB of geometry, 1 MiB of maps; the game's own: 1 MiB). */
#define GLM_RESERVE_SAFETY_CAR (8u << 20)
/* The category the next uploads count under; returns the one before. */
int glview_mem_category(int cat);
/* A block taken straight from the backend's heaps, counted (bytes 0: freed). */
void glview_mem_block(void *block, size_t bytes);
unsigned glview_mem_category_kib(int cat);
/* A race load's plan. begin: the number of opponent models to come and, when known, what the textures of the
   player's car and of all the opponent models took the last time (KiB, 0 unknown). */
void glview_budget_begin(int opp_models, int opp_cars, unsigned hint_player_kib, unsigned hint_opp_kib);
/* A function that draws a frame and swaps (the race load's loading screen), 0 for none: a plan runs it a few times
   before it measures what is free, so that vitaGL has given back what the load before it let go of. */
void glview_budget_settle(void (*fn)(void *ctx), void *ctx);
/* The opponent models still to load (their geometry stays held back). */
void glview_budget_models(int opp_models_left);
/* The category has loaded: what was held back for it is released. */
void glview_budget_done(int cat);
/* KiB the textures still to load may share now, seen from `cat` (models_left: opponent models still to load, this one
   included): what is free less vitaGL's floor and what is held back for the categories that have not loaded. */
unsigned glview_budget_allow(int cat, int models_left);
/* kib[k]: what the category's textures take with k levels more than the game's. Returns the levels to add (0..3)
   and logs the choice ("budget: ..."). */
int glview_budget_level(int cat, const char *what, const unsigned kib[4], int models_left);
void glview_budget_end(void);
/* A category loaded again at another level (the track's maps, once the cars are in and room is left). */
void glview_budget_replan(int cat, int level, unsigned plan_kib);
/* What the category's textures needed at the game's level in the last plan, KiB. */
unsigned glview_budget_need_kib(int cat);
int glview_budget_active(void);
/* The "budget WHEN:" lines of log.txt: bytes by category, levels added, what is missing. */
void glview_budget_report(const char *when);
/* GPU bytes a texture file will take, from its first bytes (128 are enough) and its whole size, at `skip` levels
   dropped: `stage` 0 a base map (compressed DDS kept as stored, anything else RGBA), 1 a map of another stage
   (compressed by vitaGL when it is not a DXT1 / DXT5 DDS); mips: 1 a compressed DDS keeps its stored chain, 2 an
   RGBA upload gets its mips (both: 3). `name` gives the kind of a file that is not a DDS (.tga, .bmp). `cap`: the
   port's size cap applied before the skip (texcache.h; 0 none: the track's maps). An estimate for the budget (the
   uploads count what they really take). */
static inline unsigned glview_tex_estimate(const char *name, const uint8_t *head, size_t head_size, size_t file_size, int stage, int mips,
                                           int skip, int cap) {
    return gfx_tex_estimate(name, head, head_size, file_size, stage, mips, skip, cap);
}

/* Opens a 3D scene in the bound target: viewport, depth, the basic program's light and the projection. Front faces
   follow the target's flips: a mirrored or upside-down target turns the winding, so back-face culling keeps the faces
   the game keeps. */
void glview_begin_scene(float x, float y, float w, float h, const GlviewScene *scene);
/* The projection of the scene begun last (GL column-major), for the shader programs. */
void glview_projection(float out[16]);
/* The same angles with other near and far planes (the headlights' pass moves them as the game does, lights.c). */
void glview_projection_planes(float near_plane, float far_plane, float out[16]);
/* Port tool (the test word "shots="): the screen of the frame being drawn written to this TGA when it ends. */
void glview_shot(const char *path);
/* The picture of the next swap read back (RGBA, bottom row first, the screen's size) and handed to fn, which owns the
   buffer (0 when it could not be read). */
void glview_shot_take(void (*fn)(uint8_t *rgba, int w, int h, void *ctx), void *ctx);
/* The open scene's projection with another far plane (same frustum otherwise), and the far plane it has now. The sky
   is drawn with one that holds all of it (track.c). */
void glview_scene_far(float far_plane);
float glview_scene_far_plane(void);
float glview_scene_near_plane(void);
/* A map of a material's other stages (specular, bump, detail maps): kept compressed, as the game keeps them. A DXT1 /
   DXT5 DDS is sent as stored (base level), anything else (DXT3, uncompressed DDS, TGA, BMP) is decoded and compressed
   again by vitaGL (DXT1 when opaque, else DXT5). skip drops that many stored levels first (the detail skip, while the
   side stays above 16). A picture takes the game's colour keys of its stage (key: image.h, spec_materiaux_textures 9).
   A DXT1 / DXT5 DDS keeps its stored mips with mip_mode 1 or 2 (see glview_upload_encoded_mips); the others have none. */
static inline GlTex glview_upload_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key) {
    return gfx_tex_stage(name, data, size, skip, mip_mode, key);
}
/* The same map from a picture's RGBA texels (the texture cache's entry of a BMP / TGA, at the port's cap): halved
   `skip` times more (image_reduce), then compressed by vitaGL. The texels (malloc'd) become the function's. */
static inline GlTex glview_upload_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip) {
    return gfx_tex_stage_rgba(name, rgba, w, h, skip);
}
/* A DDS cube map (6 faces, DXT1 / DXT5 sent compressed, other formats decoded): its texture, 0 when the file is not a
   cube map. The Vita: resampled once as a longitude / latitude map (2w x w, 1024 x 512 at most), clamped, bilinear. */
static inline unsigned glview_upload_cube(const uint8_t *data, size_t size) {
    return gfx_tex_cube(data, size);
}
/* A cube stage's file as the game loads it (sub_5D1B20 makes a cube stage's texture a cube; LoadDDSImage, sub_5F2CF0):
   a DDS cube map is its cube; a DDS that is not one fills the cube with (255, 0, 255) of alpha 0 (D3DXFillCubeTexture,
   the engine's constant 0x00FF00FF), *flat set; another file is not a cube (0). */
unsigned glview_upload_cube_stage(const uint8_t *data, size_t size, int *flat);
void glview_end_scene(void);
/* The 3D world's part of the frame on the screen (gfx.h gfx_world: the PC's ~Tone Mapping draws it into a picture of
   floating point and brings it to the screen by its curve before the interface draws over it): on 1 (its views fill the
   rectangle) or 2 (a view over the page, the showroom) from the first view to the last thing of the world (its effects
   over the picture, the virtual mirrors), the rectangle x, y, w, h of the screen it covers (the 2D layout's pixels, y
   from the top, as glview_begin_scene's); on 0 the interface again. Nothing while a target is bound (a theme's capture
   at any size: its picture as before). */
void glview_world(int on, float x, float y, float w, float h);

/* ---- services of the common layer for the backends (gfx_vitagl.c) ----
   The memory budget's accounting (kind 1 a texture, 2 a buffer, 3 a block; the bytes counted under the current
   category), its room checks (glview_room_for: a block and the copy it is sent through fit, the categories still to
   load and the floor kept; glview_tex_room: the same for a texture, which then counts towards the loading pauses),
   a loading pause when due (glview_breathe), the log of a texture made smaller (glview_note_reduced) or of its bytes
   (glview_up_digest), the upload asked exactly (glview_exact), the name of the texture being made, a buffer's room
   (glview_buffer_room: its old bytes uncounted, 0 and a log line without room), the draws counted this frame
   (glview_frame_draws_take, reset). */
void glview_acct_add(int kind, uint32_t id, size_t bytes);
/* The textures and buffers the backends made since the start (kinds 1 and 2 of glview_acct_add). */
unsigned glview_made_count(void);
void glview_acct_del(int kind, uint32_t id);
int glview_room_for(size_t block, size_t staging);
int glview_tex_room(size_t bytes);
void glview_breathe(void);
void glview_note_reduced(int w, int h, int ok);
void glview_up_digest(const char *kind, int w, int h, int extra, const void *bytes, size_t n);
int glview_exact(void);
const char *glview_upload_name_get(void);
int glview_buffer_room(unsigned id, size_t bytes, const char *what);
unsigned glview_frame_draws_take(void);

