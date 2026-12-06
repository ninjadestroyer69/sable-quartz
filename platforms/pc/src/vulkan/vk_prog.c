/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The programs of the Vulkan renderer (gfx.h "the game's programs"; rfvita docs/PORTING.md "Rendering interface" §3;
 * docs/PORTING_PC.md "Rendering (step C)"):
 *   - each GfxProgDesc is written as GLSL at run time, from the description alone, computing what §3 says each family
 *     computes, step by step, with the PC's real cube maps (texture(samplerCube, R) in world space) and none of the
 *     Vita's own departures (longitude / latitude maps, three maps at most, trimmed uniforms);
 *   - the basic program (OpenGL's fixed function the game drew with: a map times a colour, the sun on the normal, the
 *     fog, the alpha test) is a GLSL program too, one per set of vertex arrays;
 *   - GLSL and the mods' HLSL are made into SPIR-V by glslang, loaded at run time from glslang.dll (the Vulkan SDK's,
 *     shipped beside rfpc.exe); the SPIR-V is kept in run/cache/spirv, keyed by the text and glslang's version, so a
 *     program is compiled once on a machine;
 *   - pipelines are made at their first draw from a cache keyed by program + blend + vertex layout + depth attachment
 *     (the other states are dynamic), and Vulkan's own pipeline cache is kept in run/cache/pipelines.bin.
 *
 * Conventions shared with vk_frame.c: push constants (VkPush) hold the model-view, the GPU addresses of the frame's and
 * the material's parameter blocks (the basic program: its own block) and the texture word of each unit (its place in
 * the bindless table, its sampler); vertex locations are the port's arrays (0 position, 1 normal, 2 colour, 3..6 uv
 * pairs, 7 tangent, 8 binormal); the clip-space depth of OpenGL (-w..w) is mapped to Vulkan's (0..w) by every vertex
 * shader.
 */
#include "vk_int.h"

#include "fsutil.h"
#include "glview.h"
#include "hlsl.h"
#include "plat.h"
#include "port.h"
#include "shaders.h"
#include "sky.h"

#include "../platform/pc.h"

#include <glslang/Include/glslang_c_interface.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- glslang, loaded at run time ---- */

#define GLSLANG_FUNCS(X) X(glslang_initialize_process) X(glslang_get_version) X(glslang_shader_create) X(glslang_shader_delete) \
    X(glslang_shader_set_entry_point) X(glslang_shader_set_source_entry_point) \
    X(glslang_shader_preprocess) X(glslang_shader_parse) X(glslang_shader_get_info_log) X(glslang_program_create) X(glslang_program_delete) \
    X(glslang_program_add_shader) X(glslang_program_link) X(glslang_program_SPIRV_generate_with_options) X(glslang_program_SPIRV_get_size) \
    X(glslang_program_SPIRV_get) X(glslang_program_get_info_log) X(glslang_program_SPIRV_get_messages) X(glslang_shader_get_preprocessed_code)

#define GL_DECL(f) static __typeof__(&f) p_##f;
GLSLANG_FUNCS(GL_DECL)
#undef GL_DECL

static int g_glslang = -1; /* -1 not tried, 0 missing, 1 loaded */
static char g_glslang_version[64];
static glslang_resource_t g_res;
static int g_hits, g_compiled, g_kept, g_failed;
static VkPipelineLayout g_layout;
static VkPipelineCache g_cache;
static char g_cache_path[1024];

static void resources(void) {
    memset(&g_res, 0, sizeof(g_res));
    g_res.max_lights = 32;
    g_res.max_clip_planes = 6;
    g_res.max_texture_units = 32;
    g_res.max_texture_coords = 32;
    g_res.max_vertex_attribs = 64;
    g_res.max_vertex_uniform_components = 4096;
    g_res.max_varying_floats = 64;
    g_res.max_vertex_texture_image_units = 32;
    g_res.max_combined_texture_image_units = 80;
    g_res.max_texture_image_units = 32;
    g_res.max_fragment_uniform_components = 4096;
    g_res.max_draw_buffers = 32;
    g_res.max_vertex_uniform_vectors = 1024;
    g_res.max_varying_vectors = 32;
    g_res.max_fragment_uniform_vectors = 1024;
    g_res.max_vertex_output_vectors = 32;
    g_res.max_fragment_input_vectors = 32;
    g_res.min_program_texel_offset = -8;
    g_res.max_program_texel_offset = 7;
    g_res.max_clip_distances = 8;
    g_res.max_compute_work_group_count_x = 65535;
    g_res.max_compute_work_group_count_y = 65535;
    g_res.max_compute_work_group_count_z = 65535;
    g_res.max_compute_work_group_size_x = 1024;
    g_res.max_compute_work_group_size_y = 1024;
    g_res.max_compute_work_group_size_z = 64;
    g_res.max_compute_uniform_components = 1024;
    g_res.max_compute_texture_image_units = 16;
    g_res.max_compute_image_uniforms = 8;
    g_res.max_compute_atomic_counters = 8;
    g_res.max_compute_atomic_counter_buffers = 1;
    g_res.max_varying_components = 128;
    g_res.max_vertex_output_components = 128;
    g_res.max_geometry_input_components = 64;
    g_res.max_geometry_output_components = 128;
    g_res.max_fragment_input_components = 128;
    g_res.max_image_units = 8;
    g_res.max_combined_image_units_and_fragment_outputs = 8;
    g_res.max_combined_shader_output_resources = 8;
    g_res.max_image_samples = 0;
    g_res.max_vertex_image_uniforms = 0;
    g_res.max_fragment_image_uniforms = 8;
    g_res.max_combined_image_uniforms = 8;
    g_res.max_geometry_texture_image_units = 16;
    g_res.max_geometry_output_vertices = 256;
    g_res.max_geometry_total_output_components = 1024;
    g_res.max_geometry_uniform_components = 1024;
    g_res.max_geometry_varying_components = 64;
    g_res.max_tess_control_input_components = 128;
    g_res.max_tess_control_output_components = 128;
    g_res.max_tess_control_texture_image_units = 16;
    g_res.max_tess_control_uniform_components = 1024;
    g_res.max_tess_control_total_output_components = 4096;
    g_res.max_tess_evaluation_input_components = 128;
    g_res.max_tess_evaluation_output_components = 128;
    g_res.max_tess_evaluation_texture_image_units = 16;
    g_res.max_tess_evaluation_uniform_components = 1024;
    g_res.max_tess_patch_components = 120;
    g_res.max_patch_vertices = 32;
    g_res.max_tess_gen_level = 64;
    g_res.max_viewports = 16;
    g_res.max_combined_atomic_counters = 8;
    g_res.max_atomic_counter_bindings = 1;
    g_res.max_fragment_atomic_counter_buffers = 1;
    g_res.max_combined_atomic_counter_buffers = 1;
    g_res.max_atomic_counter_buffer_size = 16384;
    g_res.max_transform_feedback_buffers = 4;
    g_res.max_transform_feedback_interleaved_components = 64;
    g_res.max_cull_distances = 8;
    g_res.max_combined_clip_and_cull_distances = 8;
    g_res.max_samples = 4;
    g_res.max_dual_source_draw_buffers_ext = 1;
    g_res.limits.non_inductive_for_loops = 1;
    g_res.limits.while_loops = 1;
    g_res.limits.do_while_loops = 1;
    g_res.limits.general_uniform_indexing = 1;
    g_res.limits.general_attribute_matrix_vector_indexing = 1;
    g_res.limits.general_varying_indexing = 1;
    g_res.limits.general_sampler_indexing = 1;
    g_res.limits.general_variable_indexing = 1;
    g_res.limits.general_constant_matrix_vector_indexing = 1;
}

static int glslang_load(void) {
    char path[1024];
    wchar_t *w;
    HMODULE m;
    if (g_glslang >= 0) return g_glslang;
    g_glslang = 0;
    snprintf(path, sizeof(path), "%s/glslang.dll", pc_exe_dir());
    w = pc_wide(path);
    m = w ? LoadLibraryW(w) : 0;
    free(w);
    if (!m) {
        pc_log("vulkan: glslang.dll not found beside rfpc.exe: programs cannot be compiled (only those in run/cache/spirv)");
        return 0;
    }
#define GL_LOAD(f)                                                   \
    p_##f = (__typeof__(&f))(void (*)(void))GetProcAddress(m, #f); \
    if (!p_##f) {                                                    \
        pc_log("vulkan: glslang.dll lacks %s", #f);                 \
        return 0;                                                    \
    }
    GLSLANG_FUNCS(GL_LOAD)
#undef GL_LOAD
    p_glslang_initialize_process();
    {
        glslang_version_t v;
        p_glslang_get_version(&v);
        snprintf(g_glslang_version, sizeof(g_glslang_version), "glslang %d.%d.%d%s%s", v.major, v.minor, v.patch, v.flavor && v.flavor[0] ? "-" : "",
                 v.flavor ? v.flavor : "");
    }
    resources();
    pc_log("vulkan: %s loaded (programs written as GLSL and mods' HLSL made into SPIR-V at run time)", g_glslang_version);
    g_glslang = 1;
    return 1;
}

const char *vk_prog_glslang_version(void) {
    return g_glslang_version[0] ? g_glslang_version : "glslang ?";
}

/* ---- the SPIR-V cache (run/cache/spirv) ---- */

#define SPV_FORMAT "rfpc-spirv-2"

static uint64_t fnv(uint64_t h, const void *data, size_t n) {
    const unsigned char *p = data;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static void spv_path(const char *text, int stage, int hlsl, const char *entry, char *out, size_t cap) {
    uint64_t h = 14695981039346656037ull;
    char head[64];
    snprintf(head, sizeof(head), "%s %d %d", SPV_FORMAT, stage, hlsl);
    h = fnv(h, head, strlen(head) + 1);
    h = fnv(h, entry ? entry : "main", strlen(entry ? entry : "main") + 1);
    h = fnv(h, text, strlen(text));
    snprintf(out, cap, "%s/spirv/%016llx.spv", plat_cache_dir(), (unsigned long long)h);
}

/* File: "RFPCSPV1", u32 key length, the key (format, glslang's version, stage, language, entry, text), u32 words, the
   words. Read only when the key is the same byte for byte (another text under the same hash is compiled again). */
static void spv_key(char **key, size_t *n, const char *text, int stage, int hlsl, const char *entry) {
    size_t tl = strlen(text), cap = tl + 256;
    *key = malloc(cap);
    if (!*key) return;
    *n = (size_t)snprintf(*key, cap, "%s|%s|%d|%d|%s|", SPV_FORMAT, vk_prog_glslang_version(), stage, hlsl, entry ? entry : "main");
    memcpy(*key + *n, text, tl);
    *n += tl;
}

static uint32_t *spv_read(const char *path, const char *key, size_t key_n, size_t *words) {
    uint8_t *data = 0;
    size_t size = 0;
    uint32_t kn, wn;
    uint32_t *out;
    if (!read_file(path, &data, &size)) return 0;
    if (size < 16 || memcmp(data, "RFPCSPV1", 8) != 0) {
        free(data);
        return 0;
    }
    memcpy(&kn, data + 8, 4);
    if ((size_t)kn != key_n || 12 + (size_t)kn + 4 > size || memcmp(data + 12, key, key_n) != 0) {
        free(data);
        return 0;
    }
    memcpy(&wn, data + 12 + kn, 4);
    if (16 + (size_t)kn + (size_t)wn * 4 != size || !wn) {
        free(data);
        return 0;
    }
    out = malloc((size_t)wn * 4);
    if (out) memcpy(out, data + 16 + kn, (size_t)wn * 4);
    free(data);
    *words = wn;
    return out;
}

static void spv_write(const char *path, const char *key, size_t key_n, const uint32_t *code, size_t words) {
    size_t size = 16 + key_n + words * 4;
    uint8_t *buf = malloc(size);
    uint32_t kn = (uint32_t)key_n, wn = (uint32_t)words;
    char dir[1024];
    if (!buf) return;
    memcpy(buf, "RFPCSPV1", 8);
    memcpy(buf + 8, &kn, 4);
    memcpy(buf + 12, key, key_n);
    memcpy(buf + 12 + key_n, &wn, 4);
    memcpy(buf + 16 + key_n, code, words * 4);
    snprintf(dir, sizeof(dir), "%s/spirv", plat_cache_dir());
    make_dirs(dir);
    if (write_file(path, buf, size)) g_kept++;
    free(buf);
}

uint32_t *vk_spirv(const char *text, int stage, int hlsl, const char *entry, size_t *words, char *err, size_t cap) {
    char path[1024];
    char *key = 0;
    size_t key_n = 0;
    uint32_t *code;
    glslang_input_t in;
    glslang_shader_t *sh;
    glslang_program_t *pr;
    glslang_spv_options_t opt;
    glslang_stage_t st = stage ? GLSLANG_STAGE_FRAGMENT : GLSLANG_STAGE_VERTEX;
    int messages;
    if (err && cap) err[0] = 0;
    *words = 0;
    glslang_load();
    spv_key(&key, &key_n, text, stage, hlsl, entry);
    if (!key) return 0;
    spv_path(text, stage, hlsl, entry, path, sizeof(path));
    code = spv_read(path, key, key_n, words);
    if (code) {
        g_hits++;
        free(key);
        return code;
    }
    if (g_glslang != 1) {
        if (err && cap) snprintf(err, cap, "glslang.dll missing");
        free(key);
        return 0;
    }
    messages = GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT;
    if (hlsl) messages |= GLSLANG_MSG_READ_HLSL_BIT | GLSLANG_MSG_HLSL_DX9_COMPATIBLE_BIT | GLSLANG_MSG_HLSL_LEGALIZATION_BIT;
    memset(&in, 0, sizeof(in));
    in.language = hlsl ? GLSLANG_SOURCE_HLSL : GLSLANG_SOURCE_GLSL;
    in.stage = st;
    in.client = GLSLANG_CLIENT_VULKAN;
    in.client_version = GLSLANG_TARGET_VULKAN_1_3;
    in.target_language = GLSLANG_TARGET_SPV;
    in.target_language_version = GLSLANG_TARGET_SPV_1_6;
    in.code = text;
    in.default_version = hlsl ? 100 : 460;
    in.default_profile = GLSLANG_NO_PROFILE;
    in.messages = (glslang_messages_t)messages;
    in.resource = &g_res;
    sh = p_glslang_shader_create(&in);
    if (!sh) {
        free(key);
        return 0;
    }
    if (hlsl) {
        /* a mod's shader: its entry named by the GFX file, "main" in the SPIR-V (its bindings and locations are
           placed afterwards in the SPIR-V, vk_hlsl.c) */
        p_glslang_shader_set_entry_point(sh, "main");
        p_glslang_shader_set_source_entry_point(sh, entry ? entry : "main");
    }
    g_compiled++;
    if (!p_glslang_shader_preprocess(sh, &in) || !p_glslang_shader_parse(sh, &in)) {
        if (err && cap) snprintf(err, cap, "%s", p_glslang_shader_get_info_log(sh));
        p_glslang_shader_delete(sh);
        free(key);
        g_failed++;
        return 0;
    }
    pr = p_glslang_program_create();
    p_glslang_program_add_shader(pr, sh);
    if (!p_glslang_program_link(pr, messages)) {
        if (err && cap) snprintf(err, cap, "%s", p_glslang_program_get_info_log(pr));
        p_glslang_program_delete(pr);
        p_glslang_shader_delete(sh);
        free(key);
        g_failed++;
        return 0;
    }
    memset(&opt, 0, sizeof(opt));
    /* HLSL needs SPIRV-Tools' legalisation; GLSL is left to the driver's own optimiser */
    opt.disable_optimizer = hlsl ? false : true;
    opt.optimize_performance = hlsl ? true : false;
    p_glslang_program_SPIRV_generate_with_options(pr, st, &opt);
    *words = p_glslang_program_SPIRV_get_size(pr);
    code = *words ? malloc(*words * 4) : 0;
    if (code) p_glslang_program_SPIRV_get(pr, code);
    p_glslang_program_delete(pr);
    p_glslang_shader_delete(sh);
    if (code) spv_write(path, key, key_n, code, *words);
    free(key);
    return code;
}

/* A mod's HLSL as glslang's preprocessor leaves it (the GFX's defines applied, #if resolved): malloc'd, 0 on failure. */
char *vk_hlsl_preprocess(const char *text, int stage, char *err, size_t cap) {
    glslang_input_t in;
    glslang_shader_t *sh;
    char *out = 0;
    if (err && cap) err[0] = 0;
    if (glslang_load() != 1) {
        if (err && cap) snprintf(err, cap, "glslang.dll missing");
        return 0;
    }
    memset(&in, 0, sizeof(in));
    in.language = GLSLANG_SOURCE_HLSL;
    in.stage = stage ? GLSLANG_STAGE_FRAGMENT : GLSLANG_STAGE_VERTEX;
    in.client = GLSLANG_CLIENT_VULKAN;
    in.client_version = GLSLANG_TARGET_VULKAN_1_3;
    in.target_language = GLSLANG_TARGET_SPV;
    in.target_language_version = GLSLANG_TARGET_SPV_1_6;
    in.code = text;
    in.default_version = 100;
    in.default_profile = GLSLANG_NO_PROFILE;
    in.messages = (glslang_messages_t)(GLSLANG_MSG_READ_HLSL_BIT | GLSLANG_MSG_HLSL_DX9_COMPATIBLE_BIT | GLSLANG_MSG_ONLY_PREPROCESSOR_BIT);
    in.resource = &g_res;
    sh = p_glslang_shader_create(&in);
    if (!sh) return 0;
    if (p_glslang_shader_preprocess(sh, &in)) {
        const char *pp = p_glslang_shader_get_preprocessed_code(sh);
        out = pp ? xstrdup(pp) : 0;
    } else if (err && cap) {
        snprintf(err, cap, "%s", p_glslang_shader_get_info_log(sh));
    }
    p_glslang_shader_delete(sh);
    return out;
}

VkShaderModule vk_shader_module(const uint32_t *code, size_t words) {
    VkShaderModuleCreateInfo ci;
    VkShaderModule m = 0;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = words * 4;
    ci.pCode = code;
    if (vkCreateShaderModule(VC.device, &ci, 0, &m) != VK_SUCCESS) return 0;
    return m;
}

/* ---- GLSL text ---- */

typedef struct Src {
    char *p;
    size_t n, cap;
} Src;

static void put(Src *s, const char *fmt, ...) {
    va_list ap;
    int k;
    for (;;) {
        if (s->n + 1024 > s->cap) {
            s->cap = s->cap ? s->cap * 2 : 8192;
            s->p = realloc(s->p, s->cap);
            if (!s->p) abort();
        }
        va_start(ap, fmt);
        k = vsnprintf(s->p + s->n, s->cap - s->n, fmt, ap);
        va_end(ap);
        /* a text longer than the room left (the sun's functions): the room made larger, the text written again */
        if (k >= 0 && (size_t)k >= s->cap - s->n) {
            s->cap = (s->n + (size_t)k + 1024) * 2;
            s->p = realloc(s->p, s->cap);
            if (!s->p) abort();
            continue;
        }
        break;
    }
    if (k > 0) s->n += (size_t)k;
}

/* A texture word's place and sampler (VK_TEX_WORD), bounded to the table: a word gone wrong reads a place of the table,
   which always holds a live view (vk_tex.c table_fill), and a sampler place, which always holds a sampler, never a
   descriptor outside the table (docs/PORTING_PC.md "The first loss: a map's place outside the table"). */
#define K_TABLE_INDEX "#define TIX(t) min((t) & 0xFFFFFu, 32767u)\n#define SIX(t) min((t) >> 20, 511u)\n"
_Static_assert(VK_TEX_MAX == 32768 && VK_SAMPLERS == 512, "K_TABLE_INDEX bounds the words to the table");

/* The port's sun shadows (game/gfx.h GfxSunShadow, written by vk_frame.c vkg_sun_shadow_set): the cascades' matrices
   from eye space (GFX_SUN_CASCADES), their reaches and depth ranges (8 places each), k (read, penumbra, strength,
   fade), the clouds' map's matrix, cl (read, the lightmaps' fade), w (the clouds' map's texture word, the maps' side
   and count), ..., sf (the smallest filter, the texels a cascade's reach spans, its map's side: a texel is 2 rad / sf.y,
   a map spans 2 rad x w.y / sf.y, the reach and a margin), lq (the pairs' second lamps), cv, cy, cw and cv1 .. cw2 (~Rain Car Shelter:
   the cars' three cover maps, game/gfx.h GfxSunShadow cover, cover_y and their texture words), ws and wq (the wet
   look's probe, vk_frame.c WETP: three words for every 2^wq.x-th pixel of every 2^wq.x-th row, wq.y of them a row;
   wq.x 0 none), dl and dc (~Directional Light, game/gfx.h GfxSceneLight: its weight and the sun's factor, the sky's cube;
   every view's, in the block of no shadow too), ao (~Ambient Occlusion: its picture's texture word, 0 none, the
   prepass's depth's, the view's near and far planes' bits; the screen's pass's copies only, vk_frame.c ao_block), mr,
   mf, mt (~Wet Mirror View, game/gfx.h GfxSunShadow mirror, mref and the words of its picture and its depth).
   The frame's block points to it. */
static const char k_sun_block[] =
    "#ifdef WETP\n"
    "layout(buffer_reference, std430, buffer_reference_align = 16) buffer WetS { uint px[]; };\n"
    "#define WETS_T WetS\n"
    "#else\n"
    "#define WETS_T uvec2\n"
    "#endif\n"
    "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer SunP { mat4 m[5]; float rad[8]; float dep[8]; vec4 k; mat4 cm; "
    "vec4 cl; uvec4 w; vec4 wt; vec4 cam; vec4 sc; mat4 ip; mat4 rp; vec4 rf; vec4 rv; vec4 pd; uvec4 hw; vec4 lp[8]; vec4 lc[8]; vec4 ld[8]; "
    "vec4 wm; vec4 wm2; vec4 wr; uvec4 ww; vec4 sf; vec4 lq[8]; vec4 cv; vec4 cy; uvec4 cw; vec4 ds; uvec4 dw; vec4 cv1; vec4 cy1; "
    "uvec4 cw1; vec4 cv2; vec4 cy2; uvec4 cw2; WETS_T ws; uvec2 wq; vec4 dl; vec4 dc[6]; uvec4 ao; mat4 mr; vec4 mf; uvec4 mt; };\n";

const char *vk_prog_sun_block(void) {
    return k_sun_block;
}

/* ~Directional Light (game/port.h PORT_DIRECTIONAL_LIGHT; docs/PORTING.md "Directional light"): the light of a lit
   program summed in linear light (lin: the game's values to the power 2.2, enc back) and given to the game's own
   formula sat(c x fDif + fAmb) as the two terms that make it that sum: fAmb the sky's light at the normal (the
   material's ambient's scene part, MatP la, in linear light times the sky's cube at the world normal, times the
   ambient occlusion) brought back to the display's values, plus the material's own glow (amb - la) as the game adds
   it; fDif the step the sun's light (lin(dif) x the sun's factor x c x the share of the sun at the pixel) adds over it,
   divided by c, the cosine the game's formula multiplies it by. dl.x is the weight of the port's light (0: the game's
   terms). ~Ambient Occlusion (ao, the share of the sky a pixel sees, 0..1) multiplies the sky's light in linear light,
   so its display value by aop = ao^(1 / 2.2); with the game's terms, the ambient's scene part: amb - la (1 - aop). */
static const char k_dl_funcs[] =
    "vec3 dl_lin(vec3 x) { return pow(max(x, vec3(0.0)), vec3(2.2)); }\n"
    "vec3 dl_enc(vec3 x) { return pow(max(x, vec3(0.0)), vec3(1.0 / 2.2)); }\n"
    "vec3 dl_cube(vec3 n) {\n"
    " SunP s = pc.fp.sh;\n"
    " vec3 q = n * n;\n"
    " return q.x * (n.x >= 0.0 ? s.dc[0].rgb : s.dc[1].rgb) + q.y * (n.y >= 0.0 ? s.dc[2].rgb : s.dc[3].rgb) + "
    "q.z * (n.z >= 0.0 ? s.dc[4].rgb : s.dc[5].rgb);\n"
    "}\n"
    "vec3 dl_sky(vec3 ne, vec3 la, float ao) {\n"
    " vec3 nw = vec3(dot(pc.fp.w0.xyz, ne), dot(pc.fp.w1.xyz, ne), dot(pc.fp.w2.xyz, ne));\n"
    " float l = length(nw);\n"
    " nw = l > 1e-8 ? nw / l : vec3(0.0, 1.0, 0.0);\n"
    " return dl_lin(la) * dl_cube(nw) * ao;\n"
    "}\n"
    "vec4 dl_amb(vec4 amb, vec3 la, vec3 sky, float aop) {\n"
    " return vec4(mix(amb.rgb - la * (1.0 - aop), dl_enc(sky) + max(amb.rgb - la, vec3(0.0)), pc.fp.sh.dl.x), amb.a);\n"
    "}\n"
    "vec3 dl_dif(vec3 dif, vec3 sky, float c, float v) {\n"
    " float k = clamp(c, 0.0, 1.0);\n"
    " vec3 d = (dl_enc(sky + dl_lin(dif) * pc.fp.sh.dl.yzw * (k * v)) - dl_enc(sky)) / max(k, 1e-4);\n"
    " return mix(dif * v, d, pc.fp.sh.dl.x);\n"
    "}\n"
    "vec3 dl_sat(vec3 x) { return mix(clamp(x, 0.0, 1.0), max(x, vec3(0.0)), pc.fp.sh.dl.x); }\n"
    "vec4 dl_sat(vec4 x) { return vec4(dl_sat(x.rgb), clamp(x.a, 0.0, 1.0)); }\n";

/* ~Ambient Occlusion in a pixel program: the share of the sky the pixel sees (vk_frame.c ao_pass's picture, 1 none).
   A fragment nearer than the prepass's depth there by more than 2 % (what the prepass leaves out: the alpha-tested
   leaves and fences, a mod's shader, what is drawn after it stopped) is not in that picture: 1, it does not take the
   occlusion of what lies behind it. */
static const char k_ao_read[] =
    "float dl_ao() {\n"
    " uint t = pc.fp.sh.ao.x, u = pc.fp.sh.ao.y;\n"
    " if (t == 0u) return 1.0;\n"
    " ivec2 q = ivec2(gl_FragCoord.xy);\n"
    " if (u != 0u) {\n"
    "  float n = uintBitsToFloat(pc.fp.sh.ao.z), f = uintBitsToFloat(pc.fp.sh.ao.w);\n"
    "  float dp = texelFetch(sampler2D(T2D[TIX(u)], SMP[SIX(u)]), q, 0).r;\n"
    "  float zf = 2.0 * n * f / ((f + n) - (2.0 * gl_FragCoord.z - 1.0) * (f - n));\n"
    "  float zp = 2.0 * n * f / ((f + n) - (2.0 * dp - 1.0) * (f - n));\n"
    "  if (zf < zp * 0.98) return 1.0;\n"
    " }\n"
    " return texelFetch(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), q, 0).r;\n"
    "}\n";

/* The first `from` of text made `to` (text holds cap bytes); 0 when it is not there or does not fit. */
static int text_swap(char *text, size_t cap, const char *from, const char *to) {
    char *at = strstr(text, from);
    size_t nf = strlen(from), nt = strlen(to), n = strlen(text);
    if (!at || n - nf + nt + 1 > cap) return 0;
    memmove(at + nt, at + nf, n - (size_t)(at - text) - nf + 1);
    memcpy(at, to, nt);
    return 1;
}

/* ~Rain Shelter (game/gfx.h GfxSunShadow wroof): the roof over a point, from the atlas of ~Standing Water's map read
   unfiltered (B, A: 1 + the roof's height over wr.y in wr.z, 0 none): 1 under the open sky (no roof over the cell, or
   the point above it, the roof's own top included), 0 under it, bilinear between the cells' centres. */
#define K_SHELTER \
    "float wt_open_cell(SunP s, ivec2 c, float y) {\n" \
    " if (c.x < 0 || c.y < 0) return 1.0;\n" \
    " ivec2 t = c >> 4;\n" \
    " if (float(t.x) >= s.wm2.z || float(t.y) >= s.wm2.w) return 1.0;\n" \
    " uint tt = s.ww.x;\n" \
    " vec4 e = texelFetch(sampler2D(T2D[TIX(tt)], SMP[SIX(tt)]), t, 0);\n" \
    " if (e.a < 0.5) return 1.0;\n" \
    " uvec4 b = uvec4(e * 255.0 + 0.5);\n" \
    " ivec2 slot = ivec2(int(b.x | ((b.z & 15u) << 8)), int(b.y | ((b.z >> 4) << 8)));\n" \
    " uint ta = s.ww.y;\n" \
    " vec4 a = texelFetch(sampler2D(T2D[TIX(ta)], SMP[SIX(ta)]), slot * 18 + 1 + (c - t * 16), 0);\n" \
    " uint code = uint(a.b * 255.0 + 0.5) * 256u + uint(a.a * 255.0 + 0.5);\n" \
    " if (code == 0u || code >= 32768u) return 1.0;\n" \
    " return y > s.wr.y + float(code - 1u) * s.wr.z - 0.1 ? 1.0 : 0.0;\n" \
    "}\n" \
    "float wt_open(vec3 p) {\n" \
    " SunP s = pc.fp.sh;\n" \
    " if (s.wr.x <= 0.0) return 1.0;\n" \
    " vec2 g = (p.xz - s.wm.xy) * s.wm.z - 0.5;\n" \
    " vec2 f = floor(g);\n" \
    " vec2 u = g - f;\n" \
    " ivec2 c = ivec2(f);\n" \
    " float a = wt_open_cell(s, c, p.y);\n" \
    " float b = wt_open_cell(s, c + ivec2(1, 0), p.y);\n" \
    " float d = wt_open_cell(s, c + ivec2(0, 1), p.y);\n" \
    " float e = wt_open_cell(s, c + ivec2(1, 1), p.y);\n" \
    " return mix(mix(a, b, u.x), mix(d, e, u.x), u.y);\n" \
    "}\n"

/* ~Rain Car Shelter (game/gfx.h GfxSunShadow cover): the share of the open sky the cars leave over the world point p,
   from their cover maps read unfiltered (the highest car surface over each texel: cv the map's centre and 1 / its span,
   cy its top, its depth range, its texel and its side), the first of the three whose box holds p (the eye's own, then
   the two rings about it, each four times the one before; cv1, cy1, cw1 and cv2, cy2, cw2): 1 off the maps, where
   nothing is over the texel, or where the highest surface over it is at most e + s texels above p (e: a margin; s the
   point's own surface's rise over a texel, met a little off where the texel was drawn); 0 where it is 3 cm higher
   still. */
#define K_CAR_SHELTER \
    "float car_open_map(vec4 cv, vec4 cy, uint t, vec3 p, float e, float sl, inout bool done) {\n" \
    " if (done || cv.z <= 0.0) return 1.0;\n" \
    " vec2 uv = vec2(0.5 + (p.x - cv.x) * cv.z, 0.5 - (p.z - cv.y) * cv.z);\n" \
    " if (uv.x <= 0.0 || uv.y <= 0.0 || uv.x >= 1.0 || uv.y >= 1.0 || p.y > cy.x || p.y < cy.x - cy.y) return 1.0;\n" \
    " done = true;\n" \
    " float d = texelFetch(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), ivec2(uv * cy.w), 0).r;\n" \
    " if (d >= 1.0) return 1.0;\n" \
    " float m = e + sl * cy.z;\n" \
    " return 1.0 - smoothstep(m, m + 0.03, cy.x - d * cy.y - p.y);\n" \
    "}\n" \
    "float car_open(vec3 p, float e, float sl) {\n" \
    " SunP s = pc.fp.sh;\n" \
    " if (s.cv.z <= 0.0) return 1.0;\n" \
    " bool done = false;\n" \
    " float o = car_open_map(s.cv, s.cy, s.cw.x, p, e, sl, done);\n" \
    " o *= car_open_map(s.cv1, s.cy1, s.cw1.x, p, e, sl, done);\n" \
    " o *= car_open_map(s.cv2, s.cy2, s.cw2.x, p, e, sl, done);\n" \
    " return o;\n" \
    "}\n"

/* The water's map for the splashes' veil (game/splash.c, the sky's kind 7: SKY_WATER): at the point xz, the puddle's
   share (where the water rises over the road's texture, as the wet look's, without its edges' noise), the share of the
   texture's depth it fills, and 1 where the map's ground holds water (a paved cell); without the map every ground is
   taken as paved, off it none is. */
#define K_SKY_WATER \
    "vec3 sky_water(vec2 xz) {\n" \
    " SunP s = pc.fp.sh;\n" \
    " if (s.pd.x <= 0.0) return vec3(0.0, 0.0, 1.0);\n" \
    " vec2 g = (xz - s.wm.xy) * s.wm.z;\n" \
    " vec2 tf = floor(g * 0.0625);\n" \
    " if (tf.x < 0.0 || tf.y < 0.0 || tf.x >= s.wm2.z || tf.y >= s.wm2.w) return vec3(0.0);\n" \
    " uint tt = s.ww.x;\n" \
    " vec4 e = texelFetch(sampler2D(T2D[TIX(tt)], SMP[SIX(tt)]), ivec2(tf), 0);\n" \
    " if (e.a < 0.5) return vec3(0.0);\n" \
    " uvec4 b = uvec4(e * 255.0 + 0.5);\n" \
    " vec2 slot = vec2(float(b.x | ((b.z & 15u) << 8)), float(b.y | ((b.z >> 4) << 8)));\n" \
    " uint ta = s.ww.y;\n" \
    " vec4 a = textureLod(sampler2D(T2D[TIX(ta)], SMP[SIX(ta)]), (slot * 18.0 + 1.0 + (g - tf * 16.0)) / s.wm2.xy, 0.0);\n" \
    " float d = a.r * 25.5;\n" \
    " return vec3(smoothstep(0.0, 0.4, d - s.pd.y), clamp(d / max(s.pd.y, 1e-3), 0.0, 1.0), a.g);\n" \
    "}\n"

/* What a lit program reads of them: the share of the sun at the pixel (eye space pe), PCSS (Fernando, "Percentage-
   Closer Soft Shadows", 2005) on the cascades:
   - the cascade by the distance from the eye (blended over the last tenth of its reach into the next);
   - the point taken off its surface by 0.4 texel of that cascade along the triangle's own normal (from the
     derivatives, the same for every cascade the point reads, so that a shadow keeps its place; Holbert,
     "Normal Offset Shadows", 2011), and every reading compared along the receiver's plane rather than at one depth
     (Isidoro, "Shadow Mapping: GPU-based Tips and Techniques", GDC 2006: the plane's depth across the map, from the
     same normal turned into the map), so that a surface lit at a low sun never shadows itself in a wide filter;
   - the blockers: 16 gathered 2 x 2 texels (the 4 x 4 about the point, then a Vogel disc of 30 cm or 4 texels), a
     texel blocking when nearer the sun than the plane; none: lit (no filter);
   - the penumbra's radius: the sun's angular radius (half of ~Dynamic Shadow Sun Size, the real sun's 0.53 degrees)
     times the blockers' mean height over the plane (a car's shadow sharp at its wheels, a tree's soft), at least
     ~Dynamic Shadow Filter (0.85 texel), at most 0.8 of the disc searched (a blocker farther out is not seen);
   - where that filter reads only the 4 x 4 texels about the point (at most a texel's radius), those texels decide:
     none blocking, lit; all blocking, in the shade (no filter);
   - else filtered by 24 compared readings on a fixed Vogel disc (no per-pixel turn: no noise, nothing that swims on the
     screen), each the hardware's bilinear comparison, in the first cascade where the penumbra spans at most the
     smallest filter: a wide penumbra is read from a coarser cascade (as a level of detail), blended from the finer one
     over the last 40 % before it (about 3 texels at most in a filter, which 24 readings cover); each reading at the
     map's one level (textureLod 0, GL_EXT_texture_shadow_lod: the texels and weights of textureGrad with null
     gradients, which cost three times as much: 28 November 2026, the same pictures);
   faded out over the last fifth of the last reach, times the strength; then the share the clouds' map lets through.
   A fragment of the screen's pass that the depth prepass shows covered (SunP w.w: vk_frame.c PRE) reads nothing: its
   colour is never seen (sun_hid: sun_wet leaves it too). */
static const char k_sun_funcs[] =
    "layout(set = 0, binding = 3) uniform texture2DArray SUNMAP;\n"
    "layout(set = 0, binding = 4) uniform sampler SUNCMP;\n"
    "struct SunC { vec3 q; vec2 dz; float t; };\n"
    "SunC sun_at(SunP s, int c, vec3 pe, vec3 ng, float off) {\n"
    " SunC a;\n"
    " float R = s.rad[c], D = s.dep[c];\n"
    " a.t = 2.0 * R / s.sf.y;\n"
    " vec3 v = mat3(s.m[c]) * ng;\n"
    " vec3 n = vec3(v.xy * (2.0 * R * (float(s.w.y) / s.sf.y)), v.z * D);\n"
    " a.q = (s.m[c] * vec4(pe + ng * off, 1.0)).xyz;\n"
    " a.q.z -= 0.1 * a.t / D;\n"
    " a.dz = -n.xy / (n.z < 0.0 ? min(n.z, -0.1) : max(n.z, 0.1)) * (a.t / D);\n"
    " return a;\n"
    "}\n"
    "float sun_blockers(SunP s, int c, SunC a, float sr, out float hb, out float nc) {\n"
    " float side = float(s.w.y), sum = 0.0, nb = 0.0;\n"
    " float eps = 0.75 * (abs(a.dz.x) + abs(a.dz.y)) + 0.5 * a.t / s.dep[c];\n"
    " for (int i = 0; i < 16; i++) {\n"
    "  vec2 o;\n"
    "  if (i < 4) o = vec2(i == 0 || i == 3 ? -1.0 : 1.0, i < 2 ? -1.0 : 1.0);\n"
    "  else { float g = float(i - 4) * 2.3999632; o = vec2(cos(g), sin(g)) * (sqrt((float(i - 4) + 0.5) / 12.0) * sr); }\n"
    "  vec4 d = textureGather(sampler2DArray(SUNMAP, SMP[0]), vec3(a.q.xy + o / side, float(c)), 0);\n"
    "  float zp = a.q.z + dot(a.dz, o) - eps;\n"
    "  vec4 b = vec4(lessThan(d, vec4(zp)));\n"
    "  sum += dot(b, vec4(zp) - d);\n"
    "  nb += dot(b, vec4(1.0));\n"
    "  if (i == 3) nc = nb;\n"
    " }\n"
    " hb = nb > 0.0 ? sum / nb * s.dep[c] : 0.0;\n"
    " return nb;\n"
    "}\n"
    "float sun_pcf(SunP s, int c, SunC a, float rho) {\n"
    " float side = float(s.w.y), lit = 0.0;\n"
    " for (int i = 0; i < 24; i++) {\n"
    "  float g = float(i) * 2.3999632;\n"
    "  vec2 o = vec2(cos(g), sin(g)) * (sqrt((float(i) + 0.5) / 24.0) * rho);\n"
    "  lit += textureLod(sampler2DArrayShadow(SUNMAP, SUNCMP), vec4(a.q.xy + o / side, float(c), a.q.z + dot(a.dz, o)), 0.0);\n"
    " }\n"
    " return lit * (1.0 / 24.0);\n"
    "}\n"
    "float sun_share(SunP s, int c, int n, float d, vec3 pe, vec3 ng) {\n"
    " float side = s.sf.y, off = 0.8 * s.rad[c] / side;\n"
    " SunC a = sun_at(s, c, pe, ng, off);\n"
    " if (a.q.x <= 0.0 || a.q.x >= 1.0 || a.q.y <= 0.0 || a.q.y >= 1.0) return 1.0;\n"
    " float hb, nc, sr = max(4.0, 0.3 / a.t);\n"
    " if (sun_blockers(s, c, a, sr, hb, nc) < 0.5) return 1.0;\n"
    " float pm = min(hb * 0.5 * s.k.y, 0.8 * sr * a.t);\n"
    " int cp = c;\n"
    " while (cp < n - 1 && pm > 0.6 * s.sf.x * 2.0 * s.rad[cp + 1] / side) cp++;\n"
    " int lo = c, hi = c + 1;\n"
    " float w = c < n - 1 ? smoothstep(0.8 * s.rad[c], 0.9 * s.rad[c], d) : 0.0;\n"
    " if (cp > c) {\n"
    "  lo = cp - 1;\n"
    "  hi = cp;\n"
    "  float wp = smoothstep(0.6, 1.0, pm / (s.sf.x * 2.0 * s.rad[cp] / side));\n"
    "  w = cp == c + 1 ? max(w, wp) : wp;\n"
    " }\n"
    " if (w <= 0.0 && max(pm / a.t, s.sf.x) <= 1.0) {\n"
    "  if (nc < 0.5) return 1.0;\n"
    "  if (nc > 15.5) return 0.0;\n"
    " }\n"
    " float v = 1.0;\n"
    " if (w < 1.0) {\n"
    "  SunC b = lo == c ? a : sun_at(s, lo, pe, ng, off);\n"
    "  v = sun_pcf(s, lo, b, max(pm / b.t, s.sf.x));\n"
    " }\n"
    " if (w > 0.0) {\n"
    "  SunC b = sun_at(s, hi, pe, ng, off);\n"
    "  v = mix(v, sun_pcf(s, hi, b, max(pm / b.t, s.sf.x)), w);\n"
    " }\n"
    " return v;\n"
    "}\n"
    "bool sun_hid = false;\n"
    "float sun_term(vec3 pe, out vec3 ng) {\n"
    " SunP s = pc.fp.sh;\n"
    " ng = cross(dFdx(pe), dFdy(pe));\n"
    " float nl = length(ng);\n"
    " ng = nl > 1e-12 ? ng / nl : vec3(0.0, 0.0, 1.0);\n"
    " if (dot(ng, pe) > 0.0) ng = -ng;\n"
    " if (s.w.w != 0u) {\n"
    "  uint t = s.w.w;\n"
    "  sun_hid = gl_FragCoord.z > texelFetch(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), ivec2(gl_FragCoord.xy), 0).r + 9.5367431640625e-7;\n"
    "  if (sun_hid) return 1.0;\n"
    " }\n"
    " float v = 1.0;\n"
    " if (s.k.x > 0.5) {\n"
    "  int n = int(s.w.z);\n"
    "  float d = length(pe), e = s.rad[n - 1];\n"
    "  if (d < e) {\n"
    "   int c = 0;\n"
    "   while (c < n - 1 && d > 0.9 * s.rad[c]) c++;\n"
    "   v = sun_share(s, c, n, d, pe, ng);\n"
    "   v = mix(v, 1.0, smoothstep(s.k.w * e, 0.98 * e, d));\n"
    "  }\n"
    "  v = mix(1.0, v, s.k.z);\n"
    " }\n"
    " if (s.cl.x > 0.5) {\n"
    "  vec2 cu = (s.cm * vec4(pe, 1.0)).xy;\n"
    "  uint t = s.w.x;\n"
    "  v *= textureLod(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), cu, 0.0).r;\n"
    " }\n"
    " return v;\n"
    "}\n"
    /* The wet look (game/port.h PORT_WET_TRACK_LOOK): a surface facing up (its normal from the derivatives, the
       world's up through the frame's rows), wet as the dry line: darker, what it mirrors by Schlick's Fresnel of water,
       the sun's glint by its share; while it rains, near the eye (fading from 12 to 30 m), the drops' impacts on it: two
       grids of cells (0.4 m) each with a drop at its own pace and place (the rain's chance), a bright dot as it falls and
       a ring spreading and fading. ~Puddles (pd, wm, wm2, ww): the water of ~Standing Water's map (its depth, mm,
       bilinear between the cells, from the atlas of tiles the table points to): a puddle where it rises above the road's
       texture (pd.y), its edge moved by a fixed value noise (pd.z mm, pd.w m; the same integer hashes as sky_puddle_at),
       mirror-like, the rings livelier, only over a pond's cells and no higher than its water (wt_at); under the texture's
       depth it wets the ground (its share of that depth); only where the map's ground holds water. ~Wet Reflections (rf,
       rp, rv, hw): what the ground mirrors is the last frame's main view, its depth marched along the reflected ray (28
       steps growing, 5 to refine), its picture where the ray meets it, the sky of that picture where the ray leaves the
       scene on the screen, beyond the picture what it shows nearest in the ray's azimuth (ssr_far), the horizon's light
       (the fog's colour) only when nothing of it is in the picture or no copy was taken; rough wet asphalt mirrors less
       than a puddle, a colourful surface less than a grey one, a road of the track's TDF as asphalt whatever its colour
       (car 2); the lamps (lp, lc, ld: the cars' head and tail lamps) glint on it,
       stretched toward the eye as on a wet road. ~Rain Car Shelter (car: a car's draw, MatP.kr.w): the rain's impacts on
       any surface stop where a car is over it (car_open: the cars' cover map), and a car's own surface takes the rain's
       wetness only where nothing of the cars covers it, never the ground's water (its puddles, the water in the road's
       texture under it); its own surface counts as open within 1 cm plus what its slope rises over 0.71 texel. */
    "float pd_cell(ivec2 c, uint k) {\n"
    " uint h = (uint(c.x) * 0x8DA6B343u) ^ (uint(c.y) * 0xD8163841u) ^ (k * 0xCB1AB31Fu);\n"
    " h ^= h >> 13;\n"
    " h *= 0x5BD1E995u;\n"
    " h ^= h >> 15;\n"
    " return float(h >> 8) * (1.0 / 16777216.0);\n"
    "}\n"
    "float pd_noise(vec2 q, uint k) {\n"
    " vec2 f = floor(q);\n"
    " vec2 u = q - f;\n"
    " u = u * u * (3.0 - 2.0 * u);\n"
    " ivec2 c = ivec2(f);\n"
    " return mix(mix(pd_cell(c, k), pd_cell(c + ivec2(1, 0), k), u.x), mix(pd_cell(c + ivec2(0, 1), k), pd_cell(c + ivec2(1, 1), k), u.x), u.y);\n"
    "}\n"
    K_SHELTER
    K_CAR_SHELTER
    /* ~Puddles: the water over the drawn surface at p (mm) from its pond's level (the atlas's B and A from 0x8000,
       unfiltered: the highest level of the four cells about p, a pond's level being one): the map's depth is the water
       over the ground it read (the HAT's), and a kerb or a wall's foot drawn higher than that ground, over a pond's
       cells, stays out of the water (it took the pond's flat mirror before, a plane hiding the lower ground about it from
       a low camera); 1 cm for the level's step and the drawn ground's own. -1e9 where none of the four cells is a pond
       holding water (wt_at: no puddle there, whatever the depth: the runoff), 1e9 where one is but its level is out of
       the code's range (0xFFFF: no cut, as before) */
    "float wt_level_cell(SunP s, ivec2 c) {\n"
    " if (c.x < 0 || c.y < 0) return -1e9;\n"
    " ivec2 t = c >> 4;\n"
    " if (float(t.x) >= s.wm2.z || float(t.y) >= s.wm2.w) return -1e9;\n"
    " uint tt = s.ww.x;\n"
    " vec4 e = texelFetch(sampler2D(T2D[TIX(tt)], SMP[SIX(tt)]), t, 0);\n"
    " if (e.a < 0.5) return -1e9;\n"
    " uvec4 b = uvec4(e * 255.0 + 0.5);\n"
    " ivec2 slot = ivec2(int(b.x | ((b.z & 15u) << 8)), int(b.y | ((b.z >> 4) << 8)));\n"
    " uint ta = s.ww.y;\n"
    " vec4 a = texelFetch(sampler2D(T2D[TIX(ta)], SMP[SIX(ta)]), slot * 18 + 1 + (c - t * 16), 0);\n"
    " uint code = uint(a.b * 255.0 + 0.5) * 256u + uint(a.a * 255.0 + 0.5);\n"
    " if (code < 32768u) return -1e9;\n"
    " if (code == 65535u) return 1e9;\n"
    " return s.wr.y + float(code - 32768u) * s.wr.w;\n"
    "}\n"
    "float wt_above(vec3 p) {\n"
    " SunP s = pc.fp.sh;\n"
    " if (s.wr.w <= 0.0) return 1e9;\n"
    " ivec2 c = ivec2(floor((p.xz - s.wm.xy) * s.wm.z - 0.5));\n"
    " float l = max(max(wt_level_cell(s, c), wt_level_cell(s, c + ivec2(1, 0))), max(wt_level_cell(s, c + ivec2(0, 1)), wt_level_cell(s, c + ivec2(1, 1))));\n"
    " return l < -1e8 ? -1e9 : l > 1e8 ? 1e9 : (l + 0.01 - p.y) * 1000.0;\n"
    "}\n"
    /* The water at p: x the puddle's share, y the share of the road's texture it fills, z where the map's ground holds
       water. A puddle is a pond's water standing over the drawn surface (the CPU's sky_puddle_at reads the ponds alone,
       water.c water_depth): where no pond holds water about p, the map's depth is the runoff's film, which stays in the
       texture (it is held to its depth, and its texel's tenths of a millimetre, 0.5 for the full 0.457, are not water over
       it); the rim's noise moves a pond's edge, it makes no water of its own. Until 28 November 2026 the runoff's full
       texel and the noise made puddles of their own wherever the runoff gathers (the feet of the kerbs, the walls and
       the barriers), at any height: a raised foot over them a mirror, white where the reflection took the horizon's
       light (the user's picture of 28 November). */
    "vec3 wt_at(vec3 p) {\n"
    " SunP s = pc.fp.sh;\n"
    " if (s.pd.x <= 0.0) return vec3(0.0);\n"
    " vec2 xz = p.xz;\n"
    " vec2 g = (xz - s.wm.xy) * s.wm.z;\n"
    " vec2 tf = floor(g * 0.0625);\n"
    " if (tf.x < 0.0 || tf.y < 0.0 || tf.x >= s.wm2.z || tf.y >= s.wm2.w) return vec3(0.0);\n"
    " uint tt = s.ww.x;\n"
    " vec4 e = texelFetch(sampler2D(T2D[TIX(tt)], SMP[SIX(tt)]), ivec2(tf), 0);\n"
    " if (e.a < 0.5) return vec3(0.0);\n"
    " uvec4 b = uvec4(e * 255.0 + 0.5);\n"
    " vec2 slot = vec2(float(b.x | ((b.z & 15u) << 8)), float(b.y | ((b.z >> 4) << 8)));\n"
    " uint ta = s.ww.y;\n"
    " vec4 a = textureLod(sampler2D(T2D[TIX(ta)], SMP[SIX(ta)]), (slot * 18.0 + 1.0 + (g - tf * 16.0)) / s.wm2.xy, 0.0);\n"
    " float d = a.r * 25.5;\n"
    " if (d <= 0.0) return vec3(0.0, 0.0, a.g);\n"
    " if (d <= s.pd.y - s.pd.z) return vec3(0.0, d / s.pd.y, a.g);\n"
    " float l = wt_above(p);\n"
    " if (l < -1e8) return vec3(0.0, min(d / s.pd.y, 1.0), a.g);\n"
    " float dp = max(min(d, l), 0.0);\n"
    " if (d > s.pd.y) d = dp;\n"
    " vec2 q = xz / s.pd.w;\n"
    " float n = pd_noise(q, 1u) * 0.6 + pd_noise(q * 2.7, 2u) * 0.4;\n"
    " return vec3(smoothstep(0.0, 0.4, dp - s.pd.y + s.pd.z * (2.0 * n - 1.0)), clamp(d / s.pd.y, 0.0, 1.0), a.g);\n"
    "}\n"
    /* ~Dry Line (ds, dw): the surface's wetness at xz from its atlas (the same slots as the water's, through its table),
       bilinear between the cells' centres, renormalised where the map's cells end (A: 1 on a cell with a ground, R weighted
       by it: water.c water_surface_texels); -1 off the map */
    "float wt_surf(vec2 xz) {\n"
    " SunP s = pc.fp.sh;\n"
    " if (s.ds.x <= 0.5) return -1.0;\n"
    " vec2 g = (xz - s.wm.xy) * s.wm.z;\n"
    " vec2 tf = floor(g * 0.0625);\n"
    " if (tf.x < 0.0 || tf.y < 0.0 || tf.x >= s.wm2.z || tf.y >= s.wm2.w) return -1.0;\n"
    " uint tt = s.ww.x;\n"
    " vec4 e = texelFetch(sampler2D(T2D[TIX(tt)], SMP[SIX(tt)]), ivec2(tf), 0);\n"
    " if (e.a < 0.5) return -1.0;\n"
    " uvec4 b = uvec4(e * 255.0 + 0.5);\n"
    " vec2 slot = vec2(float(b.x | ((b.z & 15u) << 8)), float(b.y | ((b.z >> 4) << 8)));\n"
    " uint ta = s.dw.x;\n"
    " vec4 a = textureLod(sampler2D(T2D[TIX(ta)], SMP[SIX(ta)]), (slot * 18.0 + 1.0 + (g - tf * 16.0)) / s.wm2.xy, 0.0);\n"
    " return a.a > 0.02 ? a.r / a.a : -1.0;\n"
    "}\n"
    "vec4 ssr_tex(uint t, vec2 uv) { return textureLod(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), uv, 0.0); }\n"
    "float ssr_dist(float d) { SunP s = pc.fp.sh; return s.rf.z / ((d * 2.0 - 1.0) + s.rf.y); }\n"
    "vec2 ssr_uv(vec4 c) {\n"
    " SunP s = pc.fp.sh;\n"
    " vec2 u = c.xy / c.w * 0.5 + 0.5;\n"
    " return vec2(s.rv.x + u.x * s.rv.z, s.rv.y + (1.0 - u.y) * s.rv.w);\n"
    "}\n"
    /* ssr_why (the probe's third word): how the march ended, 1 a hit, 2 out of the picture (past its edges or behind
       the eye) without having passed behind anything, 3 after it passed behind something of the picture (deeper than
       its thickness) and found nothing it could take, 4 its 28 steps run in front of everything (toward the sky or the
       far scene) */
    "uint ssr_why = 0u;\n"
    "vec4 ssr_trace(vec3 pe, vec3 r) {\n"
    " SunP s = pc.fp.sh;\n"
    " float t = 0.08 + 0.015 * length(pe);\n"
    " float tp = 0.0;\n"
    " bool hid = false;\n"
    " ssr_why = 4u;\n"
    " for (int i = 0; i < 28; i++) {\n"
    "  vec4 c = s.rp * vec4(pe + r * t, 1.0);\n"
    "  if (c.w < 0.05) { ssr_why = hid ? 3u : 2u; break; }\n"
    "  vec2 nd = c.xy / c.w;\n"
    "  if (abs(nd.x) > 1.0 || abs(nd.y) > 1.0) { ssr_why = hid ? 3u : 2u; break; }\n"
    "  float dz = ssr_dist(ssr_tex(s.hw.y, ssr_uv(c)).r);\n"
    "  float df = c.w - dz;\n"
    "  if (df > 0.0) hid = true;\n"
    "  if (df > 0.0 && df < max(0.35, (t - tp) * 1.5)) {\n"
    "   float a = tp;\n"
    "   float b = t;\n"
    "   for (int k = 0; k < 5; k++) {\n"
    "    float m = 0.5 * (a + b);\n"
    "    vec4 cm = s.rp * vec4(pe + r * m, 1.0);\n"
    "    if (cm.w > ssr_dist(ssr_tex(s.hw.y, ssr_uv(cm)).r)) b = m; else a = m;\n"
    "   }\n"
    "   vec4 cb = s.rp * vec4(pe + r * b, 1.0);\n"
    "   vec2 e = 1.0 - abs(cb.xy / cb.w);\n"
    "   float fade = smoothstep(0.0, 0.12, min(e.x, e.y)) * (1.0 - smoothstep(0.6, 1.0, float(i) / 28.0));\n"
    "   ssr_why = 1u;\n"
    "   return vec4(ssr_tex(s.hw.x, ssr_uv(cb)).rgb, fade);\n"
    "  }\n"
    "  tp = t;\n"
    "  t = t * 1.3 + 0.12;\n"
    " }\n"
    " if (ssr_why == 4u && hid) ssr_why = 3u;\n"
    " return vec4(0.0);\n"
    "}\n"
    /* Where the ray's own direction is not in the last picture (above it, beside it, behind the eye): what the picture
       shows nearest to it, in the ray's azimuth, from the ray down to the horizon (the eye space's world up, pc.fp.w1):
       the first of four directions on that arc whose point of the picture is the far scene (beyond 500 m, where the
       march of a near pixel ends, or past nine tenths of the view's far plane: the sky, the far scenery, the fog of a
       short view), else the nearest to the ray it shows (what stands in the way: a roof, a deck, a cabin's roof above
       the windscreen), else, nothing of the arc in the picture, the horizon's light. Until 28
       November 2026 the horizon's light (the fog's colour) at once: in a dark rain under the clouds a light grey far
       brighter than the sky drawn, the puddles' and the barriers' grazing mirrors white. wst_k: which (3 far, 4 near, 5
       the horizon's light), for the probe. */
    "int wst_k = 0;\n"
    "vec3 ssr_far(vec3 r, vec3 env) {\n"
    " SunP s = pc.fp.sh;\n"
    " vec3 u = pc.fp.w1.xyz;\n"
    " vec3 hz = r - u * max(dot(u, r), 0.0);\n"
    " vec3 near = env;\n"
    " bool seen = false;\n"
    " float far = min(500.0, 0.9 * ssr_dist(1.0));\n"
    " for (int i = 0; i < 4; i++) {\n"
    "  vec4 c = s.rp * vec4(mix(r, hz, float(i) * (1.0 / 3.0)), 0.0);\n"
    "  if (c.w <= 1e-4) continue;\n"
    "  vec2 nd = c.xy / c.w;\n"
    "  if (abs(nd.x) > 0.98 || abs(nd.y) > 0.98) continue;\n"
    "  vec2 uv = ssr_uv(c);\n"
    "  vec3 col = ssr_tex(s.hw.x, uv).rgb;\n"
    "  if (ssr_dist(ssr_tex(s.hw.y, uv).r) > far) { wst_k = 3; return col; }\n"
    "  if (!seen) { near = col; seen = true; }\n"
    " }\n"
    " wst_k = seen ? 4 : 5;\n"
    " return near;\n"
    "}\n"
    /* ~Wet Mirror View (mr, mf, mt; track.c track_wet_view): the wet ground's own view, drawn this frame from the main
       camera mirrored in the plane of the ground it looks at, holds what the last picture does not (past its edges,
       behind a car, the cockpit, a wall). The reflected ray is marched in its depth from the point itself: on a ground in
       that plane the ray is its eye's own ray through the point, so that what its eye sees beyond the point is the
       reflection (a sloping or cambered ground bends it a little: the march, and its margin past the main view's
       field). wmv_why (the probe's third word, bits 4-7): 1 a hit, 2 nothing beyond the point in it (the sky, the scene
       past its far plane: the last picture's sky stays), 3 out of its picture, 4 the point hidden from its eye
       (something between them: a ground lower than the plane, seen from above), 5 passed behind something, 6 its steps
       run out; its picture fades over its edges' last mf.w of a half side */
    "uint wmv_why = 0u;\n"
    "float wmv_dist(float d) { SunP s = pc.fp.sh; return s.mf.z / ((d * 2.0 - 1.0) + s.mf.y); }\n"
    /* a target's rows as drawn: its projection turned over (glview.c, a target's sy -1), its viewport not (vk_frame.c
       set_dynamic), row 0 at y -1: no turn, unlike the screen's copies (ssr_uv) */
    "vec2 wmv_uv(vec4 c) { return c.xy / c.w * 0.5 + 0.5; }\n"
    "vec4 wmv_trace(vec3 pe, vec3 r) {\n"
    " SunP s = pc.fp.sh;\n"
    " wmv_why = 3u;\n"
    " vec4 c = s.mr * vec4(pe, 1.0);\n"
    " if (c.w < 0.05) return vec4(0.0);\n"
    " vec2 nd = c.xy / c.w;\n"
    " if (abs(nd.x) > 1.0 || abs(nd.y) > 1.0) return vec4(0.0);\n"
    " float d0 = ssr_tex(s.mt.y, wmv_uv(c)).r;\n"
    " if (d0 >= 1.0) { wmv_why = 2u; return vec4(0.0); }\n"
    " if (wmv_dist(d0) < c.w - max(0.25, 0.02 * c.w)) { wmv_why = 4u; return vec4(0.0); }\n"
    " float t = 0.08 + 0.015 * length(pe);\n"
    " float tp = 0.0;\n"
    " wmv_why = 6u;\n"
    " for (int i = 0; i < 24; i++) {\n"
    "  c = s.mr * vec4(pe + r * t, 1.0);\n"
    "  if (c.w < 0.05) { wmv_why = 3u; break; }\n"
    "  nd = c.xy / c.w;\n"
    "  if (abs(nd.x) > 1.0 || abs(nd.y) > 1.0) { wmv_why = 3u; break; }\n"
    "  float d = ssr_tex(s.mt.y, wmv_uv(c)).r;\n"
    "  if (d >= 1.0) { wmv_why = 2u; break; }\n"
    "  float df = c.w - wmv_dist(d);\n"
    "  if (df > 0.0 && df < max(0.35, (t - tp) * 1.5)) {\n"
    "   float a = tp;\n"
    "   float b = t;\n"
    "   for (int k = 0; k < 4; k++) {\n"
    "    float m = 0.5 * (a + b);\n"
    "    vec4 cm = s.mr * vec4(pe + r * m, 1.0);\n"
    "    if (cm.w > wmv_dist(ssr_tex(s.mt.y, wmv_uv(cm)).r)) b = m; else a = m;\n"
    "   }\n"
    "   vec4 cb = s.mr * vec4(pe + r * b, 1.0);\n"
    "   vec2 e = 1.0 - abs(cb.xy / cb.w);\n"
    "   wmv_why = 1u;\n"
    "   return vec4(ssr_tex(s.mt.x, wmv_uv(cb)).rgb, smoothstep(0.0, s.mf.w, min(e.x, e.y)));\n"
    "  }\n"
    "  if (df > 0.0) { wmv_why = 5u; break; }\n"
    "  tp = t;\n"
    "  t = t * 1.35 + 0.1;\n"
    " }\n"
    " return vec4(0.0);\n"
    "}\n"
    /* where the march meets nothing: the last picture in the ray's direction (the sky, the far scenery), faded at its
       edges toward what ssr_far finds */
    "vec3 ssr_sky(vec3 r, vec3 env) {\n"
    " SunP s = pc.fp.sh;\n"
    " vec4 c = s.rp * vec4(r, 0.0);\n"
    " float k = 0.0;\n"
    " vec3 sky = vec3(0.0);\n"
    " if (c.w > 1e-4) {\n"
    "  vec2 nd = c.xy / c.w;\n"
    "  if (abs(nd.x) <= 1.0 && abs(nd.y) <= 1.0) {\n"
    "   vec2 e = 1.0 - abs(nd);\n"
    "   k = smoothstep(0.0, 0.1, min(e.x, e.y));\n"
    "   sky = ssr_tex(s.hw.x, ssr_uv(c)).rgb;\n"
    "   wst_k = 2;\n"
    "   if (k >= 1.0) return sky;\n"
    "  }\n"
    " }\n"
    " vec3 f = ssr_far(r, env);\n"
    " if (k > 0.5) wst_k = 2;\n"
    " return mix(f, sky, k);\n"
    "}\n"
    /* The wet look's probe (vk_frame.c WETP; the "wet:" lines of log.txt): on a probe's frame, every 2^wq.x-th pixel of
       every 2^wq.x-th row keeps three words: the nearest depth its fragments brought (an atomic minimum), what the
       fragment that lowered it last found (wst_w, packed while the probe is laid, stored by sun_wet once) and how its
       marches ended (wst_x: ssr_why, 0 none traced, and wmv_why in bits 4-7): k (0 the
       march's hit, 1 the picture's sky in the ray's direction, 2 the far scene along its azimuth, 3 the nearest thing
       there, 4 the horizon's light, 5 no copy, 6 a surface not facing up, 7 facing up and dry: a roof or a car over it,
       8 the wet ground's own view's hit where the last picture's march found nothing),
       its puddle and its road (bits 4, 5), the luminance (Rec. 709) of its surface and of what it mirrors (x 128, 9 bits
       each), of the light the water reflects (x 1024, 7 bits); bit 31 set. Two fragments of a pixel racing may leave
       the farther's words (rare: a sample of the screen, not a count of it). */
    "uint wst_w = 0u, wst_x = 0u;\n"
    "uint wst_pack(uint k, float pud, float road, vec3 cs, vec3 en, vec3 rf) {\n"
    " const vec3 Y = vec3(0.2126, 0.7152, 0.0722);\n"
    " uint ls = uint(clamp(dot(cs, Y) * 128.0, 0.0, 511.0));\n"
    " uint lm = uint(clamp(dot(en, Y) * 128.0, 0.0, 511.0));\n"
    " uint lr = uint(clamp(dot(rf, Y) * 1024.0, 0.0, 127.0));\n"
    " return 0x80000000u | k | (pud > 0.5 ? 16u : 0u) | (road > 0.5 ? 32u : 0u) | (ls << 6) | (lm << 15) | (lr << 24);\n"
    "}\n"
    "#ifdef WETP\n"
    "void wst_put() {\n"
    " SunP s = pc.fp.sh;\n"
    " uvec2 p = uvec2(gl_FragCoord.xy);\n"
    " uint sh = s.wq.x;\n"
    " if (((p.x | p.y) & ((1u << sh) - 1u)) != 0u) return;\n"
    " uint i = ((p.y >> sh) * s.wq.y + (p.x >> sh)) * 3u;\n"
    " uint z = floatBitsToUint(gl_FragCoord.z);\n"
    " WetS q = s.ws;\n"
    " if (atomicMin(q.px[i], z) >= z) {\n"
    "  q.px[i + 1u] = wst_w;\n"
    "  q.px[i + 2u] = wst_x;\n"
    " }\n"
    "}\n"
    "#define WST(k, pu, ro, cs, en, rf) if (s.wq.x != 0u) wst_w = wst_pack(k, pu, ro, cs, en, rf)\n"
    "#else\n"
    "#define WST(k, pu, ro, cs, en, rf)\n"
    "#endif\n"
    "vec3 sun_wet_in(vec3 c, vec3 pe, vec3 ng, float sv, float car) {\n"
    " SunP s = pc.fp.sh;\n"
    " if (s.wt.w < 0.5 || sun_hid) return c;\n"
    " float up = dot(pc.fp.w1.xyz, ng);\n"
    " float face = smoothstep(0.7, 0.92, up);\n"
    " if (face <= 0.0) { WST(6u, 0.0, 0.0, c, vec3(0.0), vec3(0.0)); return c; }\n"
    " vec3 c0 = c;\n"
    " vec3 wp = s.cam.xyz + vec3(dot(pc.fp.w0.xyz, pe), dot(pc.fp.w1.xyz, pe), dot(pc.fp.w2.xyz, pe));\n"
    /* a road of the track (MatP.kr.w 2: a material the TDF's paved blocks name, track.c g_mat_wet) is asphalt or
       concrete whatever its colour; any other surface by its colour (grass less glossy than grey asphalt) */
    " float road = car > 1.5 ? 1.0 : 0.0;\n"
    " float mx = max(c.r, max(c.g, c.b));\n"
    " float grey = max(road, 1.0 - smoothstep(0.12, 0.35, (mx - min(c.r, min(c.g, c.b))) / max(mx, 1e-3)));\n"
    " vec3 wd = wt_at(wp);\n"
    " float roof = wt_open(wp);\n"
    " float open = roof * car_open(wp, 0.01, 0.71 * sqrt(max(1.0 - up * up, 0.0)) / up);\n"
    " bool onCar = car > 0.5 && car < 1.5 && s.cv.z > 0.0;\n"
    /* ~Dry Line: the ground's wetness its surface's (the game's w_off off the map) */
    " float gw = s.wt.x;\n"
    " if (s.ds.x > 0.5) { float sv2 = wt_surf(wp.xz); gw = sv2 >= 0.0 ? min(sv2, 1.0) : s.ds.y; }\n"
    " float wet = (onCar ? s.wt.x * open : max(gw, wd.y * wd.z) * roof) * face;\n"
    " float pud = onCar ? 0.0 : wd.x * wd.z * face;\n"
    " float water = max(wet, pud);\n"
    " if (water <= 0.0) { WST(7u, 0.0, road, c, vec3(0.0), vec3(0.0)); return c; }\n"
    " vec3 v = normalize(-pe);\n"
    " vec3 n = normalize(mix(ng, pc.fp.w1.xyz, pud));\n"
    " float cv = max(dot(n, v), 0.0);\n"
    " float F = 0.02 + 0.98 * pow(1.0 - cv, 5.0);\n"
    " vec3 r = reflect(-v, n);\n"
    " vec3 env = pc.fp.fogc.rgb * 0.85;\n"
    " float gloss = mix(0.25 + 0.45 * grey, 1.0, pud);\n"
    " int wk = 8;\n"
    " vec3 sk = env;\n"
    " vec4 h = vec4(0.0);\n"
    " if (s.rf.x > 0.5) {\n"
    "  sk = ssr_sky(r, env);\n"
    "  h = ssr_trace(pe, r);\n"
    "  wk = h.a > 0.5 ? 3 : wst_k + 2;\n"
    "  wst_x = ssr_why;\n"
    " }\n"
    /* ~Wet Mirror View: where the last picture's march found nothing whole, the ground's own view's hit, taken as that
       march's (the same share of the surface's gloss), the picture's sky where neither finds anything */
    " if (s.mf.x > 0.5 && h.a < 0.999) {\n"
    "  vec4 m = wmv_trace(pe, r);\n"
    "  float a = h.a + (1.0 - h.a) * m.a;\n"
    "  if (a > 0.0) h = vec4((h.rgb * h.a + m.rgb * ((1.0 - h.a) * m.a)) / a, a);\n"
    "  if (wk != 3 && m.a > 0.5) wk = 11;\n"
    "  wst_x |= wmv_why << 4;\n"
    " }\n"
    " env = mix(sk, h.rgb, h.a * (0.55 + 0.45 * gloss));\n"
    " float glint = pow(max(dot(r, pc.fp.sun.xyz), 0.0), mix(600.0, 2500.0, pud)) * mix(8.0, 24.0, pud);\n"
    " float kr = mix(F * (0.35 + 0.45 * grey), 0.2 + 0.8 * F, pud);\n"
    " c = c * (1.0 - 0.3 * wet - 0.45 * pud) + water * (kr * env + glint * s.sc.rgb * sv);\n"
    " WST(uint(wk - 3), pud, road, c0, env, water * kr * env);\n"
    " for (uint i = 0u; i < s.hw.z; i++) {\n"
    /* one lamp at lp, or a pair: the second at lq (lq.w 1) */
    "  for (int e = 0; e < 2; e++) {\n"
    "  if (e == 1 && s.lq[i].w < 0.5) break;\n"
    "  vec3 l = (e == 0 ? s.lp[i].xyz : s.lq[i].xyz) - pe;\n"
    "  float dl = length(l);\n"
    "  l /= max(dl, 1e-3);\n"
    "  float cone = s.lc[i].w > 0.5 ? smoothstep(s.ld[i].w - 0.05, s.ld[i].w + 0.1, dot(-l, s.ld[i].xyz)) : smoothstep(-0.2, 0.3, dot(-l, s.ld[i].xyz));\n"
    "  float lf = 0.02 + 0.98 * pow(1.0 - max(dot(normalize(l + v), v), 0.0), 5.0);\n"
    "  float sp = pow(max(dot(r, l), 0.0), mix(40.0, 700.0, pud)) * mix(2.0, 10.0, pud);\n"
    "  c += s.lc[i].rgb * (sp * cone * lf * water / (1.0 + dl * dl / (s.lp[i].w * s.lp[i].w)));\n"
    "  }\n"
    " }\n"
    " float near = (1.0 - smoothstep(12.0, 30.0, length(pe))) * face * s.wt.y * open;\n"
    " if (near > 0.0) {\n"
    "  float ring = 0.0;\n"
    "  for (int l = 0; l < 2; l++) {\n"
    "   vec2 g = wp.xz * 2.5 + float(l) * 0.5;\n"
    "   vec2 cell = floor(g);\n"
    "   float h = fract(sin(dot(cell, vec2(12.9898, 78.233)) + float(l) * 7.13) * 43758.5453);\n"
    "   if (fract(h * 91.7) > 0.35 + 0.65 * s.wt.y) continue;\n"
    "   float per = 0.45 + 0.6 * fract(h * 7.31);\n"
    "   float ph = fract((s.wt.z + h * 13.0) / per);\n"
    "   vec2 cc = cell + 0.25 + 0.5 * vec2(fract(h * 17.3), fract(h * 31.9));\n"
    "   float d = length(g - cc);\n"
    "   float rr = ph * 0.42;\n"
    "   ring += (1.0 - smoothstep(0.0, 0.035, abs(d - rr))) * (1.0 - ph) * (1.0 - ph) * 0.8;\n"
    "   ring += (1.0 - smoothstep(0.0, 0.05, d)) * (1.0 - smoothstep(0.0, 0.07, ph)) * 1.5;\n"
    "  }\n"
    "  c += ring * near * (1.0 + 1.5 * pud) * (env * 0.45 + 0.04);\n"
    " }\n"
    " return c;\n"
    "}\n"
    "vec3 sun_wet(vec3 c, vec3 pe, vec3 ng, float sv, float car) {\n"
    " vec3 o = sun_wet_in(c, pe, ng, sv, car);\n"
    "#ifdef WETP\n"
    " if (wst_w != 0u) wst_put();\n"
    "#endif\n"
    " return o;\n"
    "}\n";

/* ~True Cloud Shadows (docs/PORTING.md "Cloud shadows that follow the clouds (port choice)"): the clouds' map read
   through the sun's disc at the clouds' height (SunP cl.w, its radius on the map: sky.h sky_cloud_shadow_penumbra):
   four readings with the disc's spread (each axis's variance r^2 / 4), in place of k_sun_funcs's one. Written when the
   choice is on (read once a run): off, the text is the first version's. */
static const char k_cloud_one[] = "  v *= textureLod(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), cu, 0.0).r;\n";
static const char k_cloud_disc[] =
    "  vec2 ca = vec2(0.66, 0.26) * s.cl.w;\n"
    "  vec2 cb = vec2(-0.26, 0.66) * s.cl.w;\n"
    "  v *= 0.25 * (textureLod(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), cu + ca, 0.0).r + textureLod(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), cu - ca, 0.0).r\n"
    "             + textureLod(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), cu + cb, 0.0).r + textureLod(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), cu - cb, 0.0).r);\n";

/* The rain on the cars (rain_reads): a car's part with its exposure (vRx.z) takes car_rain in place of the wet look's
   rule (written into sun_wet_in before its first test: a car's water does not wait for the ground's). */
static int g_text_rain;
static const char k_wet_first[] = " if (s.wt.w < 0.5 || sun_hid) return c;\n";
static const char k_wet_first_rain[] = " if (vRx.z > 0.5) return car_rain(c, pe, ng, sv);\n if (s.wt.w < 0.5 || sun_hid) return c;\n";
static const char k_wet_head[] = "vec3 sun_wet_in(vec3 c, vec3 pe, vec3 ng, float sv, float car) {\n";
/* What a car's water mirrors (car_rain_terms; the windscreen's water seen from outside, glass_fragment_glsl): the car's
   surroundings, never the car itself (the spec's 7.3 and 7.5 mirror a cubemap, the scene about the car). The wet look's
   reflections read the last picture, and the car's water is in it: mirrored, a drop's rim fed its own light back frame
   after frame toward c / (1 - F) (its own pixel, read by a ray grazing past the car's edge or going on along the view,
   or its neighbour's), white rims and, where it grew without end, the post's veil over the whole screen (until 4
   December 2026). So the march (ssr_trace's) ends without a hit where it meets the car itself, and the picture in the
   ray's direction, then along its azimuth down to the horizon (ssr_sky's and ssr_far's rules), skips what is the car's:
   a point of this eye's space is the car's when it lies over the body's footprint (the wetness map's box less its
   0.6 m widening on each side, rainfx_car.c RC_WIDEN) within the box's diagonal of the mirroring point (car_self); a
   point of the last picture is taken in the direction it was read in, at its depth, the eye taken as still
   (car_seen). */
static const char k_car_env[] =
    "bool car_self(RainC rc, vec3 pe, vec3 q) {\n"
    " SunP s = pc.fp.sh;\n"
    " vec2 sz = 1.0 / rc.box.zw;\n"
    " if (dot(q - pe, q - pe) > dot(sz, sz)) return false;\n"
    " vec4 w = vec4(s.cam.xyz + vec3(dot(pc.fp.w0.xyz, q), dot(pc.fp.w1.xyz, q), dot(pc.fp.w2.xyz, q)), 1.0);\n"
    " vec2 u = vec2(dot(rc.w2c[0], w) - rc.box.x, dot(rc.w2c[2], w) - rc.box.y);\n"
    " return u.x > 0.6 && u.y > 0.6 && u.x < sz.x - 0.6 && u.y < sz.y - 0.6;\n"
    "}\n"
    "vec3 car_seen(vec3 d, float dz) {\n"
    " vec3 n = normalize(d);\n"
    " return n * (dz / max(-n.z, 1e-3));\n"
    "}\n"
    "vec4 car_trace(RainC rc, vec3 pe, vec3 r) {\n"
    " SunP s = pc.fp.sh;\n"
    " float t = 0.08 + 0.015 * length(pe);\n"
    " float tp = 0.0;\n"
    " for (int i = 0; i < 28; i++) {\n"
    "  vec4 c = s.rp * vec4(pe + r * t, 1.0);\n"
    "  if (c.w < 0.05) break;\n"
    "  vec2 nd = c.xy / c.w;\n"
    "  if (abs(nd.x) > 1.0 || abs(nd.y) > 1.0) break;\n"
    "  float dz = ssr_dist(ssr_tex(s.hw.y, ssr_uv(c)).r);\n"
    "  float df = c.w - dz;\n"
    "  if (df > 0.0 && df < max(0.35, (t - tp) * 1.5)) {\n"
    "   float a = tp;\n"
    "   float b = t;\n"
    "   for (int k = 0; k < 5; k++) {\n"
    "    float m = 0.5 * (a + b);\n"
    "    vec4 cm = s.rp * vec4(pe + r * m, 1.0);\n"
    "    if (cm.w > ssr_dist(ssr_tex(s.hw.y, ssr_uv(cm)).r)) b = m; else a = m;\n"
    "   }\n"
    "   if (car_self(rc, pe, pe + r * b)) return vec4(0.0);\n"
    "   vec4 cb = s.rp * vec4(pe + r * b, 1.0);\n"
    "   vec2 e = 1.0 - abs(cb.xy / cb.w);\n"
    "   float fade = smoothstep(0.0, 0.12, min(e.x, e.y)) * (1.0 - smoothstep(0.6, 1.0, float(i) / 28.0));\n"
    "   return vec4(ssr_tex(s.hw.x, ssr_uv(cb)).rgb, fade);\n"
    "  }\n"
    "  tp = t;\n"
    "  t = t * 1.3 + 0.12;\n"
    " }\n"
    " return vec4(0.0);\n"
    "}\n"
    "vec3 car_far(RainC rc, vec3 pe, vec3 r, vec3 env) {\n"
    " SunP s = pc.fp.sh;\n"
    " vec3 u = pc.fp.w1.xyz;\n"
    " vec3 hz = r - u * max(dot(u, r), 0.0);\n"
    " float far = min(500.0, 0.9 * ssr_dist(1.0)), k = 0.0;\n"
    " vec3 sky = vec3(0.0), got = env;\n"
    " bool seen = false;\n"
    " for (int i = 0; i < 4; i++) {\n"
    "  vec3 d = mix(r, hz, float(i) * (1.0 / 3.0));\n"
    "  vec4 c = s.rp * vec4(d, 0.0);\n"
    "  if (c.w <= 1e-4) continue;\n"
    "  vec2 nd = c.xy / c.w;\n"
    "  if (abs(nd.x) > 1.0 || abs(nd.y) > 1.0) continue;\n"
    "  vec2 uv = ssr_uv(c);\n"
    "  float dz = ssr_dist(ssr_tex(s.hw.y, uv).r);\n"
    "  if (car_self(rc, pe, car_seen(d, dz))) continue;\n"
    "  vec3 col = ssr_tex(s.hw.x, uv).rgb;\n"
    "  if (i == 0) {\n"
    "   vec2 e = 1.0 - abs(nd);\n"
    "   k = smoothstep(0.0, 0.1, min(e.x, e.y));\n"
    "   sky = col;\n"
    "   if (k >= 1.0) return sky;\n"
    "  }\n"
    "  if (abs(nd.x) > 0.98 || abs(nd.y) > 0.98) continue;\n"
    "  if (dz > far) {\n"
    "   got = col;\n"
    "   break;\n"
    "  }\n"
    "  if (!seen) {\n"
    "   got = col;\n"
    "   seen = true;\n"
    "  }\n"
    " }\n"
    " return mix(got, sky, k);\n"
    "}\n";

/* The car's surface wet (the spec's 7.2, 7.3): its wetness the vertex's exposure (twice it, at most 1) less its heat
   (the heat's share: 1 while it moves) times the car's: its map's (rainfx_car.c, bilinear between the cells' centres)
   at the point's place in the car's frame near, its mean far (k.z); the paint and the glass darkened by 0.35 of it,
   the rough surfaces (the tyres) by 0.7; a film of water over it (the fixed drops' normals, three-way in the car's
   frame: the top at 0.5 x 2 of the place, the sides at 0.75 x 2.4, their slope times 1.5); the sky and the scene
   mirrored with Fresnel's term (the wet look's reflections when on), the sun's highlight of power 80, as much as the
   surface is wet.
   The drops and the streaks (7.5, ~Rain Car Drops: the tiled maps, vk_rain.c), within 30 m: in the car's frame turned
   with its speed (two turns blended, rainfx_car.c), the top (facing up past 0.4) the drops' map at 0.5 x 3.6 of the
   place, two readings offset by a noise of the place (x 0.18, eight steps) blended, faded from 20 to 30 m; the sides
   (facing up under 0.8, within 20 m) the streaks' map on the side's plane, the two nearest of four diagonals blended,
   at 0.75 x 3, faded from 14 to 20 m; top and sides by sat((up - 0.4) 2.5); their mask sat(4 a - 6 (1 - e
   sat(5 up + 3))), e the open sky over the point (~Rain Shelter) times the vertex's exposure, the strength and
   sat(10 I); each drop a lens of water on the wet surface: one surface, one mirror, the drops' normal mixed into the
   film's by the mask (the surface at least as wet as the mask), the sun's highlight of power 250 in place of 80 by
   the mask. The spec mirrors the drops' cubemap at its 5.5th level; the port has no cubemap and mirrors what the wet
   surface mirrors (a second mirror added over the wet one made grey patches where the mask lies, 3 December). A ray
   the water's normal sends into the part's own surface (below its triangle's plane: a drop's far rim, the film's
   slope, seen grazing) does not leave the car: the lacquer or the glass under the water sends it back up by their own
   Fresnel term (n 1.5, Schlick's 0.04; 1 grazing, so the light goes on across the plane), mirrored by that plane, the
   rest going into the paint the pixel already shows. Until 4 December 2026 it was marched as it was: it met at its
   first step the surface it left and took that pixel's own last light, fed back frame after frame toward
   c / (1 - F), the far rims of the drops white under a dark sky (the user's report of 4 December). Not on a
   car's glass seen from inside it (the windscreen's own water is another piece). The maps are read with the gradients
   of the point's place on the screen, taken at the head where the whole draw runs the same way.
   The wiped arcs (~Rain Wipers, the spec's 10.4): on the glass, its whole water (the film's wetness, so its darkening,
   its mirror and its fixed drops' slope, and the drops' exposure) times the share of it an arc holds again, sat(the
   time since the blade last passed the point x 0.5 sat(5 I)) (a glass full again in 2 s of heavy rain, the pace the
   windscreen's own water fills its arcs at); until 4 December 2026 only the drops' exposure, the film's fixed drops
   staying behind the blade (the user's report of that day: seen from outside, the drops landing were not wiped);
   that time from the wiper's phase and cycle (its two passes over the point's angle in each cycle: the port's sweep
   (1 - cos 2 pi phase) / 2, the game's at an even speed) and how long it has stood parked (car_wipe). */
static const char k_car_rain[] =
    "float car_cell(RainC rc, ivec2 c) {\n"
    " c = clamp(c, ivec2(0), ivec2(31));\n"
    " uint i = uint(c.y * 32 + c.x);\n"
    " return float((rc.map[i >> 2u] >> ((i & 3u) * 8u)) & 255u) * (1.0 / 255.0);\n"
    "}\n"
    "float car_wet(RainC rc, vec3 p) {\n"
    " if (rc.k.z < 1.5) return rc.k.x;\n"
    " vec2 g = vec2((p.x - rc.box.x) * rc.box.z, (p.z - rc.box.y) * rc.box.w) * 32.0 - 0.5;\n"
    " ivec2 c = ivec2(floor(g));\n"
    " vec2 f = g - vec2(c);\n"
    " return mix(mix(car_cell(rc, c), car_cell(rc, c + ivec2(1, 0)), f.x), mix(car_cell(rc, c + ivec2(0, 1)), car_cell(rc, c + ivec2(1, 1)), f.x), f.y);\n"
    "}\n"
    "vec4 car_tx(uint t, vec2 uv, vec2 gx, vec2 gy) { return textureGrad(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), uv, gx, gy); }\n"
    "float car_wipe(RainC rc, vec3 p) {\n"
    " float f = 1.0;\n"
    " for (int k = 0; k < 8; k++) {\n"
    "  vec4 A = rc.wp[k * 4], B = rc.wp[k * 4 + 1], C = rc.wp[k * 4 + 2], D = rc.wp[k * 4 + 3];\n"
    "  if (B.w <= 0.0) continue;\n"
    "  vec3 d = p - A.xyz;\n"
    "  float h = dot(d, B.xyz);\n"
    "  vec3 dp = d - h * B.xyz;\n"
    "  float r = length(dp);\n"
    "  if (abs(h) > D.w || r < A.w || r > B.w) continue;\n"
    /* its angle from the sweep's start less the blade's own at that distance (its line off the centre, rc.wp[32 + k].x:
       the arc starts and ends along the blade, rainfx.h RainWiper off) */
    "  float al = atan(dot(dp, cross(B.xyz, C.xyz)), dot(dp, C.xyz)) - asin(clamp(rc.wp[32 + k].x / max(r, 1e-4), -1.0, 1.0));\n"
    "  if (al < -1.0) al += 6.2831853;\n"
    "  else if (al >= 5.2831853) al -= 6.2831853;\n"
    "  float u = al / max(C.w, 1e-3);\n"
    "  if (u < 0.0 || u > 1.0) continue;\n"
    "  float p1 = D.y < 0.0 ? 0.5 * u : acos(1.0 - 2.0 * u) * 0.15915494;\n"
    "  float ago = D.z + abs(D.y) * min(fract(D.x - p1), fract(D.x + p1));\n"
    "  f = min(f, clamp(ago * 0.5 * clamp(5.0 * rc.d.x, 0.0, 1.0), 0.0, 1.0));\n"
    " }\n"
    " return f;\n"
    "}\n"
    "float car_hash(vec2 i) { return fract(sin(dot(i, vec2(12.9898, 78.233))) * 43758.5453); }\n"
    "float car_noise(vec2 p) {\n"
    " vec2 i = floor(p), f = fract(p);\n"
    " f = f * f * (3.0 - 2.0 * f);\n"
    " return mix(mix(car_hash(i), car_hash(i + vec2(1.0, 0.0)), f.x), mix(car_hash(i + vec2(0.0, 1.0)), car_hash(i + vec2(1.0, 1.0)), f.x), f.y);\n"
    "}\n"
    /* the top's reading: p, dx, dy the place and its gradients in the car's (turned) frame */
    "vec4 car_top(uint t, vec3 p, vec3 dx, vec3 dy) {\n"
    " vec2 q = p.xz * 0.5;\n"
    " float nz = car_noise(q * 0.18) * 8.0, i = floor(nz);\n"
    " vec2 uv = q * 3.6, gx = dx.xz * 1.8, gy = dy.xz * 1.8;\n"
    " vec4 a = car_tx(t, uv + vec2(sin(3.0 * i), sin(7.0 * i)), gx, gy);\n"
    " vec4 b = car_tx(t, uv + vec2(sin(3.0 * i + 3.0), sin(7.0 * i + 7.0)), gx, gy);\n"
    " return mix(a, b, smoothstep(0.0, 1.0, nz - i));\n"
    "}\n"
    /* a side's reading: the plane across the diagonal d, k its scale a metre (its v down) */
    "vec4 car_side(uint t, vec3 p, vec3 dx, vec3 dy, vec2 d, float k) {\n"
    " return car_tx(t, vec2(dot(p.xz, d), -p.y) * k, vec2(dot(dx.xz, d), -dx.y) * k, vec2(dot(dy.xz, d), -dy.y) * k);\n"
    "}\n"
    /* the two diagonals blended by sb, each read only when its weight is not 0 */
    "vec4 car_sides(uint t, vec3 p, vec3 dx, vec3 dy, float k, float sb) {\n"
    " vec4 a = sb < 1.0 ? car_side(t, p, dx, dy, vec2(0.7071, 0.7071), k) : vec4(0.0);\n"
    " vec4 b = sb > 0.0 ? car_side(t, p, dx, dy, vec2(0.7071, -0.7071), k) : vec4(0.0);\n"
    " return mix(a, b, sb);\n"
    "}\n"
    /* the water's terms: rgb the light it adds, a the share of the surface's own colour it keeps (car_rain below; the
       rain drawn over a draw whose program does not read it, rain_over_fragment_glsl) */
    "vec4 car_rain_terms(vec3 pe, vec3 ng, float sv) {\n"
    " vec3 ex = dFdx(pe), ey = dFdy(pe);\n"
    /* (a lamp's glow, a part that adds its light: GFX_RAIN_LIGHT, 1 + 3) */
    " if (sun_hid || vRx.z > 3.5) return vec4(0.0, 0.0, 0.0, 1.0);\n"
    " SunP s = pc.fp.sh;\n"
    " RainD q = RainD(pc.rd);\n"
    " RainC rc = RainC(q.car);\n"
    " vec3 wp = s.cam.xyz + vec3(dot(pc.fp.w0.xyz, pe), dot(pc.fp.w1.xyz, pe), dot(pc.fp.w2.xyz, pe));\n"
    " float heat = 1.0 - vRx.y * rc.k.y;\n"
    " float wf = clamp(heat * min(2.0 * vRx.x, 1.0), 0.0, 2.0);\n"
    " vec4 wh = vec4(wp, 1.0);\n"
    " vec3 p = vec3(dot(rc.w2c[0], wh), dot(rc.w2c[1], wh), dot(rc.w2c[2], wh));\n"
    " float wet = clamp(wf * car_wet(rc, p), 0.0, 1.0);\n"
    " float cw = q.cls == 1u ? car_wipe(rc, p) : 1.0;\n"
    " wet *= cw;\n"
    " float dist = length(pe);\n"
    " bool rough = q.cls == 2u;\n"
    " bool drops = rc.d.y > 0.0 && rc.tx.x != 0u && dist < 30.0 && !rough && !(rc.d.z > 0.5 && q.cls == 1u);\n"
    /* the drops' exposure; their mask sat(4 a - 6 (1 - e k)), a and k at most 1, is 0 while e is 1/3 or less */
    " float e = 0.0;\n"
    " if (drops) {\n"
    "  e = min(2.0 * vRx.x, 1.0) * clamp(heat, 0.0, 1.0) * rc.d.y * clamp(10.0 * rc.d.x, 0.0, 1.0);\n"
    "  e *= cw;\n"
    "  if (e > 1.0 / 3.0) e *= wt_open(wp);\n"
    "  drops = e > 1.0 / 3.0;\n"
    " }\n"
    " if (wet <= 0.0 && !drops) return vec4(0.0, 0.0, 0.0, 1.0);\n"
    " vec3 v = normalize(-pe);\n"
    " vec3 n = normalize(ng);\n"
    /* the car's axes in the eye's space: the normal and the screen's gradients in the car's frame */
    " vec3 ax = pc.fp.w0.xyz * rc.w2c[0].x + pc.fp.w1.xyz * rc.w2c[0].y + pc.fp.w2.xyz * rc.w2c[0].z;\n"
    " vec3 ay = pc.fp.w0.xyz * rc.w2c[1].x + pc.fp.w1.xyz * rc.w2c[1].y + pc.fp.w2.xyz * rc.w2c[1].z;\n"
    " vec3 az = pc.fp.w0.xyz * rc.w2c[2].x + pc.fp.w1.xyz * rc.w2c[2].y + pc.fp.w2.xyz * rc.w2c[2].z;\n"
    " vec3 nc = vec3(dot(ax, n), dot(ay, n), dot(az, n));\n"
    " vec3 dx = vec3(dot(ax, ex), dot(ay, ex), dot(az, ex)), dy = vec3(dot(ax, ey), dot(ay, ey), dot(az, ey));\n"
    " float up = nc.y;\n"
    " vec2 hz = nc.xz / max(length(nc.xz), 1e-4);\n"
    /* the side's plane: across the normal's way, the two diagonals blended */
    " float w1 = abs(dot(hz, vec2(0.7071, 0.7071))), w2 = abs(dot(hz, vec2(0.7071, -0.7071)));\n"
    " float sb = smoothstep(0.3, 0.7, w1 / (w1 + w2 + 1e-4));\n"
    " vec3 sx = mix(ax + az, ax - az, sb) * 0.7071;\n"
    " float tb = clamp((up - 0.4) * 2.5, 0.0, 1.0);\n"
    " vec3 tT = mix(sx, ax, tb), tB = mix(-ay, az, tb);\n"
    /* the drops' mask and normal (the top's and the sides' maps in the turned frames) */
    " float m = 0.0;\n"
    " vec2 dn = vec2(0.0);\n"
    " if (drops) {\n"
    "  vec4 z0 = vec4(0.5, 0.5, 0.0, 0.0), dt = z0, ds = z0;\n"
    "  for (int k = 0; k < 2; k++) {\n"
    "   float wk = k == 0 ? 1.0 - rc.d.w : rc.d.w;\n"
    "   if (wk <= 0.0) continue;\n"
    "   vec2 cs = k == 0 ? rc.rot.xy : rc.rot.zw;\n"
    "   vec3 pr = vec3(p.x, cs.x * p.y - cs.y * p.z, cs.y * p.y + cs.x * p.z);\n"
    "   vec3 rx = vec3(dx.x, cs.x * dx.y - cs.y * dx.z, cs.y * dx.y + cs.x * dx.z);\n"
    "   vec3 ry = vec3(dy.x, cs.x * dy.y - cs.y * dy.z, cs.y * dy.y + cs.x * dy.z);\n"
    "   if (up > 0.4) dt += wk * (car_top(rc.tx.x, pr, rx, ry) - z0);\n"
    "   if (up < 0.8 && dist < 20.0) ds += wk * (car_sides(rc.tx.y, pr, rx, ry, 2.25, sb) - z0);\n"
    "  }\n"
    "  float ta = dt.a * clamp(1.0 - (dist - 20.0) / 10.0, 0.0, 1.0), sa = ds.b * clamp(1.0 - (dist - 14.0) / 6.0, 0.0, 1.0);\n"
    "  m = clamp(4.0 * mix(sa, ta, tb) - 6.0 * (1.0 - e * clamp(5.0 * up + 3.0, 0.0, 1.0)), 0.0, 1.0);\n"
    "  dn = (mix(ds.rg, dt.rg, tb) - 0.5) * 2.0;\n"
    " }\n"
    " float wm = max(wet, m);\n"
    " if (wm <= 0.0) return vec4(0.0, 0.0, 0.0, 1.0);\n"
    /* one surface: the film's normal, the drops' mixed in by their mask */
    " vec3 nf = n;\n"
    " if (wet > 0.0 && rc.tx.z != 0u) {\n"
    "  vec2 ft = car_tx(rc.tx.z, p.xz, dx.xz, dy.xz).rg;\n"
    "  vec2 fs = car_sides(rc.tx.z, p, dx, dy, 1.8, sb).rg;\n"
    "  vec2 fn = (mix(fs, ft, tb) - 0.5) * 1.5 * wet;\n"
    "  nf = normalize(n + fn.x * tT + fn.y * tB);\n"
    " }\n"
    " if (m > 0.0) nf = normalize(mix(nf, normalize(nf + dn.x * tT + dn.y * tB), m));\n"
    " float cv = max(dot(nf, v), 0.0);\n"
    " float F = 0.02 + 0.98 * pow(1.0 - cv, 5.0);\n"
    " vec3 r = reflect(-v, nf);\n"
    " float hr = dot(r, n), kb = 1.0;\n"
    " if (hr < 0.0) {\n"
    "  r -= 2.0 * hr * n;\n"
    "  kb = 0.04 + 0.96 * pow(1.0 + hr, 5.0);\n"
    " }\n"
    " vec3 env = pc.fp.fogc.rgb * 0.85;\n"
    " if (s.rf.x > 0.5) {\n"
    "  vec3 sk = car_far(rc, pe, r, env);\n"
    "  vec4 h = car_trace(rc, pe, r);\n"
    "  env = mix(sk, h.rgb, h.a);\n"
    " }\n"
    " float kr = wm * (rough ? 0.25 : 1.0) * F;\n"
    " float rs = max(dot(r, pc.fp.sun.xyz), 0.0);\n"
    " float glint = mix(pow(rs, 80.0) * 3.5 * wet * (rough ? 0.3 : 1.0), pow(rs, 250.0) * 10.0, m);\n"
    " return vec4((kr * env + glint * s.sc.rgb * sv) * kb, 1.0 - wm * (rough ? 0.7 : 0.35));\n"
    "}\n"
    "vec3 car_rain(vec3 c, vec3 pe, vec3 ng, float sv) {\n"
    " vec4 t = car_rain_terms(pe, ng, sv);\n"
    " return c * t.a + t.rgb;\n"
    "}\n";

static void put_sun_funcs(Src *s) {
    const char *at = sky_true_cloud_shadows_on() ? strstr(k_sun_funcs, k_cloud_one) : 0;
    if (g_text_rain) {
        /* the text with the rain on the cars: car_rain before sun_wet_in, its call at its head */
        size_t cap = sizeof(k_sun_funcs) + sizeof(k_cloud_disc) + sizeof(k_car_rain) + sizeof(k_wet_first_rain) + 64;
        char *text = malloc(cap), *head;
        if (!text) abort();
        if (at) snprintf(text, cap, "%.*s%s%s", (int)(at - k_sun_funcs), k_sun_funcs, k_cloud_disc, at + strlen(k_cloud_one));
        else snprintf(text, cap, "%s", k_sun_funcs);
        head = strstr(text, k_wet_head);
        if (!head || !text_swap(head, cap - (size_t)(head - text), k_wet_first, k_wet_first_rain) ||
            !text_swap(text, cap, k_wet_head, "@@")) abort();
        head = strstr(text, "@@");
        put(s, "%.*s", (int)(head - text), text);
        put(s, "%s%s%s", k_car_env, k_car_rain, k_wet_head);
        put(s, "%s", head + 2);
        free(text);
        return;
    }
    if (!at) {
        put(s, "%s", k_sun_funcs);
        return;
    }
    put(s, "%.*s", (int)(at - k_sun_funcs), k_sun_funcs);
    put(s, "%s", k_cloud_disc);
    put(s, "%s", at + strlen(k_cloud_one));
}

/* A program that reads the sun shadows: a game's program lit by the sun (per vertex or per pixel), while the port's
   choices that make them are on (made at the program's making: off, the program is the game's exactly). */
static int sun_reads(const GfxProgDesc *k) {
    if (k->f.sky || k->f.proj || k->f.shadow || !k->f.light || k->f.ambonly) return 0;
    return port_on(PORT_DYNAMIC_SHADOWS) || port_on(PORT_CLOUD_SHADOWS) || port_on(PORT_WET_TRACK_LOOK) || port_on(PORT_DIRECTIONAL_LIGHT) ||
           port_on(PORT_AMBIENT_OCCLUSION);
}

/* ~Directional Light or ~Ambient Occlusion in a lit program of the port's (k_dl_funcs). */
static int dl_reads(const GfxProgDesc *k) {
    return sun_reads(k) && (port_on(PORT_DIRECTIONAL_LIGHT) || port_on(PORT_AMBIENT_OCCLUSION)) && (k->f.light == 1 || k->f.light == 2);
}

/* ~Ambient Occlusion read by such a program. */
static int ao_reads(const GfxProgDesc *k) {
    return dl_reads(k) && port_on(PORT_AMBIENT_OCCLUSION);
}

/* ~Rain Car Wetness (docs/PORTING.md "Rain on the cars (the port's own, after a clean-room spec)") read by a lit
   program of the port's (not a mod's, not the animated men's): each vertex's exposure and heat fetched by its index
   (VkPush.p2: the part's RainD block, vk_frame.c vkg_rain_part), the car's block (RainC), car_rain in sun_wet. The
   choice read once a run; off, the program's text is the game's exactly. */
static int rain_reads(const GfxProgDesc *k) {
    static int on = -1;
    if (on < 0) on = port_on(PORT_RAIN_CAR_WET) ? 1 : 0;
    return on && !k->skin && sun_reads(k);
}

/* MatP's la (vk_frame.c vkg_prog_material): after the omni lights, else in op[0]'s place (a program without them). */
static const char *dl_la(const GfxProgDesc *k) {
    return k->f.omni ? "pc.mp.la" : "pc.mp.op[0]";
}

/* game/gfx.h gfx_prog_reads_wet: the port's program of a lit material (fragment_glsl's sun_wet), not a mod's shader
   (vk_hlsl.c: no wet look). */
int vk_prog_reads_wet(const GfxProgDesc *k) {
    return k && k->mod < 0 && sun_reads(k) && port_on(PORT_WET_TRACK_LOOK);
}

/* game/gfx.h gfx_prog_reads_rain (~Rain Car Wetness): 1 the program reads the rain on the cars itself (rain_reads: a
   lit program of the port's); 2 the backend draws it over each of its draws of a car's part (vk_frame.c RO: a mod's
   own shader, a program of the port's lit by no light); 0 not at all (the choice off, the animated men's programs, the
   basic program: no material of a car is drawn without a program at any ShaderLevel, matsurvey). */
int vk_prog_reads_rain(const GfxProgDesc *k) {
    if (!k || !port_on(PORT_RAIN_CAR_WET)) return 0;
    if (k->skin && k->mod < 0) return 0;
    return k->mod < 0 && rain_reads(k) ? 1 : 2;
}

/* A map the combination multiplies in (its digit next to a '*') read at another uv pair than the base map: a lightmap
   (game/port.h PORT_SHADOW_LIGHTMAPS). */
static int lightmap_stage(const GfxProgDesc *k, int t) {
    const char *c = k->f.combo;
    int i;
    if (t < RS_T1 || t > RS_T3 || k->f.lerp2 || k->uv[t] < 0 || k->uv[t] == k->uv[RS_T0]) return 0;
    for (i = 0; c[i]; i++) {
        if (c[i] != (char)('0' + t)) continue;
        if ((i > 0 && c[i - 1] == '*') || c[i + 1] == '*') return 1;
    }
    return 0;
}

/* The wet look's probe in the pixel program being written (fragment_glsl: a lit program that cuts nothing by its alpha,
   on a device with the pixel programs' stores): its define before the views' block, and the depth's test before the
   program (a program that stores runs for every fragment otherwise, the hidden ones too: its cost doubled the main
   view's in the rain; with no discard and no depth of its own, the test is the same before or after it). */
static int g_prelude_wetp;
/* The text being written reads the rain on the cars (rain_reads). */
static int g_prelude_rain;
/* ... and is the glass's water (glass_vertex_glsl): the blocks with their windscreen's words, no exposure passed */
static int g_prelude_glass;
/* ... and is the rain drawn over a part (rain_over_vertex_glsl): the part's block with its cover's words */
static int g_prelude_over;
/* The text being written is a program's HDR variant (~Tone Mapping, vk_tone.c): drawn into the world's picture of
   floating point, where nothing holds the colour to 1 any more but the program itself. */
static int g_hdr_text;

/* What every program shares: buffer references to the parameter blocks, the push constants, the bindless maps. */
static void prelude(Src *s, int fragment, int basic) {
    put(s, "#version 460\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_nonuniform_qualifier : require\n");
    if (g_prelude_rain && !basic) put(s, "#extension GL_EXT_buffer_reference_uvec2 : require\n");
    /* the sun's compared readings at level 0 (k_sun_funcs sun_pcf: textureLod of a shadow array) */
    if (fragment && !basic) put(s, "#extension GL_EXT_texture_shadow_lod : require\n");
    /* the wet look's probe (sun_wet, wst_put: its atomic minimum and store, which need the device's pixel stores) */
    if (fragment && !basic && g_prelude_wetp) put(s, "#define WETP 1\nlayout(early_fragment_tests) in;\n");
    if (basic) {
        put(s, "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer BasicP { mat4 P; vec4 color; vec4 light; vec4 amb; "
               "vec4 lcol; vec4 fog; vec4 fogc; };\n"
               "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Unused { vec4 x; };\n"
               "layout(push_constant) uniform PC { mat4 mv; BasicP bp; Unused unused; uint tex[8]; } pc;\n");
    } else {
        put(s, "%s", k_sun_block);
        put(s, "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FrameP { mat4 P; vec4 fog; vec4 sun; vec4 fogc; "
               "vec4 w0; vec4 w1; vec4 w2; SunP sh; };\n"
               "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MatP { vec4 amb; vec4 dif; vec4 spc; vec4 tint; "
               "vec4 kr; vec4 op[6]; vec4 oc[6]; vec4 on; vec4 la; };\n"
               "layout(push_constant) uniform PC { mat4 mv; FrameP fp; MatP mp; uint tex[8]%s; } pc;\n",
            g_prelude_rain ? "; uvec2 rd" : "");
        if (g_prelude_rain) {
            /* the rain on the cars: the car's block (game/gfx.h GfxRainCar), the part's (vk_frame.c vkg_rain_part); the
               glass's water (g_prelude_glass) reads their windscreen's words too */
            put(s, "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer RainC { vec4 w2c[3]; vec4 box; vec4 k; "
                   "vec4 d; vec4 rot; uvec4 tx; uint map[256]; vec4 g; uvec4 gx; vec4 wp[40]; };\n"
                   "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer RainD { uvec2 car; uint xt; uint first; "
                   "uint cls;%s };\n",
                g_prelude_glass  ? " uint gt; uint gfirst; uint gflags; uint gcopy;"
                : g_prelude_over ? " uint gt; uint gfirst; uint gflags; uint gcopy; uint ct; uint cf; float cref;"
                                 : "");
            if (fragment && !g_prelude_glass) put(s, "layout(location = 13) in vec3 vRx;\n");
            else if (!fragment)
                put(s, "layout(set = 0, binding = 0) uniform texture2D T2D[];\nlayout(set = 0, binding = 2) uniform sampler SMP[%d];\n" K_TABLE_INDEX,
                    VK_SAMPLERS);
        }
    }
    if (fragment) {
        put(s, "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
               "layout(set = 0, binding = 1) uniform textureCube TCUBE[];\n"
               "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n" K_TABLE_INDEX
               "vec4 tex2(uint u, vec2 uv) { uint t = pc.tex[u]; return texture(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), uv); }\n"
               "vec4 texc(uint u, vec3 d) { uint t = pc.tex[u]; return texture(samplerCube(TCUBE[TIX(t)], SMP[SIX(t)]), d); }\n",
               VK_SAMPLERS);
    }
}

/* Varying slot of a sampler's uv pair: two pairs per vec4 (as the console's programs). */
static void uv_slots(const GfxProgDesc *k, int slot[RS_COUNT], int *count) {
    int s, n = 0;
    for (s = 0; s < RS_COUNT; s++) {
        slot[s] = -1;
        if (s != RS_CUBE && k->uv[s] >= 0) slot[s] = n++;
    }
    *count = n;
}

static const char *pair(int slot) {
    static const char *const k[6] = {"vA.xy", "vA.zw", "vB.xy", "vB.zw", "vC.xy", "vC.zw"};
    return slot >= 0 && slot < 6 ? k[slot] : "vA.xy";
}

/* The headlights' projection (gfx.h GfxProgFeat.proj, spec_phares 6.5): the receiver's vertex as its own
   programs take it (the pipeline feeds the same arrays); the facing term sqrt(max(0, N.l)) as the colour, the projected
   coordinates divided by w per vertex, the base map at uv pair 0; out = projected map x facing x base map, alpha x the
   receiver's ambient alpha, no fog. Its block (mp) holds GfxProjParams in place of the material's. */
static void proj_prelude(Src *s, int fragment) {
    put(s, "#version 460\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_nonuniform_qualifier : require\n"
           "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FrameP { mat4 P; vec4 fog; vec4 sun; vec4 fogc; "
           "vec4 w0; vec4 w1; vec4 w2; };\n"
           "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer ProjP { mat4 T; vec4 L; vec4 k; };\n"
           "layout(push_constant) uniform PC { mat4 mv; FrameP fp; ProjP mp; uint tex[8]; } pc;\n");
    if (fragment) {
        put(s, "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
               "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n" K_TABLE_INDEX
               "vec4 tex2(uint u, vec2 uv) { uint t = pc.tex[u]; return texture(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), uv); }\n",
               VK_SAMPLERS);
    }
}

/* The beam as a light (gfx.h GfxProgFeat.proj 2, the port choice ~Beam Light): the frame's block with the sun
   shadows' (the wet look's wetness, puddles, eye's place), the projector's block with the lamps; the vertex gives the
   eye-space point, the normal and the scene's fog fraction (linear on the radial distance, as the materials' vertex
   shaders); the pixel runs the common text (game/shaders.c shader_proj_light_text), then, on a wet surface as sun_wet
   finds it, darkens the light as the wet look darkens the surface and adds what the water reflects of each of the two
   lamps toward the eye: Schlick's Fresnel of water, a normalized Blinn-Phong lobe from rough wet asphalt (60) to a
   puddle's mirror (2000). A car's surface (GfxProjParams.car, the block's k.z) as sun_wet takes it on a car: the rain's
   wetness only where the cars' cover map leaves it open (car_open, ~Rain Car Shelter), never the ground's water under
   it; until 26 November 2026 the ground's rule, which lit a closed cockpit's floor under the beams as a wet road. */
static void proj_light_prelude(Src *s, int fragment) {
    put(s, "#version 460\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_nonuniform_qualifier : require\n");
    if (fragment) put(s, "#extension GL_EXT_texture_shadow_lod : require\n");
    put(s, "%s", k_sun_block);
    put(s, "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FrameP { mat4 P; vec4 fog; vec4 sun; vec4 fogc; "
           "vec4 w0; vec4 w1; vec4 w2; SunP sh; };\n"
           "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer ProjP { mat4 T; vec4 L; vec4 k; vec4 lamp; vec4 up; "
           "vec4 fwd; vec4 col; vec4 dif; vec4 lamp2; vec4 spc; };\n"
           "layout(push_constant) uniform PC { mat4 mv; FrameP fp; ProjP mp; uint tex[8]; } pc;\n");
    if (fragment) {
        put(s, "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
               "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n" K_TABLE_INDEX
               "vec4 tex2(uint u, vec2 uv) { uint t = pc.tex[u]; return texture(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), uv); }\n",
               VK_SAMPLERS);
    }
}

static void proj_light_vertex_glsl(const GfxProgDesc *k, Src *s) {
    int i;
    proj_light_prelude(s, 0);
    put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n");
    for (i = 0; i < k->uv_sets && i < 4; i++) put(s, "layout(location = %d) in vec2 aUv%d;\n", 3 + i, i);
    if (k->tangents) put(s, "layout(location = 7) in vec3 aTan;\nlayout(location = 8) in vec3 aBin;\n");
    put(s, "layout(location = 0) out vec4 oA;\nlayout(location = 1) out vec3 oP;\nlayout(location = 2) out vec3 oN;\nlayout(location = 3) out float oF;\n"
           "layout(location = 4) out vec2 oS;\n"
           "void main() {\n"
           " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
           " gl_Position = pc.fp.P * pe;\n"
           " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
           " oP = pe.xyz;\n"
           " oN = (pc.mv * vec4(aNrm, 0.0)).xyz;\n"
           " float d = length(pe.xyz);\n"
           " vec4 vFog = pc.fp.fog;\n"
           " oF = vFog.w < 0.5 ? 1.0 : clamp((vFog.y - d) / max(vFog.y - vFog.x, 0.001), 0.0, 1.0);\n"
           " vec4 q = pc.mp.T * pe;\n"
           " oA = vec4(q.xy / q.w, aUv0);\n"
           " oS = aUv0;\n");
    /* the receiver's specular map's uv pair (the block's k.w) */
    for (i = 1; i < k->uv_sets && i < 4; i++) put(s, " if (pc.mp.k.w > %d.5) oS = aUv%d;\n", i - 1, i);
    put(s, "}\n");
}

static void proj_light_fragment_glsl(const GfxProgDesc *k, Src *s) {
    int unit[RS_COUNT];
    char *text;
    shader_prog_units(k, unit);
    proj_light_prelude(s, 1);
    put(s, "#define float2 vec2\n#define float3 vec3\n#define float4 vec4\n#define saturate(x) clamp((x), 0.0, 1.0)\n#define lerp mix\n"
           "#define rsqrt inversesqrt\n#define frac fract\n"
           "#define fLamp pc.mp.lamp\n#define fLamp2 pc.mp.lamp2\n#define fUp pc.mp.up\n#define fFwd pc.mp.fwd\n#define fCol pc.mp.col\n"
           "#define fAlb pc.mp.dif\n#define fA pc.mp.k.x\n#define fSpc pc.mp.spc\n");
    put_sun_funcs(s);
    put(s, "layout(location = 0) in vec4 vA;\nlayout(location = 1) in vec3 vP;\nlayout(location = 2) in vec3 vN;\nlayout(location = 3) in float vF;\n"
           "layout(location = 4) in vec2 vS;\n"
           "layout(location = 0) out vec4 outColor;\nvoid main() {\n"
           " vec4 t0 = tex2(%du, vA.zw);\n",
        unit[RS_T0]);
    if (k->test) put(s, " if (t0.a < pc.mp.k.y) discard;\n");
    put(s, "#define PROJ_T1(uv) tex2(%du, (uv))\n#define PROJ_SPEC(uv) tex2(%du, (uv))\n", unit[RS_T1], unit[RS_SPEC]);
    text = malloc(4096);
    if (!text) abort();
    shader_proj_light_text(text, 4096);
    put(s, "%s", text);
    free(text);
    put(s, " SunP sw = pc.fp.sh;\n"
           " if (sw.wt.w > 0.5) {\n"
           "  vec3 ng = cross(dFdx(vP), dFdy(vP));\n"
           "  float ngl = length(ng);\n"
           "  ng = ngl > 1e-12 ? ng / ngl : vec3(0.0, 0.0, 1.0);\n"
           "  if (dot(ng, vP) > 0.0) ng = -ng;\n"
           "  float up = dot(pc.fp.w1.xyz, ng);\n"
           "  float face = smoothstep(0.7, 0.92, up);\n"
           "  if (face > 0.0) {\n"
           "   vec3 wp = sw.cam.xyz + vec3(dot(pc.fp.w0.xyz, vP), dot(pc.fp.w1.xyz, vP), dot(pc.fp.w2.xyz, vP));\n"
           "   vec3 wd = wt_at(wp);\n"
           "   float gw = sw.wt.x;\n"
           "   if (sw.ds.x > 0.5) { float sv2 = wt_surf(wp.xz); gw = sv2 >= 0.0 ? sv2 : sw.ds.y; }\n"
           "   bool onCar = pc.mp.k.z > 0.5 && sw.cv.z > 0.0;\n"
           "   float wet = onCar ? sw.wt.x * wt_open(wp) * car_open(wp, 0.01, 0.71 * sqrt(max(1.0 - up * up, 0.0)) / up) * face\n"
           "                     : max(gw, wd.y * wd.z) * face * wt_open(wp);\n"
           "   float pud = onCar ? 0.0 : wd.x * wd.z * face;\n"
           "   float water = max(wet, pud);\n"
           "   if (water > 0.0) {\n"
           "    o.rgb *= 1.0 - 0.3 * wet - 0.45 * pud;\n"
           "    vec3 v = normalize(-vP);\n"
           "    vec3 nw = normalize(mix(ng, pc.fp.w1.xyz, pud));\n"
           "    float e = mix(60.0, 2000.0, pud);\n"
           "    vec3 hv = normalize(bL0 + v);\n"
           "    float F = 0.02 + 0.98 * pow(1.0 - max(dot(hv, v), 0.0), 5.0);\n"
           "    vec3 xs = bE0 * (max(dot(nw, bL0), 0.0) * F * (e + 8.0) * 0.125 * pow(max(dot(nw, hv), 0.0), e));\n"
           "    hv = normalize(bL1 + v);\n"
           "    F = 0.02 + 0.98 * pow(1.0 - max(dot(hv, v), 0.0), 5.0);\n"
           "    xs += bE1 * (max(dot(nw, bL1), 0.0) * F * (e + 8.0) * 0.125 * pow(max(dot(nw, hv), 0.0), e));\n"
           "    o.rgb += (1.0 - exp(-xs)) * (water * vF);\n"
           "   }\n"
           "  }\n"
           " }\n"
           " outColor = o;\n}\n");
}

static void proj_vertex_glsl(const GfxProgDesc *k, Src *s) {
    int i;
    if (k->f.proj == 2) {
        proj_light_vertex_glsl(k, s);
        return;
    }
    proj_prelude(s, 0);
    put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n");
    for (i = 0; i < k->uv_sets && i < 4; i++) put(s, "layout(location = %d) in vec2 aUv%d;\n", 3 + i, i);
    if (k->tangents) put(s, "layout(location = 7) in vec3 aTan;\nlayout(location = 8) in vec3 aBin;\n");
    put(s, "layout(location = 0) out vec4 oCol;\nlayout(location = 1) out vec4 oA;\n"
           "void main() {\n"
           " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
           " gl_Position = pc.fp.P * pe;\n"
           " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
           " vec3 n = normalize((pc.mv * vec4(aNrm, 0.0)).xyz);\n"
           " float c = sqrt(clamp(dot(n, pc.mp.L.xyz), 0.0, 1.0));\n"
           " oCol = vec4(c);\n"
           " vec4 q = pc.mp.T * pe;\n"
           " oA = vec4(q.xy / q.w, aUv0);\n"
           "}\n");
}

static void proj_fragment_glsl(const GfxProgDesc *k, Src *s) {
    int unit[RS_COUNT];
    if (k->f.proj == 2) {
        proj_light_fragment_glsl(k, s);
        return;
    }
    shader_prog_units(k, unit);
    proj_prelude(s, 1);
    put(s, "layout(location = 0) in vec4 vCol;\nlayout(location = 1) in vec4 vA;\n"
           "layout(location = 0) out vec4 outColor;\nvoid main() {\n"
           " vec4 b = tex2(%du, vA.zw);\n",
        unit[RS_T0]);
    if (k->test) put(s, " if (b.a < pc.mp.k.y) discard;\n");
    put(s, " vec4 o = tex2(%du, vA.xy) * vCol * b;\n"
           " o.a *= pc.mp.k.x;\n"
           " outColor = o;\n}\n",
        unit[RS_T1]);
}

/* A shadow's projection (gfx.h GfxProgFeat.shadow, spec_ombres 6.4, 6.5): only the receiver's position is
   read (the pipeline feeds the receiver's own arrays). The map's coordinates and the blot's, divided by w per vertex;
   the scene's fog on the radial distance, per vertex; the eye-space position for the fixed receivers' tests, made per
   pixel on the triangle's own plane (its normal from the position's derivatives, turned to the eye). The pixel: the
   coverage (the map's alpha, the mean of 5 readings in a cross with the blur) clamped to the map's cell, times the
   strength; with the blot, the game's mix. Its block (mp) holds GfxShadowParams in place of the material's. */
static void shadow_prelude(Src *s, int fragment) {
    put(s, "#version 460\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_nonuniform_qualifier : require\n"
           "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FrameP { mat4 P; vec4 fog; vec4 sun; vec4 fogc; "
           "vec4 w0; vec4 w1; vec4 w2; };\n"
           "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer ShadowP { mat4 T; mat4 A; vec4 rect; vec4 k; vec4 L; "
           "vec4 C; };\n"
           "layout(push_constant) uniform PC { mat4 mv; FrameP fp; ShadowP mp; uint tex[8]; } pc;\n");
    if (fragment) {
        put(s, "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
               "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n" K_TABLE_INDEX
               "vec4 tex2(uint u, vec2 uv) { uint t = pc.tex[u]; return texture(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), uv); }\n",
            VK_SAMPLERS);
    }
}

static void shadow_vertex_glsl(const GfxProgDesc *k, Src *s) {
    shadow_prelude(s, 0);
    put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n"
           "layout(location = 3) in vec2 aUv0;\n"
           "layout(location = 0) out vec4 oA;\nlayout(location = 1) out float oF;\nlayout(location = 2) out vec3 oE;\n"
           "void main() {\n"
           " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
           " gl_Position = pc.fp.P * pe;\n"
           " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
           " oE = pe.xyz;\n"
           " vec4 vFog = pc.fp.fog;\n"
           " float d = length(pe.xyz);\n"
           " float fl = clamp((vFog.y - d) / max(vFog.y - vFog.x, 0.001), 0.0, 1.0);\n"
           " float fe = exp(-vFog.z * d);\n"
           " float fq = exp(-(vFog.z * d) * (vFog.z * d));\n"
           " oF = vFog.w < 0.5 ? 1.0 : (vFog.w < 1.5 ? fl : (vFog.w < 2.5 ? fe : fq));\n"
           " vec4 q = pc.mp.T * pe;\n");
    if (k->f.shadow == 2) put(s, " vec4 q2 = pc.mp.A * pe;\n oA = vec4(q.xy / q.w, q2.xy / q2.w);\n}\n");
    else put(s, " oA = vec4(q.xy / q.w, 0.0, 0.0);\n}\n");
}

static void shadow_fragment_glsl(const GfxProgDesc *k, Src *s) {
    int unit[RS_COUNT];
    shader_prog_units(k, unit);
    shadow_prelude(s, 1);
    put(s, "layout(location = 0) in vec4 vA;\nlayout(location = 1) in float vF;\nlayout(location = 2) in vec3 vE;\n"
           "layout(location = 0) out vec4 outColor;\nvoid main() {\n"
           " vec3 n = cross(dFdx(vE), dFdy(vE));\n"
           " if (dot(n, vE) > 0.0) n = -n;\n"
           " float zl = -dot(vE - pc.mp.C.xyz, pc.mp.L.xyz);\n"
           " float g = step(-0.087156 * length(n), dot(n, pc.mp.L.xyz)) * step(0.0, dot(n, pc.mp.C.xyz - vE)) * step(-2.5 * pc.mp.C.w, zl) * "
           "step(zl, 150.0 * pc.mp.C.w);\n"
           " g = max(g, 1.0 - pc.mp.L.w);\n"
           " vec4 r = pc.mp.rect;\n"
           " float c = tex2(%du, clamp(vA.xy, r.xy, r.zw)).a;\n",
        unit[RS_T0]);
    if (k->f.blur) {
        put(s, " vec2 st = pc.mp.k.zw;\n"
               " c += tex2(%du, clamp(vA.xy - vec2(0.0, st.y), r.xy, r.zw)).a;\n"
               " c += tex2(%du, clamp(vA.xy - vec2(st.x, 0.0), r.xy, r.zw)).a;\n"
               " c += tex2(%du, clamp(vA.xy + vec2(st.x, 0.0), r.xy, r.zw)).a;\n"
               " c += tex2(%du, clamp(vA.xy + vec2(0.0, st.y), r.xy, r.zw)).a;\n"
               " c *= 0.2;\n",
            unit[RS_T0], unit[RS_T0], unit[RS_T0], unit[RS_T0]);
    }
    put(s, " float a = c * pc.mp.k.x;\n vec3 rgb = vec3(0.0);\n");
    if (k->f.shadow == 2) {
        put(s, " vec4 b = tex2(%du, vA.zw) * pc.mp.k.y;\n"
               " a = clamp(a * (1.0 - b.a) + b.a, 0.0, 1.0);\n"
               " rgb = clamp(b.rgb, 0.0, 1.0);\n",
            unit[RS_T1]);
    }
    put(s, " outColor = vec4(mix(pc.fp.fogc.rgb, rgb, vF), a * g);\n}\n");
}

/* A long text appended whole (put grows by 1 KiB steps only). */
static void put_text(Src *s, const char *text) {
    size_t n = strlen(text);
    if (s->n + n + 1 > s->cap) {
        while (s->n + n + 1 > s->cap) s->cap = s->cap ? s->cap * 2 : 8192;
        s->p = realloc(s->p, s->cap);
        if (!s->p) abort();
    }
    memcpy(s->p + s->n, text, n + 1);
    s->n += n;
}

/* The port's dynamic sky (gfx.h GfxProgFeat.sky, game/sky.h): the dome's position only; the pixel computes the
   sky of its direction by the common text (game/sky.c sky_program_text, CG syntax mapped here), its block (mp) holding
   GfxSkyParams' rows, the noise atlas on unit 0 read at level 0 (the march's reads are in loops). The light sky (kind 8,
   ~Light Sky: the console's, off on the PC) is drawn as the dome (kind 1), its table on unit 0. */
static void sky_prelude(Src *s, int fragment) {
    put(s, "#version 460\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_nonuniform_qualifier : require\n");
    put(s, "%s", k_sun_block);
    put(s, "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FrameP { mat4 P; vec4 fog; vec4 sun; vec4 fogc; "
           "vec4 w0; vec4 w1; vec4 w2; SunP sh; };\n"
           "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer SkyP { vec4 v[%d]; };\n"
           "layout(push_constant) uniform PC { mat4 mv; FrameP fp; SkyP mp; uint tex[8]; } pc;\n",
        GFX_SKY_ROWS);
    if (fragment) {
        put(s, "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
               "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n" K_TABLE_INDEX
               "vec4 texl(uint u, vec2 uv) { uint t = pc.tex[u]; return textureLod(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), uv, 0.0); }\n",
            VK_SAMPLERS);
    }
}

static void sky_vertex_glsl(Src *s, int kind) {
    sky_prelude(s, 0);
    if (kind == 4) {
        /* the port's rain: a cylinder about the eye, its point passed */
        put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n"
               "layout(location = 3) in vec2 aUv0;\n"
               "layout(location = 0) out vec3 oE;\n"
               "void main() {\n"
               " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
               " gl_Position = pc.fp.P * pe;\n"
               " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
               " oE = aPos;\n"
               "}\n");
        return;
    }
    if (kind == 5) {
        /* the splashes and the spray (game/splash.c): quads in the world, their corner's uv and their time (oE), their
           numbers (the normal's y and z, the uv pairs 1 to 3) and their light (the colour: its bytes blue, green, red,
           alpha as every vertex colour of gfx.h, D3DCOLOR's, so read .zyxw as the meshes' programs do; until 27
           November 2026 read as they came, the splashes' and the spray's red and blue swapped: a bluish daylight drew
           them warm, a tail lamp's red blue), passed flat */
        put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n"
               "layout(location = 3) in vec2 aUv0;\nlayout(location = 4) in vec2 aUv1;\nlayout(location = 5) in vec2 aUv2;\n"
               "layout(location = 6) in vec2 aUv3;\n"
               "layout(location = 0) out vec3 oE;\nlayout(location = 1) flat out vec4 oK;\nlayout(location = 2) flat out vec4 oQ;\n"
               "layout(location = 3) flat out vec4 oC;\n"
               "void main() {\n"
               " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
               " gl_Position = pc.fp.P * pe;\n"
               " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
               " oE = vec3(aUv0, aNrm.x);\n"
               " oK = vec4(aNrm.y, aNrm.z, aUv1);\n"
               " oQ = vec4(aUv2, aUv3);\n"
               " oC = aCol.zyxw;\n"
               "}\n");
        return;
    }
    if (kind == 9) {
        /* the drops on the lens (~Rain Lens Drops, game/rainfx_lens.c): a quad a drop, its corners in the view's -1..1 and
           its water's height (the position), its corner in the drop (uv), its centre and radius (the normal), passed
           flat with the height */
        put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n"
               "layout(location = 3) in vec2 aUv0;\n"
               "layout(location = 0) out vec3 oE;\nlayout(location = 1) flat out vec4 oK;\nlayout(location = 2) flat out vec4 oQ;\n"
               "layout(location = 3) flat out vec4 oC;\n"
               "void main() {\n"
               " gl_Position = vec4(aPos.xy, 0.5, 1.0);\n"
               " oE = vec3(aUv0, 0.0);\n"
               " oK = vec4(aNrm, aPos.z);\n"
               " oQ = vec4(0.0);\n"
               " oC = aCol.zyxw;\n"
               "}\n");
        return;
    }
    if (kind == 11) {
        /* the drops leaving the cars (~Rain Car Drips, game/rainfx_drips.c): quads in the world, their corner in the quad
           (uv), their numbers (the normal: the shape, the streak's half length or the ring's radius, the alpha), the
           glint's place, the fog's keep and the drop's own value (the colour's bytes, read .zyxw as every vertex colour of
           gfx.h), passed flat */
        put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n"
               "layout(location = 3) in vec2 aUv0;\n"
               "layout(location = 0) out vec3 oE;\nlayout(location = 1) flat out vec4 oK;\nlayout(location = 2) flat out vec4 oQ;\n"
               "layout(location = 3) flat out vec4 oC;\n"
               "void main() {\n"
               " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
               " gl_Position = pc.fp.P * pe;\n"
               " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
               " oE = vec3(aUv0, 0.0);\n"
               " oK = vec4(aNrm, 0.0);\n"
               " oQ = vec4(0.0);\n"
               " oC = aCol.zyxw;\n"
               "}\n");
        return;
    }
    if (kind >= 2 && kind != 8) {
        /* the clouds' shadow map, the drops on the screen, the drops on the mirror (kind 10): a quad over the target, its
           corners -1..1 (the drops' at the depth of row 21: a closed car's cabin, game/sky.c sky_cabin) */
        put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n"
               "layout(location = 3) in vec2 aUv0;\n"
               "layout(location = 0) out vec3 oE;\n"
               "void main() {\n"
               " gl_Position = vec4(aPos.xy, %s, 1.0);\n", kind == 3 ? "pc.mp.v[21].x" : "0.5");
        put(s, ""
               " oE = aPos;\n"
               "}\n");
        return;
    }
    put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n"
           "layout(location = 3) in vec2 aUv0;\n"
           "layout(location = 0) out vec3 oE;\n"
           "void main() {\n"
           " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
           " gl_Position = pc.fp.P * pe;\n"
           " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
           " oE = pe.xyz;\n"
           "}\n");
}

static void sky_fragment_glsl(Src *s, int kind) {
    char *text = malloc(65536);
    if (!text) abort();
    sky_prelude(s, 1);
    if (g_hdr_text) put(s, "%s", vk_tone_defines());
    put(s, "#define float2 vec2\n#define float3 vec3\n#define float4 vec4\n#define saturate(x) clamp((x), 0.0, 1.0)\n#define lerp mix\n"
           "#define frac fract\n#define atan2(y, x) atan((y), (x))\n#define ddx dFdx\n#define ddy dFdy\n"
           "#define SKY_ROW(i) pc.mp.v[i]\n#define SKY_TEX(uv) texl(0u, (uv))\n#define SKY_MAP(uv) texl(1u, (uv))\n#define SKY_FOG pc.fp.fog\n#define fFog pc.fp.fogc.rgb\n"
           "#define fW0 pc.fp.w0.xyz\n#define fW1 pc.fp.w1.xyz\n#define fW2 pc.fp.w2.xyz\n#define SKY_SHELTER(p) (wt_open(p) * car_open(p, 0.05, 0.0))\n"
           "#define SKY_WATER(xz) sky_water(xz)\n"
           "#define SKY_DEPTH_HERE() texelFetch(sampler2D(T2D[TIX(pc.tex[0])], SMP[SIX(pc.tex[0])]), ivec2(gl_FragCoord.xy), 0).r\n"
           "layout(location = 0) in vec3 vE;\nlayout(location = 0) out vec4 outColor;\n");
    /* the splashes' numbers (game/splash.c, kind 5), the drops' on the lens (game/rainfx_lens.c, kind 9), the cars' drips'
       (game/rainfx_drips.c, kind 11) */
    if (kind == 5 || kind == 9 || kind == 11) put(s, "layout(location = 1) flat in vec4 vK;\nlayout(location = 2) flat in vec4 vQ;\nlayout(location = 3) flat in vec4 vC;\n");
    /* ~Rain Shelter and ~Rain Car Shelter: the roofs and the cars' cover map of the views' block (game/sky.h
       SKY_SHELTER: a point of the rain or of the veil under a car's surface 5 cm or more above it takes none); the water's
       map of the splashes' veil (SKY_WATER) */
    put(s, "%s%s%s", K_SHELTER, K_CAR_SHELTER, K_SKY_WATER);
    sky_program_text(0, text, 65536);
    put_text(s, text);
    put(s, "void main() {\n");
    sky_program_text(kind >= 2 ? kind : 1, text, 65536);
    put_text(s, text);
    if (g_hdr_text) put(s, " o.rgb = rfv_hdr_dither(o.rgb);\n");
    put(s, " outColor = o;\n}\n");
    free(text);
}

/* The names of the program text rfvita writes once for both machines (shader_vertex_body, shader_pixel_body: CG
   syntax) mapped to GLSL and to this backend's parameter blocks. */
static void shared_names(Src *s, int fragment) {
    put(s, "#define float2 vec2\n#define float3 vec3\n#define float4 vec4\n#define saturate(x) clamp((x), 0.0, 1.0)\n#define lerp mix\n"
           "#define rsqrt inversesqrt\n");
    if (fragment) {
        put(s, "#define fAmb pc.mp.amb\n#define fDif pc.mp.dif.rgb\n#define fSun pc.fp.sun.xyz\n#define fSpc pc.mp.spc\n#define fKk pc.mp.kr.x\n"
               "#define fRef pc.mp.kr.y\n#define fKz pc.mp.kr.z\n#define fFog pc.fp.fogc.rgb\n#define fTint pc.mp.tint\n#define fW0 pc.fp.w0.xyz\n"
               "#define fW1 pc.fp.w1.xyz\n#define fW2 pc.fp.w2.xyz\n");
    } else {
        int i;
        put(s, "#define vSun pc.fp.sun.xyz\n#define vAmb pc.mp.amb\n#define vDif pc.mp.dif.rgb\n#define vSpc pc.mp.spc\n#define vFog pc.fp.fog\n"
               "#define vFogM pc.fp.sun.w\n#define vOn pc.mp.on.x\n");
        for (i = 0; i < GFX_OMNI_MAX; i++) put(s, "#define vOp%d pc.mp.op[%d]\n#define vOc%d pc.mp.oc[%d]\n", i, i, i, i);
    }
}

/* The fifth and sixth varyings' names (game/gfx.h GfxProgNeeds). */
static const char *slot5(const GfxProgNeeds *n) {
    return n->tframe ? "vT" : n->tlight ? "vL" : n->vh ? "vH" : n->vs ? "vS" : 0;
}

static const char *slot6(const GfxProgNeeds *n) {
    return n->tframe ? "vBn" : n->et ? "vEt" : n->vr ? "vR" : 0;
}

/* The animated pit crew (game/gfx.h GfxProgDesc.skin): the palette by its address after the push block's other members
   (VkPush.p2), 3 rows a joint; the joints and weights at locations 9 and 10. */
static void skin_prelude(Src *s) {
    put(s, "#version 460\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_nonuniform_qualifier : require\n");
    put(s, "%s", k_sun_block);
    put(s, "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FrameP { mat4 P; vec4 fog; vec4 sun; vec4 fogc; "
           "vec4 w0; vec4 w1; vec4 w2; SunP sh; };\n"
           "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MatP { vec4 amb; vec4 dif; vec4 spc; vec4 tint; "
           "vec4 kr; vec4 op[6]; vec4 oc[6]; vec4 on; vec4 la; };\n"
           "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer BoneP { vec4 b[]; };\n"
           "layout(push_constant) uniform PC { mat4 mv; FrameP fp; MatP mp; uint tex[8]; BoneP bones; } pc;\n"
           "#define vBone pc.bones.b\n#define SKIN_ROW(j) (int((j) + 0.5) * 3)\n"
           "layout(location = 9) in vec4 aJnt;\nlayout(location = 10) in vec4 aWgt;\n");
}

/* The vertex program of a family: declarations here, what it computes in game/shaders.c (shader_vertex_body). */
static void vertex_glsl(const GfxProgDesc *k, Src *s) {
    int slot[RS_COUNT], n, i;
    GfxProgNeeds nd;
    char *text;
    if (k->f.proj) {
        proj_vertex_glsl(k, s);
        return;
    }
    if (k->f.shadow) {
        shadow_vertex_glsl(k, s);
        return;
    }
    if (k->f.sky) {
        sky_vertex_glsl(s, k->f.sky);
        return;
    }
    shader_prog_needs(k, &nd);
    uv_slots(k, slot, &n);
    if (k->skin) {
        skin_prelude(s);
    } else {
        g_prelude_rain = rain_reads(k);
        prelude(s, 0, 0);
        g_prelude_rain = 0;
    }
    shared_names(s, 0);
    if (dl_reads(k) && k->f.light == 1) put(s, "%s", k_dl_funcs);
    put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 1) in vec3 aNrm;\nlayout(location = 2) in vec4 aCol;\n");
    for (i = 0; i < k->uv_sets && i < 4; i++) put(s, "layout(location = %d) in vec2 aUv%d;\n", 3 + i, i);
    if (k->tangents) put(s, "layout(location = 7) in vec3 aTan;\nlayout(location = 8) in vec3 aBin;\n");
    put(s, "layout(location = 0) out vec4 oCol;\nlayout(location = 1) out vec4 oN;\n");
    if (n > 0) put(s, "layout(location = 2) out vec4 oA;\n");
    if (n > 2) put(s, "layout(location = 3) out vec4 oB;\n");
    if (n > 4) put(s, "layout(location = 4) out vec4 oC;\n");
    if (nd.e) put(s, "layout(location = 5) out vec3 oE;\n");
    if (slot5(&nd)) put(s, "layout(location = 6) out vec3 o5;\n");
    if (slot6(&nd)) put(s, "layout(location = 7) out vec3 o6;\n");
    if (k->f.omni == 1) put(s, "layout(location = 8) out vec4 oO;\n");
    if (sun_reads(k)) {
        /* the port's sun shadows: the eye-space point, the DX7 colour without the sun (game/shaders.c
           shader_vertex_shade_body) */
        put(s, "layout(location = 9) out vec3 oSh;\n");
        if (k->f.light == 1) put(s, "layout(location = 10) out vec4 oColS;\n");
        if (k->f.light == 1 && ao_reads(k)) put(s, "layout(location = 11) out vec3 oAoS;\nlayout(location = 12) out vec3 oAoL;\n");
    }
    if (rain_reads(k)) put(s, "layout(location = 13) out vec3 oRx;\n");
    put(s, "void main() {\n");
    if (k->skin) {
        /* the position and the normal carried by the palette first (game/shaders.c shader_skin_body), then as any
           program */
        text = malloc(4096);
        if (!text) abort();
        shader_skin_body(text, 4096);
        put(s, "%s", text);
        free(text);
        put(s, " vec4 pe = pc.mv * vec4(sp, 1.0);\n"
               " gl_Position = pc.fp.P * pe;\n"
               " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
               " vec3 nr = (pc.mv * vec4(sn, 0.0)).xyz;\n");
    } else {
        put(s, " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
               " gl_Position = pc.fp.P * pe;\n"
               " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
               " vec3 nr = (pc.mv * vec4(aNrm, 0.0)).xyz;\n");
    }
    if (k->tangents) put(s, " vec3 tg = (pc.mv * vec4(aTan, 0.0)).xyz;\n vec3 bn = (pc.mv * vec4(aBin, 0.0)).xyz;\n");
    put(s, " vec4 col = aCol.zyxw;\n");
    if (sun_reads(k)) put(s, " vec4 colIn = col;\n oSh = pe.xyz;\n");
    if (dl_reads(k) && k->f.light == 1) {
        /* ~Directional Light (k_dl_funcs) lit per vertex: the sky's light at the normal, the game's terms made of it
           (the sun's share at the pixel mixes the colours with and without the sun, vColS) */
        put(s, " vec3 DLS = dl_sky(nr, %s.rgb, 1.0);\n vec4 AMBV = dl_amb(pc.mp.amb, %s.rgb, DLS, 1.0);\n", dl_la(k), dl_la(k));
        put(s, "#undef vAmb\n#define vAmb AMBV\n#undef vDif\n#define vDif dl_dif(pc.mp.dif.rgb, DLS, dot(nr, vSun), 1.0)\n");
        if (ao_reads(k)) {
            /* ~Ambient Occlusion at the pixel (k_dl_funcs): what the colour without the sun and the one with it lose
               when the sky is hidden (its share 1 - aop), the vertex's colour times the sky's part of each (in the
               display's values: the sky's light alone, its step under the sun's) */
            put(s, " vec3 DLL = dl_lin(pc.mp.dif.rgb) * pc.fp.sh.dl.yzw * clamp(dot(nr, vSun), 0.0, 1.0);\n"
                   " oAoS = colIn.rgb * mix(%s.rgb, dl_enc(DLS), pc.fp.sh.dl.x);\n"
                   " oAoL = colIn.rgb * mix(%s.rgb, dl_enc(DLS + DLL) - dl_enc(DLL), pc.fp.sh.dl.x);\n",
                dl_la(k), dl_la(k));
        }
    }
    text = malloc(16384);
    if (!text) abort();
    shader_vertex_body(k, text, 16384);
    put(s, "%s", text);
    if (sun_reads(k)) {
        shader_vertex_shade_body(k, text, 16384);
        put(s, "%s", text);
    }
    free(text);
    for (i = 0; i < 3; i++) {
        static const char *const out[3] = {"oA", "oB", "oC"};
        int a = -1, b = -1, ss;
        if (n <= i * 2) break;
        for (ss = 0; ss < RS_COUNT; ss++) {
            if (slot[ss] == i * 2) a = k->uv[ss];
            if (slot[ss] == i * 2 + 1) b = k->uv[ss];
        }
        if (b >= 0) put(s, " %s = vec4(aUv%d, aUv%d);\n", out[i], a, b);
        else put(s, " %s = vec4(aUv%d, 0.0, 0.0);\n", out[i], a);
    }
    if (rain_reads(k)) {
        /* the rain on the cars: the vertex's exposure (0..127 on 0..1) and heat from the part's texture, 1024 vertices a row,
           and 1 + its surface's class (0: not a car's part with them) */
        put(s, " oRx = vec3(0.0);\n"
               " if (pc.rd != uvec2(0u)) {\n"
               "  RainD q = RainD(pc.rd);\n"
               "  uint i = q.first + uint(gl_VertexIndex);\n"
               "  vec4 e = texelFetch(sampler2D(T2D[TIX(q.xt)], SMP[SIX(q.xt)]), ivec2(int(i & 1023u), int(i >> 10u)), 0);\n"
               "  oRx = vec3(min(e.r * (255.0 / 127.0), 1.0), e.g, 1.0 + float(q.cls));\n"
               " }\n");
    }
    put(s, "}\n");
}

/* The pixel program of a family: the maps read here, what it computes in game/shaders.c (shader_pixel_body), then what
   Direct3D 9 does after the pixel shader (the colour held to 0..1, the fog, the port's tint, the alpha test). */
static void fragment_glsl(const GfxProgDesc *k, Src *s) {
    int slot[RS_COUNT], n, t, unit[RS_COUNT], sun, dx7;
    GfxProgNeeds nd;
    const char *s5, *s6;
    char *text;
    if (k->f.proj) {
        proj_fragment_glsl(k, s);
        return;
    }
    if (k->f.shadow) {
        shadow_fragment_glsl(k, s);
        return;
    }
    if (k->f.sky) {
        sky_fragment_glsl(s, k->f.sky);
        return;
    }
    shader_prog_needs(k, &nd);
    s5 = slot5(&nd);
    s6 = slot6(&nd);
    uv_slots(k, slot, &n);
    shader_prog_units(k, unit);
    g_prelude_wetp = VC.frag_atomics && sun_reads(k) && !k->test;
    g_prelude_rain = rain_reads(k);
    prelude(s, 1, 0);
    g_prelude_wetp = 0;
    g_prelude_rain = 0;
    if (g_hdr_text) put(s, "%s", vk_tone_defines());
    shared_names(s, 1);
    sun = sun_reads(k);
    dx7 = sun && k->f.light == 1;
    if (sun) {
        g_text_rain = rain_reads(k);
        put_sun_funcs(s);
        g_text_rain = 0;
        if (dl_reads(k)) put(s, "%s", k_dl_funcs);
        if (ao_reads(k)) put(s, "%s", k_ao_read);
        if (k->f.light == 2) {
            /* the sun's light and its specular times its share at the pixel */
            put(s, "#undef fDif\n#define fDif (pc.mp.dif.rgb * SUNV)\n#undef fSpc\n#define fSpc vec4(pc.mp.spc.rgb * SUNV, pc.mp.spc.a)\n");
        }
    }
    put(s, "layout(location = 0) in vec4 %s;\nlayout(location = 1) in vec4 vN;\n", dx7 ? "vCol0" : "vCol");
    if (n > 0) put(s, "layout(location = 2) in vec4 vA;\n");
    if (n > 2) put(s, "layout(location = 3) in vec4 vB;\n");
    if (n > 4) put(s, "layout(location = 4) in vec4 vC;\n");
    if (nd.e) put(s, "layout(location = 5) in vec3 vE;\n");
    if (s5) put(s, "layout(location = 6) in vec3 %s%s;\n", s5, dx7 && nd.vs ? "0" : "");
    if (s6) put(s, "layout(location = 7) in vec3 %s;\n", s6);
    if (k->f.omni == 1) put(s, "layout(location = 8) in vec4 vO;\n");
    if (sun) put(s, "layout(location = 9) in vec3 vSh;\n");
    if (dx7) put(s, "layout(location = 10) in vec4 vColS;\n");
    if (dx7 && ao_reads(k)) put(s, "layout(location = 11) in vec3 vAoS;\nlayout(location = 12) in vec3 vAoL;\n");
    put(s, "layout(location = 0) out vec4 outColor;\nvoid main() {\n");
    if (sun) {
        put(s, " vec3 SUNN;\n float SUNV = sun_term(vSh, SUNN);\n");
        /* DX7: the colour lit per vertex between the one without the sun and the one with it; its specular too */
        if (dx7) put(s, " vec4 vCol = mix(vColS, vCol0, SUNV);\n");
        /* ~Ambient Occlusion lit per vertex: the sky's part the pixel does not see taken off */
        if (dx7 && ao_reads(k)) put(s, " vCol.rgb = max(vCol.rgb - (1.0 - pow(dl_ao(), 1.0 / 2.2)) * mix(vAoS, vAoL, SUNV), vec3(0.0));\n");
        if (dx7 && nd.vs) put(s, " vec3 vS = vS0 * SUNV;\n");
        if (dl_reads(k) && k->f.light == 2) {
            /* ~Directional Light (k_dl_funcs): the sky's light at the vertex normal, the game's terms made of it */
            put(s, " float DLA = %s;\n vec3 DLS = dl_sky(vN.xyz, %s.rgb, DLA);\n vec4 AMBV = dl_amb(pc.mp.amb, %s.rgb, DLS, pow(DLA, 1.0 / 2.2));\n",
                ao_reads(k) ? "dl_ao()" : "1.0", dl_la(k), dl_la(k));
            put(s, "#undef fAmb\n#define fAmb AMBV\n#undef fDif\n#define fDif dl_dif(pc.mp.dif.rgb, DLS, %s, SUNV)\n", shader_pixel_nl(&k->f));
        }
    }
    for (t = 0; t <= RS_BUMP; t++) {
        if (k->uv[t] >= 0) put(s, " vec4 t%d = tex2(%du, %s);\n", t, unit[t], pair(slot[t]));
        else put(s, " vec4 t%d = %s;\n", t, t == RS_BUMP ? "vec4(0.5, 0.5, 1.0, 1.0)" : "vec4(1.0)");
        if (sun && lightmap_stage(k, t)) put(s, " t%d = mix(t%d, vec4(1.0), (1.0 - SUNV) * pc.fp.sh.cl.y);\n", t, t);
    }
    text = malloc(16384);
    if (!text) abort();
    shader_pixel_body(k, 0, text, 16384);
    if (g_hdr_text && dl_reads(k) && k->f.light == 2) {
        /* ~Directional Light in the HDR picture (~Tone Mapping): the light past the game's white, a face turned to the
           sun brighter than level ground where the game held both at 1 (the hold of D, shader_pixel_body's saturate,
           made dl_sat: none at the port's light's full weight) */
        text_swap(text, 16384, " float4 D = saturate(", " float4 D = dl_sat(");
        text_swap(text, 16384, " D.rgb = saturate(D.rgb + ", " D.rgb = dl_sat(D.rgb + ");
    }
    put(s, "%s", text);
    if (k->f.cube) put(s, " vec4 E = texc(%du, Rw);\n", unit[RS_CUBE]);
    shader_pixel_body(k, 1, text, 16384);
    put(s, "%s", text);
    free(text);
    if (g_hdr_text) {
        /* ~Tone Mapping (docs/PORTING_PC.md "Tone mapping (port choice)"): Direct3D's hold of the result to 0..1 kept for
           the material's own colour (the maps lit by the scene's light, c x D x V, the light itself held by the game's
           sat()); what the specular term (S, DX7's vertex specular) and the reflection (E) add, and the light the wet
           look mirrors (the last picture's, its sun and lamps), passes white: the light the game cut at the frame
           buffer's 1. */
        if (!k->f.spec && !k->f.vspec && !k->f.cube) {
            /* (under ~Directional Light, the maps lit past the game's white by its weight) */
            if (dl_reads(k) && k->f.light == 2) put(s, " o = vec4(clamp(o.rgb, vec3(0.0), vec3(mix(1.0, 64.0, pc.fp.sh.dl.x))), clamp(o.a, 0.0, 1.0));\n");
            else put(s, " o = clamp(o, 0.0, 1.0);\n");
        }
        if (sun) put(s, " o.rgb = sun_wet(o.rgb, vSh, SUNN, SUNV, pc.mp.kr.w);\n");
        put(s, " o = vec4(max(o.rgb, vec3(0.0)), clamp(o.a, 0.0, 1.0));\n");
    } else {
        if (sun) put(s, " o.rgb = sun_wet(o.rgb, vSh, SUNN, SUNV, pc.mp.kr.w);\n");
        put(s, " o = clamp(o, 0.0, 1.0);\n");
    }
    put(s, " o.rgb = mix(pc.fp.fogc.rgb, o.rgb, vN.w);\n"
           " o = o * pc.mp.tint;\n");
    if (k->test) put(s, " if (o.a < pc.mp.kr.y) discard;\n");
    /* (~Tone Mapping: the store dither of the HDR picture, vk_tone.c) */
    if (g_hdr_text) put(s, " o.rgb = rfv_hdr_dither(o.rgb);\n");
    put(s, " outColor = o;\n}\n");
}
/* The basic program: OpenGL's fixed function as the game used it. */
static void basic_vertex_glsl(int variant, Src *s) {
    prelude(s, 0, 1);
    put(s, "layout(location = 0) in vec3 aPos;\n");
    if (variant & VK_BASIC_NRM) put(s, "layout(location = 1) in vec3 aNrm;\n");
    if (variant & VK_BASIC_COL) put(s, "layout(location = 2) in vec4 aCol;\n");
    if (variant & VK_BASIC_UV) put(s, "layout(location = 3) in vec2 aUv;\n");
    put(s, "layout(location = 0) out vec4 vCol;\nlayout(location = 1) out vec2 vUv;\nlayout(location = 2) out float vFog;\n"
           "void main() {\n"
           " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
           " gl_Position = pc.bp.P * pe;\n"
           " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n");
    put(s, " vec4 c = %s;\n", (variant & VK_BASIC_COL) ? "aCol" : "pc.bp.color");
    /* the sun on the normal (GL_COLOR_MATERIAL: ambient and diffuse are the colour; the light's ambient is 0) */
    put(s, " if (pc.bp.light.w > 0.5) {\n"
           "  vec3 n = normalize(transpose(inverse(mat3(pc.mv))) * %s);\n"
           "  float l = max(dot(n, pc.bp.light.xyz), 0.0);\n"
           "  c.rgb = clamp(pc.bp.amb.rgb * c.rgb + l * pc.bp.lcol.rgb * c.rgb, 0.0, 1.0);\n"
           " }\n",
        (variant & VK_BASIC_NRM) ? "aNrm" : "vec3(0.0, 0.0, 1.0)");
    put(s, " vCol = c;\n vUv = %s;\n", (variant & VK_BASIC_UV) ? "aUv" : "vec2(0.0)");
    put(s, " float d = length(pe.xyz);\n"
           " vec4 fg = pc.bp.fog;\n"
           " vFog = fg.w < 0.5 ? 1.0 : fg.w < 1.5 ? clamp((fg.y - d) / max(fg.y - fg.x, 0.001), 0.0, 1.0) : fg.w < 2.5 ? clamp(exp(-fg.z * d), 0.0, 1.0)"
           " : clamp(exp(-(fg.z * d) * (fg.z * d)), 0.0, 1.0);\n"
           "}\n");
}

static void basic_fragment_glsl(Src *s) {
    prelude(s, 1, 1);
    put(s, "layout(location = 0) in vec4 vCol;\nlayout(location = 1) in vec2 vUv;\nlayout(location = 2) in float vFog;\n"
           "layout(location = 0) out vec4 outColor;\n"
           "void main() {\n"
           " vec4 c = vCol;\n"
           " if (pc.bp.amb.w > 0.5) c *= tex2(0u, vUv);\n"
           " int f = int(pc.bp.lcol.w + 0.5);\n"
           " float r = pc.bp.fogc.w;\n"
           " bool pass = f == 0 || f == 7 || (f == 1 && c.a < r) || (f == 2 && c.a == r) || (f == 3 && c.a <= r) || (f == 4 && c.a > r) ||"
           " (f == 5 && c.a != r) || (f == 6 && c.a >= r);\n"
           " if (!pass) discard;\n"
           " if (pc.bp.fog.w > 0.5) c.rgb = mix(pc.bp.fogc.rgb, c.rgb, vFog);\n"
           " outColor = c;\n"
           "}\n");
}

/* The depth of the sun's cascades (game/gfx.h gfx_sun_cascade_begin): the position through the model-view and the
   cascade's projection (the frame's block the pass gives), the pit crew's through its palette first; cut by the base
   map's alpha (unit 0, the material's reference) when tested. No colour. */
static void depth_vertex_glsl(int v, Src *s) {
    char *text;
    if (v & VK_DEPTH_SKIN) {
        skin_prelude(s);
        put(s, "layout(location = 1) in vec3 aNrm;\n");
    } else {
        prelude(s, 0, 0);
    }
    shared_names(s, 0);
    put(s, "layout(location = 0) in vec3 aPos;\n");
    if (v & VK_DEPTH_TESTED) put(s, "layout(location = 3) in vec2 aUv0;\nlayout(location = 0) out vec2 oUv;\n");
    put(s, "void main() {\n");
    if (v & VK_DEPTH_SKIN) {
        text = malloc(4096);
        if (!text) abort();
        shader_skin_body(text, 4096);
        put(s, "%s", text);
        free(text);
        put(s, " vec4 pe = pc.mv * vec4(sp, 1.0);\n");
    } else {
        put(s, " vec4 pe = pc.mv * vec4(aPos, 1.0);\n");
    }
    put(s, " gl_Position = pc.fp.P * pe;\n gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n");
    if (v & VK_DEPTH_TESTED) put(s, " oUv = aUv0;\n");
    put(s, "}\n");
}

/* ~Rain Windscreen (vk_glass.c; docs/PORTING.md "Rain on the cars (the port's own, after a clean-room spec)"; the spec's
   9.4, 9.6): the water on the active car's glass, drawn over each draw of its glass (vk_frame.c GO) whatever the
   material's program (the cockpit's windscreen is often drawn unlit, by a program that reads no light at all): a
   pipeline key's prog VK_GLASS_PROG, the part's position only, its vertices' places in the atlas fetched by their index
   (VkPush.p2: the part's RainD, its glass words, vk_frame.c vkg_rain_glass_part), premultiplied over what is drawn.
   The vertex: its place in the atlas, the glass's outward normal there (the atlas's map 2: the unwrap's, smooth over
   the glass; the car block's gx.w), the distance's fog (the game's four modes). */
static void glass_vertex_glsl(Src *s) {
    g_prelude_rain = g_prelude_glass = 1;
    prelude(s, 0, 0);
    g_prelude_rain = g_prelude_glass = 0;
    put(s, "layout(location = 0) in vec3 aPos;\n"
           "layout(location = 0) out vec3 oPe;\nlayout(location = 1) out vec3 oNe;\nlayout(location = 2) out vec3 oRg;\n"
           "layout(location = 3) out float oFog;\n"
           "void main() {\n"
           " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
           " gl_Position = pc.fp.P * pe;\n"
           " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
           " oPe = pe.xyz;\n"
           " oNe = vec3(0.0);\n"
           " oRg = vec3(0.0);\n"
           " float d = length(pe.xyz);\n"
           " vec4 fg = pc.fp.fog;\n"
           " oFog = fg.w < 0.5 ? 1.0 : fg.w < 1.5 ? clamp((fg.y - d) / max(fg.y - fg.x, 0.001), 0.0, 1.0) : fg.w < 2.5 ? clamp(exp(-fg.z * d), 0.0, 1.0)"
           " : clamp(exp(-(fg.z * d) * (fg.z * d)), 0.0, 1.0);\n"
           " if (pc.rd != uvec2(0u)) {\n"
           "  RainD q = RainD(pc.rd);\n"
           "  RainC rc = RainC(q.car);\n"
           "  uint j = q.gfirst + uint(gl_VertexIndex);\n"
           "  uvec4 b = uvec4(texelFetch(sampler2D(T2D[TIX(q.gt)], SMP[SIX(q.gt)]), ivec2(int(j & 1023u), int(j >> 10u)), 0) * 255.0 + 0.5);\n"
           "  float u = float(b.r * 256u + b.g), v = float(b.b * 256u + b.a);\n"
           "  if (u < 65534.5) {\n"
           "   oRg = vec3(u / 65534.0, v / 65534.0, 1.0);\n"
           "   uint nt = rc.gx.w;\n"
           "   if (nt != 0u) oNe = (pc.mv * vec4(textureLod(sampler2D(T2D[TIX(nt)], SMP[SIX(nt)]), oRg.xy, 0.0).rgb * 2.0 - 1.0, 0.0)).xyz;\n"
           "  }\n"
           " }\n"
           "}\n");
}

/* The pixel: the final map (the water's slope RG, its height B, the drops' alpha A) and the film and fog read at the
   place with its own gradients. The water's normal: the glass's tilted by the slope along the atlas's axes (their
   directions on the glass from the place's gradients on the screen), turned with the glass seen from inside (the water
   lies outside). Its light: the mirror of the wet look (Fresnel's term on the water's normal: the march in the last
   picture, else its sky) on the drops, the sun's highlight of power 250 on the drops (the sun's share at the
   point: k_sun_funcs sun_term), all by the weather's sqrt(1 - D) (rc.g.y) (the film's own mirror is the wet look's,
   vk_prog.c car_rain, on a lit glass); seen from outside, a ray the water sends into the glass goes back up off it
   by the glass's Fresnel term, mirrored by its plane (car_rain's rule: the march no longer reads the drop's own last
   light, 4 December 2026); the fog and the film a veil of the horizon's
   light (0.6 of the fog, 0.15 of the film and 0.3 of the wipers' traces read a level up: ~Rain Wipers, at most 0.85).
   Bent (~Rain Glass Refraction, from the cockpit): behind a
   drop, the screen's copy before the glass read where the ray leaving the water goes, turned by a thin prism's
   (n - 1) = 0.33 times the water normal's tilt (the view's projection making it a place on the screen); past water's
   critical angle (48.6 degrees between the water's normal and the glass's) the drop's steep rim lets nothing through
   and mirrors the cabin instead (Fresnel's term raised to it). Premultiplied: the veil's alpha
   fo and the bent share w over what is drawn (alpha 1 - (1 - fo)(1 - w)), the light added; faded by the fog. */
static void glass_fragment_glsl(Src *s) {
    g_prelude_rain = g_prelude_glass = 1;
    prelude(s, 1, 0);
    g_prelude_rain = g_prelude_glass = 0;
    put_sun_funcs(s);
    put(s, "%s", k_car_env);
    put(s, "layout(location = 0) in vec3 vPe;\nlayout(location = 1) in vec3 vNe;\nlayout(location = 2) in vec3 vRg;\n"
           "layout(location = 3) in float vFog;\n"
           "layout(location = 0) out vec4 outColor;\n"
           "vec4 gtex(uint t, vec2 uv, vec2 gx, vec2 gy) { return textureGrad(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), uv, gx, gy); }\n"
           "void main() {\n"
           " vec3 pe = vPe;\n"
           " vec2 uv = vRg.xy, gx = dFdx(uv), gy = dFdy(uv);\n"
           " vec3 ex = dFdx(pe), ey = dFdy(pe);\n"
           " vec3 ng;\n"
           " float sv = sun_term(pe, ng);\n"
           " RainD q = RainD(pc.rd);\n"
           " RainC rc = RainC(q.car);\n"
           " if (vRg.z < 0.99 || rc.gx.x == 0u || dot(vNe, vNe) < 1e-12) discard;\n"
           " SunP s = pc.fp.sh;\n"
           " vec4 f = gtex(rc.gx.x, uv, gx, gy);\n"
           " vec4 fm = rc.gx.y != 0u ? gtex(rc.gx.y, uv, gx, gy) : vec4(0.0);\n"
           " float wx = rc.g.y;\n"
           " vec3 v = normalize(-pe);\n"
           " vec3 N = normalize(vNe);\n"
           " float side = 1.0;\n"
           " if (dot(N, v) < 0.0) {\n"
           "  N = -N;\n"
           "  side = -1.0;\n"
           " }\n"
           " vec3 p2 = cross(ey, N), p1 = cross(N, ex);\n"
           " float sd = dot(ex, p2) < 0.0 ? -1.0 : 1.0;\n"
           " vec3 T = (p2 * gx.x + p1 * gy.x) * sd, B = (p2 * gx.y + p1 * gy.y) * sd;\n"
           " float im = inversesqrt(max(max(dot(T, T), dot(B, B)), 1e-24));\n"
           " T *= im;\n"
           " B *= im;\n"
           " vec2 nw = (f.rg - 0.5) * 2.0;\n"
           " float drop = clamp(f.a * 1.5, 0.0, 1.0);\n"
           " vec3 Nw = normalize(N + side * (nw.x * T + nw.y * B));\n"
           " float cv = max(dot(Nw, v), 0.0);\n"
           " float F = 0.02 + 0.98 * pow(1.0 - cv, 5.0);\n"
           " float tr = side < 0.0 ? smoothstep(0.62, 0.70, dot(Nw, N)) : 1.0;\n"
           " F = max(F, 1.0 - tr);\n"
           " vec3 r = reflect(-v, Nw);\n"
           " float hr = side > 0.0 ? dot(r, N) : 0.0, kb = 1.0;\n"
           " if (hr < 0.0) {\n"
           "  r -= 2.0 * hr * N;\n"
           "  kb = 0.04 + 0.96 * pow(1.0 + hr, 5.0);\n"
           " }\n"
           " vec3 env = pc.fp.fogc.rgb * 0.85;\n"
           " if (s.rf.x > 0.5 && drop > 0.0) {\n"
           "  vec3 sk = car_far(rc, pe, r, env);\n"
           "  vec4 h = car_trace(rc, pe, r);\n"
           "  env = mix(sk, h.rgb, h.a);\n"
           " }\n"
           " float rs = max(dot(r, pc.fp.sun.xyz), 0.0);\n"
           " vec3 R = (F * env * drop + pow(rs, 250.0) * 10.0 * drop * s.sc.rgb * sv * rc.g.w) * wx * kb;\n"
           " float tr0 = rc.gx.z != 0u ? gtex(rc.gx.z, uv, gx * 2.0, gy * 2.0).r : 0.0;\n"
           " float fo = clamp(fm.g * 0.6 + fm.r * 0.15 + tr0 * 0.3, 0.0, 0.85) * wx;\n"
           " float w = 0.0;\n"
           " vec3 bg = vec3(0.0);\n"
           " if ((q.gflags & 2u) != 0u && q.gcopy != 0u && drop > 0.0) {\n"
           "  uint cw = q.gcopy;\n"
           "  vec2 ss = vec2(textureSize(sampler2D(T2D[TIX(cw)], SMP[SIX(cw)]), 0));\n"
           "  vec2 d = (Nw.xy - N.xy) * (0.33 * 0.5) * vec2(pc.fp.P[0][0], pc.fp.P[1][1]);\n"
           "  vec2 su = gl_FragCoord.xy / ss + vec2(d.x, -d.y);\n"
           "  bg = textureLod(sampler2D(T2D[TIX(cw)], SMP[SIX(cw)]), clamp(su, vec2(0.001), vec2(0.999)), 0.0).rgb * tr;\n"
           "  w = drop * wx;\n"
           " }\n"
           " float a = 1.0 - (1.0 - fo) * (1.0 - w);\n"
           " vec3 c = R + pc.fp.fogc.rgb * 0.6 * fo + (1.0 - fo) * w * bg;\n"
           " outColor = vec4(c, a) * vFog;\n"
           "}\n");
}

/* ~Rain Car Wetness drawn over a car's part whose program does not read it (docs/PORTING.md "Rain on the cars (the
   port's own, after a clean-room spec)"; vk_frame.c RO): a mod's own shader, a program
   of the port's lit by no light, the basic program. A pipeline key's prog VK_RAIN_OVER_PROG, the part's position only:
   the point in the eye's space, the distance's fog (the game's four modes, as the glass's water), the vertex's exposure
   and heat fetched by its index as the lit programs fetch it (vertex_glsl). The pixel: the lit programs' own terms of
   the water (car_rain_terms: the surface's normal from the derivatives, the sun's share at the point) given as
   premultiplied over what the draw left: the surface's colour kept by t.a, the water's light t.rgb added, both through
   the fog as the lit programs' fog takes them (their colour mixed toward the fog's after the water: the fog's share of
   what the darkening takes added back). */
static void rain_over_vertex_glsl(Src *s) {
    g_prelude_rain = g_prelude_over = 1;
    prelude(s, 0, 0);
    g_prelude_rain = g_prelude_over = 0;
    put(s, "layout(location = 0) in vec3 aPos;\nlayout(location = 3) in vec2 aUv;\n"
           "layout(location = 0) out vec3 oPe;\nlayout(location = 1) out float oFog;\nlayout(location = 2) out vec2 oUv;\n"
           "layout(location = 13) out vec3 oRx;\n"
           "void main() {\n"
           " oUv = aUv;\n"
           " vec4 pe = pc.mv * vec4(aPos, 1.0);\n"
           " gl_Position = pc.fp.P * pe;\n"
           " gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n"
           " oPe = pe.xyz;\n"
           " float d = length(pe.xyz);\n"
           " vec4 fg = pc.fp.fog;\n"
           " oFog = fg.w < 0.5 ? 1.0 : fg.w < 1.5 ? clamp((fg.y - d) / max(fg.y - fg.x, 0.001), 0.0, 1.0) : fg.w < 2.5 ? clamp(exp(-fg.z * d), 0.0, 1.0)"
           " : clamp(exp(-(fg.z * d) * (fg.z * d)), 0.0, 1.0);\n"
           " oRx = vec3(0.0);\n"
           " if (pc.rd != uvec2(0u)) {\n"
           "  RainD q = RainD(pc.rd);\n"
           "  uint i = q.first + uint(gl_VertexIndex);\n"
           "  vec4 e = texelFetch(sampler2D(T2D[TIX(q.xt)], SMP[SIX(q.xt)]), ivec2(int(i & 1023u), int(i >> 10u)), 0);\n"
           "  oRx = vec3(min(e.r * (255.0 / 127.0), 1.0), e.g, 1.0 + float(q.cls));\n"
           " }\n"
           "}\n");
}

static void rain_over_fragment_glsl(Src *s) {
    g_prelude_rain = g_prelude_over = 1;
    prelude(s, 1, 0);
    g_prelude_rain = g_prelude_over = 0;
    g_text_rain = 1;
    put_sun_funcs(s);
    g_text_rain = 0;
    put(s, "layout(location = 0) in vec3 vPe;\nlayout(location = 1) in float vFog;\nlayout(location = 2) in vec2 vUv;\n"
           "layout(location = 0) out vec4 outColor;\n"
           "void main() {\n"
           /* (a triangle none of whose vertices sees the sky takes no water: neither its wetness nor its drops; the
              same for the whole primitive, before any derivative is taken) */
           " if (vRx.z < 0.5 || vRx.x <= 0.0) discard;\n"
           " vec3 ng;\n"
           " float sv = sun_term(vPe, ng);\n"
           " vec4 t = car_rain_terms(vPe, ng, sv);\n"
           " RainD q = RainD(pc.rd);\n"
           " float cov = 1.0;\n"
           " if (q.ct != 0u) {\n"
           "  float al = texture(sampler2D(T2D[TIX(q.ct)], SMP[SIX(q.ct)]), vUv).a;\n"
           "  if ((q.cf & 1u) != 0u && al < q.cref) discard;\n"
           "  if ((q.cf & 2u) != 0u) cov = al;\n"
           " }\n"
           " float a = (1.0 - t.a) * cov;\n"
           " t.rgb *= cov;\n"
           " if (a <= 0.0 && dot(t.rgb, t.rgb) <= 0.0) discard;\n"
           " outColor = vec4(t.rgb * vFog + pc.fp.fogc.rgb * ((1.0 - vFog) * a), a);\n"
           "}\n");
}

static void depth_fragment_glsl(Src *s) {
    prelude(s, 1, 0);
    put(s, "layout(location = 0) in vec2 vUv;\nvoid main() {\n if (tex2(0u, vUv).a < pc.mp.kr.y) discard;\n}\n");
}

/* ---- programs ---- */

enum { PROGS_MAX = 1024 };
static GfxProg *g_progs[PROGS_MAX];
static int g_nprogs;
static VkShaderModule g_basic_vs[VK_BASIC_VARIANTS], g_basic_fs;
/* the depth programs of the sun's cascades, and their SPIR-V kept */
static VkShaderModule g_depth_vs[VK_DEPTH_VARIANTS], g_depth_fs;
/* ~Rain Windscreen's water over the glass (glass_vertex_glsl; vk_glass_prog_ready) */
static VkShaderModule g_glass_vs, g_glass_fs;
/* ~Rain Car Wetness drawn over a draw whose program does not read it (rain_over_vertex_glsl; vk_rain_over_prog_ready) */
static VkShaderModule g_rover_vs, g_rover_fs;
static uint32_t *g_depth_vs_code[VK_DEPTH_VARIANTS], *g_depth_fs_code;
static size_t g_depth_vs_words[VK_DEPTH_VARIANTS], g_depth_fs_words;
/* the basic program's SPIR-V, kept for a device made again */
static uint32_t *g_basic_vs_code[VK_BASIC_VARIANTS], *g_basic_fs_code;
static size_t g_basic_vs_words[VK_BASIC_VARIANTS], g_basic_fs_words;

/* A GLSL text's module; its SPIR-V given to *keep (and its words) when asked, else freed. While the device is lost the
   module is not made (*module 0) but the SPIR-V is kept: the device made again makes it (vk_prog_remake). 0 when the
   text does not compile. */
static int module_of(const char *text, int stage, const char *what, VkShaderModule *module, uint32_t **keep, size_t *keep_words) {
    char err[1024];
    size_t words = 0;
    uint32_t *code = vk_spirv(text, stage, 0, "main", &words, err, sizeof(err));
    *module = 0;
    if (!code) {
        char line[1300];
        snprintf(line, sizeof(line), "shaders: %s %s does not compile: %s", what, stage ? "fragment" : "vertex", err);
        shaders_log(line);
        pc_log("%s", line);
        return 0;
    }
    if (vk_live()) {
        *module = vk_shader_module(code, words);
        if (!*module) {
            free(code);
            return 0;
        }
    }
    if (keep) {
        *keep = code;
        *keep_words = words;
    } else {
        free(code);
    }
    return 1;
}

int vk_prog_register(GfxProg *p) {
    int i;
    /* a number given back (vk_prog_free) is given again: the registry stays as large as the programs alive */
    for (i = 0; i < g_nprogs && g_progs[i]; i++) {
    }
    if (i >= PROGS_MAX) return 0;
    g_progs[i] = p;
    p->id = i + 1;
    if (i == g_nprogs) g_nprogs++;
    return 1;
}

int vk_prog_count(void) {
    return g_nprogs;
}

GfxProg *vk_prog_at(int i) {
    return i >= 0 && i < g_nprogs ? g_progs[i] : 0;
}

int vk_prog_alive(void) {
    int i, n = 0;
    for (i = 0; i < g_nprogs; i++) n += g_progs[i] != 0;
    return n;
}

/* The programs whose pixel differs when drawn into the world's HDR picture (~Tone Mapping): the materials'
   (fragment_glsl's end), the skies (game/sky.c: the sun and the light about it, the bolt) and the drops on the screen
   and on the lens and the mirror (the picture they bend); the headlights' projections, the shadows and the port's other
   effects write the same either way. */
static int prog_has_hdr(const GfxProgDesc *d) {
    if (d->f.proj || d->f.shadow) return 0;
    return !d->f.sky || d->f.sky == 1 || d->f.sky == 3 || d->f.sky == 8 || d->f.sky == 9 || d->f.sky == 10;
}

GfxProg *vk_prog_make(const GfxProgDesc *d, const char *what) {
    Src vs = {0}, fs = {0};
    GfxProg *p;
    int unit[RS_COUNT];
    /* Test switch TestNoShaders=1 (rfpc.ini or --TestNoShaders): no program is made, every material falls back to the
       basic program (as the word "noshaders" does in Vita3K). */
    if (pc_setting_int("TestNoShaders", 0)) return 0;
    p = calloc(1, sizeof(*p));
    if (!p) return 0;
    vertex_glsl(d, &vs);
    fragment_glsl(d, &fs);
    p->key = *d;
    {
        int ok = module_of(vs.p, 0, what, &p->vs, &p->vs_code, &p->vs_words) && module_of(fs.p, 1, what, &p->fs, &p->fs_code, &p->fs_words);
        free(vs.p);
        free(fs.p);
        if (!ok) p->vs_words = p->fs_words = 0;
    }
    if (p->vs_words && p->fs_words && vk_tone_on() && prog_has_hdr(d)) {
        /* its HDR variant (~Tone Mapping), made with it: the pipelines may be made ahead by a thread */
        Src hs = {0};
        g_hdr_text = 1;
        fragment_glsl(d, &hs);
        g_hdr_text = 0;
        if (!module_of(hs.p, 1, what, &p->fs_hdr, &p->fs_hdr_code, &p->fs_hdr_words)) p->fs_hdr_words = 0;
        free(hs.p);
    }
    if (!p->vs_words || !p->fs_words || !vk_prog_register(p)) {
        if (p->vs) vkDestroyShaderModule(VC.device, p->vs, 0);
        if (p->fs) vkDestroyShaderModule(VC.device, p->fs, 0);
        if (p->fs_hdr) vkDestroyShaderModule(VC.device, p->fs_hdr, 0);
        free(p->vs_code);
        free(p->fs_code);
        free(p->fs_hdr_code);
        free(p);
        return 0;
    }
    shader_prog_units(d, unit);
    p->cube_unit = d->f.cube ? unit[RS_CUBE] : -1;
    gfx_mat_identity(p->mv);
    vk_pipeline_prewarm(p);
    return p;
}

void vk_prog_status(char *out, size_t cap) {
    snprintf(out, cap, "SPIR-V cache %d read, %d compiled, %d kept%s", g_hits, g_compiled, g_kept, g_failed ? " (some failed)" : "");
}

int vk_prog_cache_hits(void) {
    return g_hits;
}

void vk_prog_limits(char *out, size_t cap) {
    snprintf(out, cap, "shaders: Vulkan %s, 8 texture units a program (bindless table of %d), %s", VC.device_name, VK_TEX_MAX, vk_prog_glslang_version());
}

VkPipelineLayout vk_prog_layout(void) {
    return g_layout;
}

/* ---- pipelines ---- */

typedef struct PipeSlot {
    VkPipeKey key;
    VkPipeline pipe;
    int used;
    struct PipeJob *job; /* made in the background: waiting or done (vk_pipeline takes it) */
} PipeSlot;

static PipeSlot *g_pipes;
static unsigned g_pipe_cap, g_pipe_n;

static uint64_t key_hash(const VkPipeKey *k) {
    return fnv(14695981039346656037ull, k, sizeof(*k));
}

static VkFormat vertex_format(int f) {
    switch (f) {
    case VK_FMT_F2: return VK_FORMAT_R32G32_SFLOAT;
    case VK_FMT_F3: return VK_FORMAT_R32G32B32_SFLOAT;
    case VK_FMT_F4: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case VK_FMT_SNORM4: return VK_FORMAT_R8G8B8A8_SNORM;
    case VK_FMT_UNORM4: return VK_FORMAT_R8G8B8A8_UNORM;
    default: return VK_FORMAT_R32G32B32_SFLOAT;
    }
}

static VkBlendFactor blend_factor(int d3d) {
    switch (d3d) {
    case GFX_ZERO: return VK_BLEND_FACTOR_ZERO;
    case GFX_ONE: return VK_BLEND_FACTOR_ONE;
    case GFX_SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR;
    case GFX_INV_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case GFX_SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
    case GFX_INV_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case GFX_DST_ALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
    case GFX_INV_DST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case GFX_DST_COLOR: return VK_BLEND_FACTOR_DST_COLOR;
    case GFX_INV_DST_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case GFX_SRC_ALPHA_SAT: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    default: return VK_BLEND_FACTOR_ONE;
    }
}

/* A pipeline made (any thread: nothing written but the pipeline cache, which Vulkan guards itself); *res the result. */
static VkPipeline pipeline_create(const VkPipeKey *k, VkResult *res) {
    VkShaderModule vs = 0, fs = 0;
    VkPipelineLayout layout = g_layout;
    VkPipelineShaderStageCreateInfo st[2];
    VkVertexInputBindingDescription bind;
    VkVertexInputAttributeDescription attr[9];
    VkPipelineVertexInputStateCreateInfo vi;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cba;
    VkPipelineColorBlendStateCreateInfo cb;
    VkDynamicState dyn[10] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
                              VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
                              VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
    VkPipelineDynamicStateCreateInfo dy;
    VkPipelineRenderingCreateInfo ri;
    VkFormat color = vk_color_format(k->fmt);
    VkGraphicsPipelineCreateInfo ci;
    VkPipeline pipe = 0;
    VkResult r;
    int i;
    if (k->depth == 2 || k->depth == 3) {
        /* a sun cascade's depth: its own programs, a fragment only to cut by the alpha; the main view's depth prepass
           (vk_frame.c PRE, depth 3): the same programs, never cut */
        int v = k->prog & ~VK_DEPTH_PROG;
        if (!(k->prog & VK_DEPTH_PROG) || v >= VK_DEPTH_VARIANTS) return 0;
        vs = g_depth_vs[v];
        fs = (v & VK_DEPTH_TESTED) ? g_depth_fs : 0;
        if (!vs || ((v & VK_DEPTH_TESTED) && !fs)) return 0;
    } else if (k->prog == VK_GLASS_PROG) {
        /* ~Rain Windscreen's water over the glass (glass_vertex_glsl), made at its first use (vk_glass_prog_ready) */
        vs = g_glass_vs;
        fs = g_glass_fs;
    } else if (k->prog == VK_RAIN_OVER_PROG) {
        /* ~Rain Car Wetness over a draw whose program does not read it (rain_over_vertex_glsl, vk_rain_over_prog_ready) */
        vs = g_rover_vs;
        fs = g_rover_fs;
    } else if (k->prog & 0x8000) {
        int v = k->prog & 0x7FFF;
        if (v >= VK_BASIC_VARIANTS) return 0;
        vs = g_basic_vs[v];
        fs = g_basic_fs;
    } else if (k->prog >= 1 && k->prog <= g_nprogs && g_progs[k->prog - 1]) {
        GfxProg *p = g_progs[k->prog - 1];
        vs = p->vs;
        fs = k->fmt != VK_COLOR_LDR && p->fs_hdr ? p->fs_hdr : p->fs;
        if (p->mod) layout = vk_hlsl_layout();
    }
    if (!vs || (!fs && k->depth != 2 && k->depth != 3)) return 0;
    memset(st, 0, sizeof(st));
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = fs;
    st[1].pName = "main";
    if (k->depth != 2 && k->depth != 3 && !(k->prog & 0x8000) && k->prog != VK_GLASS_PROG && k->prog != VK_RAIN_OVER_PROG && g_progs[k->prog - 1] &&
        g_progs[k->prog - 1]->mod) {
        st[0].pName = "main";
        st[1].pName = "main";
    }
    memset(&bind, 0, sizeof(bind));
    bind.binding = 0;
    bind.stride = 0;
    bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    memset(attr, 0, sizeof(attr));
    for (i = 0; i < k->nattr && i < 9; i++) {
        attr[i].location = k->attr[i].loc;
        attr[i].binding = 0;
        attr[i].format = vertex_format(k->attr[i].fmt);
        attr[i].offset = k->attr[i].off;
    }
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = (uint32_t)(k->nattr > 9 ? 9 : k->nattr);
    vi.pVertexAttributeDescriptions = attr;
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1.0f;
    /* a cascade keeps the casters beyond its near plane (toward the sun) at depth 0 */
    if (k->depth == 2 && VC.depth_clamp) rs.depthClampEnable = VK_TRUE;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    /* the pass's samples: the screen's (FSAA as MSAA) or 1 (render targets: textures, as the game's) */
    ms.rasterizationSamples = k->samples > 1 ? (VkSampleCountFlagBits)k->samples : VK_SAMPLE_COUNT_1_BIT;
    memset(&ds, 0, sizeof(ds));
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    memset(&cba, 0, sizeof(cba));
    cba.blendEnable = k->blend ? VK_TRUE : VK_FALSE;
    cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = blend_factor(k->src);
    cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = blend_factor(k->dst);
    if (cba.dstColorBlendFactor == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE) cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    memset(&dy, 0, sizeof(dy));
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 10;
    dy.pDynamicStates = dyn;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &color;
    ri.depthAttachmentFormat = k->depth ? VC.depth_format : VK_FORMAT_UNDEFINED;
    ri.stencilAttachmentFormat = k->depth && vk_depth_has_stencil() ? VC.depth_format : VK_FORMAT_UNDEFINED;
    if (k->depth == 2 || k->depth == 3) {
        /* a sun cascade, the depth prepass: depth only (the prepass's of the screen's format) */
        ri.colorAttachmentCount = 0;
        ri.pColorAttachmentFormats = 0;
        if (k->depth == 2) {
            ri.depthAttachmentFormat = VK_SUN_DEPTH_FORMAT;
            ri.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;
        }
        cb.attachmentCount = 0;
        cb.pAttachments = 0;
    }
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.pNext = &ri;
    ci.stageCount = fs ? 2 : 1;
    ci.pStages = st;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = layout;
    r = vkCreateGraphicsPipelines(VC.device, g_cache, 1, &ci, 0, &pipe);
    *res = r;
    return r == VK_SUCCESS ? pipe : 0;
}

static VkPipeline pipeline_made(const VkPipeKey *k, VkPipeline pipe, VkResult r) {
    if (!pipe) {
        if (r != VK_SUCCESS) pc_log("vulkan: pipeline of program %d not made (%s)", (int)k->prog, vk_result_name(r));
        return 0;
    }
    vk_stats.pipelines_made++;
    return pipe;
}

/* ---- pipelines made ahead, in the background (docs/PORTING_PC.md §32) ----
   The keys the draws asked for are kept in run/cache/pipekeys.bin, each with its program's signature (its SPIR-V's,
   not its number, which depends on the order the programs are made in) in place of the program; when a program is made
   (a load: the track's, the cars' materials, a mod's shaders), the keys known for its signature are given to a thread
   that makes their pipelines while the load goes on (option PipelinesAhead, 1 by default). A draw that asks for a key
   still waiting takes it back and makes it itself, or waits for the one being made. The pipelines are the same objects
   the draw would have made (the same create info): only when they are made changes. */

typedef struct PipeJob {
    VkPipeKey key;
    VkPipeline pipe;
    VkResult res;
    int taken, done; /* taken under the lock; done written by the builder (release) after pipe */
    struct PipeJob *next;
} PipeJob;

typedef struct KnownKey {
    uint64_t sig;  /* the program's signature (0: the basic program, whose key names its variant) */
    VkPipeKey key; /* prog 0 for a program's */
} KnownKey;

static struct {
    Thread thread;
    ThreadSema sema;
    ThreadMutex lock;
    int started, quit;
    PipeJob *head, *tail; /* the queue (under the lock) */
    int inflight;         /* jobs taken and not done (under the lock) */
    KnownKey *known;
    int nknown, capknown, dirty;
    char path[1024];
    unsigned made_main, made_ahead, taken_back, waited;
    uint64_t main_us, wait_us;
} BG;

static void bg_thread(void *arg) {
    (void)arg;
    for (;;) {
        PipeJob *j;
        VkResult r = VK_SUCCESS;
        VkPipeline pipe;
        thread_sema_wait(&BG.sema);
        if (BG.quit) break;
        thread_mutex_lock(&BG.lock);
        j = BG.head;
        if (j) {
            BG.head = j->next;
            if (!BG.head) BG.tail = 0;
            j->taken = 1;
            BG.inflight++;
        }
        thread_mutex_unlock(&BG.lock);
        if (!j) continue;
        pipe = pipeline_create(&j->key, &r);
        j->pipe = pipe;
        j->res = r;
        thread_mutex_lock(&BG.lock);
        BG.inflight--;
        __atomic_store_n(&j->done, 1, __ATOMIC_RELEASE);
        thread_mutex_unlock(&BG.lock);
    }
}

/* The queue emptied (its jobs stay with their slots) and the job being made waited for: the device can be let go of. */
static void bg_quiesce(void) {
    if (!BG.started) return;
    for (;;) {
        int busy;
        thread_mutex_lock(&BG.lock);
        BG.head = BG.tail = 0;
        busy = BG.inflight;
        thread_mutex_unlock(&BG.lock);
        if (!busy) break;
        thread_sleep_us(100);
    }
}

static uint64_t prog_sig(GfxProg *p) {
    if (!p->sig) {
        uint64_t h = fnv(14695981039346656037ull, &p->mod, sizeof(p->mod));
        if (p->vs_code) h = fnv(h, p->vs_code, p->vs_words * 4u);
        if (p->fs_code) h = fnv(h, p->fs_code, p->fs_words * 4u);
        p->sig = h ? h : 1u;
    }
    return p->sig;
}

static void known_add(const VkPipeKey *k) {
    KnownKey e;
    int i;
    memset(&e, 0, sizeof(e));
    e.key = *k;
    if (!(k->prog & 0x8000)) {
        if (k->prog < 1 || k->prog > g_nprogs || !g_progs[k->prog - 1]) return;
        e.sig = prog_sig(g_progs[k->prog - 1]);
        e.key.prog = 0;
    }
    for (i = 0; i < BG.nknown; i++) {
        if (BG.known[i].sig == e.sig && memcmp(&BG.known[i].key, &e.key, sizeof(e.key)) == 0) return;
    }
    if (BG.nknown >= BG.capknown) {
        int cap = BG.capknown ? BG.capknown * 2 : 256;
        KnownKey *n = realloc(BG.known, (size_t)cap * sizeof(KnownKey));
        if (!n) return;
        BG.known = n;
        BG.capknown = cap;
    }
    BG.known[BG.nknown++] = e;
    BG.dirty = 1;
}

#define KNOWN_MAGIC 0x4B505052u /* "RPPK" */

static void known_load(void) {
    uint8_t *data = 0;
    size_t size = 0;
    uint32_t head[3];
    snprintf(BG.path, sizeof(BG.path), "%s/pipekeys.bin", plat_cache_dir());
    if (!read_file(BG.path, &data, &size)) return;
    if (size >= sizeof(head)) {
        memcpy(head, data, sizeof(head));
        if (head[0] == KNOWN_MAGIC && head[1] == (uint32_t)sizeof(KnownKey) && size >= sizeof(head) + (size_t)head[2] * sizeof(KnownKey)) {
            BG.known = malloc((size_t)(head[2] ? head[2] : 1) * sizeof(KnownKey));
            if (BG.known) {
                memcpy(BG.known, data + sizeof(head), (size_t)head[2] * sizeof(KnownKey));
                BG.nknown = BG.capknown = (int)head[2];
            }
        }
    }
    free(data);
}

static void known_save(void) {
    uint8_t *buf;
    uint32_t head[3];
    size_t size;
    if (!BG.dirty || !BG.path[0]) return;
    size = sizeof(head) + (size_t)BG.nknown * sizeof(KnownKey);
    buf = malloc(size);
    if (!buf) return;
    head[0] = KNOWN_MAGIC;
    head[1] = (uint32_t)sizeof(KnownKey);
    head[2] = (uint32_t)BG.nknown;
    memcpy(buf, head, sizeof(head));
    if (BG.nknown) memcpy(buf + sizeof(head), BG.known, (size_t)BG.nknown * sizeof(KnownKey));
    if (write_file(BG.path, buf, size)) BG.dirty = 0;
    free(buf);
}

static void bg_start(void) {
    known_load();
    if (!pc_setting_int("PipelinesAhead", 1)) return;
    if (thread_sema_create(&BG.sema, "rfpc_pipes", 0) != 0) return;
    if (thread_mutex_create(&BG.lock, "rfpc_pipes") != 0) {
        thread_sema_free(&BG.sema);
        return;
    }
    if (thread_create(&BG.thread, "rfpc_pipes", bg_thread, 0, THREAD_CORE_ANY, 256 * 1024) != 0) {
        thread_sema_free(&BG.sema);
        thread_mutex_free(&BG.lock);
        return;
    }
    BG.started = 1;
}

static void bg_stop(void) {
    if (!BG.started) return;
    bg_quiesce();
    BG.quit = 1;
    thread_sema_post(&BG.sema);
    thread_join(&BG.thread);
    thread_sema_free(&BG.sema);
    thread_mutex_free(&BG.lock);
    BG.started = 0;
}

void vk_pipeline_stats(char *out, size_t cap) {
    snprintf(out, cap, "pipelines: %u made by the draws (%.1f ms on the main thread), %u made ahead in the background (%s), %u taken back, %u waited for (%.1f ms); %d keys known",
             BG.made_main, (double)BG.main_us / 1000.0, BG.made_ahead, BG.started ? "PipelinesAhead 1" : "off", BG.taken_back, BG.waited,
             (double)BG.wait_us / 1000.0, BG.nknown);
}

/* The key's slot in the table, made (*fresh 1) when it has none; 0 without memory. */
static PipeSlot *slot_of(const VkPipeKey *k, int *fresh) {
    uint64_t h;
    unsigned i, mask;
    *fresh = 0;
    if (g_pipe_n * 2 >= g_pipe_cap) {
        /* grown: every pipeline placed again */
        unsigned cap = g_pipe_cap ? g_pipe_cap * 2 : 1024, j;
        PipeSlot *n = calloc(cap, sizeof(PipeSlot));
        if (!n) return 0;
        for (j = 0; j < g_pipe_cap; j++) {
            if (!g_pipes[j].used) continue;
            h = key_hash(&g_pipes[j].key);
            for (i = (unsigned)h & (cap - 1); n[i].used; i = (i + 1) & (cap - 1)) {
            }
            n[i] = g_pipes[j];
        }
        free(g_pipes);
        g_pipes = n;
        g_pipe_cap = cap;
    }
    mask = g_pipe_cap - 1;
    h = key_hash(k);
    for (i = (unsigned)h & mask; g_pipes[i].used; i = (i + 1) & mask) {
        if (memcmp(&g_pipes[i].key, k, sizeof(*k)) == 0) return &g_pipes[i];
    }
    memset(&g_pipes[i], 0, sizeof(g_pipes[i]));
    g_pipes[i].key = *k;
    g_pipes[i].used = 1;
    g_pipe_n++;
    *fresh = 1;
    return &g_pipes[i];
}

VkPipeline vk_pipeline(const VkPipeKey *k) {
    PipeSlot *s;
    int fresh;
    if (!vk_live()) return 0;
    s = slot_of(k, &fresh);
    if (!s) return 0;
    if (fresh) {
        uint64_t t0 = thread_now_us();
        VkResult r = VK_SUCCESS;
        VkPipeline pipe = pipeline_create(k, &r);
        s->pipe = pipeline_made(k, pipe, r);
        BG.made_main++;
        BG.main_us += thread_now_us() - t0;
        known_add(k);
        return s->pipe;
    }
    if (s->job) {
        PipeJob *j = s->job;
        int mine = 0;
        uint64_t t0 = thread_now_us();
        thread_mutex_lock(&BG.lock);
        if (!j->taken) {
            /* still in the queue: taken back, made here now */
            PipeJob **pp = &BG.head, *prev = 0;
            while (*pp && *pp != j) prev = *pp, pp = &(*pp)->next;
            if (*pp) {
                *pp = j->next;
                if (BG.tail == j) BG.tail = prev;
            }
            j->taken = 1;
            mine = 1;
        }
        thread_mutex_unlock(&BG.lock);
        if (mine) {
            j->pipe = pipeline_create(&j->key, &j->res);
            BG.taken_back++;
            BG.main_us += thread_now_us() - t0;
        } else {
            if (!__atomic_load_n(&j->done, __ATOMIC_ACQUIRE)) {
                BG.waited++;
                while (!__atomic_load_n(&j->done, __ATOMIC_ACQUIRE)) thread_sleep_us(20);
                BG.wait_us += thread_now_us() - t0;
            }
            BG.made_ahead++;
        }
        s->pipe = pipeline_made(k, j->pipe, j->res);
        s->job = 0;
        free(j);
    }
    return s->pipe;
}

/* The pipelines known for a program (0: the basic program's variants) given to the background thread, at its making. */
void vk_pipeline_prewarm(GfxProg *p) {
    uint64_t sig;
    int i, fresh;
    if (!BG.started || !vk_live()) return;
    sig = p ? prog_sig(p) : 0;
    for (i = 0; i < BG.nknown; i++) {
        KnownKey *e = &BG.known[i];
        VkPipeKey k;
        PipeSlot *s;
        PipeJob *j;
        if (e->sig != sig || (p ? (e->key.prog & 0x8000) != 0 : (e->key.prog & 0x8000) == 0)) continue;
        k = e->key;
        if (p) k.prog = (uint16_t)p->id;
        s = slot_of(&k, &fresh);
        if (!s || !fresh) continue;
        j = calloc(1, sizeof(*j));
        if (!j) {
            /* left to the draw that asks for it */
            s->used = 0;
            g_pipe_n--;
            continue;
        }
        j->key = k;
        s->job = j;
        thread_mutex_lock(&BG.lock);
        if (BG.tail) BG.tail->next = j;
        else BG.head = j;
        BG.tail = j;
        thread_mutex_unlock(&BG.lock);
        thread_sema_post(&BG.sema);
    }
}

/* ---- start and end ---- */

static void cache_save(void) {
    size_t size = 0;
    void *data;
    if (!g_cache || vkGetPipelineCacheData(VC.device, g_cache, &size, 0) != VK_SUCCESS || !size) return;
    data = malloc(size);
    if (data && vkGetPipelineCacheData(VC.device, g_cache, &size, data) == VK_SUCCESS) {
        if (write_file(g_cache_path, data, size)) pc_log("vulkan: pipeline cache kept (%u KiB, %u pipelines made this run)", (unsigned)(size / 1024), vk_stats.pipelines_made);
    }
    free(data);
}

/* Test switch TestAllPrograms=1: every family game/shaders.c can describe (a superset: each output form with each
   lighting, the DX8 and DX7 variants, every bump frame, specular colour or map and each specular term, the omni lights,
   a combination of the list below, the alpha test) is written as GLSL and compiled, at start; the count and the
   failures go to the log. */
static void test_all_programs(void) {
    static const char *const combos[] = {"0", "s(0)", "0*1", "s(0+1)", "s(0+1+2)", "s(0+1)*2", "s(0*1+2+3)", "s(v*2+3)", "v", "w", "k", "m", "a",
                                         "u", "s(0+1+2)*3", "0*1*2*3"};
    int form, light, dx8, bump, spec, omni, n = 0, bad = 0, counter = 0;
    uint64_t t0 = thread_now_us();
    for (form = 0; form < SH_FORMS; form++) {
        int reads_e = form >= SH_C_LERPK && form != SH_BS && form != SH_SPEC_DA;
        for (light = 0; light < 3; light++) {
            for (dx8 = 0; dx8 < (light == 2 ? 2 : 1); dx8++) {
                for (bump = 0; bump < (light == 2 ? 4 : 1); bump++) {
                    for (spec = 0; spec < (light == 2 ? 4 : light == 1 ? 3 : 1); spec++) {
                        for (omni = 0; omni < 2; omni++) {
                            GfxProgDesc d;
                            Src vs = {0}, fs = {0};
                            VkShaderModule v, f;
                            int s;
                            char what[64];
                            {
                                /* Only what shaders.c can describe: the specular forms with a specular term, the
                                   reflection with the vertex normal or the world-frame bump, the tangent-frame bumps
                                   without reflection, the DX8 forms with DX8 and no world-frame bump. */
                                int needs_s = form == SH_SPEC || form == SH_SPEC_DA || (form >= SH_CS_LERPK && form <= SH_BS) ||
                                              (form >= SH_BCS_ADD_CA && form <= SH_BCS_ADDK) || form == SH_8CS_LERPK || form == SH_8CS_ADD ||
                                              form == SH_8CS_MAP;
                                int dx8_form = form >= SH_SPEC_DA;
                                if (light < 2 && form != SH_UNLIT && form != SH_NOV && form != SH_8C_LERPK && form != SH_8C_ADDK) continue;
                                if (light == 2 && (needs_s ? spec == 0 : spec != 0)) continue;
                                if (light == 2 && dx8_form && !dx8) continue;
                                if (light == 2 && dx8 && !dx8_form && form != SH_LIT && form != SH_SPEC && form != SH_UNLIT) continue;
                                if (dx8 && bump == 3) continue;
                                if (reads_e && (bump == 1 || bump == 2)) continue;
                                if (form == SH_BS ? (bump != 2 || spec < 2) : (bump == 2 && !dx8)) continue;
                                if (((form >= SH_BC_LERPK && form <= SH_BC_ADD_T1A) || (form >= SH_BCS_ADD_CA && form <= SH_BCS_ADDK)) && bump != 3) continue;
                                if (light == 2 && dx8 && spec == 3 && !(form == SH_8CS_MAP)) continue;
                            }
                            memset(&d, 0, sizeof(d));
                            d.f.light = (uint8_t)light;
                            d.f.form = (uint8_t)form;
                            str_copy(d.f.combo, sizeof(d.f.combo), combos[counter++ % (int)(sizeof(combos) / sizeof(combos[0]))]);
                            d.f.dx8 = (uint8_t)dx8;
                            d.f.bump = (uint8_t)bump;
                            d.f.cube = (uint8_t)reads_e;
                            d.f.vcube = (uint8_t)(reads_e && light == 1);
                            if (light == 2) {
                                d.f.spec = (uint8_t)(spec == 0 ? 0 : spec == 1 ? 1 : 2);
                                d.f.specsat = (uint8_t)(spec == 3 ? (dx8 ? 2 : 1) : 0);
                            } else if (light == 1) {
                                d.f.vspec = (uint8_t)(spec > 0);
                                d.f.spec = (uint8_t)(spec == 2 ? 2 : 0);
                                d.f.ambonly = (uint8_t)(spec == 0 && (counter & 1));
                            } else {
                                d.f.fogz = (uint8_t)(counter & 1);
                            }
                            if (form == SH_BS) {
                                d.f.lerp2 = (uint8_t)(counter & 1);
                                d.f.matalpha = (uint8_t)((counter >> 1) & 1);
                            }
                            if (omni && light == 2) {
                                d.f.omni = 1;
                                d.f.omni_sqrt = 1;
                                d.f.omni_half = (uint8_t)(d.f.spec != 0);
                                d.f.omni_spec = (uint8_t)(d.f.spec != 0);
                                d.f.omni_smooth = (uint8_t)(form == SH_BS);
                                d.f.omni_vcol = (uint8_t)(dx8 && (counter & 2));
                            } else if (omni && light == 1 && !d.f.ambonly) {
                                d.f.omni = 3;
                            }
                            d.test = (uint8_t)((counter >> 2) & 1);
                            for (s = 0; s < RS_COUNT; s++) d.uv[s] = -1;
                            d.uv[RS_T0] = 0;
                            d.uv[RS_T1] = 1;
                            d.uv[RS_T2] = 2;
                            d.uv[RS_T3] = 3;
                            if (d.f.spec == 2) d.uv[RS_SPEC] = 1;
                            if (bump) d.uv[RS_BUMP] = 2;
                            if (d.f.cube) d.uv[RS_CUBE] = 0;
                            d.uv_sets = 4;
                            d.tangents = (uint8_t)(bump != 0);
                            d.mod = -1;
                            vertex_glsl(&d, &vs);
                            fragment_glsl(&d, &fs);
                            snprintf(what, sizeof(what), "test %d (form %d light %d)", n, form, light);
                            v = f = 0;
                            if (!module_of(vs.p, 0, what, &v, 0, 0) || !module_of(fs.p, 1, what, &f, 0, 0) || !v || !f) bad++;
                            if (v) vkDestroyShaderModule(VC.device, v, 0);
                            if (f) vkDestroyShaderModule(VC.device, f, 0);
                            free(vs.p);
                            free(fs.p);
                            n++;
                        }
                    }
                }
            }
        }
    }
    pc_log("vulkan: TestAllPrograms: %d descriptions written as GLSL and compiled, %d failed, in %.1f s", n, bad,
           (double)(thread_now_us() - t0) / 1e6);
}

/* The pipeline layout of the generated programs and Vulkan's pipeline cache (from the last run's file). */
static int layout_and_cache(void) {
    VkPipelineLayoutCreateInfo li;
    VkPushConstantRange pr;
    VkDescriptorSetLayout set = vk_tex_set_layout();
    VkPipelineCacheCreateInfo pci;
    uint8_t *data = 0;
    size_t size = 0;
    memset(&pr, 0, sizeof(pr));
    pr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pr.size = sizeof(VkPush);
    memset(&li, 0, sizeof(li));
    li.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    li.setLayoutCount = 1;
    li.pSetLayouts = &set;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(VC.device, &li, 0, &g_layout) != VK_SUCCESS) return 0;
    /* Vulkan's pipeline cache from the last run (the driver checks it is its own) */
    snprintf(g_cache_path, sizeof(g_cache_path), "%s/pipelines.bin", plat_cache_dir());
    make_dirs(plat_cache_dir());
    read_file(g_cache_path, &data, &size);
    memset(&pci, 0, sizeof(pci));
    pci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    pci.initialDataSize = data ? size : 0;
    pci.pInitialData = data;
    if (vkCreatePipelineCache(VC.device, &pci, 0, &g_cache) != VK_SUCCESS) {
        pci.initialDataSize = 0;
        pci.pInitialData = 0;
        vkCreatePipelineCache(VC.device, &pci, 0, &g_cache);
    }
    free(data);
    return 1;
}

int vk_prog_init(void) {
    int v;
    if (!layout_and_cache()) return 0;
    {
        Src fs = {0};
        basic_fragment_glsl(&fs);
        module_of(fs.p, 1, "basic program", &g_basic_fs, &g_basic_fs_code, &g_basic_fs_words);
        free(fs.p);
    }
    for (v = 0; v < VK_BASIC_VARIANTS; v++) {
        Src vs = {0};
        basic_vertex_glsl(v, &vs);
        module_of(vs.p, 0, "basic program", &g_basic_vs[v], &g_basic_vs_code[v], &g_basic_vs_words[v]);
        free(vs.p);
    }
    if (!g_basic_fs || !g_basic_vs[0]) {
        pc_log("vulkan: the basic program cannot be made (glslang.dll and run/cache/spirv): nothing could be drawn");
        return 0;
    }
    {
        /* the sun cascades' depth programs (a refusal: no sun shadow) */
        Src fs = {0};
        depth_fragment_glsl(&fs);
        module_of(fs.p, 1, "sun cascade depth", &g_depth_fs, &g_depth_fs_code, &g_depth_fs_words);
        free(fs.p);
        for (v = 0; v < VK_DEPTH_VARIANTS; v++) {
            Src vs = {0};
            depth_vertex_glsl(v, &vs);
            module_of(vs.p, 0, "sun cascade depth", &g_depth_vs[v], &g_depth_vs_code[v], &g_depth_vs_words[v]);
            free(vs.p);
        }
    }
    if (pc_setting_int("TestAllPrograms", 0)) test_all_programs();
    bg_start();
    vk_pipeline_prewarm(0);
    return 1;
}

/* Pipelines and modules let go of (the SPIR-V kept), then the cache and the layout. */
/* The probe of the sun shadows' reading (the "perf" lines: vk_frame.c probe_pass): a triangle over the screen whose
   pixels each read the sun's share as a lit program does (k_sun_funcs sun_term), at the point the depth prepass holds
   there (its depth through the view's projection inverted, SunP ip; its normal from the point's derivatives), the
   prepass's texture word in the push block's tex[0]; R8 out (what it writes is never shown: its time is the measure).
   Made at its first use, let go of with the programs. */
static VkShaderModule g_probe_vs, g_probe_fs;
static VkPipeline g_probe_pipe;
static int g_probe_failed;

/* A triangle over the screen through vs and fs into one R8 picture (the sun's probe, the ambient occlusion's passes):
   no depth, no blending, the viewport and scissors given at the draw. 0 when it cannot be made. */
static VkPipeline screen_pipeline(VkShaderModule vs, VkShaderModule fs) {
    VkPipeline pipe = 0;
    VkPipelineShaderStageCreateInfo st[2];
    VkPipelineVertexInputStateCreateInfo vi;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cba;
    VkPipelineColorBlendStateCreateInfo cb;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy;
    VkPipelineRenderingCreateInfo ri;
    VkFormat color = VK_FORMAT_R8_UNORM;
    VkGraphicsPipelineCreateInfo ci;
    memset(st, 0, sizeof(st));
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = fs;
    st[1].pName = "main";
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = vp.scissorCount = 1;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    memset(&ds, 0, sizeof(ds));
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    memset(&cba, 0, sizeof(cba));
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    memset(&dy, 0, sizeof(dy));
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &color;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.pNext = &ri;
    ci.stageCount = 2;
    ci.pStages = st;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = g_layout;
    if (vkCreateGraphicsPipelines(VC.device, g_cache, 1, &ci, 0, &pipe) != VK_SUCCESS) pipe = 0;
    return pipe;
}

/* The triangle over the screen's vertex program. */
static const char k_screen_vs[] = "#version 460\nvoid main() {\n vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
                                  " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n}\n";

VkPipeline vk_probe_pipeline(void) {
    Src s;
    if (g_probe_pipe || g_probe_failed || !vk_live()) return g_probe_pipe;
    memset(&s, 0, sizeof(s));
    put(&s, "%s", k_screen_vs);
    if (!module_of(s.p, 0, "the sun's probe", &g_probe_vs, 0, 0)) g_probe_failed = 1;
    s.n = 0;
    prelude(&s, 1, 0);
    put(&s, "%s", k_sun_funcs);
    put(&s, "layout(location = 0) out vec4 outColor;\n"
            "void main() {\n"
            " SunP s = pc.fp.sh;\n"
            " uint t = pc.tex[0];\n"
            " vec2 sz = vec2(textureSize(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), 0));\n"
            " float d = texelFetch(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), ivec2(gl_FragCoord.xy), 0).r;\n"
            " vec4 c = s.ip * vec4(gl_FragCoord.x / sz.x * 2.0 - 1.0, 1.0 - gl_FragCoord.y / sz.y * 2.0, d * 2.0 - 1.0, 1.0);\n"
            " vec3 ng;\n"
            " float v = sun_term(c.xyz / c.w, ng);\n"
            " outColor = vec4(d < 1.0 ? v : 1.0);\n"
            "}\n");
    if (!g_probe_failed && !module_of(s.p, 1, "the sun's probe", &g_probe_fs, 0, 0)) g_probe_failed = 1;
    free(s.p);
    if (g_probe_failed) return 0;
    g_probe_pipe = screen_pipeline(g_probe_vs, g_probe_fs);
    if (!g_probe_pipe) g_probe_failed = 1;
    return g_probe_pipe;
}

/* ~Ambient Occlusion (game/port.h PORT_AMBIENT_OCCLUSION; docs/PORTING_PC.md "Ambient occlusion (port choice)"): the
   main view's, from its depth prepass (vk_frame.c ao_pass), in two triangles over the screen into R8 pictures. The
   push block: mv's columns (the view's frustum: left, right, bottom, top; its near and far planes, the radius in
   metres, the strength; its rectangle on the screen: x, y from the top, width, height; the farthest a pixel looks in
   pixels, the screen's width and height), tex[0] the prepass's depth, tex[1] the first pass's picture (the second's).
   - A pixel's point in eye space from its depth (OpenGL's frustum: the depth (ndc + 1) / 2) and its normal from the
     depths of its neighbours (on each axis the side nearer in depth: an edge's other side left out).
   - The first pass, after GTAO (Jimenez, Wu, Pesce, Jarabo 2016, "Practical Real-Time Strategies for Accurate Indirect
     Occlusion"): in 2 slices through the eye ray, the highest horizon on each side among 6 points of the depth up to
     the radius (nearer points denser), each point's weight falling to 0 at the radius (a far occluder does not count),
     the horizons held to the surface's own half space; the cosine-weighted visible arc of each slice in closed form,
     weighted by the normal's length in the slice, over what the open surface sees (1 when nothing hides the sky). The
     slices' angle and the points' offset change over every 4 x 4 pixels (the interleaved sampling of Bavoil and Jansen,
     2013, in one pass: 16 rotations): the 4 x 4 blur sums them.
   - The second pass: the mean over 4 x 4 pixels of the first's, each weighted by how near its point lies to the
     pixel's plane (2 % of the depth: an edge keeps its side), so the pattern goes and no halo crosses an edge. */
static const char k_ao_common[] =
    "layout(location = 0) out vec4 outColor;\n"
    "float ao_depth(ivec2 q) {\n"
    " uint t = pc.tex[0];\n"
    " return texelFetch(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), q, 0).r;\n"
    "}\n"
    "vec3 ao_eye(vec2 p, float d) {\n"
    " vec4 fr = pc.mv[0], nf = pc.mv[1], rc = pc.mv[2];\n"
    " float z = 2.0 * nf.x * nf.y / ((2.0 * d - 1.0) * (nf.y - nf.x) - (nf.y + nf.x));\n"
    " vec2 uv = vec2((p.x - rc.x) / rc.z, 1.0 - (p.y - rc.y) / rc.w);\n"
    " return vec3(mix(fr.x, fr.y, uv.x), mix(fr.z, fr.w, uv.y), -nf.x) * (z / -nf.x);\n"
    "}\n"
    "vec3 ao_at(ivec2 q) { return ao_eye(vec2(q) + 0.5, ao_depth(q)); }\n"
    "vec3 ao_normal(ivec2 q, vec3 P, ivec2 hi) {\n"
    " vec3 l = ao_at(max(q - ivec2(1, 0), ivec2(0))), r = ao_at(min(q + ivec2(1, 0), hi));\n"
    " vec3 u = ao_at(max(q - ivec2(0, 1), ivec2(0))), d = ao_at(min(q + ivec2(0, 1), hi));\n"
    " vec3 dx = abs(r.z - P.z) < abs(P.z - l.z) ? r - P : P - l;\n"
    " vec3 dy = abs(d.z - P.z) < abs(P.z - u.z) ? d - P : P - u;\n"
    " vec3 n = cross(dx, dy);\n"
    " float k = length(n);\n"
    " n = k > 1e-12 ? n / k : vec3(0.0, 0.0, 1.0);\n"
    " return dot(n, P) > 0.0 ? -n : n;\n"
    "}\n";

static const char k_ao_main[] =
    "const float AO_B[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);\n"
    "void main() {\n"
    " ivec2 q = ivec2(gl_FragCoord.xy), hi = ivec2(pc.mv[3].yz) - 1;\n"
    " float d = ao_depth(q);\n"
    " vec3 P = ao_eye(vec2(q) + 0.5, d);\n"
    " float R = pc.mv[1].z;\n"
    " float rpx = min(R * pc.mv[2].w * pc.mv[1].x / ((pc.mv[0].w - pc.mv[0].z) * max(-P.z, 1e-3)), pc.mv[3].x);\n"
    " if (d >= 1.0 || rpx < 2.0) { outColor = vec4(1.0); return; }\n"
    " vec3 N = ao_normal(q, P, hi), V = normalize(-P);\n"
    " int cell = (q.x & 3) + 4 * (q.y & 3);\n"
    " float rot = (AO_B[cell] + 0.5) / 16.0, jit = (AO_B[(cell * 7 + 5) & 15] + 0.5) / 16.0;\n"
    " float vis = 0.0, tot = 0.0, R2 = R * R;\n"
    " for (int i = 0; i < 2; i++) {\n"
    "  float phi = (float(i) + rot) * 1.5707963;\n"
    "  vec2 dir = vec2(cos(phi), sin(phi));\n"
    "  vec3 d3 = vec3(dir.x, -dir.y, 0.0);\n"
    "  vec3 ox = normalize(d3 - dot(d3, V) * V);\n"
    "  vec3 ax = cross(ox, V);\n"
    "  vec3 pn = N - ax * dot(N, ax);\n"
    "  float pl = length(pn);\n"
    "  if (pl < 1e-4) continue;\n"
    "  float n = sign(dot(pn, ox)) * acos(clamp(dot(pn, V) / pl, -1.0, 1.0));\n"
    "  float sn = sin(n), cn = cos(n), c2 = -sn, c1 = sn;\n"
    "  for (int j = 0; j < 6; j++) {\n"
    "   float t = (float(j) + jit) / 6.0;\n"
    "   vec2 o = dir * max(1.0, t * t * rpx);\n"
    "   for (int e = 0; e < 2; e++) {\n"
    "    ivec2 sq = ivec2(floor(gl_FragCoord.xy + (e == 0 ? o : -o)));\n"
    "    if (any(lessThan(sq, ivec2(0))) || any(greaterThan(sq, hi))) continue;\n"
    "    vec3 v = ao_at(sq) - P;\n"
    "    float l2 = dot(v, v);\n"
    "    if (l2 < 1e-10) continue;\n"
    "    float c = dot(v, V) * inversesqrt(l2), w = clamp(1.0 - l2 / R2, 0.0, 1.0);\n"
    "    if (e == 0) c2 = max(c2, mix(-sn, c, w));\n"
    "    else c1 = max(c1, mix(sn, c, w));\n"
    "   }\n"
    "  }\n"
    "  float h2 = min(acos(clamp(c2, -1.0, 1.0)), n + 1.5707963), h1 = max(-acos(clamp(c1, -1.0, 1.0)), n - 1.5707963);\n"
    "  vis += pl * 0.25 * (-cos(2.0 * h1 - n) + cn + 2.0 * h1 * sn - cos(2.0 * h2 - n) + cn + 2.0 * h2 * sn);\n"
    "  tot += pl * (cn + n * sn);\n"
    " }\n"
    " float ao = tot > 1e-6 ? clamp(vis / tot, 0.0, 1.0) : 1.0;\n"
    " outColor = vec4(pow(ao, pc.mv[1].w));\n"
    "}\n";

static const char k_ao_blur[] =
    "void main() {\n"
    " ivec2 q = ivec2(gl_FragCoord.xy), hi = ivec2(pc.mv[3].yz) - 1;\n"
    " float d = ao_depth(q);\n"
    " if (d >= 1.0) { outColor = vec4(1.0); return; }\n"
    " vec3 P = ao_eye(vec2(q) + 0.5, d);\n"
    " vec3 N = ao_normal(q, P, hi);\n"
    " float tol = 1.0 / (0.02 * max(-P.z, 1e-3));\n"
    " uint t = pc.tex[1];\n"
    " float s = 0.0, ws = 0.0;\n"
    " for (int y = -2; y < 2; y++)\n"
    "  for (int x = -2; x < 2; x++) {\n"
    "   ivec2 sq = clamp(q + ivec2(x, y), ivec2(0), hi);\n"
    "   float w = max(0.0, 1.0 - abs(dot(ao_at(sq) - P, N)) * tol);\n"
    "   s += texelFetch(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), sq, 0).r * w;\n"
    "   ws += w;\n"
    "  }\n"
    " outColor = vec4(ws > 0.0 ? s / ws : 1.0);\n"
    "}\n";

static VkShaderModule g_ao_vs, g_ao_fs[2];
static VkPipeline g_ao_pipe[2];
static int g_ao_failed;

VkPipeline vk_ao_pipeline(int k) {
    static const char *const what[2] = {"the ambient occlusion", "the ambient occlusion's blur"};
    Src s;
    if (k < 0 || k > 1) return 0;
    if (g_ao_pipe[k] || g_ao_failed || !vk_live()) return g_ao_pipe[k];
    memset(&s, 0, sizeof(s));
    if (!g_ao_vs) {
        put(&s, "%s", k_screen_vs);
        if (!module_of(s.p, 0, what[k], &g_ao_vs, 0, 0)) g_ao_failed = 1;
        s.n = 0;
    }
    prelude(&s, 1, 0);
    put(&s, "%s%s", k_ao_common, k ? k_ao_blur : k_ao_main);
    if (!g_ao_failed && !module_of(s.p, 1, what[k], &g_ao_fs[k], 0, 0)) g_ao_failed = 1;
    free(s.p);
    if (g_ao_failed) return 0;
    g_ao_pipe[k] = screen_pipeline(g_ao_vs, g_ao_fs[k]);
    if (!g_ao_pipe[k]) g_ao_failed = 1;
    return g_ao_pipe[k];
}

/* ~Rain Windscreen's programs (glass_vertex_glsl), made at the first glass drawn with its water; 0 when they cannot be
   (the glass then drawn without its water). Let go of with the programs (probe_free), made again at the next use. */
static int g_glass_failed;

int vk_glass_prog_ready(void) {
    Src s;
    if ((g_glass_vs && g_glass_fs) || g_glass_failed || !vk_live()) return g_glass_vs && g_glass_fs;
    memset(&s, 0, sizeof(s));
    glass_vertex_glsl(&s);
    if (!module_of(s.p, 0, "the glass's water", &g_glass_vs, 0, 0)) g_glass_failed = 1;
    s.n = 0;
    glass_fragment_glsl(&s);
    if (!g_glass_failed && !module_of(s.p, 1, "the glass's water", &g_glass_fs, 0, 0)) g_glass_failed = 1;
    free(s.p);
    return !g_glass_failed;
}

/* ~Rain Car Wetness's programs drawn over a draw whose program does not read the rain (rain_over_vertex_glsl), made at
   the first such draw of a car's part; 0 when they cannot be (the part then drawn dry, as before). Let go of with the
   programs (probe_free), made again at the next use. */
static int g_rover_failed;

int vk_rain_over_prog_ready(void) {
    Src s;
    if ((g_rover_vs && g_rover_fs) || g_rover_failed || !vk_live()) return g_rover_vs && g_rover_fs;
    memset(&s, 0, sizeof(s));
    rain_over_vertex_glsl(&s);
    if (!module_of(s.p, 0, "the rain over a part", &g_rover_vs, 0, 0)) g_rover_failed = 1;
    s.n = 0;
    rain_over_fragment_glsl(&s);
    if (!g_rover_failed && !module_of(s.p, 1, "the rain over a part", &g_rover_fs, 0, 0)) g_rover_failed = 1;
    free(s.p);
    return !g_rover_failed;
}

static void probe_free(void) {
    int k;
    if (VC.device) {
        if (g_probe_pipe) vkDestroyPipeline(VC.device, g_probe_pipe, 0);
        if (g_probe_vs) vkDestroyShaderModule(VC.device, g_probe_vs, 0);
        if (g_probe_fs) vkDestroyShaderModule(VC.device, g_probe_fs, 0);
        for (k = 0; k < 2; k++) {
            if (g_ao_pipe[k]) vkDestroyPipeline(VC.device, g_ao_pipe[k], 0);
            if (g_ao_fs[k]) vkDestroyShaderModule(VC.device, g_ao_fs[k], 0);
        }
        if (g_ao_vs) vkDestroyShaderModule(VC.device, g_ao_vs, 0);
        if (g_glass_vs) vkDestroyShaderModule(VC.device, g_glass_vs, 0);
        if (g_glass_fs) vkDestroyShaderModule(VC.device, g_glass_fs, 0);
        if (g_rover_vs) vkDestroyShaderModule(VC.device, g_rover_vs, 0);
        if (g_rover_fs) vkDestroyShaderModule(VC.device, g_rover_fs, 0);
    }
    g_glass_vs = g_glass_fs = 0;
    g_rover_vs = g_rover_fs = 0;
    g_probe_pipe = 0;
    g_probe_vs = g_probe_fs = 0;
    for (k = 0; k < 2; k++) {
        g_ao_pipe[k] = 0;
        g_ao_fs[k] = 0;
    }
    g_ao_vs = 0;
}

static void prog_free_gpu(void) {
    unsigned i;
    int v;
    bg_quiesce();
    probe_free();
    for (i = 0; i < g_pipe_cap; i++) {
        if (g_pipes[i].used && g_pipes[i].pipe && VC.device) vkDestroyPipeline(VC.device, g_pipes[i].pipe, 0);
        if (g_pipes[i].used && g_pipes[i].job) {
            if (g_pipes[i].job->done && g_pipes[i].job->pipe && VC.device) vkDestroyPipeline(VC.device, g_pipes[i].job->pipe, 0);
            free(g_pipes[i].job);
        }
    }
    free(g_pipes);
    g_pipes = 0;
    g_pipe_cap = g_pipe_n = 0;
    for (i = 0; i < (unsigned)g_nprogs; i++) {
        GfxProg *p = g_progs[i];
        if (!p) continue;
        if (VC.device) {
            if (p->vs) vkDestroyShaderModule(VC.device, p->vs, 0);
            if (p->fs) vkDestroyShaderModule(VC.device, p->fs, 0);
            if (p->fs_hdr) vkDestroyShaderModule(VC.device, p->fs_hdr, 0);
        }
        p->vs = p->fs = p->fs_hdr = 0;
    }
    for (v = 0; v < VK_BASIC_VARIANTS; v++) {
        if (g_basic_vs[v] && VC.device) vkDestroyShaderModule(VC.device, g_basic_vs[v], 0);
        g_basic_vs[v] = 0;
    }
    if (g_basic_fs && VC.device) vkDestroyShaderModule(VC.device, g_basic_fs, 0);
    g_basic_fs = 0;
    for (v = 0; v < VK_DEPTH_VARIANTS; v++) {
        if (g_depth_vs[v] && VC.device) vkDestroyShaderModule(VC.device, g_depth_vs[v], 0);
        g_depth_vs[v] = 0;
    }
    if (g_depth_fs && VC.device) vkDestroyShaderModule(VC.device, g_depth_fs, 0);
    g_depth_fs = 0;
    if (g_cache && VC.device) vkDestroyPipelineCache(VC.device, g_cache, 0);
    g_cache = 0;
    if (g_layout && VC.device) vkDestroyPipelineLayout(VC.device, g_layout, 0);
    g_layout = 0;
}

void vk_prog_shutdown(void) {
    int i, v;
    bg_stop();
    known_save();
    cache_save();
    prog_free_gpu();
    for (i = 0; i < g_nprogs; i++) {
        if (!g_progs[i]) continue;
        free(g_progs[i]->vs_code);
        free(g_progs[i]->fs_code);
        free(g_progs[i]->fs_hdr_code);
        g_progs[i]->vs_code = g_progs[i]->fs_code = g_progs[i]->fs_hdr_code = 0;
    }
    for (v = 0; v < VK_BASIC_VARIANTS; v++) {
        free(g_basic_vs_code[v]);
        g_basic_vs_code[v] = 0;
    }
    free(g_basic_fs_code);
    g_basic_fs_code = 0;
    for (v = 0; v < VK_DEPTH_VARIANTS; v++) {
        free(g_depth_vs_code[v]);
        g_depth_vs_code[v] = 0;
    }
    free(g_depth_fs_code);
    g_depth_fs_code = 0;
}

void vk_prog_drop(void) {
    /* the cache of a lost device is not kept (its file stays the last run's) */
    prog_free_gpu();
}

int vk_prog_remake(void) {
    int i, v, failed = 0;
    if (!layout_and_cache()) return 0;
    g_basic_fs = g_basic_fs_code ? vk_shader_module(g_basic_fs_code, g_basic_fs_words) : 0;
    for (v = 0; v < VK_BASIC_VARIANTS; v++) g_basic_vs[v] = g_basic_vs_code[v] ? vk_shader_module(g_basic_vs_code[v], g_basic_vs_words[v]) : 0;
    if (!g_basic_fs || !g_basic_vs[0]) return 0;
    g_depth_fs = g_depth_fs_code ? vk_shader_module(g_depth_fs_code, g_depth_fs_words) : 0;
    for (v = 0; v < VK_DEPTH_VARIANTS; v++) g_depth_vs[v] = g_depth_vs_code[v] ? vk_shader_module(g_depth_vs_code[v], g_depth_vs_words[v]) : 0;
    for (i = 0; i < g_nprogs; i++) {
        GfxProg *p = g_progs[i];
        if (!p) continue;
        p->vs = p->vs_code ? vk_shader_module(p->vs_code, p->vs_words) : 0;
        p->fs = p->fs_code ? vk_shader_module(p->fs_code, p->fs_words) : 0;
        p->fs_hdr = p->fs_hdr_code ? vk_shader_module(p->fs_hdr_code, p->fs_hdr_words) : 0;
        if (!p->vs || !p->fs) failed++;
    }
    if (failed) pc_log("vulkan: %d programs not made again (their draws left out)", failed);
    /* the pipelines known, made again ahead as at the start */
    vk_pipeline_prewarm(0);
    for (i = 0; i < g_nprogs; i++) {
        if (g_progs[i]) vk_pipeline_prewarm(g_progs[i]);
    }
    return 1;
}

/* A program given back (game/gfx.h gfx_prog_free, vk_int.h). The thread that makes pipelines ahead is stopped first
   (its queue emptied, the pipeline it makes waited for: the slots of the other programs keep their jobs, which a draw
   then makes itself); the program's pipelines leave the table, which is filled again without them (open addressing),
   and go with its modules and memory to vk_mem.c's list: the frames recorded so far may still draw with them. */
void vk_prog_free(GfxProg *p) {
    PipeSlot *old = g_pipes;
    unsigned cap = g_pipe_cap, i;
    if (!p || p->id < 1 || p->id > g_nprogs || g_progs[p->id - 1] != p) return;
    bg_quiesce();
    if (old && cap) {
        PipeSlot *n = calloc(cap, sizeof(PipeSlot));
        unsigned kept = 0;
        if (n) {
            for (i = 0; i < cap; i++) {
                PipeSlot *s = &old[i];
                uint64_t h;
                unsigned j;
                if (!s->used) continue;
                if (s->key.depth != 2 && s->key.depth != 3 && !(s->key.prog & 0x8000) && s->key.prog == (uint16_t)p->id) {
                    vk_later_pipeline(s->pipe);
                    if (s->job) {
                        if (s->job->done) vk_later_pipeline(s->job->pipe);
                        free(s->job);
                    }
                    continue;
                }
                h = key_hash(&s->key);
                for (j = (unsigned)h & (cap - 1); n[j].used; j = (j + 1) & (cap - 1)) {
                }
                n[j] = *s;
                kept++;
            }
            free(old);
            g_pipes = n;
            g_pipe_n = kept;
        }
    }
    vk_later_module(p->vs);
    vk_later_module(p->fs);
    if (p->fs_hdr) vk_later_module(p->fs_hdr);
    free(p->vs_code);
    free(p->fs_code);
    free(p->fs_hdr_code);
    vk_later_memory(p->vregs);
    vk_later_memory(p->pregs);
    g_progs[p->id - 1] = 0;
    while (g_nprogs > 0 && !g_progs[g_nprogs - 1]) g_nprogs--;
    vk_later_memory(p);
}
