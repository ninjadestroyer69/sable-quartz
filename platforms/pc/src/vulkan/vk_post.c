/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The sky's effects over the world's picture (the PC's ~Sky Haze, ~Sun Shafts, ~Lens Flare, ~Auto Exposure, ~Sky
 * Grading; game/gfx.h GfxPost, given by game/sky.c sky_post_frame; docs/PORTING.md "The sky's effects (port
 * choices)", docs/PORTING_PC.md "The sky's effects: costs"). Written from the articles the manual cites; no code of
 * another project.
 *
 * At the world's pass of a frame (vk_frame.c world_pass, with ~Tone Mapping), before the tone curve:
 *   - the air (~Sky Haze, ~Sun Shafts): a picture of half the screen's size (RGBA16F), each texel marching the ray of
 *     its pixel (the depth's copy gives its length; a sky pixel's ends at the clouds' base, at most the clouds' reach)
 *     in a step each 80 m (3 to 12), offset by a 2 x 2 ordered pattern: Rayleigh's and Mie's scattering and extinction
 *     of sky.c's air at the step's height (Hillaire, "A Scalable and Production Ready Sky and Atmosphere Rendering
 *     Technique", EGSR 2020: the single scattering of the sun plus the sky's light taken as isotropic), integrated
 *     exactly over each step's constant medium (Hillaire, "Physically Based Sky, Atmosphere and Cloud Rendering in
 *     Frostbite", SIGGRAPH 2016); with ~Sun Shafts the sun at each step seen through the sun's cascades (one
 *     comparison, the sun's block of the centre picture) and the clouds' map: the light shafts as the shadows in the
 *     air (Mitchell, "Volumetric Light Scattering as a Post-Process", GPU Gems 3, 2007, for what they are; marched as
 *     Wronski, "Volumetric Fog", SIGGRAPH 2014, reads the shadows along the view). The texel holds the light the air
 *     adds and the share of the surface's light it lets through; a sky pixel, whose air the sky's program already
 *     holds lit, is darkened by the shadows' share of the sun's light in that air times the air's share of the pixel
 *     as the dome draws it (1 - exp(-D / its clouds' aerial distance)): a share, never a light taken off.
 *   - the measure (~Auto Exposure, ~Lens Flare): the picture's luminances on 64 x 32 cells (16 bilinear readings each:
 *     the mean of the log2 of those on the scenery, the cell's weight of a centre-weighted meter), their histogram (64
 *     bins of a quarter EV about the scene's grey, made in two passes: the rows, then their sum), and the eye's
 *     adaptation in one texel (two, written in turn): the mean of the log2 between 40 % and 95 % of the histogram's
 *     weight (the darkest and the brightest left out), the exposure that takes back the game's share of its difference
 *     with the scene's 18 % grey, bounded, reached exponentially (faster toward the light than toward the dark); with
 *     it, the share of the sun's disc the scenery leaves (32 readings over it, at least 2 pixels about its centre, each
 *     the sky's depth or a light past 8 times the game's white: the sun through a glass that writes the depth; a
 *     reading past the picture's edge takes the edge's pixel), smoothed in time (the lens's ghosts and glare follow it
 *     without flickering behind a fence or leaves).
 *   - then vk_tone.c's pass of the effects (vk_tone_post_pass) reads this block: the surfaces' white (~Sky Grading:
 *     CAT02's gains as one matrix of Rec. 709, on the scenery's pixels only: the sky is a light, not a surface under
 *     the scene's light; every pixel of a pass without the depth's copy), the air brought up to the screen's pixels by
 *     depth (the 4 texels about it, each weighed by its distance's likeness), the lens's glare about the sun (by the
 *     pixel's angle from it, every main picture) and its ghosts (the centre picture), the exposure, before the curve's
 *     table (which holds the colourfulness: vk_tone_grade).
 * The air and the lens belong to the frame's first world pass (the main views'); the exposure and the grade to all of
 * its passes.
 */
#include "vk_int.h"

#include "plat.h"
#include "port.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LUM_W 64
#define LUM_H 32
#define HIST_N 64
/* ~Bloom's pyramid: at most 9 levels from half the screen's size, down to a level of 8 rows or more */
#define BLOOM_MAX 9

/* The block's rows (vec4s, std430), as the programs read it (k_head's PostP). */
enum {
    R_VR = 0,   /* each picture's rectangle: x, y from the screen's top, w, h (pixels) */
    R_VP = 3,   /* its projection: P0, P5, P8, P9 */
    R_VD = 6,   /* P10, P14 */
    R_EW = 9,   /* its eye space to the world's (3 rows each) */
    R_EC = 18,  /* to the centre's eye space (3 rows each) */
    R_SUN = 27, /* toward the sun, the eye's height */
    R_SUNC,     /* the sun's irradiance in the air, its share through the clouds at the camera */
    R_AMB,      /* the sky's and the ground's radiance in the air, a sky pixel's longest path */
    R_BR,       /* Rayleigh's scattering, Mie's */
    R_MED,      /* Mie's extinction, the scale heights, Mie's asymmetry */
    R_SKY,      /* the clouds' base over the ground, the dome's aerial distance */
    R_ON,       /* the air, the shafts, the lens, the exposure */
    R_SCR,      /* the screen's size, the air's picture's */
    R_WR,       /* the world's rectangle (from the top) */
    R_FL,       /* the sun in the centre picture (ndc), in front, its angular radius */
    R_FL2,      /* the sun's irradiance into the lens, the glare's A */
    R_FL3,      /* toward the sun in the centre's eye space, the glare's theta0^2 */
    R_FL4,      /* the glare's bound (rad), the seen share's time constant (s) */
    R_GH,       /* the ghosts (GFX_POST_GHOSTS rows) */
    R_EX = R_GH + GFX_POST_GHOSTS, /* the exposure's target, its share, its bound, the frame's time */
    R_EX2,      /* the time constants, reset, the pictures */
    R_CAT,      /* ~Sky Grading: the surfaces' white, CAT02's gains as a matrix of Rec. 709 (3 rows: its columns), on */
    R_GS = R_CAT + 3, /* ~Grade Sun: on, its contrast's k_half - 1, the curve's log slope at the grey, the height's share */
    R_BL,       /* ~Bloom: added (on), its threshold, each level's share, a pixel's cap (the pyramid: ~Bloom or ~Glare) */
    R_BL2,      /* ~Glare: on, its threshold, its strength */
    R_W,        /* words: the depth, the HDR picture, the air, the adaptation before */
    R_W2,       /* the luminances, the histogram's rows, the adaptation now, the ghosts' count */
    R_W3,       /* the histogram */
    R_W4,       /* the bloom's pyramid (its finest level, summed), the glare's streaks (lines 0 to 3, 4 to 6) */
    R_ROWS
};

typedef struct PostImg {
    VkImage image;
    VkImageView view;
    VkAlloc mem;
    unsigned tex;
    int w, h;
} PostImg;

static struct {
    int have;          /* a block given for frame `frame` */
    unsigned frame;
    GfxPost p;
    VkDeviceAddress sun_at; /* the centre picture's sun block (vkg_sun_shadow_set), its arena's epoch */
    unsigned sun_epoch;
    VkDeviceAddress sun;    /* the frame's, taken with the block */
    unsigned first_done;    /* the frame whose first world pass took the air and the lens */
    /* the pictures */
    PostImg air, lum, hist, sum, adapt[2];
    PostImg bd[BLOOM_MAX], bu[BLOOM_MAX]; /* ~Bloom: the pyramid's levels down, and summed up */
    int nb;
    PostImg gl[4];  /* ~Glare: the streaks (two images of 4 and 3 lines, each passed twice in turn) */
    int glare_on;   /* this pass's */
    float glare_len[2];
    int cur;      /* the adaptation written last */
    int measured; /* the adaptation holds a measure */
    unsigned measured_frame;
    /* this pass's */
    VkDeviceAddress blk;
    int flags;
    /* the programs */
    VkShaderModule vs, air_fs, lum_fs, hist_fs, sum_fs, adapt_fs;
    VkPipeline air_p, lum_p, hist_p, sum_p, adapt_p;
    VkShaderModule pre_fs, down_fs, up_fs, streak_fs;
    VkPipeline pre_p, down_p, up_p, streak_p;
    int failed, said, bloom_failed;
    char head[16384];
    unsigned passes;
} P;

/* ---- the programs ---- */

/* The head of every program of the effects (vk_tone.c's pass of the effects too): the sun's block, the effects' block,
   the push block (VkPush: p0 the effects' block, p1 the sun's), the table, the helpers. */
static const char k_head_fmt[] =
    "#version 460\n"
    "#extension GL_EXT_buffer_reference : require\n"
    "#extension GL_EXT_nonuniform_qualifier : require\n"
    "#extension GL_EXT_texture_shadow_lod : require\n"
    "%s"
    "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer PostP { vec4 vr[3]; vec4 vp[3]; vec4 vd[3]; "
    "vec4 ew[9]; vec4 ec[9]; vec4 sun; vec4 sunc; vec4 amb; vec4 br; vec4 med; vec4 sky; vec4 on; vec4 scr; vec4 wr; vec4 fl; "
    "vec4 fl2; vec4 fl3; vec4 fl4; vec4 gh[%d]; vec4 ex; vec4 ex2; vec4 cat[3]; vec4 gs; vec4 bl; vec4 bl2; uvec4 w; uvec4 w2; uvec4 w3; uvec4 w4; };\n"
    "layout(push_constant) uniform PC { mat4 mv; PostP pp; SunP sp; uint tex[8]; } pc;\n"
    "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
    "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n"
    "layout(set = 0, binding = 3) uniform texture2DArray SUNMAP;\n"
    "layout(set = 0, binding = 4) uniform sampler SUNCMP;\n"
    "#define TIX(t) min((t) & 0xFFFFFu, 32767u)\n#define SIX(t) min((t) >> 20, 511u)\n"
    "#define PP_TEX(t) sampler2D(T2D[TIX(t)], SMP[SIX(t)])\n"
    "layout(location = 0) out vec4 outColor;\n"
    "float pp_dec(float s) { return s <= 0.04045 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4); }\n"
    "float pp_enc1(float l) { return l <= 0.0031308 ? 12.92 * l : 1.055 * pow(l, 1.0 / 2.4) - 0.055; }\n"
    "vec3 pp_lin(vec3 s) { return vec3(pp_dec(s.r), pp_dec(s.g), pp_dec(s.b)); }\n"
    "vec3 pp_enc(vec3 l) { return vec3(pp_enc1(l.r), pp_enc1(l.g), pp_enc1(l.b)); }\n"
    "float pp_y(vec3 l) { return dot(l, vec3(0.2126, 0.7152, 0.0722)); }\n"
    /* the picture a pixel (from the screen's top) lies in, -1 none */
    "int pp_view(PostP P, vec2 c) {\n"
    " int n = int(P.ex2.w);\n"
    " for (int k = 0; k < n; k++) {\n"
    "  vec4 r = P.vr[k];\n"
    "  if (c.x >= r.x && c.y >= r.y && c.x < r.x + r.z && c.y < r.y + r.w) return k;\n"
    " }\n"
    " return -1;\n"
    "}\n"
    /* its ray in the picture's eye space (z -1) */
    "vec3 pp_ray(PostP P, int k, vec2 c) {\n"
    " vec4 r = P.vr[k], q = P.vp[k];\n"
    " vec2 n = vec2((c.x - r.x) / r.z * 2.0 - 1.0, 1.0 - (c.y - r.y) / r.w * 2.0);\n"
    " return vec3((n.x + q.z) / q.x, (n.y + q.w) / q.y, -1.0);\n"
    "}\n"
    /* the eye's distance along -z of a depth (OpenGL's projection, the depth 0 near .. 1 far) */
    "float pp_z(PostP P, int k, float d) { return P.vd[k].y / ((2.0 * d - 1.0) + P.vd[k].x); }\n";

/* The air: one texel of half the screen's size for the screen's pixel 2 x (its top left one). */
static const char k_air_fs[] =
    /* the sun's share at a point of the centre picture's eye space: the cascades (one comparison of the cascade the
       distance picks, faded as the lit programs fade them), the clouds' map, else the clouds' share at the camera */
    "float pp_sun(PostP P, SunP s, vec3 pe) {\n"
    " float v = 1.0;\n"
    " if (s.k.x > 0.5) {\n"
    "  int n = int(s.w.z);\n"
    "  float d = length(pe), e = s.rad[n - 1];\n"
    "  if (d < e) {\n"
    "   int c = 0;\n"
    "   while (c < n - 1 && d > 0.9 * s.rad[c]) c++;\n"
    "   vec3 q = (s.m[c] * vec4(pe, 1.0)).xyz;\n"
    "   if (q.x > 0.0 && q.x < 1.0 && q.y > 0.0 && q.y < 1.0) {\n"
    "    float l = textureLod(sampler2DArrayShadow(SUNMAP, SUNCMP), vec4(q.xy, float(c), q.z - 0.2 / s.dep[c]), 0.0);\n"
    "    v = mix(l, 1.0, smoothstep(s.k.w * e, 0.98 * e, d));\n"
    "   }\n"
    "  }\n"
    "  v = mix(1.0, v, s.k.z);\n"
    " }\n"
    " if (s.cl.x > 0.5) {\n"
    "  uint t = s.w.x;\n"
    "  v *= textureLod(PP_TEX(t), (s.cm * vec4(pe, 1.0)).xy, 0.0).r;\n"
    " } else {\n"
    "  v *= P.sunc.w;\n"
    " }\n"
    " return v;\n"
    "}\n"
    "void main() {\n"
    " PostP P = pc.pp;\n"
    " ivec2 hp = ivec2(gl_FragCoord.xy);\n"
    " vec2 c = vec2(hp * 2) + 0.5;\n"
    " int k = pp_view(P, c);\n"
    " if (k < 0) { outColor = vec4(0.0, 0.0, 0.0, 1.0); return; }\n"
    " bool shafts = P.on.y > 0.5;\n"
    " uint td = P.w.x;\n"
    " float d = texelFetch(PP_TEX(td), hp * 2, 0).r;\n"
    " bool sky = d >= 1.0;\n"
    " if (sky && !shafts) { outColor = vec4(0.0, 0.0, 0.0, 1.0); return; }\n"
    " vec3 re = pp_ray(P, k, c);\n"
    " float rl = length(re);\n"
    " vec3 dw = vec3(dot(P.ew[k * 3].xyz, re), dot(P.ew[k * 3 + 1].xyz, re), dot(P.ew[k * 3 + 2].xyz, re)) / rl;\n"
    " vec3 ec = vec3(dot(P.ec[k * 3].xyz, re), dot(P.ec[k * 3 + 1].xyz, re), dot(P.ec[k * 3 + 2].xyz, re)) / rl;\n"
    " float D;\n"
    " if (!sky) D = pp_z(P, k, d) * rl;\n"
    " else {\n"
    "  D = P.amb.w;\n"
    "  if (dw.y > 1e-3) D = min(D, max(P.sky.x - P.sun.w, 0.0) / dw.y);\n"
    " }\n"
    " float mu = dot(dw, P.sun.xyz), g = P.med.w, g2 = g * g;\n"
    " float pr = 0.0596831 * (1.0 + mu * mu);\n"
    " float pm = 0.1193662 * (1.0 - g2) * (1.0 + mu * mu) / ((2.0 + g2) * pow(max(1.0 + g2 - 2.0 * g * mu, 1e-4), 1.5));\n"
    " int ns = int(clamp(ceil(D / 80.0), 3.0, 12.0));\n"
    " float ds = D / float(ns);\n"
    " float j = (float((hp.x & 1) * 2 + (hp.y & 1)) + 0.5) * 0.25;\n"
    " vec3 T = vec3(1.0), S = vec3(0.0), Sd = vec3(0.0), Sf = vec3(0.0);\n"
    " SunP s = pc.sp;\n"
    " for (int i = 0; i < ns; i++) {\n"
    "  float t = (float(i) + j) * ds;\n"
    "  float h = max(P.sun.w + dw.y * t, 0.0);\n"
    "  vec3 sr = P.br.rgb * exp(-h / P.med.y);\n"
    "  float em = exp(-h / P.med.z);\n"
    "  vec3 st = sr + P.med.x * em;\n"
    "  vec3 w = T * (1.0 - exp(-st * ds)) / max(st, vec3(1e-12));\n"
    "  vec3 sun = (sr * pr + P.br.w * em * pm) * P.sunc.rgb;\n"
    "  float V = shafts ? pp_sun(P, s, ec * t) : P.sunc.w;\n"
    "  S += w * (sun * V + (sr + P.br.w * em) * P.amb.rgb);\n"
    "  Sd += w * sun * (1.0 - V);\n"
    "  Sf += w * sun;\n"
    "  T *= exp(-st * ds);\n"
    " }\n"
    " float qf = pp_y(Sd) / max(pp_y(Sf), 1e-12) * (1.0 - exp(-D / P.sky.y));\n"
    " outColor = sky ? vec4(vec3(0.0), 1.0 - qf) : vec4(S, pp_y(T));\n"
    "}\n";

/* The luminances: cell q of 64 x 32 over the world's rectangle, 16 bilinear readings of the HDR picture; out: the
   mean of the log2 of those on the scenery (the depth's copy: the sky is a light, not a surface the scene's grey stands
   for: a reflected-light meter reads surfaces), 0, the cell's weight (a centre-weighted meter: 75 % of the weight
   within the circle of a third of the picture's half height, as a camera's centre-weighted metering gives its centre)
   times its share of scenery, 1. */
static const char k_lum_fs[] =
    "void main() {\n"
    " PostP P = pc.pp;\n"
    " vec2 q = floor(gl_FragCoord.xy);\n"
    " vec4 r = P.wr;\n"
    " vec2 cell = r.zw / vec2(64.0, 32.0), inv = 1.0 / P.scr.xy;\n"
    " uint th = P.w.y, td = P.w.x;\n"
    " float sl = 0.0, ns = 0.0;\n"
    " for (int i = 0; i < 16; i++) {\n"
    "  vec2 f = (vec2(float(i & 3), float(i >> 2)) + 0.5) * 0.25;\n"
    "  vec2 c = r.xy + (q + f) * cell;\n"
    "  if (td != 0u && texelFetch(PP_TEX(td), ivec2(c), 0).r >= 1.0) continue;\n"
    "  float y = pp_y(pp_lin(textureLod(PP_TEX(th), c * inv, 0.0).rgb));\n"
    "  sl += log2(max(y, 1e-6));\n"
    "  ns += 1.0;\n"
    " }\n"
    " vec2 u = (q + 0.5) / vec2(64.0, 32.0) - 0.5;\n"
    " u.x *= r.z / max(r.w, 1.0);\n"
    " float rr = length(u) * 2.0;\n"
    " float wt = (1.0 + 47.5 * (1.0 - smoothstep(0.28, 0.38, rr))) * ns * (1.0 / 16.0);\n"
    " outColor = vec4(ns > 0.0 ? sl / ns : 0.0, 0.0, wt, 1.0);\n"
    "}\n";

/* The histogram in two passes (each texel a short loop: a GPU's threads in parallel rather than one thread's long
   one). First a row of the cells at a time: texel (b, y) holds, of row y's 64 cells, the weight of those in bin b (a
   quarter EV from the scene's grey less 8 EV; the cells out of the range in the end bins) and their weighted log2; then
   texel b of the sum holds bin b's over the 32 rows. */
static const char k_hist_fs[] =
    "void main() {\n"
    " PostP P = pc.pp;\n"
    " ivec2 q = ivec2(gl_FragCoord.xy);\n"
    " uint tl = P.w2.x;\n"
    " float lo = P.ex.x - 8.0, bw = 16.0 / 64.0;\n"
    " float sw = 0.0, sl = 0.0;\n"
    " for (int x = 0; x < 64; x++) {\n"
    "  vec4 t = texelFetch(PP_TEX(tl), ivec2(x, q.y), 0);\n"
    "  float l = clamp(t.x, lo, lo + 16.0 - 1e-3);\n"
    "  if (int((l - lo) / bw) == q.x) { sw += t.z; sl += t.z * l; }\n"
    " }\n"
    " outColor = vec4(sw, sl, 0.0, 0.0);\n"
    "}\n";
static const char k_sum_fs[] =
    "void main() {\n"
    " PostP P = pc.pp;\n"
    " int b = int(gl_FragCoord.x);\n"
    " uint th = P.w2.y;\n"
    " vec4 s = vec4(0.0);\n"
    " for (int y = 0; y < 32; y++) s += texelFetch(PP_TEX(th), ivec2(b, y), 0);\n"
    " outColor = s;\n"
    "}\n";

/* The adaptation: x log2 of the exposure, y the share of the sun's disc seen (the lens's: smoothed over the time
   constant fl4.y; the clouds' share is the processor's), z that share this frame, w the measured mean (log2). A
   reading of the disc sees the sun when its depth is the sky's, or when its light passes 8 times the game's white (the
   sun through a glass that writes the depth: the scenery is shaded in the game's clamped values, the sun's disc passes
   white by far); the disc read over at least 2 pixels about its centre (a wire of a fence takes a share, not all or
   nothing), a reading past the picture's edge takes the edge's pixel (the sun just out of the field, within the hood). */
static const char k_adapt_fs[] =
    "void main() {\n"
    " PostP P = pc.pp;\n"
    " uint th = P.w3.x, tp = P.w.w, td = P.w.x, tc = P.w.y;\n"
    " float W = 0.0;\n"
    " for (int i = 0; i < 64; i++) W += texelFetch(PP_TEX(th), ivec2(i, 0), 0).x;\n"
    " float c0 = 0.4 * W, c1 = 0.95 * W, acc = 0.0, sw = 0.0, sl = 0.0;\n"
    " for (int i = 0; i < 64; i++) {\n"
    "  vec4 h = texelFetch(PP_TEX(th), ivec2(i, 0), 0);\n"
    "  float f = h.x > 0.0 ? clamp((min(acc + h.x, c1) - max(acc, c0)) / h.x, 0.0, 1.0) : 0.0;\n"
    "  sw += f * h.x;\n"
    "  sl += f * h.y;\n"
    "  acc += h.x;\n"
    " }\n"
    " float mean = sw > 0.0 ? sl / sw : P.ex.x;\n"
    " float want = clamp(P.ex.y * (P.ex.x - mean), -P.ex.z, P.ex.z);\n"
    " float m = want;\n"
    " vec4 pv = vec4(0.0);\n"
    " bool cont = P.ex2.z < 0.5 && P.ex.w > 0.0;\n"
    " if (cont) {\n"
    "  pv = texelFetch(PP_TEX(tp), ivec2(0), 0);\n"
    "  float prev = pv.x;\n"
    "  if (!isnan(prev) && !isinf(prev)) m = want + (prev - want) * exp(-P.ex.w / (want > prev ? P.ex2.y : P.ex2.x));\n"
    " }\n"
    " float now = 0.0;\n"
    " if (P.fl.z > 0.5 && td != 0u) {\n"
    "  vec4 r = P.vr[0];\n"
    "  vec2 c = r.xy + vec2((P.fl.x + 1.0) * 0.5 * r.z, (1.0 - P.fl.y) * 0.5 * r.w);\n"
    "  vec2 rad = max(P.fl.w * P.vp[0].xy * 0.5 * r.zw, vec2(2.0));\n"
    "  vec2 lo = r.xy + 0.5, hi = r.xy + r.zw - 0.5;\n"
    "  for (int i = 0; i < 32; i++) {\n"
    "   float a = float(i) * 2.3999632;\n"
    "   ivec2 x = ivec2(clamp(c + vec2(cos(a), sin(a)) * sqrt((float(i) + 0.5) / 32.0) * rad, lo, hi));\n"
    "   bool seen = texelFetch(PP_TEX(td), x, 0).r >= 1.0;\n"
    "   if (!seen && tc != 0u) seen = pp_y(pp_lin(texelFetch(PP_TEX(tc), x, 0).rgb)) >= 8.0;\n"
    "   if (seen) now += 1.0 / 32.0;\n"
    "  }\n"
    " }\n"
    " float vis = now;\n"
    " if (cont && !isnan(pv.y) && !isinf(pv.y) && P.fl4.y > 0.0) vis = now + (clamp(pv.y, 0.0, 1.0) - now) * exp(-P.ex.w / P.fl4.y);\n"
    /* the second texel: ~Grade Sun's facing of the sun Fs (0 to 0.5): half the share of the disc seen, the sun within
       the centre picture (faded over its last tenth to its edge), through the clouds at the camera, by its height;
       coming with the pupil's time toward the light, going with its time toward the dark */
    " if (int(gl_FragCoord.x) == 1) {\n"
    "  float fs = 0.0;\n"
    "  if (P.gs.x > 0.5 && P.fl.z > 0.5) {\n"
    "   vec2 n = abs(P.fl.xy);\n"
    "   fs = 0.5 * (1.0 - smoothstep(0.9, 1.0, max(n.x, n.y))) * vis * P.sunc.w * P.gs.w;\n"
    "  }\n"
    "  float q = fs;\n"
    "  if (cont) {\n"
    "   float pq = texelFetch(PP_TEX(tp), ivec2(1, 0), 0).x;\n"
    "   if (!isnan(pq) && !isinf(pq)) q = fs + (clamp(pq, 0.0, 0.5) - fs) * exp(-P.ex.w / (fs > pq ? P.ex2.x : P.ex2.y));\n"
    "  }\n"
    "  outColor = vec4(q, 0.0, 0.0, 0.0);\n"
    "  return;\n"
    " }\n"
    " outColor = vec4(m, vis, now, mean);\n"
    "}\n";

/* ~Bloom's first level (half the screen's size): each texel the mean of its 4 pixels as the pass of the effects takes
   them before the lens (each one's light held to the cap, the surfaces' white, the air), exposed, then only the light
   past the threshold, with a soft knee of half the threshold (the light just past it fades in). */
static const char k_pre_fs[] =
    "void main() {\n"
    " PostP P = pc.pp;\n"
    " ivec2 hp = ivec2(gl_FragCoord.xy), fm = ivec2(P.scr.xy) - 1;\n"
    " uint th = P.w.y, td = P.w.x;\n"
    " bool cat = P.cat[0].w > 0.5;\n"
    " mat3 cm = mat3(P.cat[0].xyz, P.cat[1].xyz, P.cat[2].xyz);\n"
    " vec3 acc = vec3(0.0);\n"
    " for (int i = 0; i < 4; i++) {\n"
    "  ivec2 q = min(hp * 2 + ivec2(i & 1, i >> 1), fm);\n"
    "  vec3 l = pp_lin(texelFetch(PP_TEX(th), q, 0).rgb);\n"
    "  float dq = td != 0u ? texelFetch(PP_TEX(td), q, 0).r : 0.0;\n"
    "  if (cat && dq < 1.0) l = max(cm * l, vec3(0.0));\n"
    /* the sun's disc seen (the sky's depth, or a light past 8 times the white: the sun through a glass) gives its own
       light, the scene's sun over the disc's solid angle (the sky draws it at a picture's value, not as the light it
       is), held to the cap like any pixel */
    "  if (P.fl.z > 0.5 && (dq >= 1.0 || pp_y(l) >= 8.0)) {\n"
    "   vec2 c = vec2(q) + 0.5;\n"
    "   int k = pp_view(P, c);\n"
    "   if (k >= 0) {\n"
    "    vec3 re = pp_ray(P, k, c);\n"
    "    vec3 ec = normalize(vec3(dot(P.ec[k * 3].xyz, re), dot(P.ec[k * 3 + 1].xyz, re), dot(P.ec[k * 3 + 2].xyz, re)));\n"
    "    if (dot(ec, P.fl3.xyz) > cos(P.fl.w)) l = max(l, P.fl2.rgb / (3.14159265 * P.fl.w * P.fl.w));\n"
    "   }\n"
    "  }\n"
    "  float y = pp_y(l);\n"
    "  if (y > P.bl.w) l *= P.bl.w / y;\n"
    "  acc += l;\n"
    " }\n"
    " vec3 l = acc * 0.25;\n"
    " if (P.on.x > 0.5) { vec4 a = texelFetch(PP_TEX(P.w.z), hp, 0); l = max(l * a.a + a.rgb, vec3(0.0)); }\n"
    " if (P.on.w > 0.5) l *= exp2(texelFetch(PP_TEX(P.w2.z), ivec2(0), 0).x);\n"
    " float y = pp_y(l), T = P.bl.y, kn = 0.5 * T;\n"
    " float sq = clamp(y - T + kn, 0.0, 2.0 * kn);\n"
    " sq = sq * sq / (4.0 * kn + 1e-5);\n"
    /* alpha: ~Glare's source, the light past its own threshold */
    " outColor = vec4(l * (max(sq, y - T) / max(y, 1e-5)), P.bl2.x > 0.5 ? max(y - P.bl2.y, 0.0) : 0.0);\n"
    "}\n";
/* ~Glare's streaks (Kawase 2003): each channel one line through the source, 7 readings along it b texels apart,
   weighed a^(b |s|) and normalised. pc.mv[0]: the source's texel, the target's; [1] b, a, 1 for the first pass (the
   source's alpha into every channel); [2], [3] the 4 lines' directions; pc.tex[0] the source. */
static const char k_streak_fs[] =
    "void main() {\n"
    " vec2 ts = pc.mv[0].xy, uv = gl_FragCoord.xy * pc.mv[0].zw;\n"
    " float b = pc.mv[1].x, a = pc.mv[1].y;\n"
    " bool first = pc.mv[1].z > 0.5;\n"
    " vec2 dir[4] = vec2[4](pc.mv[2].xy, pc.mv[2].zw, pc.mv[3].xy, pc.mv[3].zw);\n"
    " uint t = pc.tex[0];\n"
    " vec4 o = vec4(0.0);\n"
    " float ws = 0.0;\n"
    " for (int s = -3; s <= 3; s++) {\n"
    "  float w = pow(a, b * abs(float(s)));\n"
    "  ws += w;\n"
    "  for (int c = 0; c < 4; c++) {\n"
    "   vec4 v = textureLod(PP_TEX(t), uv + dir[c] * ts * (b * float(s)), 0.0);\n"
    "   o[c] += w * (first ? v.a : v[c]);\n"
    "  }\n"
    " }\n"
    " outColor = o / ws;\n"
    "}\n";
/* A level down (Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014): 13
   bilinear readings of the level above, five boxes of 2 x 2 texels (the centre one 0.5, the four about it 0.125
   each). pc.mv[0]: the source's texel, the target's; pc.tex[0] the source. */
static const char k_down_fs[] =
    "void main() {\n"
    " vec2 ts = pc.mv[0].xy, uv = gl_FragCoord.xy * pc.mv[0].zw;\n"
    " uint t = pc.tex[0];\n"
    "#define S(x, y) textureLod(PP_TEX(t), uv + ts * vec2(x, y), 0.0)\n"
    " vec4 o = S(0.0, 0.0) * 0.125;\n"
    " o += (S(-2.0, -2.0) + S(2.0, -2.0) + S(-2.0, 2.0) + S(2.0, 2.0)) * 0.03125;\n"
    " o += (S(0.0, -2.0) + S(-2.0, 0.0) + S(2.0, 0.0) + S(0.0, 2.0)) * 0.0625;\n"
    " o += (S(-1.0, -1.0) + S(1.0, -1.0) + S(-1.0, 1.0) + S(1.0, 1.0)) * 0.125;\n"
    " outColor = o;\n"
    "}\n";
/* A level up: the level down at this size plus the coarser sum through a 3 x 3 tent of one coarse texel (Jimenez
   2014): every level added with the same weight. pc.mv[0]: the coarse texel, the target's; pc.tex[0] the level down,
   pc.tex[1] the coarser sum. */
static const char k_up_fs[] =
    "void main() {\n"
    " vec2 ts = pc.mv[0].xy, uv = gl_FragCoord.xy * pc.mv[0].zw;\n"
    " uint t = pc.tex[1];\n"
    "#define S(x, y) textureLod(PP_TEX(t), uv + ts * vec2(x, y), 0.0)\n"
    " vec4 o = S(0.0, 0.0) * 4.0;\n"
    " o += (S(0.0, -1.0) + S(-1.0, 0.0) + S(1.0, 0.0) + S(0.0, 1.0)) * 2.0;\n"
    " o += S(-1.0, -1.0) + S(1.0, -1.0) + S(-1.0, 1.0) + S(1.0, 1.0);\n"
    " outColor = texelFetch(PP_TEX(pc.tex[0]), ivec2(gl_FragCoord.xy), 0) + o * (1.0 / 16.0);\n"
    "}\n";

/* What vk_tone.c's pass of the effects calls on the HDR picture's value s at pixel p: the effects, back in the
   picture's values (sRGB). */
static const char k_apply[] =
    "float pp_zl(PostP P, float d) { return P.vd[0].y / ((2.0 * d - 1.0) + P.vd[0].x); }\n"
    "vec3 post_apply(vec3 s, ivec2 p) {\n"
    " PostP P = pc.pp;\n"
    " vec3 l = pp_lin(s);\n"
    " if (P.cat[0].w > 0.5 && (P.w.x == 0u || texelFetch(PP_TEX(P.w.x), p, 0).r < 1.0))\n"
    "  l = max(mat3(P.cat[0].xyz, P.cat[1].xyz, P.cat[2].xyz) * l, vec3(0.0));\n"
    " if (P.on.x > 0.5) {\n"
    "  uint ta = P.w.z, td = P.w.x;\n"
    "  vec2 x = vec2(p) * 0.5;\n"
    "  ivec2 t0 = ivec2(floor(x)), hm = ivec2(P.scr.zw) - 1;\n"
    "  vec2 f = x - vec2(t0);\n"
    "  float zp = pp_zl(P, texelFetch(PP_TEX(td), p, 0).r);\n"
    "  vec4 acc = vec4(0.0);\n"
    "  float ws = 0.0;\n"
    "  for (int i = 0; i < 4; i++) {\n"
    "   ivec2 o = ivec2(i & 1, i >> 1);\n"
    "   float wb = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);\n"
    "   if (wb <= 0.0) continue;\n"
    "   ivec2 t = min(t0 + o, hm);\n"
    "   float rel = (pp_zl(P, texelFetch(PP_TEX(td), t * 2, 0).r) - zp) / zp;\n"
    "   float w = wb / (1e-4 + rel * rel);\n"
    "   acc += w * texelFetch(PP_TEX(ta), t, 0);\n"
    "   ws += w;\n"
    "  }\n"
    "  if (ws > 0.0) {\n"
    "   acc /= ws;\n"
    "   l = max(l * acc.a + acc.rgb, vec3(0.0));\n"
    "  }\n"
    " }\n"
    /* ~Bloom: the pyramid's sum at the pixel (exposed: back to the light before the exposure) times each level's share,
       added keeping the pixel's colour where the bloom outweighs it (the more saturated the pixel, the more its hue
       kept: the idea of a colour-keeping bloom, the specification's 11.3) */
    " if (P.bl.x > 0.5) {\n"
    "  vec3 B = P.bl.z * textureLod(PP_TEX(P.w4.x), (vec2(p) + 0.5) / (2.0 * P.scr.zw), 0.0).rgb;\n"
    "  if (P.on.w > 0.5) B *= exp2(-texelFetch(PP_TEX(P.w2.z), ivec2(0), 0).x);\n"
    "  float yl = pp_y(l), yb = pp_y(B), mx = max(l.r, max(l.g, l.b));\n"
    "  vec3 c = l + B;\n"
    "  if (yl > 1e-6 && mx > 0.0)\n"
    "   c = mix(c, l * ((yl + yb) / yl), clamp(yb / (yl + yb), 0.0, 1.0) * (mx - min(l.r, min(l.g, l.b))) / mx);\n"
    "  l = c;\n"
    " }\n"
    /* ~Glare: the 7 lines' mean times its strength, in the colour of the bloom's light about the pixel, added */
    " if (P.bl2.x > 0.5) {\n"
    "  uint ga = P.w4.y, gb = P.w4.z;\n"
    "  vec2 uq = (vec2(p) + 0.5) / (4.0 * vec2(textureSize(PP_TEX(ga), 0)));\n"
    "  vec4 sa = textureLod(PP_TEX(ga), uq, 0.0), sb = textureLod(PP_TEX(gb), uq, 0.0);\n"
    "  float G = P.bl2.z * (sa.r + sa.g + sa.b + sa.a + sb.r + sb.g + sb.b) / 7.0;\n"
    "  if (P.on.w > 0.5) G *= exp2(-texelFetch(PP_TEX(P.w2.z), ivec2(0), 0).x);\n"
    "  vec3 u0 = textureLod(PP_TEX(P.w4.x), (vec2(p) + 0.5) / (2.0 * P.scr.zw), 0.0).rgb;\n"
    "  float y0 = pp_y(u0);\n"
    "  l += G * (y0 > 1e-6 ? min(u0 / y0, vec3(4.0)) : vec3(1.0));\n"
    " }\n"
    " if (P.on.z > 0.5 || P.on.w > 0.5) {\n"
    "  uint tq = P.w2.z;\n"
    "  vec4 ad = texelFetch(PP_TEX(tq), ivec2(0), 0);\n"
    /* the lens: the sun's irradiance into it (fl2.rgb) times the share of its disc seen (ad.y), the glare by the pixel's
       angle from the sun in every main picture (its ray brought into the centre's eye space), the ghosts in the centre
       picture (on the line from its axis to the sun, in its projection's units: the ultra-wide's too) */
    "  float sv = ad.y;\n"
    "  if (P.on.z > 0.5 && P.fl.z > 0.5 && sv > 1e-4) {\n"
    "   vec2 c = vec2(p) + 0.5;\n"
    "   int k = pp_view(P, c);\n"
    "   if (k >= 0) {\n"
    "    vec3 re = pp_ray(P, k, c);\n"
    "    vec3 ec = normalize(vec3(dot(P.ec[k * 3].xyz, re), dot(P.ec[k * 3 + 1].xyz, re), dot(P.ec[k * 3 + 2].xyz, re)));\n"
    "    float th = 2.0 * asin(min(0.5 * length(ec - P.fl3.xyz), 1.0));\n"
    "    if (th < P.fl4.x) {\n"
    "     float t = 1.0 - th * th / (P.fl4.x * P.fl4.x);\n"
    "     l += P.fl2.rgb * (sv * P.fl2.w * t * t / (th * th + P.fl3.w));\n"
    "    }\n"
    "    if (k == 0) {\n"
    "     vec4 r = P.vr[0];\n"
    "     vec2 n = vec2((c.x - r.x) / r.z * 2.0 - 1.0, 1.0 - (c.y - r.y) / r.w * 2.0);\n"
    "     vec2 ax = -P.vp[0].zw, sc = P.vp[0].xy;\n"
    "     vec3 gs = vec3(0.0);\n"
    "     int ng = int(P.w2.w);\n"
    "     for (int i = 0; i < ng; i++) {\n"
    "      vec4 h = P.gh[i];\n"
    "      float rg = max(h.y, P.fl.w);\n"
    "      float d = length((n - (ax + (P.fl.xy - ax) * h.x)) / (rg * sc));\n"
    "      float e = P.fl.w / rg;\n"
    "      float a = 1.0 - smoothstep(1.0 - e, 1.0 + e, d);\n"
    "      int ch = int(h.w);\n"
    "      gs[ch] += a * h.z * P.fl2[ch];\n"
    "     }\n"
    "     l += gs * sv;\n"
    "    }\n"
    "   }\n"
    "  }\n"
    "  if (P.on.w > 0.5) l *= exp2(ad.x);\n"
    " }\n"
    " return pp_enc(l);\n"
    "}\n"
    /* What the pass calls on the screen's value d after the table (gd: the table's value of the 18 % grey): ~Grade Sun
       (game/grade.c sun_terms), with the facing of the sun Fs of the adaptation's second texel: a contrast about the
       grey (a power each side, 1 + (k_half - 1) Fs / 0.5), the brightness (a power that takes the grey to its factor
       1 - 0.25 Fs^0.67 (1 - 1.25 PR^2) to the curve's log slope), the colourfulness about the luminance x
       (1 - 0.75 Fs (1 - 0.65 PR^2)), PR 0.5 */
    "vec3 post_after(vec3 d, float gd) {\n"
    " PostP P = pc.pp;\n"
    " if (P.gs.x < 0.5) return d;\n"
    " float fs = clamp(texelFetch(PP_TEX(P.w2.z), ivec2(1, 0), 0).x, 0.0, 0.5);\n"
    " if (!(fs > 1e-4) || !(gd > 0.01 && gd < 0.99)) return d;\n"
    " float k = 1.0 + P.gs.y * fs / 0.5;\n"
    " vec3 lo = gd * pow(max(d, vec3(0.0)) / gd, vec3(k));\n"
    " vec3 hi = 1.0 - (1.0 - gd) * pow(max(1.0 - d, vec3(0.0)) / (1.0 - gd), vec3(k));\n"
    " d = mix(lo, hi, step(vec3(gd), d));\n"
    " float b = 1.0 - 0.25 * pow(fs, 0.67) * (1.0 - 1.25 * 0.25);\n"
    " d = pow(max(d, vec3(0.0)), vec3(1.0 + P.gs.z * log(b) / log(gd)));\n"
    " float y = dot(d, vec3(0.2126, 0.7152, 0.0722));\n"
    " return max(vec3(y) + (d - vec3(y)) * (1.0 - 0.75 * fs * (1.0 - 0.65 * 0.25)), vec3(0.0));\n"
    "}\n";

static const char k_tri_vs[] =
    "#version 460\nvoid main() {\n vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
    " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n}\n";

static const char *head(void) {
    if (!P.head[0]) snprintf(P.head, sizeof(P.head), k_head_fmt, vk_prog_sun_block(), GFX_POST_GHOSTS, VK_SAMPLERS);
    return P.head;
}

const char *vk_post_tone_text(void) {
    static char text[24576];
    if (!text[0]) snprintf(text, sizeof(text), "%s%s", head(), k_apply);
    return text;
}

static VkShaderModule module_of(const char *body, int stage, const char *what) {
    char err[1024], *text;
    size_t words = 0, cap = strlen(head()) + strlen(body) + 16;
    uint32_t *code;
    VkShaderModule m;
    text = malloc(cap);
    if (!text) return 0;
    if (stage == 0) snprintf(text, cap, "%s", body);
    else snprintf(text, cap, "%s%s", head(), body);
    code = vk_spirv(text, stage, 0, "main", &words, err, sizeof(err));
    free(text);
    if (!code) {
        pc_log("sky effects: %s does not compile: %s", what, err);
        return 0;
    }
    m = vk_shader_module(code, words);
    free(code);
    return m;
}

/* A pipeline of one triangle over the target (one sample, no depth, no blending) into `format`. */
static VkPipeline tri_pipeline(VkShaderModule fs, VkFormat format) {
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
    VkGraphicsPipelineCreateInfo ci;
    VkPipeline pipe = 0;
    memset(st, 0, sizeof(st));
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = P.vs;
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
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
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
    ri.pColorAttachmentFormats = &format;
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
    ci.layout = vk_prog_layout();
    if (vkCreateGraphicsPipelines(VC.device, 0, 1, &ci, 0, &pipe) != VK_SUCCESS) pipe = 0;
    return pipe;
}

static int programs_make(void) {
    if (P.air_p && P.lum_p && P.hist_p && P.sum_p && P.adapt_p) return 1;
    if (P.failed) return 0;
    if (!P.vs) P.vs = module_of(k_tri_vs, 0, "the triangle");
    if (!P.air_fs) P.air_fs = module_of(k_air_fs, 1, "the air");
    if (!P.lum_fs) P.lum_fs = module_of(k_lum_fs, 1, "the luminances");
    if (!P.hist_fs) P.hist_fs = module_of(k_hist_fs, 1, "the histogram's rows");
    if (!P.sum_fs) P.sum_fs = module_of(k_sum_fs, 1, "the histogram");
    if (!P.adapt_fs) P.adapt_fs = module_of(k_adapt_fs, 1, "the adaptation");
    if (P.vs && P.air_fs && !P.air_p) P.air_p = tri_pipeline(P.air_fs, VK_FORMAT_R16G16B16A16_SFLOAT);
    if (P.vs && P.lum_fs && !P.lum_p) P.lum_p = tri_pipeline(P.lum_fs, VK_FORMAT_R16G16B16A16_SFLOAT);
    if (P.vs && P.hist_fs && !P.hist_p) P.hist_p = tri_pipeline(P.hist_fs, VK_FORMAT_R32G32B32A32_SFLOAT);
    if (P.vs && P.sum_fs && !P.sum_p) P.sum_p = tri_pipeline(P.sum_fs, VK_FORMAT_R32G32B32A32_SFLOAT);
    if (P.vs && P.adapt_fs && !P.adapt_p) P.adapt_p = tri_pipeline(P.adapt_fs, VK_FORMAT_R32G32B32A32_SFLOAT);
    if (!P.air_p || !P.lum_p || !P.hist_p || !P.sum_p || !P.adapt_p) {
        P.failed = 1;
        pc_log("sky effects: their programs cannot be made: the world is shown without them");
        return 0;
    }
    return 1;
}

/* ---- the pictures ---- */

static void img_free(PostImg *m, int now) {
    if (m->tex) vk_tex_unregister(m->tex);
    if (now) {
        if (VC.device) {
            if (m->view) vkDestroyImageView(VC.device, m->view, 0);
            if (m->image) vkDestroyImage(VC.device, m->image, 0);
        }
        vk_mem_free_now(&m->mem);
    } else {
        if (m->image) vk_later_image(m->image, m->view);
        if (m->mem.page) vk_mem_free_later(&m->mem);
    }
    memset(m, 0, sizeof(*m));
}

static int img_make(PostImg *m, int w, int h, VkFormat format, const char *name) {
    VkImageCreateInfo ci;
    VkImageViewCreateInfo vi;
    VkMemoryRequirements req;
    if (m->image && m->w == w && m->h == h) return 1;
    img_free(m, 0);
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent.width = (uint32_t)w;
    ci.extent.height = (uint32_t)h;
    ci.extent.depth = 1;
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (vkCreateImage(VC.device, &ci, 0, &m->image) != VK_SUCCESS) {
        m->image = 0;
        return 0;
    }
    vk_core_name(VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)m->image, "sky effects: %s %dx%d", name, w, h);
    vkGetImageMemoryRequirements(VC.device, m->image, &req);
    if (!vk_mem_image(&req, &m->mem)) {
        img_free(m, 1);
        return 0;
    }
    vkBindImageMemory(VC.device, m->image, m->mem.memory, m->mem.offset);
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = m->image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(VC.device, &vi, 0, &m->view) != VK_SUCCESS) {
        m->view = 0;
        img_free(m, 1);
        return 0;
    }
    m->tex = vk_tex_register(m->image, m->view, w, h, 0, 1);
    if (!m->tex) {
        img_free(m, 1);
        return 0;
    }
    vk_tex_note(m->tex, "(the sky's effects)");
    m->w = w;
    m->h = h;
    return 1;
}

static uint32_t word_of(unsigned tex) {
    int i = tex ? vk_tex_index(tex) : -1;
    return i < 0 ? 0u : VK_TEX_WORD(i, VK_SAMPLER(0, 0));
}

/* One triangle over all of m (what it held is not kept), then m read by the pixel programs; mv (4 floats) and tex (2
   words) the push block's own when given. */
static void pass_with(VkCommandBuffer cb, PostImg *m, VkPipeline pipe, VkDeviceAddress sun, const float *mv, const uint32_t *tex) {
    /* (mv: 16 floats) */
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca;
    VkViewport v;
    VkRect2D r;
    VkPush pc;
    VkDescriptorSet set;
    vk_barrier(cb, m->image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    memset(&ca, 0, sizeof(ca));
    ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    ca.imageView = m->view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = (uint32_t)m->w;
    ri.renderArea.extent.height = (uint32_t)m->h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    set = vk_tex_set();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
    memset(&v, 0, sizeof(v));
    v.width = (float)m->w;
    v.height = (float)m->h;
    v.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &v);
    r.offset.x = r.offset.y = 0;
    r.extent = ri.renderArea.extent;
    vkCmdSetScissor(cb, 0, 1, &r);
    memset(&pc, 0, sizeof(pc));
    pc.p0 = P.blk;
    pc.p1 = sun;
    if (mv) memcpy(pc.mv, mv, 16 * sizeof(float));
    if (tex) memcpy(pc.tex, tex, 2 * sizeof(uint32_t));
    vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    vk_barrier(cb, m->image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

static void pass_into(VkCommandBuffer cb, PostImg *m, VkPipeline pipe, VkDeviceAddress sun) {
    pass_with(cb, m, pipe, sun, 0, 0);
}

/* ~Bloom's programs, made at its first frame (the other effects go on without them when they fail) */
static int bloom_programs(void) {
    if (P.pre_p && P.down_p && P.up_p && P.streak_p) return 1;
    if (P.bloom_failed || !P.vs) return 0;
    if (!P.pre_fs) P.pre_fs = module_of(k_pre_fs, 1, "the bloom's first level");
    if (!P.down_fs) P.down_fs = module_of(k_down_fs, 1, "the bloom's level down");
    if (!P.up_fs) P.up_fs = module_of(k_up_fs, 1, "the bloom's level up");
    if (!P.streak_fs) P.streak_fs = module_of(k_streak_fs, 1, "the glare's streaks");
    if (P.pre_fs && !P.pre_p) P.pre_p = tri_pipeline(P.pre_fs, VK_FORMAT_R16G16B16A16_SFLOAT);
    if (P.down_fs && !P.down_p) P.down_p = tri_pipeline(P.down_fs, VK_FORMAT_R16G16B16A16_SFLOAT);
    if (P.up_fs && !P.up_p) P.up_p = tri_pipeline(P.up_fs, VK_FORMAT_R16G16B16A16_SFLOAT);
    if (P.streak_fs && !P.streak_p) P.streak_p = tri_pipeline(P.streak_fs, VK_FORMAT_R16G16B16A16_SFLOAT);
    if (!P.pre_p || !P.down_p || !P.up_p || !P.streak_p) {
        P.bloom_failed = 1;
        pc_log("sky effects: the bloom's programs cannot be made: the picture is shown without it");
        return 0;
    }
    return 1;
}

/* The pyramid's levels for a first level of w x h: halved down to a level of 8 rows or more (the last one's texel
   about an eighth of the picture's height: the bloom's reach) */
static int bloom_make(int w, int h) {
    int k, n = 1;
    if (!bloom_programs()) return 0;
    if (!img_make(&P.bd[0], w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "the bloom's level")) return 0;
    while (n < BLOOM_MAX && (h + 1) / 2 >= 8) {
        w = (w + 1) / 2;
        h = (h + 1) / 2;
        if (!img_make(&P.bd[n], w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "the bloom's level") ||
            !img_make(&P.bu[n - 1], P.bd[n - 1].w, P.bd[n - 1].h, VK_FORMAT_R16G16B16A16_SFLOAT, "the bloom's sum"))
            return 0;
        n++;
    }
    for (k = n; k < BLOOM_MAX; k++) img_free(&P.bd[k], 0);
    for (k = n - 1; k < BLOOM_MAX; k++) img_free(&P.bu[k], 0);
    P.nb = n;
    return 1;
}

/* ---- the frame ---- */

void vk_post_set(const GfxPost *p, unsigned frame) {
    if (!p || p->views < 1 || p->views > GFX_POST_VIEWS) return;
    P.p = *p;
    P.have = 1;
    P.frame = frame;
    P.sun = P.sun_at && P.sun_epoch == vk_arena_epoch ? P.sun_at : 0;
    vk_tone_grade(p->grade ? p->chroma : 1.0f, &p->gr);
}

void vk_post_sun(VkDeviceAddress addr, unsigned epoch) {
    P.sun_at = addr;
    P.sun_epoch = epoch;
}

int vk_post_wants(unsigned frame, int mode) {
    int f = 0;
    if (!P.have || P.frame != frame) {
        /* a frame without the sky's effects (the menus, the showroom): the curve without the grade */
        vk_tone_grade(1.0f, 0);
        return 0;
    }
    if (mode != 1 || P.failed || !vk_live() || !programs_make()) return 0;
    if (P.first_done != frame) {
        if (P.p.haze) f |= VK_POST_AIR | VK_POST_DEPTH;
        if (P.p.flare || P.p.expo || P.p.gr.sun) f |= VK_POST_MEASURE | VK_POST_DEPTH;
        if (P.p.gr.bloom || P.p.gr.glare) f |= VK_POST_BLOOM | VK_POST_DEPTH;
        if (P.p.grade) f |= VK_POST_GRADE | VK_POST_DEPTH;
        if (f) f |= VK_POST_FIRST;
    } else {
        if (P.p.expo && P.measured && P.measured_frame == frame) f |= VK_POST_EXPO;
        if (P.p.grade) f |= VK_POST_GRADE;
    }
    return f;
}

VkDeviceAddress vk_post_begin(int wants, int w, int h, const VkRect2D *r, unsigned hdr_tex, unsigned depth_tex) {
    const GfxPost *p = &P.p;
    VkSpan b;
    float *f;
    uint32_t *u;
    int k, air, measure, bloom, glare, hw = (w + 1) / 2, hh = (h + 1) / 2;
    P.flags = 0;
    P.blk = 0;
    if (!wants || w <= 0 || h <= 0) return 0;
    if (wants & VK_POST_FIRST) P.first_done = P.frame;
    air = (wants & VK_POST_AIR) && depth_tex && img_make(&P.air, hw, hh, VK_FORMAT_R16G16B16A16_SFLOAT, "the air");
    measure = (wants & VK_POST_MEASURE) && img_make(&P.lum, LUM_W, LUM_H, VK_FORMAT_R16G16B16A16_SFLOAT, "the luminances") &&
              img_make(&P.hist, HIST_N, LUM_H, VK_FORMAT_R32G32B32A32_SFLOAT, "the histogram's rows") &&
              img_make(&P.sum, HIST_N, 1, VK_FORMAT_R32G32B32A32_SFLOAT, "the histogram");
    if (measure && (!P.adapt[0].image || !P.adapt[1].image)) {
        P.measured = 0;
        measure = img_make(&P.adapt[0], 2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, "the adaptation") &&
                  img_make(&P.adapt[1], 2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, "the adaptation");
    }
    bloom = (wants & VK_POST_BLOOM) && (p->gr.bloom || p->gr.glare) && bloom_make(hw, hh);
    glare = bloom && p->gr.glare && P.nb >= 2;
    for (k = 0; k < 4 && glare; k++) glare = img_make(&P.gl[k], P.bd[1].w, P.bd[1].h, VK_FORMAT_R16G16B16A16_SFLOAT, "the glare's streaks");
    if (!air && !measure && !bloom && !(wants & (VK_POST_EXPO | VK_POST_GRADE))) return 0;
    b = vk_arena(R_ROWS * 16, 16);
    if (!b.map) return 0;
    f = (float *)b.map;
    u = (uint32_t *)b.map;
    memset(f, 0, R_ROWS * 16);
    for (k = 0; k < p->views; k++) {
        int i;
        f[(R_VR + k) * 4 + 0] = p->rect[k][0];
        f[(R_VR + k) * 4 + 1] = (float)h - (p->rect[k][1] + p->rect[k][3]);
        f[(R_VR + k) * 4 + 2] = p->rect[k][2];
        f[(R_VR + k) * 4 + 3] = p->rect[k][3];
        memcpy(f + (R_VP + k) * 4, p->proj[k], 4 * sizeof(float));
        f[(R_VD + k) * 4 + 0] = p->proj[k][4];
        f[(R_VD + k) * 4 + 1] = p->proj[k][5];
        for (i = 0; i < 3; i++) {
            memcpy(f + (R_EW + k * 3 + i) * 4, p->e2w[k] + i * 3, 3 * sizeof(float));
            memcpy(f + (R_EC + k * 3 + i) * 4, p->e2c[k] + i * 3, 3 * sizeof(float));
        }
    }
    memcpy(f + R_SUN * 4, p->sun, 3 * sizeof(float));
    f[R_SUN * 4 + 3] = p->eye_h;
    memcpy(f + R_SUNC * 4, p->sun_air, 3 * sizeof(float));
    f[R_SUNC * 4 + 3] = p->sun_seen;
    memcpy(f + R_AMB * 4, p->sky_air, 3 * sizeof(float));
    f[R_AMB * 4 + 3] = p->reach;
    memcpy(f + R_BR * 4, p->beta_r, 3 * sizeof(float));
    f[R_BR * 4 + 3] = p->beta_m;
    f[R_MED * 4 + 0] = p->ext_m;
    f[R_MED * 4 + 1] = p->h_r;
    f[R_MED * 4 + 2] = p->h_m;
    f[R_MED * 4 + 3] = p->g;
    f[R_SKY * 4] = p->cloud_base;
    f[R_SKY * 4 + 1] = p->aerial;
    f[R_ON * 4 + 0] = air ? 1.0f : 0.0f;
    f[R_ON * 4 + 1] = air && p->shafts && P.sun ? 1.0f : 0.0f;
    f[R_ON * 4 + 2] = measure && p->flare ? 1.0f : 0.0f;
    f[R_ON * 4 + 3] = p->expo && (measure || (wants & VK_POST_EXPO)) ? 1.0f : 0.0f;
    f[R_SCR * 4 + 0] = (float)w;
    f[R_SCR * 4 + 1] = (float)h;
    f[R_SCR * 4 + 2] = (float)hw;
    f[R_SCR * 4 + 3] = (float)hh;
    f[R_WR * 4 + 0] = (float)r->offset.x;
    f[R_WR * 4 + 1] = (float)r->offset.y;
    f[R_WR * 4 + 2] = (float)r->extent.width;
    f[R_WR * 4 + 3] = (float)r->extent.height;
    memcpy(f + R_FL * 4, p->sun_ndc, 2 * sizeof(float));
    f[R_FL * 4 + 2] = p->sun_on;
    f[R_FL * 4 + 3] = p->sun_rad;
    memcpy(f + R_FL2 * 4, p->sun_lens, 3 * sizeof(float));
    f[R_FL2 * 4 + 3] = p->glare[0];
    memcpy(f + R_FL3 * 4, p->sun_eye, 3 * sizeof(float));
    f[R_FL3 * 4 + 3] = p->glare[1];
    f[R_FL4 * 4 + 0] = p->glare[2];
    f[R_FL4 * 4 + 1] = p->vis_tau;
    memcpy(f + R_GH * 4, p->ghost, sizeof(p->ghost));
    f[R_EX * 4 + 0] = p->expo_target;
    f[R_EX * 4 + 1] = p->expo_k;
    f[R_EX * 4 + 2] = p->expo_range;
    f[R_EX * 4 + 3] = p->dt;
    f[R_EX2 * 4 + 0] = p->expo_bright;
    f[R_EX2 * 4 + 1] = p->expo_dark;
    f[R_EX2 * 4 + 2] = p->dt <= 0.0f || !P.measured ? 1.0f : 0.0f;
    f[R_EX2 * 4 + 3] = (float)p->views;
    if ((wants & VK_POST_GRADE) && p->grade) {
        /* Rec. 709 to CAT02's cones (sky.c's), the gains, back: the matrix's columns */
        static const float m[3][3] = {{0.3904725f, 0.5499044f, 0.0089016f}, {0.0709259f, 0.9631074f, 0.0013581f}, {0.0231427f, 0.1280122f, 0.9360519f}};
        static const float mi[3][3] = {{2.8583111f, -1.6287080f, -0.0248187f}, {-0.2104348f, 1.1584149f, 0.0003205f}, {-0.0418895f, -0.1181543f, 1.0688866f}};
        int i, j, c;
        for (j = 0; j < 3; j++) {
            for (i = 0; i < 3; i++) {
                float a = 0.0f;
                for (c = 0; c < 3; c++) a += mi[i][c] * p->cat[c] * m[c][j];
                f[(R_CAT + j) * 4 + i] = a;
            }
        }
        f[R_CAT * 4 + 3] = 1.0f;
    }
    /* ~Grade Sun (game/grade.c sun_terms): drawn after the table while the adaptation holds the facing of the sun */
    if (p->gr.sun && P.adapt[P.cur ^ (measure ? 1 : 0)].tex && (measure || P.measured)) {
        f[R_GS * 4 + 0] = 1.0f;
        memcpy(f + R_GS * 4 + 1, p->gr.sun_p, 3 * sizeof(float));
    }
    /* ~Bloom (game/grade.c bloom_terms): its pyramid this pass, added by ~Bloom; ~Glare's streaks (glare_terms) */
    if (bloom) {
        f[R_BL * 4 + 0] = p->gr.bloom ? 1.0f : 0.0f;
        memcpy(f + R_BL * 4 + 1, p->gr.bloom_p, 3 * sizeof(float));
    }
    if (glare) {
        f[R_BL2 * 4 + 0] = 1.0f;
        memcpy(f + R_BL2 * 4 + 1, p->gr.glare_p, 2 * sizeof(float));
    }
    /* the words; the adaptation: the one measured last is read before, the other written now */
    if (measure) P.cur ^= 1;
    u[R_W * 4 + 0] = depth_tex ? word_of(depth_tex) : 0u;
    u[R_W * 4 + 1] = word_of(hdr_tex);
    u[R_W * 4 + 2] = air ? word_of(P.air.tex) : 0u;
    u[R_W * 4 + 3] = measure ? word_of(P.adapt[P.cur ^ 1].tex) : 0u;
    u[R_W2 * 4 + 0] = measure ? word_of(P.lum.tex) : 0u;
    u[R_W2 * 4 + 1] = measure ? word_of(P.hist.tex) : 0u;
    u[R_W2 * 4 + 2] = P.adapt[P.cur].tex ? word_of(P.adapt[P.cur].tex) : 0u;
    u[R_W2 * 4 + 3] = (uint32_t)(p->ghosts < 0 ? 0 : p->ghosts > GFX_POST_GHOSTS ? GFX_POST_GHOSTS : p->ghosts);
    u[R_W3 * 4 + 0] = measure ? word_of(P.sum.tex) : 0u;
    u[R_W4 * 4 + 0] = bloom ? word_of(P.nb > 1 ? P.bu[0].tex : P.bd[0].tex) : 0u;
    u[R_W4 * 4 + 1] = glare ? word_of(P.gl[1].tex) : 0u;
    u[R_W4 * 4 + 2] = glare ? word_of(P.gl[3].tex) : 0u;
    if (bloom && !u[R_W4 * 4 + 0]) f[R_BL * 4 + 0] = f[R_BL2 * 4 + 0] = 0.0f, bloom = glare = 0;
    if (glare && (!u[R_W4 * 4 + 1] || !u[R_W4 * 4 + 2])) f[R_BL2 * 4 + 0] = 0.0f, glare = 0;
    P.glare_on = glare;
    P.glare_len[0] = p->gr.glare_p[2];
    P.glare_len[1] = p->gr.glare_p[3];
    if (!u[R_W * 4 + 1] || (air && !u[R_W * 4 + 2]) || ((measure || (wants & VK_POST_EXPO)) && !u[R_W2 * 4 + 2])) return 0;
    P.blk = b.addr;
    P.flags = (air ? VK_POST_AIR : 0) | (measure ? VK_POST_MEASURE : 0) | (bloom ? VK_POST_BLOOM : 0);
    if (!P.said) {
        P.said = 1;
        pc_log("sky effects: haze %d, shafts %d (the sun's block %s), lens flare %d (%d ghosts), auto exposure %d, grade %d; the air's "
               "picture %dx%d, the measure %dx%d, %d bins",
               p->haze, p->shafts, P.sun ? "read" : "absent", p->flare, p->ghosts, p->expo, p->grade, hw, hh, LUM_W, LUM_H, HIST_N);
        pc_log("colour grading: curve %d, saturation %d, sun %d, bloom %d (%d levels from %dx%d, threshold %.2f, %.4f a level, cap %.0f)",
               p->gr.curve, p->gr.sat, p->gr.sun, bloom, P.nb, hw, hh, (double)p->gr.bloom_p[0], (double)p->gr.bloom_p[1], (double)p->gr.bloom_p[2]);
    }
    return P.blk;
}

void vk_post_air(VkCommandBuffer cb) {
    if (!(P.flags & VK_POST_AIR) || !P.blk || !cb) return;
    /* (no sun's block this frame: no shafts, the block is never read) */
    pass_into(cb, &P.air, P.air_p, P.sun);
    P.passes++;
}

void vk_post_measure(VkCommandBuffer cb) {
    if (!(P.flags & VK_POST_MEASURE) || !P.blk || !cb) return;
    pass_into(cb, &P.lum, P.lum_p, 0);
    pass_into(cb, &P.hist, P.hist_p, 0);
    pass_into(cb, &P.sum, P.sum_p, 0);
    pass_into(cb, &P.adapt[P.cur], P.adapt_p, 0);
    P.measured = 1;
    P.measured_frame = P.frame;
    P.passes += 4;
}

void vk_post_bloom(VkCommandBuffer cb) {
    float mv[16];
    uint32_t tex[2];
    int k;
    memset(mv, 0, sizeof(mv));
    if (!(P.flags & VK_POST_BLOOM) || !P.blk || !cb) return;
    pass_into(cb, &P.bd[0], P.pre_p, 0);
    for (k = 1; k < P.nb; k++) {
        mv[0] = 1.0f / (float)P.bd[k - 1].w;
        mv[1] = 1.0f / (float)P.bd[k - 1].h;
        mv[2] = 1.0f / (float)P.bd[k].w;
        mv[3] = 1.0f / (float)P.bd[k].h;
        tex[0] = word_of(P.bd[k - 1].tex);
        tex[1] = 0;
        pass_with(cb, &P.bd[k], P.down_p, 0, mv, tex);
    }
    for (k = P.nb - 2; k >= 0; k--) {
        const PostImg *c = k == P.nb - 2 ? &P.bd[P.nb - 1] : &P.bu[k + 1];
        mv[0] = 1.0f / (float)c->w;
        mv[1] = 1.0f / (float)c->h;
        mv[2] = 1.0f / (float)P.bd[k].w;
        mv[3] = 1.0f / (float)P.bd[k].h;
        tex[0] = word_of(P.bd[k].tex);
        tex[1] = word_of(c->tex);
        pass_with(cb, &P.bu[k], P.up_p, 0, mv, tex);
    }
    P.passes += (unsigned)(2 * P.nb - 1);
    /* ~Glare: each group of lines (0 to 3, 4 to 6, at pi/2 + i pi/7) four passes of 7 readings along its lines, b = 1, 4,
       16, 64 texels apart, weighed a^(b |s|), a = exp(-1 / L): L the first rays' length for the first three passes, the
       longer ones' for the last (in texels of the quarter size); the first pass reads the light past the glare's
       threshold (the first level's alpha, down once) */
    if (P.glare_on) {
        int g, n;
        for (g = 0; g < 2; g++) {
            for (k = 0; k < 4; k++) {
                int line = g * 4 + k;
                float ang = 1.5707963f + (float)line * 0.44879895f;
                mv[8 + 2 * k] = line < 7 ? cosf(ang) : 0.0f;
                mv[9 + 2 * k] = line < 7 ? sinf(ang) : 0.0f;
            }
            for (n = 0; n < 4; n++) {
                const PostImg *src = n == 0 ? &P.bd[1] : &P.gl[g * 2 + ((n - 1) & 1)];
                PostImg *dst = &P.gl[g * 2 + (n & 1)];
                float len = (n < 3 ? P.glare_len[0] : P.glare_len[1]) * (float)P.bd[1].w;
                mv[0] = 1.0f / (float)src->w;
                mv[1] = 1.0f / (float)src->h;
                mv[2] = 1.0f / (float)dst->w;
                mv[3] = 1.0f / (float)dst->h;
                mv[4] = (float)(1 << (2 * n));
                mv[5] = expf(-1.0f / fmaxf(len, 1.0f));
                mv[6] = n == 0 ? 1.0f : 0.0f;
                tex[0] = word_of(src->tex);
                tex[1] = 0;
                pass_with(cb, dst, P.streak_p, 0, mv, tex);
            }
        }
        P.passes += 8;
    }
}

unsigned vk_post_passes(void) {
    return P.passes;
}

/* ---- the device lost, the end ---- */

static void gpu_free(void) {
    int k;
    for (k = 0; k < BLOOM_MAX; k++) {
        img_free(&P.bd[k], 1);
        img_free(&P.bu[k], 1);
    }
    P.nb = 0;
    if (VC.device) {
        if (P.pre_p) vkDestroyPipeline(VC.device, P.pre_p, 0);
        if (P.down_p) vkDestroyPipeline(VC.device, P.down_p, 0);
        if (P.up_p) vkDestroyPipeline(VC.device, P.up_p, 0);
        if (P.pre_fs) vkDestroyShaderModule(VC.device, P.pre_fs, 0);
        if (P.down_fs) vkDestroyShaderModule(VC.device, P.down_fs, 0);
        if (P.up_fs) vkDestroyShaderModule(VC.device, P.up_fs, 0);
    }
    if (VC.device) {
        if (P.streak_p) vkDestroyPipeline(VC.device, P.streak_p, 0);
        if (P.streak_fs) vkDestroyShaderModule(VC.device, P.streak_fs, 0);
    }
    for (k = 0; k < 4; k++) img_free(&P.gl[k], 1);
    P.pre_p = P.down_p = P.up_p = P.streak_p = 0;
    P.pre_fs = P.down_fs = P.up_fs = P.streak_fs = 0;
    img_free(&P.air, 1);
    img_free(&P.lum, 1);
    img_free(&P.hist, 1);
    img_free(&P.sum, 1);
    img_free(&P.adapt[0], 1);
    img_free(&P.adapt[1], 1);
    if (VC.device) {
        if (P.air_p) vkDestroyPipeline(VC.device, P.air_p, 0);
        if (P.lum_p) vkDestroyPipeline(VC.device, P.lum_p, 0);
        if (P.hist_p) vkDestroyPipeline(VC.device, P.hist_p, 0);
        if (P.sum_p) vkDestroyPipeline(VC.device, P.sum_p, 0);
        if (P.adapt_p) vkDestroyPipeline(VC.device, P.adapt_p, 0);
        if (P.vs) vkDestroyShaderModule(VC.device, P.vs, 0);
        if (P.air_fs) vkDestroyShaderModule(VC.device, P.air_fs, 0);
        if (P.lum_fs) vkDestroyShaderModule(VC.device, P.lum_fs, 0);
        if (P.hist_fs) vkDestroyShaderModule(VC.device, P.hist_fs, 0);
        if (P.sum_fs) vkDestroyShaderModule(VC.device, P.sum_fs, 0);
        if (P.adapt_fs) vkDestroyShaderModule(VC.device, P.adapt_fs, 0);
    }
    P.air_p = P.lum_p = P.hist_p = P.sum_p = P.adapt_p = 0;
    P.vs = P.air_fs = P.lum_fs = P.hist_fs = P.sum_fs = P.adapt_fs = 0;
    P.measured = 0;
    P.have = 0;
    P.sun_at = 0;
}

void vk_post_drop(void) {
    /* (made again at the next frame with the effects) */
    gpu_free();
}

void vk_post_shutdown(void) {
    gpu_free();
}
