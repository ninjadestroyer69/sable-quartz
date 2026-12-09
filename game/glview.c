/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The drawing's common layer (glview.h) over the rendering interface (gfx.h): the screen and its targets as the game
 * uses them, the scenes' projection, the 2D of the HUD and menus, the budget of the GPU's memory, the counts and the
 * memory lines of log.txt, the test words of vita3k.txt. No call to the machine's graphics library: the backend
 * (gfx_vitagl.c on the Vita) has them.
 */
#include "glview.h"
#include "d3dxdxt.h"
#include "image.h"
#include "jobs.h"
#include "plat.h"
#include "port.h"
#include "settings.h"

#include <ctype.h>
#include <zlib.h>
#include <math.h>

/* The screen's size (gfx_screen_size; 960 x 544 on the Vita, the size the 2D is laid out on). */
static float SCREEN_W = 960.0f;
static float SCREEN_H = 544.0f;
static unsigned g_font;
/* An opaque white texture: untextured 2D quads (rectangles) sample it, so every 2D quad goes through the same
   textured program of the fixed pipeline (texel 1.0 x colour = the colour, the picture does not change). */
static unsigned g_white;
/* Current render target size, and whether it is a texture (stored bottom row first, so drawn upside down). */
static int g_target_w = 960, g_target_h = 544;
static int g_target_tex, g_target_mirror;
static float g_proj[16];
/* A 3D scene is open (glview_begin_scene until glview_ortho): the counters tell 3D draws from 2D ones. */
static int g_in_scene;

/* ---- port tool: work counters of the "prof gpu:" line (draw calls, triangles, state changes, times) ---- */
enum { GLS_MAIN, GLS_TARGET, GLS_2D, GLS_KINDS };
static unsigned long g_st_draws[GLS_KINDS], g_st_tris[GLS_KINDS], g_st_ffp, g_st_quads;
static unsigned long g_st_count[GLC_COUNT], g_st_target[GLC_COUNT]; /* all counts; those of the target scenes */
static uint64_t g_st_us[GLT_COUNT];
/* Draws counted this frame (the backend's "most draws" of its "prof vgl:" line). */
static unsigned g_frame_draws;
/* Draws counted since the "perf" lines took them (glview_draws_take). */
static unsigned long g_take_draws;

/* ---- port tool: the log (main.c's log.txt) and the textures made smaller for want of GPU memory ---- */
static void (*g_log_fn)(const char *line);
static const char *g_up_name; /* file of the texture being uploaded, for the log */
static unsigned g_tex_reduced, g_tex_failed;
/* The same by category of the GPU memory budget (below). */
static unsigned g_cat_reduced[GLM_COUNT], g_cat_failed[GLM_COUNT];
static int g_mem_cat;
/* The same for want of newlib heap (a picture decoded on the CPU, a file read whole: glview_heap_room). */
static unsigned g_heap_reduced, g_heap_failed, g_cat_heap_reduced[GLM_COUNT], g_cat_heap_failed[GLM_COUNT];
/* glview_upload_exact: a texture that does not fit as it is asked is not made at all (no smaller level, no count). */
static int g_exact;

void glview_set_log(void (*fn)(const char *line)) {
    g_log_fn = fn;
}

void glview_log(const char *line) {
    if (g_log_fn && line) g_log_fn(line);
}

void glview_upload_name(const char *name) {
    g_up_name = name;
}

/* The files glview_tex_not_loaded has named, lower case (one line a file for the whole run). */
static char (*g_nl_seen)[80];
static int g_nl_n, g_nl_cap;

void glview_tex_not_loaded(const char *owner, const char *asked, const char *found, const uint8_t *head, size_t got, size_t full, char *kind,
                           size_t kind_cap) {
    char what[160] = "", key[80], line[PATH_CAP + 400];
    const char *file = found ? found : asked;
    int i;
    if (!file || !file[0]) return;
    if (found && !head) {
        str_copy(what, sizeof(what), "no room for its texels");
    } else if (found && image_describe(found, head, got, full, what, sizeof(what))) {
        /* A kind the port reads whose texels were not had: cut short, or no room for them. */
        size_t at = strlen(what);
        snprintf(what + at, sizeof(what) - at, "; its data cut short or no room for it");
    }
    if (kind && kind_cap) str_copy(kind, kind_cap, what);
    snprintf(key, sizeof(key), "%c%s", found ? 'u' : 'n', file);
    str_tolower(key);
    for (i = 0; i < g_nl_n; i++) {
        if (strcmp(g_nl_seen[i], key) == 0) return;
    }
    if (g_nl_n == g_nl_cap) {
        int cap = g_nl_cap ? g_nl_cap * 2 : 64;
        void *grown = realloc(g_nl_seen, (size_t)cap * sizeof(*g_nl_seen));
        if (!grown) return;
        g_nl_seen = grown;
        g_nl_cap = cap;
    }
    str_copy(g_nl_seen[g_nl_n++], sizeof(g_nl_seen[0]), key);
    if (found)
        snprintf(line, sizeof(line), "texture: %s found, not read (%s): %s", found, what, owner ? owner : "");
    else
        snprintf(line, sizeof(line), "texture: %s not found: %s", asked, owner ? owner : "");
    glview_log(line);
}
const char *glview_upload_name_get(void) {
    return g_up_name;
}

int glview_exact(void) {
    return g_exact;
}

/* A texture vitaGL could not store (every GPU heap full, the RAM one included: vitaGL tries VRAM, then RAM, then the
   others): it is taken one level smaller, the way Texture Detail / Opponent Detail reduce a map, and logged. */
static void note_reduced(int w, int h, int ok) {
    char line[200];
    if (ok) {
        g_tex_reduced++;
        g_cat_reduced[g_mem_cat]++;
    } else {
        g_tex_failed++;
        g_cat_failed[g_mem_cat]++;
    }
    snprintf(line, sizeof(line), "texture %s: GPU memory full, %s (%dx%d), gpu free %u KiB", g_up_name ? g_up_name : "?",
             ok ? "one level smaller" : "not loaded, even at its smallest", w, h, gfx_mem_free_kib());
    glview_log(line);
}
void glview_note_reduced(int w, int h, int ok) {
    note_reduced(w, h, ok);
}

/* ---- newlib heap (port; PORTING "The newlib heap, decoding and raising the textures") ----
   The heap is one block of plat_heap_size() bytes that vitaGL's heaps cannot lend to (plat_vita.c). A picture decoded
   on the CPU (TGA, BMP, DXT3, uncompressed DDS) needs its file and its RGBA texels there at once: before it is asked,
   the port checks that such a block can be had and that the heap keeps its floor (common.c mem_floor) for everything
   that cannot do without (xmalloc: tables, physics, the AI). Without room the picture is taken one level smaller, then left out,
   and the log says so, as for the GPU heaps. The heap's figures and its large-block space are the platform's (plat.h). */

int glview_heap_room(size_t bytes) {
    return mem_room(bytes);
}

/* The heap's two spaces for the memory lines: KiB in use in all, and the tail that says where. */
static void heap_spaces(char *out, size_t cap) {
    PlatHeap mi;
    PlatLarge lg;
    size_t space, used;
    plat_heap_info(&mi);
    plat_large_info(&lg);
    space = lg.size;
    used = (size_t)mi.in_use;
    snprintf(out, cap, "large blocks %u KiB of %u (peak %u; %u sent to the small heap, %u small blocks taken in, %u given back by the C library), small blocks %u KiB, their top %u KiB of %u",
             (unsigned)(lg.used / 1024u), (unsigned)(space / 1024u), (unsigned)(lg.peak / 1024u), lg.large_to_heap, lg.small_to_large, lg.libc_frees,
             (unsigned)((used > space ? used - space : 0) / 1024u), (unsigned)(((size_t)mi.top > space ? (size_t)mi.top - space : 0) / 1024u),
             (unsigned)((mi.size - space) / 1024u));
}

void glview_note_heap(const char *name, int w, int h, int ok) {
    char line[220];
    PlatHeap mi;
    plat_heap_info(&mi);
    if (ok) {
        g_heap_reduced++;
        g_cat_heap_reduced[g_mem_cat]++;
    } else {
        g_heap_failed++;
        g_cat_heap_failed[g_mem_cat]++;
    }
    if (g_heap_reduced + g_heap_failed > 64) return;
    snprintf(line, sizeof(line), "texture %s: heap full, %s (%dx%d), heap in use %u KiB of %u, top %u KiB",
             name ? name : g_up_name ? g_up_name : "?", ok ? "one level smaller" : "not loaded", w, h, (unsigned)(mem_heap_used() / 1024u),
             (unsigned)(mi.size / 1024u), (unsigned)(mi.top / 1024));
    glview_log(line);
}

int glview_decode_fit(const char *name, const uint8_t *data, size_t size, int plain, uint32_t key, int skip, int max_side, Image *img) {
    int extra, w = 0, h = 0, pw = 0, ph = 0;
    memset(img, 0, sizeof(*img));
    for (extra = 0; extra < (g_exact ? 1 : 4); extra++) {
        int known = image_level_size(name, data, size, skip + extra, max_side, &w, &h);
        if (extra && known && w == pw && h == ph) break; /* no smaller level */
        pw = w;
        ph = h;
        /* The texels, and the band they are reduced from (a level's worth at most). */
        if (known && !glview_heap_room((size_t)w * (size_t)h * 4u * (skip + extra > 0 ? 2u : 1u))) continue;
        if (image_decode_level(name, data, size, plain, key, skip + extra, max_side, img)) {
            if (extra) glview_note_heap(name, img->width, img->height, 1);
            return 1;
        }
        if (!image_no_room()) return 0; /* not a picture the port reads */
    }
    if (!g_exact) glview_note_heap(name, w, h, 0);
    return 0;
}

/* ---- Compressed Textures (spec_materiaux_textures 6) ---- */

static unsigned g_dxt_maps;
static uint64_t g_dxt_texels, g_dxt_us;

static int auto_dxt_on(unsigned stage_flags) {
    /* The PLR's option (1 by default), the stage not exempt: 0x1 (no reduction), 0x8000, a render target (0x2: the
       game adds 0x8003). */
    return settings_value("Compressed Textures", 1.0f) >= 0.5f && !(stage_flags & 0x8003u);
}

static void up_digest_named(const char *name, const char *kind, int w, int h, int extra, const void *bytes, size_t n);

/* The encoder's threads (port: ~Texture Encode Workers), made at the first encoding: the cores but one on the PC, none on
   the Vita. From core 1 on (a load: the steps do not run). */
static int g_enc_set;

static void auto_dxt_pool(void) {
    int n;
    Jobs *j = 0;
    if (g_enc_set) return;
    g_enc_set = 1;
    n = (int)port_value(PORT_TEXTURE_ENCODE_WORKERS);
    if (n < 0) {
        n = thread_core_count() - 1;
        if (n > 15) n = 15;
    }
    if (n > 0) {
        j = jobs_create("rfv_texenc", n, THREAD_CORE_ANY, 256 * 1024);
        if (j && jobs_workers(j) == 0) {
            jobs_free(j);
            j = 0;
        }
    }
    image_dxt_jobs(j);
    {
        char line[160];
        snprintf(line, sizeof(line), "Compressed Textures: the encoding on %d thread(s) (~Texture Encode Workers %d; the same bytes whatever the count)",
                 1 + (j ? jobs_workers(j) : 0), (int)port_value(PORT_TEXTURE_ENCODE_WORKERS));
        glview_log(line);
    }
}

static uint8_t *auto_dxt_encode(const char *name, const Image *src, int nsrc, const int *bits, int format, int mips, size_t *out_size,
                                uint64_t t0) {
    uint8_t *dds = 0;
    const Image *img = &src[0];
    auto_dxt_pool();
    if (img->width >= 16 && img->height >= 16) {
        dds = image_dxt_dds(src, nsrc, bits, format, mips ? 0 : 1, out_size);
        if (dds) {
            uint64_t us = thread_now_us() - t0;
            /* the test word updig: the encoded bytes, whatever the encoder's threads */
            up_digest_named(name, "encoded", img->width, img->height, format, dds, out_size ? *out_size : 0);
            g_dxt_maps++;
            g_dxt_texels += (uint64_t)img->width * (uint64_t)img->height;
            g_dxt_us += us;
            if (g_dxt_maps == 1)
                glview_log(d3dx_dxt_machine() ? "Compressed Textures: D3DX's encoder, rounding with the machine's mode (checked against the software copy)"
                                              : d3dx_dxt_rounding_mode() ? "Compressed Textures: D3DX's encoder, rounding in software (the machine's mode failed the check)"
                                                                       : "Compressed Textures: D3DX's encoder, rounding in software (the machine does not round toward zero when asked)");
            if (g_dxt_maps == 1) {
                char line[400];
                snprintf(line, sizeof(line), "%s; the machine rounds toward zero when asked: division %d, product %d, sum %d", d3dx_dxt_mismatch(), d3dx_dxt_rounding_mode() & 1,
                         (d3dx_dxt_rounding_mode() >> 1) & 1, (d3dx_dxt_rounding_mode() >> 2) & 1);
                glview_log(line);
            }
            if (g_dxt_maps <= 24) {
                char line[200];
                snprintf(line, sizeof(line), "texture %s: Compressed Textures, %s %dx%d%s, %.1f ms", name ? name : "?",
                         format == DDS_DXT5 ? "DXT5" : "DXT1", img->width, img->height,
                         !mips ? "" : nsrc > 1 ? " with its levels (the file's own)" : " with its levels", (double)us / 1000.0);
                glview_log(line);
            }
        }
    }
    return dds;
}

uint8_t *glview_auto_dxt(const char *name, const uint8_t *data, size_t size, unsigned stage_flags, int plain, uint32_t key, int opaque,
                         int skip, int max_side, int mips, size_t *out_size) {
    Image lv[16];
    int format, ok = 0, n = 0, k, bits[4];
    uint64_t t0;
    uint8_t *dds;
    if (out_size) *out_size = 0;
    if (!auto_dxt_on(stage_flags)) return 0;
    format = image_auto_dxt_format(name, data, size);
    if (format == DDS_NONE) return 0;
    t0 = thread_now_us();
    memset(lv, 0, sizeof(lv));
    image_dxt_source_bits(data, size, bits);
    /* A picture (a DDS keeps its own format, compressed or not: image_auto_dxt_format). */
    ok = glview_decode_fit(name, data, size, plain, key, skip, max_side, &lv[0]);
    if (ok && opaque) {
        size_t i, np = (size_t)lv[0].width * (size_t)lv[0].height;
        for (i = 0; i < np; i++) lv[0].rgba[i * 4 + 3] = 255;
    }
    n = ok;
    if (!ok) return 0;
    dds = auto_dxt_encode(name, lv, n, bits, format, mips, out_size, t0);
    for (k = 0; k < n; k++) image_free(&lv[k]);
    return dds;
}

int glview_stage_keeps_alpha(int format_alpha, int dxt_format, unsigned stage_flags, int w, int h) {
    /* The game's format choice (sub_5D0FD0): the file's own (format_alpha: image_format_alpha), or DXT1 / DXT5 with
       Compressed Textures; both DXT keep the keys' transparent black (DXT1 as its fourth colour). */
    return format_alpha || (dxt_format != DDS_NONE && auto_dxt_on(stage_flags) && w >= 16 && h >= 16);
}

uint32_t glview_file_key(const char *name, const uint8_t *data, size_t size, unsigned stage_flags, uint32_t key, int skip) {
    int w = 0, h = 0;
    if (image_dds_format(data, size) != DDS_NONE) return key;
    image_level_size(name, data, size, skip, 0, &w, &h);
    return glview_stage_keeps_alpha(image_format_alpha(name, data, size, image_file_alpha(name, data, size)), image_auto_dxt_format(name, data, size),
                                    stage_flags, w, h)
               ? key
               : key | IMAGE_KEY_OPAQUE;
}

uint8_t *glview_auto_dxt_rgba(const char *name, const uint8_t *rgba, int w, int h, int format, unsigned stage_flags, int mips,
                              size_t *out_size) {
    Image img;
    if (out_size) *out_size = 0;
    if (!rgba || format == DDS_NONE || !auto_dxt_on(stage_flags)) return 0;
    memset(&img, 0, sizeof(img));
    img.width = w;
    img.height = h;
    img.rgba = (uint8_t *)rgba;
    return auto_dxt_encode(name, &img, 1, 0, format, mips, out_size, thread_now_us());
}

void glview_auto_dxt_totals(unsigned *maps, uint64_t *texels, uint64_t *us) {
    if (maps) *maps = g_dxt_maps;
    if (texels) *texels = g_dxt_texels;
    if (us) *us = g_dxt_us;
}

/* Test (autotest "updig"): a line of log.txt for every texture handed to vitaGL, with the CRC of the bytes handed:
   two runs that load the same cars (with the texture cache and without) must write the same lines. */
static int g_updig;

void glview_upload_digest(int on) {
    g_updig = on;
}

static void up_digest(const char *kind, int w, int h, int extra, const void *bytes, size_t n) {
    char line[200];
    if (!g_updig) return;
    snprintf(line, sizeof(line), "updig %s %s %dx%d %d %u bytes crc %08x", g_up_name ? g_up_name : "?", kind, w, h, extra, (unsigned)n,
             (unsigned)crc32(crc32(0L, Z_NULL, 0), bytes, (uInt)n));
    glview_log(line);
}

static void up_digest_named(const char *name, const char *kind, int w, int h, int extra, const void *bytes, size_t n) {
    char line[200];
    if (!g_updig) return;
    snprintf(line, sizeof(line), "updig %s %s %dx%d %d %u bytes crc %08x", name ? name : "?", kind, w, h, extra, (unsigned)n,
             (unsigned)crc32(crc32(0L, Z_NULL, 0), bytes, (uInt)n));
    glview_log(line);
}

void glview_upload_exact(int on) {
    g_exact = on;
}
void glview_up_digest(const char *kind, int w, int h, int extra, const void *bytes, size_t n) {
    up_digest(kind, w, h, extra, bytes, n);
}

/* GPU memory full (port): vitaGL's GPU data stays in its own heaps, which the GPU reads as written. By default vitaGL
   takes the newlib heap once they are full (vglUseExtraMem): that heap is cached, so the GPU read vertices, indices
   and texels still sitting in the CPU's cache (triangles stretched across the screen, garbled maps), and in Vita3K the
   newlib heap itself ran out. glview_init turns that off. vitaGL then answers a refused allocation by forcing its
   garbage collector (freeing blocks the GPU may still read) and sleeping a second per try, so the port first checks
   that a heap can hold what it is about to send (a block taken and given back at once): a texture without room takes
   the reduced path below, a buffer is not made (its lot or part is not drawn) and both are logged. */
static unsigned g_room_tex, g_room_buf;
static unsigned long g_room_buf_kib;
/* ---- GPU memory budget (port; PORTING.md "GPU memory budget") ----
   Every texture, buffer and target the port makes is counted under the category being loaded (glview_mem_category).
   A race load holds back what must always be there before anything else may take the room: the essentials (HUD,
   fonts, cockpit faces and dials, the rear view's target, the effects), then the geometry of the cars still to come.
   The textures of the track, of the player's car and of each opponent model then get an allowance worked out before
   they are loaded, from the sizes of their files (glview_budget_level): when the game's own detail level does not
   fit, the whole category is taken one or more levels smaller, the way Texture Detail / Player Detail / Opponent
   Detail do. */
#define ACCT_CAP 16384u
typedef struct Acct {
    uint32_t id, bytes;
    uint8_t kind, cat; /* kind: 0 empty, 1 texture, 2 buffer, 3 a block, 255 freed */
} Acct;
static Acct g_acct[ACCT_CAP];
static uint64_t g_cat_bytes[GLM_COUNT];
static unsigned g_cat_objs[GLM_COUNT], g_cat_nobuf[GLM_COUNT];
static uint64_t g_cat_nobuf_bytes[GLM_COUNT];
static uint64_t g_acct_total;
/* Bytes still held back for a category that has not finished loading (0: nothing held). */
static uint64_t g_res_left[GLM_COUNT];
/* "gpumem=N" in vita3k.txt (tests, the emulator only): the port's own count stands for GPU heaps of N KiB in all, the
   console's (Vita3K's heaps are larger and vglMemFree is wrong there). */
static uint32_t g_sim_cap_kib;
/* "gpulate=N" with it (vita3k.txt, tests): on the console vitaGL gives memory back late. What a freed texture, buffer
   or block held, and the copy a texture is sent through once the frame's vertex pool is used up, come back at a swap
   some frames later. The console's log of 14 November 2026 shows it (run10: 202 track maps freed and loaded again in
   one frame, 49.5 MiB of them in when the heaps stood at their floor, 18.4 MiB more than the maps themselves taken
   from the heaps; "vertex pool max 19319 KiB" in that frame). The gpumem test counts memory as returned at once, so it
   could not show a load that runs out for that reason. With gpulate=N a freed object's bytes and three eighths of each
   texture sent (the measure above: 18.4 for 49.5) stay counted until N swaps later. An approximation of vitaGL's
   behaviour, for tests only. */
#define SIM_LATE_MAX 8
static int g_sim_late, g_sim_late_at, g_sim_stage = 37; /* "gpustage=P": the percentage of a texture counted as its copy */
static uint64_t g_sim_pend[SIM_LATE_MAX], g_sim_pend_total;

static void sim_late_add(uint64_t bytes) {
    if (!g_sim_cap_kib || g_sim_late <= 0) return;
    g_sim_pend[g_sim_late_at] += bytes;
    g_sim_pend_total += bytes;
}

static void sim_late_swap(void) {
    if (!g_sim_cap_kib || g_sim_late <= 0) return;
    g_sim_late_at = (g_sim_late_at + 1) % g_sim_late;
    g_sim_pend_total -= g_sim_pend[g_sim_late_at];
    g_sim_pend[g_sim_late_at] = 0;
}
static const char *const k_cat_name[GLM_COUNT] = {"menu", "essentials", "track geometry", "track textures", "player geometry",
                                                  "player textures", "opponent geometry", "opponent textures", "opponent liveries",
                                                  "showroom", "effects"};
/* The plan of the race load: what each texture category needs at the game's level, what it was allowed, the levels
   added (-1: not planned). */
static struct {
    uint32_t need_kib, allow_kib, plan_kib;
    int level, plans;
} g_plan[GLM_COUNT];
static struct {
    int active, opp_models, opp_cars, expect_opp;
    uint32_t hint_player_kib, hint_opp_kib, start_free_kib;
} g_budget;

int glview_mem_category(int cat) {
    int was = g_mem_cat;
    if (cat >= 0 && cat < GLM_COUNT) g_mem_cat = cat;
    return was;
}

static Acct *acct_find(int kind, uint32_t id, int make) {
    uint32_t h = (id * 2654435761u ^ (uint32_t)kind * 97u) & (ACCT_CAP - 1u), n;
    Acct *spare = 0;
    for (n = 0; n < ACCT_CAP; n++, h = (h + 1u) & (ACCT_CAP - 1u)) {
        Acct *a = &g_acct[h];
        if (a->kind == 0) return make ? (spare ? spare : a) : 0;
        if (a->kind == 255) {
            if (!spare) spare = a;
            continue;
        }
        if (a->id == id && a->kind == kind) return a;
    }
    return make ? spare : 0;
}

static void acct_del(int kind, uint32_t id) {
    Acct *a = id ? acct_find(kind, id, 0) : 0;
    if (!a) return;
    g_cat_bytes[a->cat] -= a->bytes;
    g_cat_objs[a->cat]--;
    g_acct_total -= a->bytes;
    sim_late_add(a->bytes);
    a->kind = 255;
}

static void acct_add(int kind, uint32_t id, size_t bytes) {
    Acct *a;
    int cat = g_mem_cat;
    if (!id) return;
    acct_del(kind, id);
    a = acct_find(kind, id, 1);
    if (!a) return;
    a->kind = (uint8_t)kind;
    a->id = id;
    a->bytes = (uint32_t)bytes;
    a->cat = (uint8_t)cat;
    g_cat_bytes[cat] += bytes;
    g_cat_objs[cat]++;
    g_acct_total += bytes;
    g_res_left[cat] = g_res_left[cat] > bytes ? g_res_left[cat] - bytes : 0;
}

void glview_mem_block(void *block, size_t bytes) {
    if (bytes) acct_add(3, (uint32_t)(uintptr_t)block, bytes);
    else acct_del(3, (uint32_t)(uintptr_t)block);
}
/* Textures and buffers made since the start (the game's gauge of texture memory: its red mark, vidstats.c). */
static unsigned g_made_count;

unsigned glview_made_count(void) {
    return g_made_count;
}

void glview_acct_add(int kind, uint32_t id, size_t bytes) {
    if (kind == 1 || kind == 2) g_made_count++;
    acct_add(kind, id, bytes);
}

void glview_acct_del(int kind, uint32_t id) {
    acct_del(kind, id);
}

int glview_gpu_room(size_t bytes) {
    if (gfx_mem_extra()) return 1;
    if (g_sim_cap_kib) return g_acct_total + g_sim_pend_total + bytes <= (uint64_t)g_sim_cap_kib * 1024u;
    return gfx_mem_room(bytes);
}

/* What the GPU heaps can still give, bytes: the backend's own figure (vitaGL's on the console, its probes in Vita3K,
   where that figure is wrong), the port's count against "gpumem=N". */
static uint64_t gpu_free_bytes(void) {
    if (g_sim_cap_kib) {
        uint64_t cap = (uint64_t)g_sim_cap_kib * 1024u, used = g_acct_total + g_sim_pend_total;
        return cap > used ? cap - used : 0;
    }
    return gfx_mem_free();
}

/* What every allocation of the port leaves to vitaGL for its own blocks during a frame (patched programs, its pool's
   overflow, blocks it frees only once the GPU is done with them): without it vitaGL stalls in its forced collections.
   The essentials, the menu and the geometry (which must never be left out) may go further down. */
#define GPU_FLOOR (8u << 20)
#define GPU_FLOOR_LOW (2u << 20)

static uint64_t held_for_others(void) {
    uint64_t sum = 0;
    int c;
    for (c = 0; c < GLM_COUNT; c++) {
        if (c != g_mem_cat) sum += g_res_left[c];
    }
    return sum;
}

/* A block of `block` bytes (with `staging` more for the copy vitaGL sends a texture through: its per-frame pool, or
   a heap block when a loading frame has used the pool up) fits now, and the heaps then keep what is held for the
   categories still to load, and vitaGL's floor. Before: a texture asked for twice its size plus 12 MiB whatever its
   size, which refused a 16 x 16 map with 10 MiB free. */
static int room_for(size_t block, size_t staging) {
    /* Geometry is never to be left out: like the essentials and the menu, it may go below vitaGL's usual floor. */
    int low = g_mem_cat == GLM_ESSENTIAL || g_mem_cat == GLM_EFFECTS || g_mem_cat == GLM_UI || g_mem_cat == GLM_TRACK_GEO || g_mem_cat == GLM_PLAYER_GEO ||
              g_mem_cat == GLM_OPP_GEO;
    uint64_t keep = held_for_others() + (low ? GPU_FLOOR_LOW : GPU_FLOOR);
    if (gfx_mem_extra()) return 1;
    if (g_sim_cap_kib) return g_acct_total + g_sim_pend_total + block + keep <= (uint64_t)g_sim_cap_kib * 1024u;
    if (!glview_gpu_room(block + staging) && !(staging && glview_gpu_room(block) && glview_gpu_room(staging))) return 0;
    return gpu_free_bytes() >= (uint64_t)block + staging + keep;
}

/* Frames while a load sends its textures (port). vitaGL gives back the copy a texture is sent through, and what a
   freed texture held, only some swaps later (FRAME_PURGE_FREQ): a plan of 50 MiB sent in one frame needed up to 19
   MiB more than its maps (console, 14 November 2026) and ran into the floor although the plan was right. Every
   BREATHE_BYTES sent, the loading screen is drawn and swapped a few times (the function glview_budget_settle was
   given), at the start of an upload, before any texture is bound. Only during a race load. */
#define BREATHE_BYTES (6u << 20)
#define BREATHE_FRAMES 4
static void (*g_settle_fn)(void *ctx);
static void *g_settle_ctx;
static size_t g_burst;
static unsigned g_breaths;
static int g_breathing;

static void breathe(void) {
    int k;
    if (g_burst < BREATHE_BYTES || !g_settle_fn || g_breathing) return;
    g_breathing = 1;
    for (k = 0; k < BREATHE_FRAMES; k++) g_settle_fn(g_settle_ctx);
    g_breathing = 0;
    g_burst = 0;
    g_breaths++;
}

void glview_breathe_now(void) {
    g_burst = BREATHE_BYTES;
    breathe();
}

static int tex_room(size_t bytes) {
    if (room_for(bytes, bytes)) {
        sim_late_add(bytes * (size_t)g_sim_stage / 100u);
        g_burst += bytes;
        return 1;
    }
    g_room_tex++;
    return 0;
}
int glview_room_for(size_t block, size_t staging) {
    return room_for(block, staging);
}

int glview_tex_room(size_t bytes) {
    return tex_room(bytes);
}

void glview_breathe(void) {
    breathe();
}

int glview_buffer_room(unsigned id, size_t bytes, const char *what) {
    acct_del(2, id);
    if (!room_for(bytes, 0)) {
        char line[200];
        g_room_buf++;
        g_room_buf_kib += (unsigned long)((bytes + 1023) / 1024);
        g_cat_nobuf[g_mem_cat]++;
        g_cat_nobuf_bytes[g_mem_cat] += bytes;
        if (g_room_buf <= 32) {
            snprintf(line, sizeof(line), "buffer %s: GPU memory full, %u KiB not stored (not drawn)", what ? what : "?",
                     (unsigned)((bytes + 1023) / 1024));
            glview_log(line);
        }
        return 0;
    }
    return 1;
}

static int g_front_ccw = 1, g_scene_flip;

int glview_front_ccw(void) {
    return g_front_ccw;
}

void glview_scene_flip(int on) {
    g_scene_flip = on != 0;
}

/* ---- the race load's plan ---- */

static uint32_t kib_of(uint64_t bytes) {
    return (uint32_t)((bytes + 1023u) / 1024u);
}

void glview_budget_begin(int opp_models, int opp_cars, unsigned hint_player_kib, unsigned hint_opp_kib) {
    char line[480];
    int c;
    memset(&g_plan, 0, sizeof(g_plan));
    for (c = 0; c < GLM_COUNT; c++) g_plan[c].level = -1;
    memset(g_res_left, 0, sizeof(g_res_left));
    memset(g_cat_reduced, 0, sizeof(g_cat_reduced));
    memset(g_cat_failed, 0, sizeof(g_cat_failed));
    memset(g_cat_nobuf, 0, sizeof(g_cat_nobuf));
    memset(g_cat_nobuf_bytes, 0, sizeof(g_cat_nobuf_bytes));
    memset(g_cat_heap_reduced, 0, sizeof(g_cat_heap_reduced));
    memset(g_cat_heap_failed, 0, sizeof(g_cat_heap_failed));
    if (opp_models < 0) opp_models = 0;
    if (!port_on(PORT_GPU_MEMORY_BUDGET)) {
        /* The port's choice PORT_GPU_MEMORY_BUDGET off: nothing held back, no level added. */
        g_budget.active = 0;
        glview_log("budget: off (~GPU Memory Budget = 0): the game's levels, nothing held back");
        return;
    }
    g_budget.active = 1;
    g_budget.expect_opp = 0;
    g_budget.opp_models = opp_models;
    g_budget.opp_cars = opp_cars > 0 ? opp_cars : 0;
    g_budget.hint_player_kib = hint_player_kib;
    g_budget.hint_opp_kib = hint_opp_kib;
    g_budget.start_free_kib = kib_of(gpu_free_bytes());
    /* What must always be there, held back from the start: the essentials, then the geometry of the player's car and
       of each opponent model (glview.h gives the measures behind the figures). */
    g_res_left[GLM_ESSENTIAL] = GLM_RESERVE_ESSENTIAL;
    g_res_left[GLM_UI] = GLM_RESERVE_UI;
    g_res_left[GLM_PLAYER_GEO] = GLM_RESERVE_PLAYER_GEO;
    g_res_left[GLM_OPP_GEO] = (uint64_t)GLM_RESERVE_OPP_GEO * (uint64_t)opp_models;
    g_res_left[GLM_OPP_LIVERY] = (uint64_t)GLM_RESERVE_OPP_LIVERY * (uint64_t)(opp_cars > 0 ? opp_cars : 0) + (opp_cars > 0 ? GLM_RESERVE_SAFETY_CAR : 0u);
    snprintf(line, sizeof(line),
             "budget: race load begins, gpu free %u KiB%s; held back: essentials %u, the session's menu pages %u, player geometry "
             "%u, opponent geometry %u (%d models), opponent liveries and safety car %u KiB (%d cars); floor %u KiB; hints: player textures %u, "
             "opponent textures %u KiB",
             g_budget.start_free_kib, !g_sim_cap_kib ? "" : g_sim_late ? " (gpumem test with gpulate: the port's count, memory back late)" : " (gpumem test: the port's count)", kib_of(g_res_left[GLM_ESSENTIAL]),
             kib_of(g_res_left[GLM_UI]),
             kib_of(g_res_left[GLM_PLAYER_GEO]), kib_of(g_res_left[GLM_OPP_GEO]), opp_models, kib_of(g_res_left[GLM_OPP_LIVERY]),
             opp_cars, GPU_FLOOR / 1024u, hint_player_kib, hint_opp_kib);
    glview_log(line);
    glview_budget_heap_line("race load begins");
}

void glview_budget_heap_line(const char *when) {
    char line[640];
    PlatHeap mi;
    char spaces[260];
    plat_heap_info(&mi);
    heap_spaces(spaces, sizeof(spaces));
    snprintf(line, sizeof(line),
             "budget: heap %s: in use %u KiB of %u (%s); held back for what must be had %u KiB; refused so far: %u pictures one "
             "level smaller, %u not loaded, %u other requests",
             when ? when : "", (unsigned)(mem_heap_used() / 1024u), (unsigned)(mi.size / 1024u), spaces, (unsigned)(mem_floor() / 1024u),
             g_heap_reduced, g_heap_failed, mem_fail_count());
    glview_log(line);
}

void glview_budget_models(int opp_models_left) {
    if (!g_budget.active || opp_models_left < 0) return;
    g_res_left[GLM_OPP_GEO] = (uint64_t)GLM_RESERVE_OPP_GEO * (uint64_t)opp_models_left;
}

void glview_budget_done(int cat) {
    if (cat >= 0 && cat < GLM_COUNT) g_res_left[cat] = 0;
}

void glview_budget_hold(int cat, size_t bytes) {
    char line[160];
    if (cat < 0 || cat >= GLM_COUNT || !g_budget.active) return;
    g_res_left[cat] = bytes;
    snprintf(line, sizeof(line), "budget: %s held back %u KiB (already in: %u KiB)", k_cat_name[cat], kib_of(bytes), kib_of(g_cat_bytes[cat]));
    glview_log(line);
}

/* What a texture category whose files are not read yet may take with k levels more than the game's, from its hint
   at the game's level: a level takes about 2/7 of the one before (measured on RallyWorld's cars: 64.9 -> 17.0 -> 5.0
   MiB for the GT ONE, 23.3 -> 11.3 MiB for five opponent models; some maps have no smaller level). */
static uint64_t est_level(uint32_t kib0, int k) {
    uint64_t v = kib0;
    while (k-- > 0) v = v * 2u / 7u;
    return v;
}

/* What is held back for the opponents' liveries (256 px, halved for each level added to their models, down to 64) and
   the safety car, with the opponents k levels below the game's, KiB. */
static uint64_t livery_kib(int k) {
    if (g_budget.opp_cars <= 0) return 0;
    return (((uint64_t)GLM_RESERVE_OPP_LIVERY * (uint64_t)g_budget.opp_cars >> (2 * (k > 2 ? 2 : k))) + GLM_RESERVE_SAFETY_CAR) / 1024u;
}

/* KiB the textures still to load may share now: what is free, less vitaGL's floor and what is held back for the
   categories that have not loaded (the essentials, the geometry of the cars to come, the opponents' liveries). */
static uint64_t budget_pool(int cat, int models_left) {
    uint64_t fr = gpu_free_bytes(), keep = GPU_FLOOR;
    int c;
    for (c = 0; c < GLM_COUNT; c++) {
        if (c == GLM_OPP_GEO && cat == GLM_OPP_TEX) {
            /* The model being loaded has its geometry in already: what is held is for the models after it. */
            uint64_t others = (uint64_t)GLM_RESERVE_OPP_GEO * (uint64_t)(models_left > 1 ? models_left - 1 : 0);
            keep += g_res_left[c] < others ? g_res_left[c] : others;
        } else if (c != cat) {
            keep += g_res_left[c];
        }
    }
    return (fr > keep ? fr - keep : 0) / 1024u;
}

unsigned glview_budget_allow(int cat, int models_left) {
    return (unsigned)budget_pool(cat, models_left);
}

/* The levels to add to a texture category (port; the rule of the GPU memory budget). kib[k] is what its files take
   with k levels more than the game's, read from the files themselves. The categories not loaded yet count for their
   hint (est_level). While everything does not fit the pool, one category goes one level down, in this order:
   opponents, player's car, track, then again; the category being planned takes the level this gives it. A level that
   frees nothing is not taken. A thirty-second of what a category is allowed is left unused: the sizes read from the
   files are a little under what the uploads take. The opponent models of a field come last, all together (spin.c bodies_finish: their
   geometry is in by then and their files are sized like the others'): they take the best level that fits the pool. */
/* On the console vitaGL gives back what a load has just let go of (the copy each texture is sent through, a model
   freed) only three or four swaps later: a plan made at once would count that memory as taken. The race load gives a
   function that draws its loading screen and swaps; a plan runs it a few times first. */
void glview_budget_settle(void (*fn)(void *ctx), void *ctx) {
    /* The pauses are the port's choice PORT_LOAD_PAUSES (port.h): without them no function is kept, and neither the
       sending of the textures nor the plans stop for the loading screen. */
    if (!port_on(PORT_LOAD_PAUSES)) fn = 0;
    g_settle_fn = fn;
    g_settle_ctx = ctx;
    g_burst = 0;
}

int glview_budget_level(int cat, const char *what, const unsigned kib[4], int models_left) {
    char line[360];
    uint64_t pool, allow;
    int k = 0, kt = 0, kp = 0, ko = 0, step;
    if (cat < 0 || cat >= GLM_COUNT) return 0;
    /* Without the budget (the port's choice PORT_GPU_MEMORY_BUDGET), the game's level. */
    if (!port_on(PORT_GPU_MEMORY_BUDGET)) return 0;
    if (g_budget.active && g_settle_fn && (!g_sim_cap_kib || g_sim_late > 0)) {
        for (step = 0; step < 5; step++) g_settle_fn(g_settle_ctx);
    }
    pool = allow = budget_pool(cat, models_left);
    if (g_budget.active && (cat == GLM_TRACK_TEX || cat == GLM_PLAYER_TEX)) {
        int track = cat == GLM_TRACK_TEX;
        uint32_t hp = track ? g_budget.hint_player_kib : 0, ho = g_budget.opp_models ? g_budget.hint_opp_kib : 0;
        /* The opponents' liveries are counted with the opponents, at their level (see livery_kib): what is held back
           for them, at the game's level so far, is not taken off the pool. */
        pool += g_res_left[GLM_OPP_LIVERY] / 1024u;
        for (step = 0; step < 9; step++) {
            uint64_t need = (track ? kib[kt] : kib[kp]) + (track ? est_level(hp, kp) : 0) + est_level(ho, ko) + livery_kib(ko);
            int which = step % 3; /* 0 opponents, 1 player, 2 track */
            if (need <= pool) break;
            if (which == 0 && ko < 3 && ho) ko++;
            else if (which == 1 && kp < 3 && (track ? hp != 0 : kib[kp + 1] < kib[kp])) kp++;
            else if (which == 2 && track && kt < 3 && kib[kt + 1] < kib[kt]) kt++;
        }
        k = track ? kt : kp;
        /* Still too much at the last step: the category takes the first level that fits what the others leave. */
        {
            uint64_t others = (track ? est_level(hp, kp) : 0) + est_level(ho, ko) + livery_kib(ko);
            allow = pool > others ? pool - others : 0;
            allow -= allow / 32u;
            while (k < 3 && kib[k] > allow) k++;
        }
        g_budget.expect_opp = ko;
        /* What stays held back for the liveries follows the level the plan now expects of the opponents. */
        if (!track) g_res_left[GLM_OPP_LIVERY] = livery_kib(ko) * 1024u;
    } else if (g_budget.active && cat == GLM_OPP_TEX) {
        /* The opponents' liveries, made when each car is first drawn, follow the level of their models (256 px, halved
           for each level down to 64): what is held back for them is part of this plan, and follows its level. */
        uint64_t liv = 0;
        pool += g_res_left[GLM_OPP_LIVERY] / 1024u;
        for (k = 0; k < 4; k++) {
            liv = livery_kib(k);
            allow = pool > liv ? pool - liv : 0;
            allow -= allow / 32u;
            if (kib[k] <= allow || k == 3) break;
        }
        g_res_left[GLM_OPP_LIVERY] = liv * 1024u;
    } else {
        allow -= allow / 32u;
        while (k < 3 && kib[k] > allow) k++;
    }
    while (k > 0 && kib[k] == kib[k - 1]) k--;
    g_plan[cat].need_kib += kib[0];
    g_plan[cat].allow_kib += (uint32_t)allow;
    g_plan[cat].plan_kib += kib[k];
    g_plan[cat].plans++;
    if (k > g_plan[cat].level) g_plan[cat].level = k;
    snprintf(line, sizeof(line),
             "budget: %s (%s): %u KiB at the game's level, %u KiB allowed of a pool of %u -> %s%d (%u KiB; one level more %u, two "
             "%u, three %u)",
             k_cat_name[cat], what ? what : "", kib[0], (unsigned)allow, (unsigned)pool, k ? "automatic level +" : "the game's level, +", k,
             kib[k], kib[1], kib[2], kib[3]);
    glview_log(line);
    return k;
}

void glview_budget_replan(int cat, int level, unsigned plan_kib) {
    if (cat < 0 || cat >= GLM_COUNT) return;
    g_plan[cat].level = level;
    g_plan[cat].plan_kib = plan_kib;
}

void glview_budget_report(const char *when) {
    char line[700];
    size_t n;
    int c;
    unsigned lost = 0;
    uint64_t fr = gpu_free_bytes();
    n = (size_t)snprintf(line, sizeof(line), "budget %s: gpu free %u KiB (%u when the load began); KiB held (objects):", when ? when : "",
                         kib_of(fr), g_budget.start_free_kib);
    for (c = 0; c < GLM_COUNT && n < sizeof(line); c++) {
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s %u (%u)%s", k_cat_name[c], kib_of(g_cat_bytes[c]), g_cat_objs[c],
                              c + 1 < GLM_COUNT ? "," : "");
    }
    glview_log(line);
    n = (size_t)snprintf(line, sizeof(line), "budget %s: levels added to the game's:", when ? when : "");
    for (c = 0; c < GLM_COUNT && n < sizeof(line); c++) {
        if (g_plan[c].level < 0) continue;
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s +%d (%u KiB wanted, %u allowed, %u planned in %d plan%s);", k_cat_name[c],
                              g_plan[c].level, g_plan[c].need_kib, g_plan[c].allow_kib, g_plan[c].plan_kib, g_plan[c].plans,
                              g_plan[c].plans > 1 ? "s" : "");
    }
    glview_log(line);
    n = (size_t)snprintf(line, sizeof(line), "budget %s: missing for want of memory:", when ? when : "");
    for (c = 0; c < GLM_COUNT && n < sizeof(line); c++) {
        if (!g_cat_reduced[c] && !g_cat_failed[c] && !g_cat_nobuf[c]) continue;
        lost++;
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s: %u textures one level smaller, %u not loaded, %u buffers not stored (%u KiB);",
                              k_cat_name[c], g_cat_reduced[c], g_cat_failed[c], g_cat_nobuf[c], kib_of(g_cat_nobuf_bytes[c]));
    }
    for (c = 0; c < GLM_COUNT && n < sizeof(line); c++) {
        if (!g_cat_heap_reduced[c] && !g_cat_heap_failed[c]) continue;
        lost++;
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s, newlib heap: %u textures one level smaller, %u not loaded;", k_cat_name[c],
                              g_cat_heap_reduced[c], g_cat_heap_failed[c]);
    }
    if (!lost && n < sizeof(line)) snprintf(line + n, sizeof(line) - n, " nothing");
    glview_log(line);
}

void glview_budget_end(void) {
    memset(g_res_left, 0, sizeof(g_res_left));
    glview_budget_report("after the load");
    glview_budget_heap_line("after the load");
    if (g_breaths) {
        char line[160];
        snprintf(line, sizeof(line), "budget: %u pauses of %d frames while the textures were sent (one every %u KiB)", g_breaths, BREATHE_FRAMES,
                 BREATHE_BYTES / 1024u);
        glview_log(line);
        g_breaths = 0;
    }
    g_budget.active = 0;
}

unsigned glview_budget_need_kib(int cat) {
    return cat >= 0 && cat < GLM_COUNT ? g_plan[cat].need_kib : 0;
}

int glview_budget_active(void) {
    return g_budget.active;
}

unsigned glview_mem_category_kib(int cat) {
    return cat >= 0 && cat < GLM_COUNT ? kib_of(g_cat_bytes[cat]) : 0;
}
void glview_count_draw(int tris, int ffp) {
    int k = !g_in_scene ? GLS_2D : g_target_tex ? GLS_TARGET : GLS_MAIN;
    g_st_draws[k]++;
    g_st_tris[k] += (unsigned long)(tris > 0 ? tris : 0);
    if (ffp) g_st_ffp++;
    g_frame_draws++;
    g_take_draws++;
}

unsigned long glview_draws_take(void) {
    unsigned long n = g_take_draws;
    g_take_draws = 0;
    return n;
}

void glview_count(int which, int n) {
    if (which < 0 || which >= GLC_COUNT) return;
    g_st_count[which] += (unsigned long)n;
    if (g_in_scene && g_target_tex) g_st_target[which] += (unsigned long)n;
}

void glview_time(int which, uint64_t us) {
    if (which >= 0 && which < GLT_COUNT) g_st_us[which] += us;
}

uint64_t glview_now(void) {
    return thread_now_us();
}

void glview_stats_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    char tail[160];
    gfx_stats_lines(glview_log);
    gfx_stats_tail(tail, sizeof(tail));
#define PF(x) ((float)(x) * f)
#define PMS(x) ((float)(x) / 1000.0f * f)
#define PM(k) PF(g_st_count[k] - g_st_target[k])
#define PT(k) PF(g_st_target[k])
    snprintf(out, cap,
             "prof gpu: main %.0f draws %.0f tris, mirror %.0f draws %.0f tris, 2d %.0f draws %.0f quads (%.2f ms), "
             "ffp %.0f; programs %.0f, textures %.0f, materials %.0f (kept %.0f), mv %.0f; track %.2f ms (main %.0f lots in "
             "%.0f draws, mirror %.0f lots in %.0f draws; track tris main %.0f + %.0f left out by pieces, mirror %.0f + %.0f); "
             "car parts main %.0f (%.0f culled), mirror %.0f (%.0f culled); "
             "faces %.1f (%.2f ms; inks found in %.2f ms, %.1f pictures read; composed in %.2f ms, %.0f px drawn, %.0f px copied; written %.1f KiB in %.2f ms) per frame; "
             "%s; "
             "textures made smaller %u, not loaded %u",
             PF(g_st_draws[GLS_MAIN]), PF(g_st_tris[GLS_MAIN]), PF(g_st_draws[GLS_TARGET]), PF(g_st_tris[GLS_TARGET]),
             PF(g_st_draws[GLS_2D]), PF(g_st_quads), PMS(g_st_us[GLT_FLUSH]), PF(g_st_ffp), PF(g_st_count[GLC_PROG]),
             PF(g_st_count[GLC_TEX]), PF(g_st_count[GLC_MAT]), PF(g_st_count[GLC_MAT_KEPT]), PF(g_st_count[GLC_MV]),
             PMS(g_st_us[GLT_TRACK]), PM(GLC_LOTS), PM(GLC_LOT_DRAWS), PT(GLC_LOTS), PT(GLC_LOT_DRAWS), PM(GLC_TRACK_TRIS),
             PM(GLC_PIECE_TRIS), PT(GLC_TRACK_TRIS), PT(GLC_PIECE_TRIS), PM(GLC_PARTS),
             PM(GLC_CULLED), PT(GLC_PARTS), PT(GLC_CULLED), PF(g_st_count[GLC_FACES]), PMS(g_st_us[GLT_FACES]), PMS(g_st_us[GLT_FACE_INK]), PF(g_st_count[GLC_FACE_SCANS]),
             PMS(g_st_us[GLT_FACE_COMPOSE]), PF(g_st_count[GLC_FACE_DRAWN]), PF(g_st_count[GLC_FACE_COPIED]),
             PF(g_st_count[GLC_FACE_BYTES]) / 1024.0f, PMS(g_st_us[GLT_FACE_WRITE]), tail, g_tex_reduced,
             g_tex_failed);
#undef PM
#undef PT
#undef PF
#undef PMS
    memset(g_st_draws, 0, sizeof(g_st_draws));
    memset(g_st_tris, 0, sizeof(g_st_tris));
    memset(g_st_count, 0, sizeof(g_st_count));
    memset(g_st_target, 0, sizeof(g_st_target));
    memset(g_st_us, 0, sizeof(g_st_us));
    g_st_ffp = g_st_quads = 0;
}
unsigned glview_frame_draws_take(void) {
    unsigned n = g_frame_draws;
    g_frame_draws = 0;
    return n;
}

/* The memory line of log.txt: what vitaGL's heaps have left (VRAM, RAM, physically contiguous, common dialog), and the
   newlib heap (plat_heap_size): in use now and its high-water mark (plat_start turns trimming off, so
   the heap's top never comes down). */
static size_t g_heap_peak;
/* The game's render targets (glview_target_create / glview_target_free): made, freed, alive and their texels (colour,
   and depth when asked). */
static unsigned g_tg_made, g_tg_freed, g_tg_live, g_tg_most;
static size_t g_tg_bytes;
void glview_mem_line(char *out, size_t cap, const char *what) {
    PlatHeap mi;
    char heaps[256], chains[100], probes[320];
    plat_heap_info(&mi);
    if (mi.top > g_heap_peak) g_heap_peak = mi.top;
    gfx_mem_heaps(heaps, sizeof(heaps));
    gfx_mem_chains(chains, sizeof(chains));
    snprintf(out, cap,
             "mem %s: %s; heap in use %u KiB, peak %u "
             "KiB of %u KiB (free below the peak: %u KiB in %u pieces, %u KiB of them at the top); textures made smaller %u, not "
             "loaded %u; %s",
             what, heaps, (unsigned)(mem_heap_used() / 1024u), (unsigned)(g_heap_peak / 1024u),
             (unsigned)(mi.size / 1024u), (unsigned)(mi.free_bytes / 1024u), (unsigned)mi.free_pieces, (unsigned)(mi.keepcost / 1024u),
             g_tex_reduced, g_tex_failed, chains);
    {
        size_t n = strlen(out);
        gfx_mem_probes(probes, sizeof(probes));
        snprintf(out + n, cap > n ? cap - n : 0,
                 "; %s; no room for %u textures, %u buffers (%lu KiB)%s; "
                 "the port counts %u KiB in the GPU heaps",
                 probes, g_room_tex, g_room_buf,
                 g_room_buf_kib, gfx_mem_extra() ? "; vitaGL may use the newlib heap (extramem)" : "", kib_of(g_acct_total));
        if (g_sim_cap_kib) {
            n = strlen(out);
            snprintf(out + n, cap > n ? cap - n : 0, " of %u (gpumem test)", g_sim_cap_kib);
        }
        n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0,
                 ": menu %u, essentials %u, track %u + %u, player %u + %u, opponents %u + %u, liveries %u, showroom %u (geometry + textures), "
                 "effects %u",
                 kib_of(g_cat_bytes[GLM_UI]), kib_of(g_cat_bytes[GLM_ESSENTIAL]), kib_of(g_cat_bytes[GLM_TRACK_GEO]),
                 kib_of(g_cat_bytes[GLM_TRACK_TEX]), kib_of(g_cat_bytes[GLM_PLAYER_GEO]), kib_of(g_cat_bytes[GLM_PLAYER_TEX]),
                 kib_of(g_cat_bytes[GLM_OPP_GEO]), kib_of(g_cat_bytes[GLM_OPP_TEX]), kib_of(g_cat_bytes[GLM_OPP_LIVERY]),
                 kib_of(g_cat_bytes[GLM_SHOWROOM]), kib_of(g_cat_bytes[GLM_EFFECTS]));
        /* The heap's two spaces (main.c): "peak" and "free below the peak" above are newlib's own figures, which count
           the large-block space as one block in use. */
        n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0, "; heap: ");
        n = strlen(out);
        heap_spaces(out + n, cap > n ? cap - n : 0);
        /* The game's render targets (glview_target_create): alive now, the most there were, made and freed so far. */
        n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0, "; render targets %u (most %u; made %u, freed %u), %u KiB of texels", g_tg_live, g_tg_most,
                 g_tg_made, g_tg_freed, kib_of(g_tg_bytes));
    }
}

void glview_heap_watch(const char *where) {
    static size_t seen;
    PlatHeap mi;
    plat_heap_info(&mi);
    if ((size_t)mi.top >= seen + (1u << 20)) {
        char line[200];
        snprintf(line, sizeof(line), "heap: top %u KiB (+%u) %s, in use %u KiB, %u KiB free at the top", (unsigned)(mi.top / 1024),
                 (unsigned)((mi.top - seen) / 1024), where ? where : "", (unsigned)(mem_heap_used() / 1024u), (unsigned)(mi.keepcost / 1024));
        if (seen) glview_log(line);
        seen = (size_t)mi.top;
    }
}

void glview_mem_log(const char *what) {
    char line[1400];
    glview_mem_line(line, sizeof(line), what);
    glview_log(line);
    if (gfx_mem_index_line(line, sizeof(line))) glview_log(line);
}
/* 2D quads are queued while they share a texture: x y u v and an RGBA8 colour per vertex (20 bytes, the colour as
   bytes as the callers give it), two triangles per quad. */
#define QUAD_CAP 512
typedef Gfx2DVert QuadVert;
static QuadVert g_quad[QUAD_CAP * 6];
static int g_quad_count;
static unsigned g_quad_tex;

static void quad_flush(void) {
    uint64_t t0;
    if (!g_quad_count) {
        return;
    }
    t0 = thread_now_us();
    gfx_draw_2d(g_quad_tex ? g_quad_tex : g_white, g_quad, g_quad_count * 6);
    glview_count_draw(g_quad_count * 2, 1);
    g_st_quads += (unsigned long)g_quad_count;
    g_quad_count = 0;
    g_st_us[GLT_FLUSH] += thread_now_us() - t0;
}

void glview_flush(void) {
    quad_flush();
}

/* ---- 2D drawing kept for later (port tool, "Simulation on several cores" in PORTING.md) ----
   The HUD reads the race while it draws, and must be drawn over the 3D view. Between glview_record_2d(1) and (0) the 2D
   calls (quads, rectangles, text, clip) are only noted, in order; glview_replay_2d then draws them, the same quads in
   the same order with the same textures and clips: the picture is the one direct drawing gives. A texture freed while
   recording (the HUD replacing one of its pictures) is freed after the replay. */
typedef struct Rec2D {
    int kind; /* 0 a quad, 1 clip, 2 unclip */
    unsigned tex;
    QuadVert v[6];
    int clip[4];
} Rec2D;
static Rec2D *g_rec;
static int g_rec_on, g_rec_n, g_rec_cap;
static unsigned *g_rec_free;
static int g_rec_free_n, g_rec_free_cap;

static Rec2D *rec_add(int kind) {
    Rec2D *r;
    if (g_rec_n >= g_rec_cap) {
        int cap = g_rec_cap ? g_rec_cap * 2 : 512;
        Rec2D *p = realloc(g_rec, (size_t)cap * sizeof(Rec2D));
        if (!p) return 0;
        g_rec = p;
        g_rec_cap = cap;
    }
    r = &g_rec[g_rec_n++];
    r->kind = kind;
    return r;
}

/* The six vertices of the next quad of this texture in the queue, or in the record. */
static QuadVert *quad_room(unsigned tex) {
    QuadVert *v;
    if (g_rec_on) {
        Rec2D *r = rec_add(0);
        static QuadVert lost[6];
        if (!r) return lost;
        r->tex = tex;
        return r->v;
    }
    if (g_quad_count && (tex != g_quad_tex || g_quad_count >= QUAD_CAP)) {
        quad_flush();
    }
    g_quad_tex = tex;
    v = g_quad + (size_t)g_quad_count * 6;
    g_quad_count++;
    return v;
}

void glview_record_2d(int on) {
    if (on) {
        quad_flush();
        g_rec_n = 0;
    }
    g_rec_on = on;
}

static void clip_set(int on, const int r[4]) {
    quad_flush();
    if (on) gfx_scissor(1, r[0], r[1], r[2], r[3]);
    else gfx_scissor(0, 0, 0, 0, 0);
}

void glview_replay_2d(void) {
    int i;
    g_rec_on = 0;
    for (i = 0; i < g_rec_n; i++) {
        const Rec2D *r = &g_rec[i];
        if (r->kind == 0) memcpy(quad_room(r->tex), r->v, sizeof(r->v));
        else clip_set(r->kind == 1, r->clip);
    }
    g_rec_n = 0;
    if (g_rec_free_n) {
        quad_flush();
        for (i = 0; i < g_rec_free_n; i++) glview_free_tex(g_rec_free[i]);
        g_rec_free_n = 0;
    }
}

/* An untextured quad samples the white texture: a texture change only when a real texture follows or precedes it. */
static void quad_push(unsigned tex, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, unsigned c) {
    QuadVert *v;
    if (!tex) {
        tex = g_white;
        u0 = v0 = u1 = v1 = 0.5f;
    }
    v = quad_room(tex);
    v[0].x = x0, v[0].y = y0, v[0].u = u0, v[0].v = v0, v[0].c = c;
    v[1].x = x1, v[1].y = y0, v[1].u = u1, v[1].v = v0, v[1].c = c;
    v[2].x = x1, v[2].y = y1, v[2].u = u1, v[2].v = v1, v[2].c = c;
    v[3] = v[0];
    v[4] = v[2];
    v[5].x = x0, v[5].y = y1, v[5].u = u0, v[5].v = v1, v[5].c = c;
}
static const uint8_t *glyph_rows(char ch) {
    static const uint8_t blank[7] = {0, 0, 0, 0, 0, 0, 0};
    switch (ch) {
    case ' ': return blank;
    case 'A': { static const uint8_t r[] = {14, 17, 17, 31, 17, 17, 17}; return r; }
    case 'B': { static const uint8_t r[] = {30, 17, 17, 30, 17, 17, 30}; return r; }
    case 'C': { static const uint8_t r[] = {14, 17, 16, 16, 16, 17, 14}; return r; }
    case 'D': { static const uint8_t r[] = {30, 17, 17, 17, 17, 17, 30}; return r; }
    case 'E': { static const uint8_t r[] = {31, 16, 16, 30, 16, 16, 31}; return r; }
    case 'F': { static const uint8_t r[] = {31, 16, 16, 30, 16, 16, 16}; return r; }
    case 'G': { static const uint8_t r[] = {14, 17, 16, 23, 17, 17, 14}; return r; }
    case 'H': { static const uint8_t r[] = {17, 17, 17, 31, 17, 17, 17}; return r; }
    case 'I': { static const uint8_t r[] = {14, 4, 4, 4, 4, 4, 14}; return r; }
    case 'J': { static const uint8_t r[] = {7, 2, 2, 2, 2, 18, 12}; return r; }
    case 'K': { static const uint8_t r[] = {17, 18, 20, 24, 20, 18, 17}; return r; }
    case 'L': { static const uint8_t r[] = {16, 16, 16, 16, 16, 16, 31}; return r; }
    case 'M': { static const uint8_t r[] = {17, 27, 21, 21, 17, 17, 17}; return r; }
    case 'N': { static const uint8_t r[] = {17, 25, 21, 19, 17, 17, 17}; return r; }
    case 'O': { static const uint8_t r[] = {14, 17, 17, 17, 17, 17, 14}; return r; }
    case 'P': { static const uint8_t r[] = {30, 17, 17, 30, 16, 16, 16}; return r; }
    case 'Q': { static const uint8_t r[] = {14, 17, 17, 17, 21, 18, 13}; return r; }
    case 'R': { static const uint8_t r[] = {30, 17, 17, 30, 20, 18, 17}; return r; }
    case 'S': { static const uint8_t r[] = {14, 17, 16, 14, 1, 17, 14}; return r; }
    case 'T': { static const uint8_t r[] = {31, 4, 4, 4, 4, 4, 4}; return r; }
    case 'U': { static const uint8_t r[] = {17, 17, 17, 17, 17, 17, 14}; return r; }
    case 'V': { static const uint8_t r[] = {17, 17, 17, 17, 17, 10, 4}; return r; }
    case 'W': { static const uint8_t r[] = {17, 17, 17, 21, 21, 21, 10}; return r; }
    case 'X': { static const uint8_t r[] = {17, 17, 10, 4, 10, 17, 17}; return r; }
    case 'Y': { static const uint8_t r[] = {17, 17, 10, 4, 4, 4, 4}; return r; }
    case 'Z': { static const uint8_t r[] = {31, 1, 2, 4, 8, 16, 31}; return r; }
    case '0': { static const uint8_t r[] = {14, 17, 19, 21, 25, 17, 14}; return r; }
    case '1': { static const uint8_t r[] = {4, 12, 4, 4, 4, 4, 14}; return r; }
    case '2': { static const uint8_t r[] = {14, 17, 1, 6, 8, 16, 31}; return r; }
    case '3': { static const uint8_t r[] = {30, 1, 1, 14, 1, 1, 30}; return r; }
    case '4': { static const uint8_t r[] = {2, 6, 10, 18, 31, 2, 2}; return r; }
    case '5': { static const uint8_t r[] = {31, 16, 30, 1, 1, 17, 14}; return r; }
    case '6': { static const uint8_t r[] = {6, 8, 16, 30, 17, 17, 14}; return r; }
    case '7': { static const uint8_t r[] = {31, 1, 2, 4, 8, 8, 8}; return r; }
    case '8': { static const uint8_t r[] = {14, 17, 17, 14, 17, 17, 14}; return r; }
    case '9': { static const uint8_t r[] = {14, 17, 17, 15, 1, 2, 12}; return r; }
    case ':': { static const uint8_t r[] = {0, 4, 4, 0, 4, 4, 0}; return r; }
    case '.': { static const uint8_t r[] = {0, 0, 0, 0, 0, 12, 12}; return r; }
    case '-': { static const uint8_t r[] = {0, 0, 0, 31, 0, 0, 0}; return r; }
    case '/': { static const uint8_t r[] = {1, 2, 4, 4, 4, 8, 16}; return r; }
    case ',': { static const uint8_t r[] = {0, 0, 0, 0, 4, 4, 8}; return r; }
    case '#': { static const uint8_t r[] = {10, 31, 10, 31, 10, 0, 0}; return r; }
    default: return blank;
    }
}
static void font_init(void) {
    uint8_t *rgba = xmalloc(128 * 64 * 4);
    int ch;
    GlTex tex;
    memset(rgba, 0, 128 * 64 * 4);
    for (ch = 32; ch < 127; ch++) {
        const uint8_t *rows = glyph_rows((char)ch);
        int glyph = ch - 32;
        int gx = (glyph % 16) * 8;
        int gy = (glyph / 16) * 8;
        int ry;
        for (ry = 0; ry < 7; ry++) {
            int rx;
            for (rx = 0; rx < 5; rx++) {
                if (rows[ry] & (1 << (4 - rx))) {
                    int i = ((gy + ry) * 128 + (gx + rx + 1)) * 4;
                    rgba[i] = rgba[i + 1] = rgba[i + 2] = rgba[i + 3] = 255;
                }
            }
        }
    }
    tex = glview_upload_rgba(rgba, 128, 64, 0);
    free(rgba);
    g_font = tex.tex;
    {
        uint8_t white[8 * 8 * 4];
        memset(white, 255, sizeof(white));
        g_white = glview_upload_rgba(white, 8, 8, 0).tex;
    }
}
/* Vita3K compatibility switches. They are read from ux0:data/rfvita/vita3k.txt, a file that exists only in
   the emulator's copy of the data. Without that file every switch is off and rendering is unchanged. */
static unsigned g_compat_off;

static char g_compat_text[256];

static void compat_load(void) {
    char *text = g_compat_text;
    const char *words = plat_emulator_words();
    if (!words) return;
    g_compat_off |= GLVIEW_COMPAT_EMULATOR;
    str_copy(text, sizeof(g_compat_text), words);
    if (strstr(text, "nolight")) g_compat_off |= GLVIEW_COMPAT_LIGHTING;
    if (strstr(text, "nofog")) g_compat_off |= GLVIEW_COMPAT_FOG;
    if (strstr(text, "nocolormat")) g_compat_off |= GLVIEW_COMPAT_COLOR_MATERIAL;
    if (strstr(text, "nonormalize")) g_compat_off |= GLVIEW_COMPAT_NORMALIZE;
    if (strstr(text, "noshaders")) g_compat_off |= GLVIEW_COMPAT_SHADERS;
    if (strstr(text, "tex4")) g_compat_off |= GLVIEW_COMPAT_TEX4;
    if (strstr(text, "rgbdbg")) g_compat_off |= GLVIEW_COMPAT_RGBDBG;
    if (strstr(text, "cpufaces")) g_compat_off |= GLVIEW_COMPAT_CPUFACES;
    if (strstr(text, "nomips")) g_compat_off |= GLVIEW_COMPAT_NOMIPS;
    if (strstr(text, "gpufaces")) g_compat_off |= GLVIEW_COMPAT_GPUFACES;
    if (strstr(text, "fbotest")) g_compat_off |= GLVIEW_COMPAT_FBOTEST;
    if (strstr(text, "notwin")) g_compat_off |= GLVIEW_COMPAT_NOTWIN; /* spin.c: no opponent model of the player's GEN (measures) */
    if (strstr(text, "facemips")) g_compat_off |= GLVIEW_COMPAT_FACEMIPS;
    if (strstr(text, "nomerge")) g_compat_off |= GLVIEW_TEST_NOMERGE;
    if (strstr(text, "nocars")) g_compat_off |= GLVIEW_TEST_NOCARS;
    if (strstr(text, "nomirror")) g_compat_off |= GLVIEW_TEST_NOMIRROR;
    if (strstr(text, "gpusync")) g_compat_off |= GLVIEW_TEST_GPUSYNC;
    if (strstr(text, "norun")) g_compat_off |= GLVIEW_TEST_NORUN;
    if (strstr(text, "nocpt")) g_compat_off |= GLVIEW_TEST_NOCPT;
}

unsigned glview_compat_flags(void) {
    return g_compat_off;
}

int glview_emulator(void) {
    return (g_compat_off & GLVIEW_COMPAT_EMULATOR) != 0;
}

int glview_compat_word(const char *word) {
    return word && word[0] && strstr(g_compat_text, word) != 0;
}

void glview_compat_add(const char *word) {
    size_t n = strlen(g_compat_text);
    if (word && word[0] && !glview_compat_word(word) && n + strlen(word) + 2 < sizeof(g_compat_text)) {
        snprintf(g_compat_text + n, sizeof(g_compat_text) - n, " %s", word);
    }
}

int glview_compat_value(const char *key, int def) {
    const char *t = key && key[0] ? strstr(g_compat_text, key) : 0;
    size_t n = t ? strlen(key) : 0;
    return t && t[n] == '=' ? atoi(t + n + 1) : def;
}
int glview_target_mode(void) {
    /* vita3k.txt only (never on the console): "cpufaces" / "gpufaces" force a path for comparisons. Vita3K keeps
       what the GPU draws on the host: reading it back from memory gives zeros there, so its check says "CPU". */
    int mode;
    if (g_compat_off & GLVIEW_COMPAT_CPUFACES) return 0;
    /* The port's choice PORT_COCKPIT_FACES_CPU off (port.h): the game's way, render targets drawn by the GPU. */
    if ((g_compat_off & GLVIEW_COMPAT_GPUFACES) || !port_on(PORT_COCKPIT_FACES_CPU)) return 2;
    mode = gfx_target_check();
    return mode < 0 ? 0 : mode;
}

int glview_init(void) {
    int w = 960, h = 544;
    compat_load();
    /* "gpumem=N" (vita3k.txt, tests): the GPU heaps count as N KiB in all (see g_sim_cap_kib). */
    {
        int cap = glview_compat_value("gpumem", 0);
        if (cap > 0 && glview_emulator()) g_sim_cap_kib = (uint32_t)cap;
        cap = glview_compat_value("gpulate", 0);
        if (cap > 0 && g_sim_cap_kib) g_sim_late = cap < SIM_LATE_MAX ? cap : SIM_LATE_MAX;
        g_sim_stage = glview_compat_value("gpustage", 37);
    }
    /* The clocks are set by plat_start (444 MHz CPU / 222 MHz GPU); the display and the GPU by the backend. */
    if (!gfx_init()) return 0;
    gfx_screen_size(&w, &h);
    SCREEN_W = (float)w;
    SCREEN_H = (float)h;
    g_target_w = w;
    g_target_h = h;
    glview_ortho();
    font_init();
    /* The check of 2D render targets runs only on request (vita3k.txt, never on the console): on the console its
       answer ("GPU") did not match what the screen showed (empty cockpit faces), and the faces are drawn on the CPU,
       the path that shows right there. */
    gfx_target_selftest((g_compat_off & (GLVIEW_COMPAT_GPUFACES | GLVIEW_COMPAT_FBOTEST)) != 0);
    return 1;
}

void glview_shutdown(void) {
    gfx_shutdown();
}

void glview_begin(void) {
    quad_flush();
    gfx_frame_begin();
    {
        /* The frame's screen (a window may change size between frames on a PC; display.h lays the 2D out on it). */
        int w = (int)SCREEN_W, h = (int)SCREEN_H;
        gfx_screen_size(&w, &h);
        SCREEN_W = (float)w;
        SCREEN_H = (float)h;
        if (!g_target_tex) {
            g_target_w = w;
            g_target_h = h;
        }
    }
    glview_ortho();
}

static int g_common_dialog;

void glview_common_dialog(int on) {
    g_common_dialog = on;
}

/* Port tool (the test word "shots=", main.c): the screen of this frame, read back before it is shown and written as a
   32-bit TGA (rows from the bottom, as read). */
static char g_shot_path[PATH_CAP];

void glview_shot(const char *path) {
    str_copy(g_shot_path, sizeof(g_shot_path), path ? path : "");
}

static void (*g_take_fn)(uint8_t *rgba, int w, int h, void *ctx);
static void *g_take_ctx;

void glview_shot_take(void (*fn)(uint8_t *rgba, int w, int h, void *ctx), void *ctx) {
    g_take_fn = fn;
    g_take_ctx = ctx;
}

/* The Screenshot command's picture (shot.c): read before the swap, handed over. */
static void shot_take(void) {
    int w = (int)SCREEN_W, h = (int)SCREEN_H;
    void (*fn)(uint8_t *, int, int, void *) = g_take_fn;
    uint8_t *px;
    if (!fn) return;
    g_take_fn = 0;
    px = w > 0 && h > 0 ? malloc((size_t)w * (size_t)h * 4) : 0;
    if (px) {
        gfx_finish();
        if (!gfx_read_pixels(0, 0, w, h, px)) {
            free(px);
            px = 0;
        }
    }
    fn(px, w, h, g_take_ctx);
}

static void shot_write(void) {
    int w = (int)SCREEN_W, h = (int)SCREEN_H, i;
    uint8_t *px, hdr[18];
    FILE *f;
    if (!g_shot_path[0] || w <= 0 || h <= 0) return;
    px = malloc((size_t)w * (size_t)h * 4);
    if (px) {
        gfx_finish();
        if (gfx_read_pixels(0, 0, w, h, px) && (f = fopen(g_shot_path, "wb")) != 0) {
            memset(hdr, 0, sizeof(hdr));
            hdr[2] = 2;
            hdr[12] = (uint8_t)(w & 255);
            hdr[13] = (uint8_t)(w >> 8);
            hdr[14] = (uint8_t)(h & 255);
            hdr[15] = (uint8_t)(h >> 8);
            hdr[16] = 32;
            hdr[17] = 8;
            fwrite(hdr, 1, sizeof(hdr), f);
            for (i = 0; i < w * h; i++) {
                uint8_t t = px[i * 4];
                px[i * 4] = px[i * 4 + 2];
                px[i * 4 + 2] = t;
                px[i * 4 + 3] = 255;
            }
            fwrite(px, 4, (size_t)w * (size_t)h, f);
            fclose(f);
        }
        free(px);
    }
    g_shot_path[0] = 0;
}

void glview_swap(void) {
    quad_flush();
    shot_write();
    shot_take();
    gfx_frame_end(g_common_dialog);
    sim_late_swap();
}

void glview_ortho(void) {
    quad_flush();
    g_in_scene = 0;
    if (g_target_tex) {
        /* Row 0 of the texture at y = 0 (the start-up check turns it over when the console stores targets the other
           way up). */
        if (gfx_target_flip()) gfx_view_2d(g_target_w, g_target_h, 0, (float)g_target_w, (float)g_target_h, 0);
        else gfx_view_2d(g_target_w, g_target_h, 0, (float)g_target_w, 0, (float)g_target_h);
    } else {
        gfx_view_2d(g_target_w, g_target_h, 0, SCREEN_W, SCREEN_H, 0);
    }
}

static size_t target_bytes(const GlTarget *t) {
    return (size_t)t->w * (size_t)t->h * (t->depth ? 8u : 4u);
}

int glview_target_create(GlTarget *t, int w, int h, int with_depth) {
    if (!gfx_target_create(t, w, h, with_depth)) return 0;
    g_tg_made++;
    g_tg_live++;
    if (g_tg_live > g_tg_most) g_tg_most = g_tg_live;
    g_tg_bytes += target_bytes(t);
    return 1;
}

void glview_target_free(GlTarget *t) {
    if (t && t->tex) {
        g_tg_freed++;
        if (g_tg_live) g_tg_live--;
        g_tg_bytes -= target_bytes(t) <= g_tg_bytes ? target_bytes(t) : g_tg_bytes;
    }
    if (t) gfx_target_free(t);
}

/* The menu themes' captures at any size (theme.c): while set, "the screen" a drawing binds back is that target. */
static const GlTarget *g_base_target;

void glview_base_target(const GlTarget *t) {
    g_base_target = t;
}

void glview_target_bind(const GlTarget *t, int mirror_x) {
    if (!t && g_base_target) t = g_base_target;
    quad_flush();
    g_target_tex = t != 0;
    g_target_mirror = t && mirror_x;
    g_target_w = t ? t->w : (int)SCREEN_W;
    g_target_h = t ? t->h : (int)SCREEN_H;
    gfx_target_bind(t);
}

void glview_free_tex(unsigned tex) {
    if (tex && g_rec_on) {
        /* A recorded quad may still draw it: freed after the replay. */
        if (g_rec_free_n >= g_rec_free_cap) {
            int cap = g_rec_free_cap ? g_rec_free_cap * 2 : 16;
            unsigned *p = realloc(g_rec_free, (size_t)cap * sizeof(unsigned));
            if (p) {
                g_rec_free = p;
                g_rec_free_cap = cap;
            }
        }
        if (g_rec_free_n < g_rec_free_cap) {
            g_rec_free[g_rec_free_n++] = tex;
            return;
        }
    }
    if (tex) {
        if (g_quad_count && g_quad_tex == tex) {
            quad_flush();
        }
        acct_del(1, tex);
        gfx_tex_free(tex);
    }
}

void glview_draw_tex(unsigned tex, float x, float y, float w, float h) {
    if (!tex || w == 0 || h == 0) {
        return;
    }
    quad_push(tex, x, y, x + w, y + h, 0, 0, 1, 1, 0xFFFFFFFFu);
}

void glview_draw_sub(unsigned tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1, unsigned color) {
    if (!tex || w == 0 || h == 0) {
        return;
    }
    quad_push(tex, x, y, x + w, y + h, u0, v0, u1, v1, color);
}

/* g7: an untextured quad with free corners, one colour (the virtual mirrors' frame, spec_retros_cockpit 2.2). */
void glview_draw_quad_flat(const float xy[8], unsigned color) {
    static const int corner[6] = {0, 1, 2, 0, 2, 3};
    QuadVert *v = quad_room(0);
    int i;
    for (i = 0; i < 6; i++, v++) {
        int k = corner[i];
        v->x = xy[k * 2];
        v->y = xy[k * 2 + 1];
        v->u = v->v = 0.0f;
        v->c = color;
    }
}

/* A textured quad with free corners (a turned needle): corners in order, their UVs, one colour. */
void glview_draw_quad(unsigned tex, const float xy[8], const float uv[8], unsigned color) {
    static const int corner[6] = {0, 1, 2, 0, 2, 3};
    QuadVert *v;
    int i;
    if (!tex) return;
    v = quad_room(tex);
    for (i = 0; i < 6; i++, v++) {
        int k = corner[i];
        v->x = xy[k * 2];
        v->y = xy[k * 2 + 1];
        v->u = uv[k * 2];
        v->v = uv[k * 2 + 1];
        v->c = color;
    }
}

void glview_clip(float x, float y, float w, float h) {
    int ix = (int)x;
    int iy = (int)y;
    int iw = (int)(w + 0.5f);
    int ih = (int)(h + 0.5f);
    if (iw < 0) iw = 0;
    if (ih < 0) ih = 0;
    {
        /* Scissors count from the bottom: the screen's, or a target's in its own rows (a menu theme's picture drawn at
           another size, glview_base_target: row 0 at y = 0, or turned over with gfx_target_flip as glview_ortho draws). */
        int r[4] = {ix, (int)SCREEN_H - (iy + ih), iw, ih};
        if (g_target_tex) r[1] = gfx_target_flip() ? g_target_h - (iy + ih) : iy;
        if (g_rec_on) {
            Rec2D *c = rec_add(1);
            if (c) memcpy(c->clip, r, sizeof(r));
            return;
        }
        clip_set(1, r);
    }
}

void glview_unclip(void) {
    if (g_rec_on) {
        rec_add(2);
        return;
    }
    clip_set(0, 0);
}

void glview_rect(float x, float y, float w, float h, unsigned color) {
    quad_push(0, x, y, x + w, y + h, 0, 0, 0, 0, color);
}

void glview_text(float x, float y, unsigned color, const char *text) {
    unsigned c = color;
    float cx = x;
    const char *p;
    if (!text || !g_font) {
        return;
    }
    for (p = text; *p; p++) {
        int ch = toupper((unsigned char)*p);
        int glyph;
        float u0, v0;
        if (ch < 32 || ch > 126) {
            cx += 8.0f;
            continue;
        }
        glyph = ch - 32;
        u0 = (float)((glyph % 16) * 8) / 128.0f;
        v0 = (float)((glyph / 16) * 8) / 64.0f;
        quad_push(g_font, cx, y, cx + 8.0f, y + 10.0f, u0, v0, u0 + 6.0f / 128.0f, v0 + 8.0f / 64.0f, c);
        cx += 8.0f;
    }
}
/* Planes of the open scene's frustum (left, right, bottom, top, near, far). */
static float g_frus[6];

/* The projection of the open scene with this far plane, for the programs (the backend's basic program takes the same
   frustum). */
static void set_frustum(float f) {
    float l = g_frus[0], r = g_frus[1], b = g_frus[2], t = g_frus[3], n = g_frus[4];
    g_frus[5] = f;
    memset(g_proj, 0, sizeof(g_proj));
    g_proj[0] = 2.0f * n / (r - l);
    g_proj[5] = 2.0f * n / (t - b);
    g_proj[8] = (r + l) / (r - l);
    g_proj[9] = (t + b) / (t - b);
    g_proj[10] = -(f + n) / (f - n);
    g_proj[11] = -1.0f;
    g_proj[14] = -2.0f * f * n / (f - n);
}

void glview_begin_scene(float x, float y, float w, float h, const GlviewScene *scene) {
    int vx = (int)x;
    int vy = (int)y;
    int vw = (int)w;
    int vh = (int)h;
    float half_h;
    GfxView3D v;
    quad_flush();
    g_in_scene = 1;
    if (vw < 8) {
        vw = 8;
    }
    if (vh < 8) {
        vh = 8;
    }
    if (vx < 0) {
        vw += vx;
        vx = 0;
    }
    if (vy < 0) {
        vh += vy;
        vy = 0;
    }
    v.x = vx;
    v.y = g_target_tex ? vy : g_target_h - (vy + vh);
    v.w = vw;
    v.h = vh;
    memcpy(v.ambient, scene->ambient, sizeof(v.ambient));
    memcpy(v.light_color, scene->light_color, sizeof(v.light_color));
    /* The vertical FOV is kept and the horizontal one follows the viewport aspect. */
    half_h = scene->near_plane * tanf(scene->fov_y * 0.5f * 3.14159265f / 180.0f);
    {
        float half_w = scene->fov_x > 0 ? scene->near_plane * tanf(scene->fov_x * 0.5f * 3.14159265f / 180.0f)
                                        : half_h * (float)vw / (float)vh;
        float sx = g_target_mirror ? -1.0f : 1.0f, sy = g_target_tex ? -1.0f : 1.0f;
        float l = -half_w * sx, r = half_w * sx, b = -half_h * sy, t = half_h * sy, n = scene->near_plane, f = scene->far_plane;
        g_frus[0] = l;
        g_frus[1] = r;
        g_frus[2] = b;
        g_frus[3] = t;
        g_frus[4] = n;
        set_frustum(f);
        /* One flip (mirror or texture target) turns the winding of every face on screen; glview_scene_flip turns it
           once more (the other faces are the front ones). */
        g_front_ccw = ((sx < 0) != (sy < 0)) ^ g_scene_flip;
    /* Mirror: adjust front face culling for winding order reversal */
    if (g_target_mirror) {
        glFrontFace(GL_CW);
    } else {
        glFrontFace(GL_CCW);
    }
    }
    memcpy(v.frustum, g_frus, sizeof(v.frustum));
    v.front_ccw = g_front_ccw;
    gfx_view_3d(&v);
}

void glview_scene_far(float far_plane) {
    set_frustum(far_plane);
    gfx_view_frustum(g_frus);
}

float glview_scene_far_plane(void) {
    return g_frus[5];
}

float glview_scene_near_plane(void) {
    return g_frus[4];
}

void glview_projection(float out[16]) {
    memcpy(out, g_proj, sizeof(g_proj));
}

void glview_projection_planes(float near_plane, float far_plane, float out[16]) {
    /* The open scene's angles, other clip planes: its sides scale with the near plane. */
    float s = g_frus[4] > 0.0f ? near_plane / g_frus[4] : 1.0f;
    float l = g_frus[0] * s, r = g_frus[1] * s, b = g_frus[2] * s, t = g_frus[3] * s, n = near_plane, f = far_plane;
    memset(out, 0, 16 * sizeof(float));
    out[0] = 2.0f * n / (r - l);
    out[5] = 2.0f * n / (t - b);
    out[8] = (r + l) / (r - l);
    out[9] = (t + b) / (t - b);
    out[10] = -(f + n) / (f - n);
    out[11] = -1.0f;
    out[14] = -2.0f * f * n / (f - n);
}
void glview_end_scene(void) {
    glview_ortho();
}

void glview_world(int on, float x, float y, float w, float h) {
    /* the interface's quads waiting are drawn first, where they were asked */
    quad_flush();
    if (g_target_tex) return;
    if (!on) {
        gfx_world(0, 0, 0, 0, 0);
        return;
    }
    {
        int x0 = (int)floorf(x), y0 = (int)floorf(y), x1 = (int)ceilf(x + w), y1 = (int)ceilf(y + h);
        gfx_world(on, x0, g_target_h - y1, x1 - x0, y1 - y0);
    }
}

unsigned glview_upload_cube_stage(const uint8_t *data, size_t size, int *flat) {
    uint8_t d[128 + 6 * 4];
    int f;
    if (flat) *flat = 0;
    if (!data || size < 128 || memcmp(data, "DDS ", 4) != 0) return 0;
    if (data[113] & 0x02) return gfx_tex_cube(data, size); /* DDSCAPS2_CUBEMAP */
    /* The cube keeps the file's format (a cube stage's texture is never made DXT, sub_5D0FD0) and D3DX writes the
       constant in it: a DXT1 cube keeps its fourth colour, transparent black, where the alpha is under one half
       (spec_materiaux_textures 9.4); a format without alpha reads its alpha as 1. A 1 x 1 A8R8G8B8 cube of the result:
       one colour over every texel of every face samples the same at any size. */
    {
        unsigned pf = (unsigned)data[80] | (unsigned)data[81] << 8;
        int fourcc = (pf & 0x4u) != 0, dxt1 = fourcc && memcmp(data + 84, "DXT1", 4) == 0, alpha = fourcc || (pf & 0x1u);
        uint8_t r = dxt1 ? 0 : 255, b = dxt1 ? 0 : 255, a = alpha ? 0 : 255;
        memset(d, 0, 128);
        for (f = 0; f < 6; f++) {
            uint8_t *px = d + 128 + f * 4;
            px[0] = b, px[1] = 0, px[2] = r, px[3] = a; /* bytes b g r a */
        }
    }
    memcpy(d, "DDS ", 4);
    d[4] = 124;
    d[8] = 0x07, d[9] = 0x10;
    d[12] = 1, d[16] = 1;
    d[76] = 32;
    d[80] = 0x41;
    d[88] = 32;
    d[92 + 2] = 0xFF;
    d[96 + 1] = 0xFF;
    d[100] = 0xFF;
    d[104 + 3] = 0xFF;
    d[108] = 0x08, d[109] = 0x10;
    d[113] = 0xFE;
    if (flat) *flat = 1;
    return gfx_tex_cube(d, sizeof(d));
}
