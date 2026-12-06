/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/*
 * The GT7 curve below (k_gt7: GTToneMappingCurveV2, the ST 2084 conversions, ICtCp, Jzazbz, GT7ToneMapping in its SDR
 * mode) is written after Polyphony Digital's sample implementation gt7_tone_mapping.cpp, under this notice:
 *
 *   MIT License
 *
 *   Copyright (c) 2025 Polyphony Digital Inc.
 *
 *   Permission is hereby granted, free of charge, to any person obtaining a copy
 *   of this software and associated documentation files (the "Software"), to deal
 *   in the Software without restriction, including without limitation the rights
 *   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 *   copies of the Software, and to permit persons to whom the Software is
 *   furnished to do so, subject to the following conditions:
 *
 *   The above copyright notice and this permission notice shall be included in all
 *   copies or substantial portions of the Software.
 *
 *   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 *   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 *   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 *   AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 *   LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 *   OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 *   SOFTWARE.
 *
 * The rest of the file is the project's (GPL-3.0-or-later).
 */
/*
 * The port's tone mapping (port choice ~Tone Mapping; docs/PORTING_PC.md "Tone mapping (port choice)"): the 3D world is
 * drawn into a picture of floating point (vk_frame.c vkg_world) whose values may pass the game's white, then brought to
 * the screen by Gran Turismo 7's tone curve in its SDR mode, written here in GLSL after Polyphony Digital's published
 * sample (gt7_tone_mapping.cpp, version 1.0 of 2025-08-10, with the presentation "Driving Toward Reality: Physically
 * Based Tone Mapping and Perceptual Fidelity in Gran Turismo 7"; MIT licence, "Copyright (c) 2025 Polyphony Digital
 * Inc.": its notice in licenses/GT7-tone-mapping-LICENSE.txt and THIRD_PARTY_NOTICES.md).
 *
 *   - The curve is computed once, when the renderer starts (its settings are port choices read then) and after a device
 *     made again, into a table: N x N x N texels (N = TONE_N), laid out as N slices of N x N side by side in one 2D
 *     image of 16-bit floats (the bindless table holds 2D textures; two bilinear readings and a mix make the
 *     trilinear one). The table's input is the logarithm of the picture's values (log2 from TONE_LO to TONE_HI, the
 *     game's display values: 1 its white), its output the logarithm of the screen's value: both curve parts the sample
 *     keeps straight in logarithms (its linear section, its toe's power) come out of the interpolation exact.
 *   - A value of the picture is the game's display value (sRGB): decoded to light (Rec. 709), times the exposure
 *     (~Tone Mapping Exposure: GT7's 1 is 100 cd/m2, its SDR paper white 250), turned into Rec. 2020 (the sample's
 *     input), mapped, turned back into Rec. 709 (held to 0..1: what the screen shows) and encoded in sRGB again.
 *   - The pass (vk_tone_pass): one triangle over the world's rectangle of the screen; each pixel reads the HDR picture
 *     (resolved first when FSAA multisamples it), the table, and adds a light dither (two uniform hashes of its place: a
 *     triangular noise of one 8-bit step) against the bands of an 8-bit screen. Black stays black (no dither).
 */
#include "vk_int.h"

#include "plat.h"
#include "port.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The table: TONE_N^3 texels, log2 of the picture's values from TONE_LO to TONE_HI (2^-10 is a quarter of the 8-bit
   screen's first step; past 2^2 everything is white). */
#define TONE_N 48
#define TONE_LO (-10.0f)
#define TONE_HI 2.0f

/* The grade's block of the bake (k_bake_fs's GradeB, std430 rows): row 0 ~Grade Curve on, ~Grade Saturation on, its
   kappa, ~Sky Grading's colourfulness; row 1 ~Grade Saturation's threshold and colourfulness now, at the reference
   (GfxGrade.sat_p); rows 2 to 17 ~Grade Curve's R (GfxGrade.r) */
#define TG_ON 0
#define TG_SAT 1
#define TG_KAPPA 2
#define TG_CHROMA 3
#define TG_S 4
#define TG_R 8
#define TG_N (TG_R + GFX_GRADE_RN)

static struct {
    int asked, on;
    VkFormat hdr_format;     /* the screen's HDR picture: B10G11R11 (R11G11B10F), else RGBA16F when the GPU cannot */
    float exposure, blend, fade0, fade1;
    int ucs;
    char defines[1024];
    /* the table */
    VkImage lut;
    VkImageView lut_view;
    VkAlloc lut_mem;
    unsigned lut_tex;
    int lut_ready;
    /* the programs */
    VkShaderModule vs, bake_fs, pass_fs, import_fs, post_fs;
    VkPipeline bake, pass[17], import[17], post[17]; /* the passes' pipelines for each sample count */
    int failed, post_failed;
    unsigned passes, bakes;
    /* ~Sky Grading and the colour grading (vk_tone_grade): the block asked (TG_*), the one the table holds, when it was
       baked (us) */
    float gw[TG_N], gb[TG_N];
    uint64_t baked_at;
} T;

/* ---- the GT7 curve in GLSL (gt7_tone_mapping.cpp, SDR mode) ---- */

static const char k_gt7[] =
    /* Gran Turismo's scale: 1.0 of the frame buffer is 100 cd/m2; its SDR paper white is 250 cd/m2. */
    "#define GT_REFERENCE_LUMINANCE 100.0\n"
    "#define GT_SDR_PAPER_WHITE 250.0\n"
    "float gt_smooth(float x, float e0, float e1) {\n"
    " float t = (x - e0) / (e1 - e0);\n"
    " if (x < e0) return 0.0;\n"
    " if (x > e1) return 1.0;\n"
    " return t * t * (3.0 - 2.0 * t);\n"
    "}\n"
    "float gt_chroma(float x, float a, float b) { return 1.0 - gt_smooth(x, a, b); }\n"
    /* "GT Tone Mapping" curve with convergent shoulder (GTToneMappingCurveV2): peak, alpha, mid point, linear section,
       toe strength; kA, kB, kC the shoulder's constants. */
    "struct GtCurve { float peak, alpha, mid, lin, toe, kA, kB, kC; };\n"
    "GtCurve gt_curve(float peak, float alpha, float gray, float lin, float toe) {\n"
    " GtCurve c;\n"
    " c.peak = peak; c.alpha = alpha; c.mid = gray; c.lin = lin; c.toe = toe;\n"
    " float k = (lin - 1.0) / (alpha - 1.0);\n"
    " c.kA = peak * lin + peak * k;\n"
    " c.kB = -peak * k * exp(lin / k);\n"
    " c.kC = -1.0 / (k * peak);\n"
    " return c;\n"
    "}\n"
    "float gt_eval(GtCurve c, float x) {\n"
    " if (x < 0.0) return 0.0;\n"
    " float wl = gt_smooth(x, 0.0, c.mid);\n"
    " float wt = 1.0 - wl;\n"
    " float shoulder = c.kA + c.kB * exp(x * c.kC);\n"
    " if (x < c.lin * c.peak) {\n"
    "  float toe = c.mid * pow(x / c.mid, c.toe);\n"
    "  return wt * toe + wl * x;\n"
    " }\n"
    " return shoulder;\n"
    "}\n"
    /* ST 2084 (PQ) and its inverse, the exponent scaled for Jzazbz; the frame buffer's scale on the linear side. */
    "float gt_eotf(float n, float s) {\n"
    " n = clamp(n, 0.0, 1.0);\n"
    " float m1 = 0.1593017578125, m2 = 78.84375 * s, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;\n"
    " float np = pow(n, 1.0 / m2);\n"
    " float l = max(np - c1, 0.0);\n"
    " l = l / (c2 - c3 * np);\n"
    " l = pow(l, 1.0 / m1);\n"
    " return l * 10000.0 / GT_REFERENCE_LUMINANCE;\n"
    "}\n"
    "float gt_ieotf(float v, float s) {\n"
    " float m1 = 0.1593017578125, m2 = 78.84375 * s, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;\n"
    " float y = v * GT_REFERENCE_LUMINANCE / 10000.0;\n"
    " float ym = pow(max(y, 0.0), m1);\n"
    " return exp2(m2 * (log2(c1 + c2 * ym) - log2(1.0 + c3 * ym)));\n"
    "}\n"
    /* ICtCp (ITU-T T.302), linear Rec. 2020 in and out. */
    "vec3 gt_ictcp(vec3 c) {\n"
    " float l = (c.r * 1688.0 + c.g * 2146.0 + c.b * 262.0) / 4096.0;\n"
    " float m = (c.r * 683.0 + c.g * 2951.0 + c.b * 462.0) / 4096.0;\n"
    " float s = (c.r * 99.0 + c.g * 309.0 + c.b * 3688.0) / 4096.0;\n"
    " float lp = gt_ieotf(l, 1.0), mp = gt_ieotf(m, 1.0), sp = gt_ieotf(s, 1.0);\n"
    " return vec3((2048.0 * lp + 2048.0 * mp) / 4096.0, (6610.0 * lp - 13613.0 * mp + 7003.0 * sp) / 4096.0,\n"
    "             (17933.0 * lp - 17390.0 * mp - 543.0 * sp) / 4096.0);\n"
    "}\n"
    "vec3 gt_ictcp_rgb(vec3 i) {\n"
    " float l = i.x + 0.00860904 * i.y + 0.11103 * i.z;\n"
    " float m = i.x - 0.00860904 * i.y - 0.11103 * i.z;\n"
    " float s = i.x + 0.560031 * i.y - 0.320627 * i.z;\n"
    " float ll = gt_eotf(l, 1.0), ml = gt_eotf(m, 1.0), sl = gt_eotf(s, 1.0);\n"
    " return vec3(max(3.43661 * ll - 2.50645 * ml + 0.0698454 * sl, 0.0), max(-0.79133 * ll + 1.9836 * ml - 0.192271 * sl, 0.0),\n"
    "             max(-0.0259499 * ll - 0.0989137 * ml + 1.12486 * sl, 0.0));\n"
    "}\n"
    /* Jzazbz (Safdar et al. 2017, the coefficients for linear Rec. 2020), the exponent scaled by 1.7. */
    "vec3 gt_jzazbz(vec3 c) {\n"
    " float l = c.r * 0.530004 + c.g * 0.355704 + c.b * 0.086090;\n"
    " float m = c.r * 0.289388 + c.g * 0.525395 + c.b * 0.157481;\n"
    " float s = c.r * 0.091098 + c.g * 0.147588 + c.b * 0.734234;\n"
    " float lp = gt_ieotf(l, 1.7), mp = gt_ieotf(m, 1.7), sp = gt_ieotf(s, 1.7);\n"
    " float iz = 0.5 * lp + 0.5 * mp;\n"
    " return vec3((0.44 * iz) / (1.0 - 0.56 * iz) - 1.6295499532821566e-11, 3.524000 * lp - 4.066708 * mp + 0.542708 * sp,\n"
    "             0.199076 * lp + 1.096799 * mp - 1.295875 * sp);\n"
    "}\n"
    "vec3 gt_jzazbz_rgb(vec3 j) {\n"
    " float jz = j.x + 1.6295499532821566e-11;\n"
    " float iz = jz / (0.44 + 0.56 * jz);\n"
    " float l = iz + j.y * 1.386050432715393e-1 + j.z * 5.804731615611869e-2;\n"
    " float m = iz + j.y * -1.386050432715393e-1 + j.z * -5.804731615611869e-2;\n"
    " float s = iz + j.y * -9.601924202631895e-2 + j.z * -8.118918960560390e-1;\n"
    " float ll = gt_eotf(l, 1.7), ml = gt_eotf(m, 1.7), sl = gt_eotf(s, 1.7);\n"
    " return vec3(ll * 2.990669 + ml * -2.049742 + sl * 0.088977, ll * -1.634525 + ml * 3.145627 + sl * -0.483037,\n"
    "             ll * -0.042505 + ml * -0.377983 + sl * 1.448019);\n"
    "}\n"
    "vec3 gt_ucs(vec3 c, bool jz) { return jz ? gt_jzazbz(c) : gt_ictcp(c); }\n"
    "vec3 gt_ucs_rgb(vec3 u, bool jz) { return jz ? gt_jzazbz_rgb(u) : gt_ictcp_rgb(u); }\n"
    /* GT7ToneMapping initialised as SDR then applied: linear Rec. 2020 (frame buffer values) in, 0..1 out. */
    "vec3 gt7_sdr(vec3 rgb, float blend, float fade0, float fade1, bool jz) {\n"
    " float sdr = 1.0 / (GT_SDR_PAPER_WHITE / GT_REFERENCE_LUMINANCE);\n"
    " float target = GT_SDR_PAPER_WHITE / GT_REFERENCE_LUMINANCE;\n"
    " GtCurve c = gt_curve(target, 0.25, 0.538, 0.444, 1.280);\n"
    " float target_ucs = gt_ucs(vec3(target), jz).x;\n"
    " vec3 ucs = gt_ucs(rgb, jz);\n"
    " vec3 sk = vec3(gt_eval(c, rgb.r), gt_eval(c, rgb.g), gt_eval(c, rgb.b));\n"
    " vec3 sku = gt_ucs(sk, jz);\n"
    " float cs = gt_chroma(ucs.x / target_ucs, fade0, fade1);\n"
    " vec3 sc = gt_ucs_rgb(vec3(sku.x, ucs.y * cs, ucs.z * cs), jz);\n"
    " vec3 b = (1.0 - blend) * sk + blend * sc;\n"
    " return sdr * min(b, vec3(target));\n"
    "}\n";

/* The table's texel: its place gives the picture's value of each channel (log2 from lo to lo + span), the GT7 curve
   maps it; out: log2 of the screen's value (sRGB, 0..1). Push block (VkPush.mv): [0] lo, span, N, exposure; [1] blend,
   fade start, fade end, UCS (0 ICtCp, 1 Jzazbz); [2].w ~Sky Grading's colourfulness; [3].x 1 when p0 is the grade's
   block (GradeB: TG_*). */
static const char k_bake_fs[] =
    "#version 460\n"
    "#extension GL_EXT_buffer_reference : require\n"
    "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer GradeB { vec4 k; vec4 s; vec4 r[16]; };\n"
    "layout(push_constant) uniform PC { mat4 mv; GradeB gb; } pc;\n"
    "layout(location = 0) out vec4 outColor;\n"
    "float srgb_dec(float s) { return s <= 0.04045 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4); }\n"
    "float srgb_enc(float l) { return l <= 0.0031308 ? 12.92 * l : 1.055 * pow(l, 1.0 / 2.4) - 0.055; }\n"
    /* ~Grade Curve's R at the screen's value d: its 64 values at (j / 63)^2, linear between them */
    "float grade_r(GradeB G, float d) {\n"
    " float t = sqrt(clamp(d, 0.0, 1.0)) * 63.0;\n"
    " int i = min(int(t), 62), j = i + 1;\n"
    " return mix(G.r[i >> 2][i & 3], G.r[j >> 2][j & 3], t - float(i));\n"
    "}\n"
    "%s"
    "void main() {\n"
    " float lo = pc.mv[0].x, span = pc.mv[0].y, n = pc.mv[0].z, expo = pc.mv[0].w;\n"
    " ivec2 p = ivec2(gl_FragCoord.xy);\n"
    " int ni = int(n + 0.5);\n"
    " int b = p.x / ni;\n"
    " vec3 u = vec3(float(p.x - b * ni), float(p.y), float(b)) / (n - 1.0);\n"
    " vec3 s = exp2(lo + u * span);\n"
    " vec3 l = vec3(srgb_dec(s.r), srgb_dec(s.g), srgb_dec(s.b));\n"
    /* ~Sky Grading (mv[2].w: the colourfulness's factor, 1 none): the colours about their luminance (the surfaces'
       white, CAT02's gains, is the effects' pass's: vk_post.c) */
    " float ly = dot(l, vec3(0.2126, 0.7152, 0.0722)), ch = pc.mv[2].w;\n"
    /* ~Grade Saturation (game/grade.c saturation): in its place, the factor by the texel's brightness g (its value with
       the green and blue weights swapped, through kappa, cubed) now against the clear day of reference */
    " if (pc.mv[3].x > 0.5 && pc.gb.k.y > 0.5) {\n"
    "  GradeB G = pc.gb;\n"
    "  float g = min(pow(10.0 * G.k.z * max(dot(s, vec3(0.2126, 0.0722, 0.7152)), 0.0), 3.0), 1.0);\n"
    "  ch = (1.0 + (G.s.y - 1.0) * clamp(G.s.x - g, 0.0, 1.0)) / (1.0 + (G.s.w - 1.0) * clamp(G.s.z - g, 0.0, 1.0));\n"
    " }\n"
    " l = max(vec3(ly) + (l - vec3(ly)) * ch, vec3(0.0)) * expo;\n"
    /* Rec. 709 to Rec. 2020 (ITU-R BT.2087), the curve, and back */
    " vec3 w = vec3(dot(vec3(0.627403896, 0.329283039, 0.043313065), l), dot(vec3(0.069097289, 0.919540395, 0.011362316), l),\n"
    "               dot(vec3(0.016391439, 0.088013308, 0.895595253), l));\n"
    " vec3 o = gt7_sdr(w, pc.mv[1].x, pc.mv[1].y, pc.mv[1].z, pc.mv[1].w > 0.5);\n"
    " vec3 d = vec3(dot(vec3(1.660491, -0.587641, -0.072850), o), dot(vec3(-0.124550, 1.132900, -0.008349), o),\n"
    "               dot(vec3(-0.018151, -0.100579, 1.118730), o));\n"
    " d = clamp(d, 0.0, 1.0);\n"
    " d = vec3(srgb_enc(d.r), srgb_enc(d.g), srgb_enc(d.b));\n"
    /* ~Grade Curve: R, on the screen's values (game/grade.c) */
    " if (pc.mv[3].x > 0.5 && pc.gb.k.x > 0.5) { GradeB G = pc.gb; d = vec3(grade_r(G, d.r), grade_r(G, d.g), grade_r(G, d.b)); }\n"
    " outColor = vec4(log2(max(d, vec3(exp2(-24.0)))), 1.0);\n"
    "}\n";

/* The pass: the HDR picture (pc.tex[0], read at the pixel) through the table (pc.tex[1]), dithered. Push block
   (VkPush.mv): [0] lo, span, N, and 1 for a view drawn over the page: the page's copy (pc.tex[2]) brought into the
   picture under it (vk_tone_import); a pixel the world left as it found it (within the HDR picture's rounding of the
   page's value) keeps the page, every sample (discarded). */
static const char k_pass_fs[] =
    "#version 460\n"
    "#extension GL_EXT_nonuniform_qualifier : require\n"
    "layout(push_constant) uniform PC { mat4 mv; uvec2 a; uvec2 b; uint tex[8]; } pc;\n"
    "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
    "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n"
    "#define TIX(t) min((t) & 0xFFFFFu, 32767u)\n#define SIX(t) min((t) >> 20, 511u)\n"
    "layout(location = 0) out vec4 outColor;\n"
    "float tone_hash(uvec2 p, uint k) {\n"
    " uint h = p.x * 0x8da6b343u ^ p.y * 0xd8163841u ^ k * 0xcb1ab31fu;\n"
    " h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;\n"
    " return float(h >> 8) * (1.0 / 16777216.0);\n"
    "}\n"
    "void main() {\n"
    " ivec2 p = ivec2(gl_FragCoord.xy);\n"
    " uint th = pc.tex[0], tl = pc.tex[1];\n"
    " vec3 s = texelFetch(sampler2D(T2D[TIX(th)], SMP[SIX(th)]), p, 0).rgb;\n"
    " float lo = pc.mv[0].x, span = pc.mv[0].y, n = pc.mv[0].z;\n"
    " if (pc.mv[0].w > 0.5) {\n"
    "  uint tp = pc.tex[2];\n"
    "  vec3 pg = texelFetch(sampler2D(T2D[TIX(tp)], SMP[SIX(tp)]), ivec2(p), 0).rgb;\n"
    "  if (all(lessThanEqual(abs(s - pg), pg * (1.0 / 32.0) + 1e-4))) discard;\n"
    " }\n"
    " if (max(s.r, max(s.g, s.b)) <= exp2(lo)) { outColor = vec4(0.0, 0.0, 0.0, 1.0); return; }\n"
    " vec3 u = clamp((log2(max(s, vec3(1e-30))) - lo) / span, 0.0, 1.0) * (n - 1.0);\n"
    " float z = min(floor(u.b), n - 2.0);\n"
    " float f = u.b - z;\n"
    " vec2 uv = vec2(z * n + u.r + 0.5, u.g + 0.5) / vec2(n * n, n);\n"
    " vec3 a = texture(sampler2D(T2D[TIX(tl)], SMP[SIX(tl)]), uv).rgb;\n"
    " vec3 c = texture(sampler2D(T2D[TIX(tl)], SMP[SIX(tl)]), uv + vec2(1.0 / n, 0.0)).rgb;\n"
    " vec3 d = exp2(mix(a, c, f));\n"
    " d += (tone_hash(uvec2(p), 1u) + tone_hash(uvec2(p), 2u) - 1.0) * (1.0 / 255.0);\n"
    " outColor = vec4(d, 1.0);\n"
    "}\n";

/* The pass with the sky's effects (vk_tone_post_pass: game/gfx.h gfx_post, vk_post.c): vk_post.c's head and
   post_apply (the air, the lens, the exposure, on the HDR picture's value), then the curve as k_pass_fs (no page:
   the main views fill their rectangle). Push block: mv[0] as k_pass_fs's, p0 the effects' block. */
static const char k_post_main[] =
    "float tone_hash(uvec2 p, uint k) {\n"
    " uint h = p.x * 0x8da6b343u ^ p.y * 0xd8163841u ^ k * 0xcb1ab31fu;\n"
    " h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;\n"
    " return float(h >> 8) * (1.0 / 16777216.0);\n"
    "}\n"
    "void main() {\n"
    " ivec2 p = ivec2(gl_FragCoord.xy);\n"
    " uint th = pc.tex[0], tl = pc.tex[1];\n"
    " vec3 s = post_apply(texelFetch(sampler2D(T2D[TIX(th)], SMP[SIX(th)]), p, 0).rgb, p);\n"
    " float lo = pc.mv[0].x, span = pc.mv[0].y, n = pc.mv[0].z;\n"
    " if (max(s.r, max(s.g, s.b)) <= exp2(lo)) { outColor = vec4(0.0, 0.0, 0.0, 1.0); return; }\n"
    " vec3 u = clamp((log2(max(s, vec3(1e-30))) - lo) / span, 0.0, 1.0) * (n - 1.0);\n"
    " float z = min(floor(u.b), n - 2.0);\n"
    " float f = u.b - z;\n"
    " vec2 uv = vec2(z * n + u.r + 0.5, u.g + 0.5) / vec2(n * n, n);\n"
    " vec3 a = texture(sampler2D(T2D[TIX(tl)], SMP[SIX(tl)]), uv).rgb;\n"
    " vec3 c = texture(sampler2D(T2D[TIX(tl)], SMP[SIX(tl)]), uv + vec2(1.0 / n, 0.0)).rgb;\n"
    " vec3 d = exp2(mix(a, c, f));\n"
    /* ~Grade Sun (vk_post.c post_after), about the table's value of the 18 % grey */
    " if (pc.pp.gs.x > 0.5) {\n"
    "  float ug = clamp((log2(0.4614) - lo) / span, 0.0, 1.0) * (n - 1.0);\n"
    "  float zg = min(floor(ug), n - 2.0);\n"
    "  vec2 uvg = vec2(zg * n + ug + 0.5, ug + 0.5) / vec2(n * n, n);\n"
    "  float gd = exp2(mix(texture(sampler2D(T2D[TIX(tl)], SMP[SIX(tl)]), uvg).g,\n"
    "                      texture(sampler2D(T2D[TIX(tl)], SMP[SIX(tl)]), uvg + vec2(1.0 / n, 0.0)).g, ug - zg));\n"
    "  d = post_after(d, gd);\n"
    " }\n"
    " d += (tone_hash(uvec2(p), 1u) + tone_hash(uvec2(p), 2u) - 1.0) * (1.0 / 255.0);\n"
    " outColor = vec4(d, 1.0);\n"
    "}\n";

static const char k_tri_vs[] =
    "#version 460\nvoid main() {\n vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
    " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n}\n";
/* The page brought into the HDR picture (pc.tex[0]: its copy, one sample, read at the pixel), as it is: under a view
   drawn over the page (the showroom), the world's edges blend with it in floating point. */
static const char k_import_fs[] =
    "#version 460\n"
    "#extension GL_EXT_nonuniform_qualifier : require\n"
    "layout(push_constant) uniform PC { mat4 mv; uvec2 a; uvec2 b; uint tex[8]; } pc;\n"
    "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
    "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n"
    "#define TIX(t) min((t) & 0xFFFFFu, 32767u)\n#define SIX(t) min((t) >> 20, 511u)\n"
    "layout(location = 0) out vec4 outColor;\n"
    "void main() {\n"
    " uint t = pc.tex[0];\n"
    " outColor = vec4(texelFetch(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), ivec2(gl_FragCoord.xy), 0).rgb, 1.0);\n"
    "}\n";

/* ---- the choice and the formats ---- */

static int programs_make(void);

static int format_ok(VkFormat f, int samples) {
    VkFormatProperties fp;
    VkImageFormatProperties ip;
    VkFormatFeatureFlags want = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    vkGetPhysicalDeviceFormatProperties(VC.gpu, f, &fp);
    if ((fp.optimalTilingFeatures & want) != want) return 0;
    if (vkGetPhysicalDeviceImageFormatProperties(VC.gpu, f, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                                 0, &ip) != VK_SUCCESS)
        return 0;
    return samples <= 1 || (ip.sampleCounts & (VkSampleCountFlags)samples) != 0;
}

int vk_tone_init(void) {
    if (!T.asked) {
        T.asked = 1;
        T.gw[TG_CHROMA] = 1.0f;
        T.on = port_on(PORT_TONE_MAPPING);
        T.exposure = port_value(PORT_TONE_EXPOSURE);
        T.blend = port_value(PORT_TONE_BLEND);
        T.fade0 = port_value(PORT_TONE_FADE_START);
        T.fade1 = port_value(PORT_TONE_FADE_END);
        T.ucs = port_value(PORT_TONE_UCS) >= 0.5f;
        if (!(T.exposure > 0.0f)) T.exposure = 2.5f;
        if (T.fade1 <= T.fade0) T.fade1 = T.fade0 + 0.01f;
    }
    if (!T.on) return 1;
    T.hdr_format = format_ok(VK_FORMAT_B10G11R11_UFLOAT_PACK32, VC.samples) ? VK_FORMAT_B10G11R11_UFLOAT_PACK32 : VK_FORMAT_R16G16B16A16_SFLOAT;
    if (!format_ok(VK_FORMAT_R16G16B16A16_SFLOAT, 1)) {
        pc_log("tone mapping: the GPU cannot draw into 16-bit floating point pictures: ~Tone Mapping off");
        T.on = 0;
        return 1;
    }
    /* The knee of the port's sky (game/sky.c, its HDR part): where the curve's linear section ends, in the game's light
       (GT7's linear section times its peak, over the exposure). The programs' store dither (rfv_hdr_dither, before the
       colour is written): R11G11B10F keeps 6 bits of mantissa in red and green, 5 in blue (an 8-bit screen's 2 to 4
       steps near white, its bands across a sky's gradient); a uniform noise of one step of the format, relative to the
       value, makes them a grain the tone curve's own dither then hides. RGBA16F's 10 bits need none. */
    {
        double sr = T.hdr_format == VK_FORMAT_B10G11R11_UFLOAT_PACK32 ? 1.0 / 64.0 : 0.0, sb = sr * 2.0;
        snprintf(T.defines, sizeof(T.defines),
                 "#define RFV_HDR 1\n#define RFV_HDR_KNEE %.6f\n"
                 "vec3 rfv_hdr_dither(vec3 c) {\n"
                 " uvec2 p = uvec2(gl_FragCoord.xy);\n"
                 " uint h = p.x * 0x8da6b343u ^ p.y * 0xd8163841u;\n"
                 " h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;\n"
                 " vec3 u = vec3(float(h & 1023u), float((h >> 10) & 1023u), float((h >> 20) & 1023u)) * (1.0 / 1024.0) - 0.5;\n"
                 " return c * (1.0 + u * vec3(%.8f, %.8f, %.8f));\n"
                 "}\n",
                 0.444 * 2.5 / (double)T.exposure, sr, sr, sb);
    }
    /* its programs made now: without them the world stays on the screen as without the choice */
    if (!programs_make()) {
        T.on = 0;
        return 1;
    }
    pc_log("tone mapping: ~Tone Mapping 1: the world drawn in %s, GT7's curve in SDR (exposure %.2f, %s, blend %.2f, fade %.2f to %.2f), "
           "a table of %d^3",
           T.hdr_format == VK_FORMAT_B10G11R11_UFLOAT_PACK32 ? "R11G11B10F" : "RGBA16F (the GPU has no R11G11B10F for this screen)",
           (double)T.exposure, T.ucs ? "Jzazbz" : "ICtCp", (double)T.blend, (double)T.fade0, (double)T.fade1, TONE_N);
    return 1;
}

int vk_tone_on(void) {
    return T.on;
}

VkFormat vk_color_format(int kind) {
    switch (kind) {
    case VK_COLOR_HDR: return T.hdr_format ? T.hdr_format : VK_FORMAT_R16G16B16A16_SFLOAT;
    case VK_COLOR_HDR_ALPHA: return VK_FORMAT_R16G16B16A16_SFLOAT;
    default: return VK_FORMAT_R8G8B8A8_UNORM;
    }
}

const char *vk_tone_defines(void) {
    return T.on ? T.defines : "";
}

/* ---- the table and the programs ---- */

static void lut_free(int now) {
    if (T.lut_tex) vk_tex_unregister(T.lut_tex);
    if (now) {
        if (VC.device) {
            if (T.lut_view) vkDestroyImageView(VC.device, T.lut_view, 0);
            if (T.lut) vkDestroyImage(VC.device, T.lut, 0);
        }
        vk_mem_free_now(&T.lut_mem);
    } else {
        if (T.lut) vk_later_image(T.lut, T.lut_view);
        if (T.lut_mem.page) vk_mem_free_later(&T.lut_mem);
    }
    T.lut = 0;
    T.lut_view = 0;
    memset(&T.lut_mem, 0, sizeof(T.lut_mem));
    T.lut_tex = 0;
    T.lut_ready = 0;
}

static int lut_make(void) {
    VkImageCreateInfo ci;
    VkImageViewCreateInfo vi;
    VkMemoryRequirements req;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    ci.extent.width = TONE_N * TONE_N;
    ci.extent.height = TONE_N;
    ci.extent.depth = 1;
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (vkCreateImage(VC.device, &ci, 0, &T.lut) != VK_SUCCESS) return 0;
    vk_core_name(VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)T.lut, "the tone curve's table %dx%d", TONE_N * TONE_N, TONE_N);
    vkGetImageMemoryRequirements(VC.device, T.lut, &req);
    if (!vk_mem_image(&req, &T.lut_mem)) {
        vkDestroyImage(VC.device, T.lut, 0);
        T.lut = 0;
        return 0;
    }
    vkBindImageMemory(VC.device, T.lut, T.lut_mem.memory, T.lut_mem.offset);
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = T.lut;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = ci.format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(VC.device, &vi, 0, &T.lut_view) != VK_SUCCESS) {
        T.lut_view = 0;
        lut_free(1);
        return 0;
    }
    T.lut_tex = vk_tex_register(T.lut, T.lut_view, TONE_N * TONE_N, TONE_N, 0, 1);
    vk_tex_note(T.lut_tex, "(the tone curve's table)");
    if (!T.lut_tex) {
        lut_free(1);
        return 0;
    }
    return 1;
}

static VkShaderModule module_of_text(const char *text, int stage, const char *what) {
    char err[1024];
    size_t words = 0;
    uint32_t *code = vk_spirv(text, stage, 0, "main", &words, err, sizeof(err));
    VkShaderModule m;
    if (!code) {
        pc_log("tone mapping: %s does not compile: %s", what, err);
        return 0;
    }
    m = vk_shader_module(code, words);
    free(code);
    return m;
}

/* A pipeline of one triangle over the target (no vertex, no depth, no blending) into `format` at `samples`. */
static VkPipeline tri_pipeline(VkShaderModule fs, VkFormat format, int samples) {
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
    st[0].module = T.vs;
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
    ms.rasterizationSamples = samples > 1 ? (VkSampleCountFlagBits)samples : VK_SAMPLE_COUNT_1_BIT;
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
    char *text;
    size_t cap = sizeof(k_gt7) + sizeof(k_bake_fs) + sizeof(k_pass_fs) + sizeof(k_import_fs) + 256;
    if (T.vs && T.bake_fs && T.pass_fs && T.import_fs) return 1;
    if (T.failed) return 0;
    text = malloc(cap);
    if (!text) return 0;
    if (!T.vs) T.vs = module_of_text(k_tri_vs, 0, "the triangle");
    snprintf(text, cap, k_bake_fs, k_gt7);
    if (!T.bake_fs) T.bake_fs = module_of_text(text, 1, "the curve's table");
    snprintf(text, cap, k_pass_fs, VK_SAMPLERS);
    if (!T.pass_fs) T.pass_fs = module_of_text(text, 1, "the pass");
    snprintf(text, cap, k_import_fs, VK_SAMPLERS);
    if (!T.import_fs) T.import_fs = module_of_text(text, 1, "the page's import");
    free(text);
    if (!T.vs || !T.bake_fs || !T.pass_fs || !T.import_fs) {
        T.failed = 1;
        pc_log("tone mapping: its programs cannot be made: the world is shown without the curve");
        return 0;
    }
    return 1;
}

/* The curve baked into the table (on cb, outside any pass): one triangle over the N^2 x N image. */
static int lut_bake(VkCommandBuffer cb) {
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca;
    VkViewport v;
    VkRect2D r;
    VkPush pc;
    VkDescriptorSet set;
    if (!T.lut && !lut_make()) return 0;
    if (!T.bake) T.bake = tri_pipeline(T.bake_fs, VK_FORMAT_R16G16B16A16_SFLOAT, 1);
    if (!T.bake) return 0;
    vk_barrier(cb, T.lut, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    memset(&ca, 0, sizeof(ca));
    ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    ca.imageView = T.lut_view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = TONE_N * TONE_N;
    ri.renderArea.extent.height = TONE_N;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, T.bake);
    set = vk_tex_set();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
    memset(&v, 0, sizeof(v));
    v.width = (float)(TONE_N * TONE_N);
    v.height = (float)TONE_N;
    v.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &v);
    r.offset.x = r.offset.y = 0;
    r.extent.width = TONE_N * TONE_N;
    r.extent.height = TONE_N;
    vkCmdSetScissor(cb, 0, 1, &r);
    memset(&pc, 0, sizeof(pc));
    pc.mv[0] = TONE_LO;
    pc.mv[1] = TONE_HI - TONE_LO;
    pc.mv[2] = (float)TONE_N;
    pc.mv[3] = T.exposure;
    pc.mv[4] = T.blend;
    pc.mv[5] = T.fade0;
    pc.mv[6] = T.fade1;
    pc.mv[7] = (float)T.ucs;
    pc.mv[11] = T.gw[TG_CHROMA];
    {
        VkSpan g = vk_arena(TG_N * sizeof(float), 16);
        if (g.map) {
            memcpy(g.map, T.gw, sizeof(T.gw));
            pc.p0 = g.addr;
            pc.mv[12] = 1.0f;
        }
    }
    vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    vk_barrier(cb, T.lut, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    T.lut_ready = 1;
    memcpy(T.gb, T.gw, sizeof(T.gb));
    T.baked_at = thread_now_us();
    if (!T.bakes++)
        pc_log("tone mapping: the curve's table baked (%d x %d x %d, log2 %g to %g)", TONE_N, TONE_N, TONE_N, (double)TONE_LO, (double)TONE_HI);
    return 1;
}

/* ~Sky Grading: the colourfulness the table is to hold (vk_post.c, every frame), and the colour grading's part; baked
   again before a pass when the colourfulness or ~Grade Saturation's numbers moved by more than 1 %, ~Grade Curve's R by
   more than 0.002 at a value or a part came or went, at most every 0.25 s (the light of the sky changes slowly). */
void vk_tone_grade(float chroma, const GfxGrade *g) {
    if (!T.asked) return;
    memset(T.gw, 0, sizeof(T.gw));
    T.gw[TG_CHROMA] = chroma;
    if (g && g->curve) {
        T.gw[TG_ON] = 1.0f;
        memcpy(T.gw + TG_R, g->r, sizeof(g->r));
    }
    if (g && g->sat) {
        T.gw[TG_SAT] = 1.0f;
        T.gw[TG_KAPPA] = g->sat_p[0];
        memcpy(T.gw + TG_S, g->sat_p + 1, 4 * sizeof(float));
    }
}

static void grade_check(VkCommandBuffer cb) {
    int i, moved, none;
    if (!T.lut_ready) return;
    moved = fabsf(T.gw[TG_CHROMA] - T.gb[TG_CHROMA]) > 0.01f * T.gb[TG_CHROMA] || T.gw[TG_ON] != T.gb[TG_ON] || T.gw[TG_SAT] != T.gb[TG_SAT];
    for (i = TG_KAPPA; i < TG_R && !moved && T.gw[TG_SAT] > 0.5f; i++) moved = i != TG_CHROMA && fabsf(T.gw[i] - T.gb[i]) > 0.01f * fabsf(T.gb[i]);
    for (i = TG_R; i < TG_N && !moved && T.gw[TG_ON] > 0.5f; i++) moved = fabsf(T.gw[i] - T.gb[i]) > 0.002f;
    /* back to none at once (a menu after the race) */
    none = T.gw[TG_CHROMA] == 1.0f && T.gw[TG_ON] == 0.0f && T.gw[TG_SAT] == 0.0f;
    if (!moved || (thread_now_us() - T.baked_at < 250000u && !none)) return;
    lut_bake(cb);
}

int vk_tone_pass(VkCommandBuffer cb, VkImageView ldr_view, int samples, unsigned hdr_tex, const VkRect2D *rect, int w, int h,
                 unsigned page_tex) {
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca;
    VkViewport v;
    VkPush pc;
    VkDescriptorSet set;
    int hi, li, pi = -1;
    if (!T.on || !cb || !vk_live() || !rect->extent.width || !rect->extent.height) return 0;
    if (samples < 1 || samples > 16) samples = 1;
    if (!programs_make()) return 0;
    if (!T.lut_ready && !lut_bake(cb)) return 0;
    grade_check(cb);
    if (!T.pass[samples]) T.pass[samples] = tri_pipeline(T.pass_fs, VK_FORMAT_R8G8B8A8_UNORM, samples);
    hi = vk_tex_index(hdr_tex);
    li = vk_tex_index(T.lut_tex);
    if (page_tex) pi = vk_tex_index(page_tex);
    if (!T.pass[samples] || hi < 0 || li < 0) return 0;
    memset(&ca, 0, sizeof(ca));
    ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    ca.imageView = ldr_view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea = *rect;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, T.pass[samples]);
    set = vk_tex_set();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
    memset(&v, 0, sizeof(v));
    v.width = (float)w;
    v.height = (float)h;
    v.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &v);
    vkCmdSetScissor(cb, 0, 1, rect);
    memset(&pc, 0, sizeof(pc));
    pc.mv[0] = TONE_LO;
    pc.mv[1] = TONE_HI - TONE_LO;
    pc.mv[2] = (float)TONE_N;
    pc.tex[0] = VK_TEX_WORD(hi, VK_SAMPLER(0, 0));
    pc.tex[1] = VK_TEX_WORD(li, VK_SAMPLER(0, 0));
    if (pi >= 0) {
        pc.mv[3] = 1.0f;
        pc.tex[2] = VK_TEX_WORD(pi, VK_SAMPLER(0, 0));
    }
    vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    T.passes++;
    return 1;
}

int vk_tone_import(VkCommandBuffer cb, VkImageView hdr_view, int samples, unsigned page_tex, const VkRect2D *rect, int w, int h, int clear) {
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca;
    VkViewport v;
    VkPush pc;
    VkDescriptorSet set;
    int pi;
    if (!T.on || !cb || !vk_live() || !rect->extent.width || !rect->extent.height) return 0;
    if (samples < 1 || samples > 16) samples = 1;
    if (!programs_make()) return 0;
    if (!T.import[samples]) T.import[samples] = tri_pipeline(T.import_fs, T.hdr_format, samples);
    pi = vk_tex_index(page_tex);
    if (!T.import[samples] || pi < 0) return 0;
    memset(&ca, 0, sizeof(ca));
    ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    ca.imageView = hdr_view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color.float32[3] = 1.0f;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    if (clear) {
        ri.renderArea.extent.width = (uint32_t)w;
        ri.renderArea.extent.height = (uint32_t)h;
    } else {
        ri.renderArea = *rect;
    }
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, T.import[samples]);
    set = vk_tex_set();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
    memset(&v, 0, sizeof(v));
    v.width = (float)w;
    v.height = (float)h;
    v.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &v);
    vkCmdSetScissor(cb, 0, 1, rect);
    memset(&pc, 0, sizeof(pc));
    pc.tex[0] = VK_TEX_WORD(pi, VK_SAMPLER(0, 0));
    vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    return 1;
}

/* The pass of the effects: vk_tone_pass's, the HDR picture's value through vk_post.c's post_apply first (the block
   `post`, vk_post_begin). 0 when it cannot (the caller then makes the plain pass). */
int vk_tone_post_pass(VkCommandBuffer cb, VkImageView ldr_view, int samples, unsigned hdr_tex, const VkRect2D *rect, int w, int h,
                      VkDeviceAddress post) {
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca;
    VkViewport v;
    VkPush pc;
    VkDescriptorSet set;
    int hi, li;
    if (!T.on || !cb || !post || !vk_live() || !rect->extent.width || !rect->extent.height || T.post_failed) return 0;
    if (samples < 1 || samples > 16) samples = 1;
    if (!programs_make()) return 0;
    if (!T.post_fs) {
        const char *head = vk_post_tone_text();
        size_t cap = strlen(head) + sizeof(k_post_main) + 16;
        char *text = malloc(cap);
        if (!text) return 0;
        snprintf(text, cap, "%s%s", head, k_post_main);
        T.post_fs = module_of_text(text, 1, "the pass of the sky's effects");
        free(text);
        if (!T.post_fs) {
            T.post_failed = 1;
            return 0;
        }
    }
    if (!T.lut_ready && !lut_bake(cb)) return 0;
    grade_check(cb);
    if (!T.post[samples]) T.post[samples] = tri_pipeline(T.post_fs, VK_FORMAT_R8G8B8A8_UNORM, samples);
    hi = vk_tex_index(hdr_tex);
    li = vk_tex_index(T.lut_tex);
    if (!T.post[samples] || hi < 0 || li < 0) return 0;
    memset(&ca, 0, sizeof(ca));
    ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    ca.imageView = ldr_view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea = *rect;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, T.post[samples]);
    set = vk_tex_set();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
    memset(&v, 0, sizeof(v));
    v.width = (float)w;
    v.height = (float)h;
    v.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &v);
    vkCmdSetScissor(cb, 0, 1, rect);
    memset(&pc, 0, sizeof(pc));
    pc.mv[0] = TONE_LO;
    pc.mv[1] = TONE_HI - TONE_LO;
    pc.mv[2] = (float)TONE_N;
    pc.p0 = post;
    pc.tex[0] = VK_TEX_WORD(hi, VK_SAMPLER(0, 0));
    pc.tex[1] = VK_TEX_WORD(li, VK_SAMPLER(0, 0));
    vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    T.passes++;
    return 1;
}

unsigned vk_tone_passes(void) {
    return T.passes;
}

/* ---- the device lost, the end ---- */

static void gpu_free(void) {
    int k;
    lut_free(1);
    if (VC.device) {
        if (T.bake) vkDestroyPipeline(VC.device, T.bake, 0);
        for (k = 0; k < 17; k++) {
            if (T.pass[k]) vkDestroyPipeline(VC.device, T.pass[k], 0);
            if (T.import[k]) vkDestroyPipeline(VC.device, T.import[k], 0);
            if (T.post[k]) vkDestroyPipeline(VC.device, T.post[k], 0);
        }
        if (T.vs) vkDestroyShaderModule(VC.device, T.vs, 0);
        if (T.bake_fs) vkDestroyShaderModule(VC.device, T.bake_fs, 0);
        if (T.pass_fs) vkDestroyShaderModule(VC.device, T.pass_fs, 0);
        if (T.import_fs) vkDestroyShaderModule(VC.device, T.import_fs, 0);
        if (T.post_fs) vkDestroyShaderModule(VC.device, T.post_fs, 0);
    }
    T.bake = 0;
    memset(T.pass, 0, sizeof(T.pass));
    memset(T.import, 0, sizeof(T.import));
    memset(T.post, 0, sizeof(T.post));
    T.vs = T.bake_fs = T.pass_fs = T.import_fs = T.post_fs = 0;
}

void vk_tone_drop(void) {
    /* (made again, and the table baked again, at the next pass) */
    gpu_free();
}

void vk_tone_shutdown(void) {
    gpu_free();
}
