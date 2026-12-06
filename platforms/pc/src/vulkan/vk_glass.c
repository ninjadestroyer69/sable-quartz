/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The port's rain on the cars: the water on the glass of the car the camera follows (game/gfx.h gfx_rain_glass, port
 * choice ~Rain Windscreen; docs/PORTING.md "Rain on the cars (the port's own, after a clean-room spec)"). Not the
 * game's: rFactor 1.255 draws no water on its glass. Everything lives in the glass's unwrap (the atlas, game/rainfx_glass.c),
 * on the frame's draw command buffer before the views, in the zone GFX_ZONE_RAIN:
 *
 *   1. the spray's source: the glass seen from above (its box, the parcels of the spray within 1 m above it and 2 m
 *      below, game/splash.c), 256 x 256 of 16-bit floats: the water's velocity (RGB, weighted) and its amount (A), the
 *      parcels added;
 *   2. its projection into the atlas, 512 x 512 (RGBA8): each texel's place (maps 0 and 1) read in the source: R the
 *      amount a (1 - 0.5 e) + 0.5 e (e the texel's exposure: the vertices' own times the open sky over the car), G the
 *      fog mix(breath, 0.5 e, sat(10 a)) (the breath: a sphere of 0.2 m about the mouth, its edge ragged; ~Rain Breath
 *      Fog), B the impact's cosine with the glass, A its speed / 40;
 *   3. the drops: 256 x 160 places (40,960) of three RGBA32F pictures taken in turn (A: u, v, its velocity in the atlas a
 *      second; B: the volume, the life, the clinging's reserve, the squash; C: the spread, the free slide's time, the
 *      mode, the freshness), one pass of a fragment a place: the candidates landing (the places given in turn from
 *      `ring`: a place that holds a drop keeps it), then every drop moved on (the spec's 12.1, in its order);
 *   4. the water's state, two pictures of 16-bit floats taken in turn with their levels (2048 x 2048 times r, r =
 *      min(1 / s, 1)): RG the flow the drops draw, B the water, A the drops' alpha: faded by lerp(0.05, 0.4, sat(30
 *      noise(2.2 uv) - 10)) / s a sixtieth of a second, held under 1 - D, then the drops drawn into it (their colour
 *      over, their alpha the larger);
 *   5. the final map (the same size, RGBA8, its levels): the water's normal from its height at +-0.0005 read at level
 *      1.5 times 1.1 (RG), the height (B), the drops' alpha (A);
 *   6. the film and the fog, two pictures of 256 x 256 taken in turn: R the water blurred (16 readings in a disc of
 *      0.015 at level 4.5), held under 1 - D; G the fog, rising toward the projection's G, fading by 0.01 a step of the
 *      5 Hz timer; both taken by a blade where it passes (the wipers' buffer's cover).
 *
 * The wipers (~Rain Wipers, the spec's 10.3, 9.4 and 12.1), before the drops:
 *   W. the wipers' buffer, 512 x 512 of 16-bit floats over the atlas: each texel the glass's place (maps 0 and 1) turned
 *      into each wiper's frame (the distance off its plane, along its arm, its angle from the sweep's start); covered
 *      when within the blade's span and between the blade's angles at the last frame and now (the blade's half width
 *      either side: the whole sector it went over, the limit of the spec's 1 to 20 substeps, no place skipped however
 *      fast it turns) or under the blade standing still: RG the move in the atlas that puts a drop there just ahead of
 *      the blade (out from under a still one, to the nearer side), B the place along the arm (the wiper's slice of
 *      0..1), A the cover; every texel of the glass tested against every wiper as it is this frame (wipe_at): no map
 *      fixed when the glass's maps were made (until 4 December 2026 their map 4's B, which kept the sweep of that
 *      moment: the wiper tool's changes wiped only within it);
 *   T. the traces, two pictures of 1024 x 1024 (RGBA8, with their levels) taken in turn: where a blade passes, its
 *      streaks laid anew (a noise along its arm, a blade's fixed wear, times the water it wiped), elsewhere fading by
 *      0.04 a step of the 5 Hz timer (5 s), none where the glass is sheltered, held under 1 - D; the glass's program
 *      reads them blurred (a level up) as a veil. Their G: the time since a blade last passed (a 255th a step of the
 *      40 Hz timer, 6.4 s at most; 0 under the blade);
 *   The drops (3.) read the buffer at their place: under a turning blade a drop is carried with it (1 % of those it
 *   meets, until it stops) or pushed just ahead of it (its own velocity then 1 to 10 % of the blade's, the spec's
 *   share; not stretched, not slowed, its volume kept, gone if pushed off the glass); under a still blade pushed out.
 *   The water (4.) is multiplied by 1 - the cover before the drops are drawn. A drop landing in the wipers' sweep (the
 *   same test over their whole sweep: in_sweep) is kept by sat(the time since a blade last passed there x 0.5
 *   sat(5 I)): the arc behind a blade fills again at the pace of the outside glass's wiped arcs (vk_prog.c car_wipe),
 *   not within a tenth of a second (3 December 2026).
 *
 * Nothing at all while the sky's clock stands (a paused replay keeps the water as it is).
 */
#include "vk_int.h"

#include "port.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GL_PW 256
#define GL_PH 160
#define GL_PN (GL_PW * GL_PH)
#define GL_SRC 256
#define GL_PROJ 512
#define GL_FILM 256
#define GL_WATER 2048
#define GL_SPRAY_MAX 4096
#define GL_WIPE 512
#define GL_TRACE 1024

typedef struct GlImg {
    VkImage image;
    VkImageView view;   /* every level (read) */
    VkImageView view0;  /* level 0 (drawn into) */
    VkAlloc mem;
    unsigned tex;
    int w, h, levels;
    VkFormat format;
    VkImageLayout layout;
} GlImg;

enum { BL_NONE, BL_ADD, BL_OVER_MAX };

static struct {
    int failed, cleared, side;
    VkShaderModule tri_vs, spl_vs, drop_vs, src_fs, proj_fs, sim_fs, fade_fs, drop_fs, fin_fs, film_fs, wipe_fs, trc_fs;
    VkPipeline src, proj, sim, fade, drop, fin, film, wipe, trc;
    GlImg srcm, projm, p[2][3], ws[2], finm, filmm[2], wipem, trcm[2];
    int pc, wc, fc, tc, src_dirty, trc_clear;
    unsigned passes;
    /* ~Rain Car Drips: the drops gone off an open glass, a list a frame's slot (its counter, then 64 of 2 vec4), read
       when the slot comes round again (its frame done: vk_frame_open waited for it) */
    VkBuffer esc_buf;
    VkDeviceMemory esc_mem;
    uint8_t *esc_map;
    VkDeviceAddress esc_addr;
    int esc_used[VK_FRAMES];
    float got[64 * VK_FRAMES * 8];
    int ngot;
} GL;

/* ---- the programs ---- */

/* the parameters' block (vk_glass_frame gp_make) and the readings */
static const char k_head[] =
    "#version 460\n"
    "#extension GL_EXT_nonuniform_qualifier : require\n"
    "#extension GL_EXT_buffer_reference : require\n"
    "#extension GL_EXT_buffer_reference_uvec2 : require\n"
    "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer GP { vec4 v[56]; uvec4 t[4]; };\n"
    "layout(buffer_reference, std430, buffer_reference_align = 16) buffer Es { uint n; uint q0; uint q1; uint q2; vec4 e[]; };\n"
    "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Sp { vec4 s[]; };\n"
    "layout(push_constant) uniform PC { mat4 mv; GP gp; Sp sp; uint tex[8]; } pc;\n"
    "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
    "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n"
    "#define ESC %d\n"
    "#define TIX(t) min((t) & 0xFFFFFu, 32767u)\n#define SIX(t) min((t) >> 20, 511u)\n"
    "vec4 TL(uint w, vec2 uv, float l) { return textureLod(sampler2D(T2D[TIX(w)], SMP[SIX(w)]), uv, l); }\n"
    "vec4 TF(uint w, ivec2 p) { return texelFetch(sampler2D(T2D[TIX(w)], SMP[SIX(w)]), p, 0); }\n"
    "float hs(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
    "float vn(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
    " return mix(mix(hs(i), hs(i + vec2(1.0, 0.0)), f.x), mix(hs(i + vec2(0.0, 1.0)), hs(i + vec2(1.0, 1.0)), f.x), f.y); }\n"
    "uint hsh(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }\n"
    "float rnd(inout uint s) { s = hsh(s); return float(s >> 8) * (1.0 / 16777216.0); }\n"
    /* the place in the car's frame from maps 0 (high bytes) and 1 (low) over the glass's box */
    "vec3 gpos(vec4 a0, vec4 a1) {\n"
    " vec3 q = (floor(a0.rgb * 255.0 + 0.5) * 256.0 + floor(a1.rgb * 255.0 + 0.5)) / 65535.0;\n"
    " return pc.gp.v[3].xyz + (pc.gp.v[4].xyz - pc.gp.v[3].xyz) * q;\n"
    "}\n"
    "#define S_ pc.gp.v[0].x\n#define KMEAN pc.gp.v[0].y\n#define DT pc.gp.v[0].z\n#define TIME pc.gp.v[0].w\n"
    "#define WI pc.gp.v[2].x\n#define DRY pc.gp.v[2].z\n"
    "#define M0 pc.gp.t[0].x\n#define M1 pc.gp.t[0].y\n#define M2 pc.gp.t[0].z\n#define M3 pc.gp.t[0].w\n"
    "#define M4 pc.gp.t[1].x\n#define WS pc.gp.t[1].y\n#define SPP pc.gp.t[1].z\n#define FILM pc.gp.t[1].w\n"
    "#define PA pc.gp.t[2].x\n#define PB pc.gp.t[2].y\n#define PCC pc.gp.t[2].z\n#define SRC pc.gp.t[2].w\n"
    "#define WIPE pc.gp.t[3].x\n#define TRC pc.gp.t[3].y\n"
    /* wiper k at a place (car space; pc.gp.v[16 + 4k]..v[19 + 4k]: its centre and r0, axis and r1, way at the sweep's
       start and the sweep, angles, the blade's half width, the glass's reach off its plane; v[48 + k].x its blade's
       line off the centre, game/rainfx.h RainWiper off): the place across its axis (dp, r) and its angle from the
       sweep's start less the blade's own at that distance (asin(off / r): the wiped surface starts and ends along the
       blade, however it leans on its arm); false off its plane's reach. Read as the blades are now, each frame: no
       fixed map of where they pass. */
    "bool wipe_at(int k, vec3 p, out vec3 dp, out float r, out float al) {\n"
    " vec4 A = pc.gp.v[16 + 4 * k], B = pc.gp.v[17 + 4 * k], C = pc.gp.v[18 + 4 * k], D = pc.gp.v[19 + 4 * k];\n"
    " vec3 d = p - A.xyz;\n"
    " float h = dot(d, B.xyz);\n"
    " dp = d - h * B.xyz;\n"
    " r = length(dp);\n"
    " al = atan(dot(dp, cross(B.xyz, C.xyz)), dot(dp, C.xyz)) - asin(clamp(pc.gp.v[48 + k].x / max(r, 1e-4), -1.0, 1.0));\n"
    " if (al < -1.0) al += 6.2831853;\n"
    " else if (al >= 5.2831853) al -= 6.2831853;\n"
    " return abs(h) <= D.w;\n"
    "}\n"
    /* a place in the wipers' sweep: within one's blade's span along the arm and its angles, the blade's half width
       either side (the drops landing there fill again at the outside glass's pace) */
    "bool in_sweep(vec3 p) {\n"
    " int nw = int(pc.gp.v[12].x + 0.5);\n"
    " for (int k = 0; k < nw && k < 8; k++) {\n"
    "  vec3 dp;\n"
    "  float r, al, hd = pc.gp.v[19 + 4 * k].z;\n"
    "  if (!wipe_at(k, p, dp, r, al) || r < pc.gp.v[16 + 4 * k].w - hd || r > pc.gp.v[17 + 4 * k].w + hd) continue;\n"
    "  float hw = hd / max(r, 0.05);\n"
    "  if (al >= -hw && al <= pc.gp.v[18 + 4 * k].w + hw) return true;\n"
    " }\n"
    " return false;\n"
    "}\n";

static const char k_tri_vs[] =
    "#version 460\nvoid main() {\n vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
    " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n}\n";

/* 1. a parcel of the spray seen from above: x z (car space), y, radius; velocity, amount */
static const char k_spl_vs[] =
    "layout(location = 0) out vec2 vQ;\n"
    "layout(location = 1) flat out vec4 vV;\n"
    "const vec2 K[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));\n"
    "void main() {\n"
    " vec4 a = pc.sp.s[gl_InstanceIndex * 2], b = pc.sp.s[gl_InstanceIndex * 2 + 1];\n"
    " vec3 lo = pc.gp.v[3].xyz, hi = pc.gp.v[4].xyz;\n"
    " vec2 q = K[gl_VertexIndex];\n"
    " vec2 c = (a.xy - lo.xz) / (hi.xz - lo.xz);\n"
    " vec2 r = vec2(a.w) / (hi.xz - lo.xz);\n"
    " vQ = q;\n"
    " vV = b;\n"
    " gl_Position = vec4((c + q * r) * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
static const char k_src_fs[] =
    "layout(location = 0) in vec2 vQ;\n"
    "layout(location = 1) flat in vec4 vV;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " float d = dot(vQ, vQ);\n"
    " if (d > 1.0) discard;\n"
    " float a = vV.w * (1.0 - d);\n"
    " o = vec4(vV.xyz * a, a);\n"
    "}\n";

/* 2. the projection into the atlas */
static const char k_proj_fs[] =
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " ivec2 px = ivec2(gl_FragCoord.xy);\n"
    " vec2 uv = (vec2(px) + 0.5) / vec2(textureSize(sampler2D(T2D[TIX(M0)], SMP[SIX(M0)]), 0));\n"
    " vec4 a0 = TL(M0, uv, 0.0), a1 = TL(M1, uv, 0.0), a2 = TL(M2, uv, 0.0);\n"
    " vec3 p = gpos(a0, a1), n = normalize(a2.rgb * 2.0 - 1.0 + 1e-5);\n"
    " vec3 lo = pc.gp.v[3].xyz, hi = pc.gp.v[4].xyz;\n"
    " vec4 s = TL(SRC, (p.xz - lo.xz) / (hi.xz - lo.xz), 0.0);\n"
    " float a = clamp(s.a, 0.0, 1.0);\n"
    " vec3 v = s.a > 1e-4 ? s.rgb / s.a : vec3(0.0);\n"
    " float e = a1.a * pc.gp.v[13].x;\n"
    /* the breath: a sphere of 0.2 m about the mouth, its edge ragged */
    " vec4 m = pc.gp.v[11];\n"
    " float br = m.w > 0.0 ? clamp((0.2 - length(p - m.xyz) + (vn(p.xy * 40.0 + p.z * 17.0) - 0.5) * 0.06) / 0.04, 0.0, 1.0) * m.w : 0.0;\n"
    " float sp = length(v);\n"
    " float ci = sp > 0.01 ? clamp(dot(n, -v / sp), 0.0, 1.0) : 0.0;\n"
    " o = vec4(a * (1.0 - 0.5 * e) + 0.5 * e, mix(br, 0.5 * e, clamp(10.0 * a, 0.0, 1.0)), ci, clamp(sp / 40.0, 0.0, 1.0));\n"
    "}\n";

/* 3. the drops: candidates landing, then each drop moved on (the spec's 12.1, in its order) */
static const char k_sim_fs[] =
    "layout(location = 0) out vec4 oA;\n"
    "layout(location = 1) out vec4 oB;\n"
    "layout(location = 2) out vec4 oC;\n"
    "void main() {\n"
    " ivec2 px = ivec2(gl_FragCoord.xy);\n"
    " int i = px.x + px.y * 256;\n"
    " vec4 a = TF(PA, px), b = TF(PB, px), c = TF(PCC, px);\n"
    " float dt = DT;\n"
    " uint sd = hsh(uint(i) * 747796405u + floatBitsToUint(pc.gp.v[6].y));\n"
    " vec3 fwd = vec3(0.0, 0.0, -1.0);\n"
    " vec4 E5 = pc.gp.v[5];\n"
    " int rel = (i - int(pc.gp.v[4].w) + 40960 * 4) % 40960;\n"
    " if (b.y <= 0.0) {\n"
    "  oA = vec4(0.0); oB = vec4(0.0); oC = vec4(0.0);\n"
    "  if (rel >= int(pc.gp.v[3].w)) return;\n"
    /* a candidate: a place at random, landing with the soft start times the exposure (p_land) */
    "  vec2 uv = vec2(rnd(sd), rnd(sd));\n"
    "  if (rnd(sd) >= E5.y) return;\n"
    "  vec4 m0 = TL(M0, uv, 0.0), m1 = TL(M1, uv, 0.0), m2 = TL(M2, uv, 0.0), m4 = TL(M4, uv, 0.0);\n"
    "  if (m0.a < 0.99 || m2.a > 0.5 || m4.a > 0.5) return;\n"
    /* in the wipers' sweep, the arc behind a blade fills again with the rain at the outside glass's pace (the spec's
       10.4, vk_prog.c car_wipe): kept by sat(the time since a blade last passed there x 0.5 sat(5 I)) */
    "  if (WIPE != 0u && TRC != 0u && in_sweep(gpos(m0, m1)) && rnd(sd) >= clamp(TL(TRC, uv, 0.0).g * (255.0 / 40.0) * 0.5 * clamp(5.0 * WI, 0.0, 1.0), 0.0, 1.0)) return;\n"
    "  vec3 n = normalize(m2.rgb * 2.0 - 1.0 + 1e-5);\n"
    "  float e = m1.a * pc.gp.v[13].x;\n"
    "  bool wet = TL(WS, uv, 2.0).b > 0.3;\n"
    "  vec4 sp = TL(SPP, uv, 0.0);\n"
    "  float spa = clamp((sp.r - 0.5 * e) / max(1.0 - 0.5 * e, 1e-3), 0.0, 1.0);\n"
    "  float vol = rnd(sd) * (0.9 + 0.3 * E5.x), sq = E5.x * E5.x + 2.0 + 2.0 * rnd(sd), bounce = 0.0, mode = 0.0;\n"
    "  vec2 v0 = vec2(0.0);\n"
    "  if (rnd(sd) < spa) {\n"
    /* the spray's: accepted by the impact's angle; a fifth of the grazing ones bounce (a free slide of 0.5 s); larger */
    "   if (!wet && rnd(sd) > sp.b) return;\n"
    "   vol = min(vol * 1.5 + 0.2, 1.5);\n"
    "   if (sp.b < 0.35 && rnd(sd) < 0.2) {\n"
    "    vec3 tu = normalize(TL(M3, uv, 0.0).rgb * 2.0 - 1.0 + 1e-5);\n"
    "    tu = normalize(tu - n * dot(tu, n) + 1e-5);\n"
    "    vec3 tv = cross(n, tu);\n"
    "    float mpu = max(TL(M3, uv, 0.0).a * 2.0 * KMEAN, 1e-3);\n"
    "    vec3 w = pc.gp.v[9].xyz;\n"
    "    v0 = vec2(dot(w, tu), dot(w, tv)) * 0.02 / mpu;\n"
    "    bounce = 0.5;\n"
    "    mode = 1.0;\n"
    "   }\n"
    "  } else if (rnd(sd) < E5.z) {\n"
    /* the speed's: against the car's way */
    "   if (!wet && (rnd(sd) > dot(n, fwd) || rnd(sd) > clamp(2.0 * e, 0.0, 1.0))) return;\n"
    "  } else {\n"
    /* the rain's: against where it comes from */
    "   if (!wet && (rnd(sd) > dot(n, -pc.gp.v[7].xyz) || rnd(sd) > clamp(2.0 * e, 0.0, 1.0))) return;\n"
    "  }\n"
    "  float fresh = rnd(sd) < E5.w ? 1.0 : 0.0;\n"
    "  oA = vec4(uv, v0);\n"
    "  oB = vec4(vol, 7.0, fresh > 0.5 ? 1.0 : 0.3 * rnd(sd), sq);\n"
    "  oC = vec4(1.0, bounce, mode, fresh);\n"
    "  return;\n"
    " }\n"
    " vec2 uv = a.xy, vel = a.zw;\n"
    " float vol = b.x, life = b.y, stick = b.z, sq = b.w, spread = c.x, bounce = c.y, mode = c.z;\n"
    " if (dt > 0.0) {\n"
    "  vec4 m0 = TL(M0, uv, 0.0), m2 = TL(M2, uv, 0.0), m3 = TL(M3, uv, 0.0), m4 = TL(M4, uv, 0.0);\n"
    "  vec3 n = normalize(m2.rgb * 2.0 - 1.0 + 1e-5);\n"
    "  float edge = m2.a;\n"
    "  vec3 tu = normalize(m3.rgb * 2.0 - 1.0 + 1e-5);\n"
    "  tu = normalize(tu - n * dot(tu, n) + 1e-5);\n"
    "  vec3 tv = cross(n, tu);\n"
    "  float mpu = max(m3.a * 2.0 * KMEAN, 1e-3);\n"
    "  vec4 w = TL(WS, uv, 2.0);\n"
    "  float film = TL(FILM, uv, 0.0).r;\n"
    "  float flow = length(w.rg) * 0.1;\n"
    /* 1. dry weather: gone fast */
    "  life -= dt * DRY * (950.0 * DRY + 50.0);\n"
    /* the forces (g, car space): the given, the headwind lifting the water in the lifted zones, a side push past +-0.7 */
    "  vec3 F = pc.gp.v[8].xyz;\n"
    "  float lift = m4.g * 2.0 - 1.0;\n"
    "  F += pc.gp.v[10].xyz * (max(pc.gp.v[9].z, 0.0) * 0.04 * lift);\n"
    "  vec3 Ft = F - n * dot(F, n);\n"
    "  float nz = vn(uv * 48.0 + vec2(TIME * 0.7, float(i) * 0.013)) * 2.0 - 1.0;\n"
    "  if (abs(nz) > 0.7) Ft += normalize(cross(n, Ft) + 1e-6) * sign(nz) * (abs(nz) - 0.7) / 0.3 * 0.35 * length(Ft);\n"
    "  vec2 f2 = vec2(dot(Ft, tu), dot(Ft, tv));\n"
    /* 2. the clinging: its reserve spent with the time, the water's flow, the volume and the force */
    "  stick -= dt * (0.08 + 2.0 * flow + 1.2 * vol * length(f2));\n"
    /* 3. the wipers: carried (1 % of the drops a turning blade meets, until it stops), pushed just ahead of it, pushed
       out from under a still one; a carried drop riding on, or a pushed one the blade left, free again */
    "  vec4 wp = WIPE != 0u ? TL(WIPE, uv, 0.0) : vec4(0.0);\n"
    "  vec2 push = vec2(0.0);\n"
    "  bool pushed = false;\n"
    "  if (wp.a > 0.5 && dot(wp.rg, wp.rg) > 1e-14) {\n"
    "   bool turning = pc.gp.v[12].y > 0.5;\n"
    "   if (turning && (mode > 2.5 || (mode < 0.5 && rnd(sd) < 0.01))) {\n"
    "    push = wp.rg - normalize(wp.rg) * min(1.2 * pc.gp.v[19].z / mpu, length(wp.rg));\n"
    "    mode = 3.0;\n"
    "   } else if (mode > 2.5) {\n"
    "    life = 0.0;\n"
    "   } else {\n"
    "    push = wp.rg;\n"
    "    mode = 2.0;\n"
    "   }\n"
    "   pushed = true;\n"
    "   stick = 0.0;\n"
    "   sq = 0.0;\n"
    "   bounce = 0.0;\n"
    "  } else if (mode > 2.5) {\n"
    "   life = 0.0;\n"
    "  } else if (mode > 1.5) {\n"
    "   mode = 0.0;\n"
    "  }\n"
    /* 4. the zones: none where the water may not be (sheltered) */
    "  if (m0.a < 0.5 || m4.a > 0.5) life = 0.0;\n"
    /* 5. aging: a quarter of the time above 1, past the budget ten times faster; the thick film takes 70 %; the edge;
       the air spreads it */
    "  float rate = life > 1.0 ? 0.25 : 1.0;\n"
    "  if (float(i) >= pc.gp.v[6].x) rate *= 10.0;\n"
    "  life -= dt * rate;\n"
    "  if (film > 0.6 && hs(vec2(float(i), 3.7)) < 0.7) life -= dt * 4.0 * (film - 0.6) / 0.4;\n"
    "  life -= dt * edge * 1.5;\n"
    "  float ap = pc.gp.v[9].w / 50.0;\n"
    "  ap *= ap;\n"
    "  spread = min(spread + dt * 0.5 * ap, 2.0);\n"
    "  life -= dt * 0.5 * ap;\n"
    /* 6. the car ahead's spray: on the glass facing it, the drops little squashed go */
    "  float st = pc.gp.v[10].w;\n"
    "  if (st > 0.0 && dot(n, fwd) > 0.3 && sq < 0.5 && rnd(sd) < 1.0 - pow(1.0 - min(2.0 * st, 1.0), dt * 60.0)) life = 0.0;\n"
    /* 7. an open glass: a drop reaching its edge leaves it, into the list of the drops gone (64 a frame: ~Rain Car Drips
       reads them back), its place, its velocity along the glass and down its slope (m/s, car space), its volume */
    "  if (m4.r > 0.5 && edge > 0.9) {\n"
    "#if ESC\n"
    "   uvec2 ea = pc.gp.t[3].zw;\n"
    "   if (life > 0.0 && (ea.x != 0u || ea.y != 0u)) {\n"
    "    Es es = Es(ea);\n"
    "    uint k = atomicAdd(es.n, 1u);\n"
    "    if (k < 64u) {\n"
    "     vec2 vg = vel * mpu;\n"
    "     vec3 sl = length(Ft) > 1e-4 ? normalize(Ft) : vec3(0.0, -1.0, 0.0);\n"
    "     es.e[k * 2u] = vec4(gpos(m0, TL(M1, uv, 0.0)), vol);\n"
    "     es.e[k * 2u + 1u] = vec4(tu * vg.x + tv * vg.y + sl * 0.3, 0.0);\n"
    "    }\n"
    "   }\n"
    "#endif\n"
    "   life = 0.0;\n"
    "  }\n"
    /* 8, 9. the velocity (m/s in the glass's tangents) */
    "  vec2 vm = vel * mpu;\n"
    "  if (pushed) {\n"
    "  } else if (bounce > 0.0) {\n"
    "   bounce -= dt;\n"
    "   if (bounce <= 0.0) mode = 0.0;\n"
    "  } else {\n"
    "   float sv = length(vm), sf = length(f2);\n"
    "   float ca = sv > 1e-5 && sf > 1e-5 ? dot(vm / sv, f2 / sf) : 1.0;\n"
    "   vm *= exp(-dt * (3.0 + 6.0 * (1.0 - clamp(2.0 * film, 0.0, 1.0)) * (1.0 - max(ca, 0.0))));\n"
    "   if (flow > 0.05) vm = mix(vm, normalize(w.rg) * length(vm), clamp(flow * dt * 4.0, 0.0, 1.0));\n"
    "   sv = length(vm);\n"
    "   if (sv > 0.005) {\n"
    /* three probes of the water 0.02 ahead bend the way toward the water already there */
    "    vec2 d = vm / sv, d2 = vec2(d.x / mpu, d.y / mpu);\n"
    "    d2 = normalize(d2);\n"
    "    float best = TL(WS, uv + d2 * 0.02, 2.0).b, turn = 0.0;\n"
    "    for (int k = -1; k <= 1; k += 2) {\n"
    "     float an = 0.5 * float(k);\n"
    "     vec2 r = vec2(d2.x * cos(an) - d2.y * sin(an), d2.x * sin(an) + d2.y * cos(an));\n"
    "     float h = TL(WS, uv + r * 0.02, 2.0).b;\n"
    "     if (h > best + 0.02) { best = h; turn = an; }\n"
    "    }\n"
    "    float an = turn * clamp(dt * 6.0, 0.0, 1.0);\n"
    "    vm = vec2(vm.x * cos(an) - vm.y * sin(an), vm.x * sin(an) + vm.y * cos(an));\n"
    "   }\n"
    "   if (stick <= 0.0) vm += f2 * dt * (30.0 - 20.0 * edge) * 0.1;\n"
    "  }\n"
    "  vm *= 1.0 - clamp(edge * dt * 3.0, 0.0, 1.0);\n"
    /* 10. the move: the volume spent on the way, at most 0.008 of the atlas a sixtieth of a second */
    "  vec2 du = vm / mpu * dt;\n"
    "  if (pushed) {\n"
    /* a pushed drop: moved as the blade puts it, its own velocity then 1 to 10 % of the blade's; a carried one rides */
    "   du = push;\n"
    "   uv += du;\n"
    "   vel = du / dt * (mode > 2.5 ? 1.0 : 0.01 + 0.09 * hs(vec2(float(i), 9.1)));\n"
    "   if (TL(M0, uv, 0.0).a < 0.5) life = 0.0;\n"
    "  } else {\n"
    "   float cap = 0.008 * dt * 60.0, ld = length(du);\n"
    "   if (ld > cap) du *= cap / ld;\n"
    "   vol -= length(du) * mpu * 2.0;\n"
    "   uv += du;\n"
    "   vel = du / dt;\n"
    "  }\n"
    /* the impact's flattening (the radius's 1 + 1.6 squash) gone in about a quarter of a second, the drop gathered into
       its bead (the port's rate: the spec leaves it open) */
    "  sq *= exp(-dt * 12.0);\n"
    /* 11. the end */
    "  if (vol < 0.0 || life <= 0.0 || uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) life = 0.0;\n"
    " }\n"
    " if (life <= 0.0) { oA = vec4(0.0); oB = vec4(0.0); oC = vec4(0.0); return; }\n"
    " oA = vec4(uv, vel);\n"
    " oB = vec4(vol, life, stick, sq);\n"
    " oC = vec4(spread, bounce, mode, c.w);\n"
    "}\n";

/* 4. the water faded, held under 1 - D (pc.mv[0][0]: the side's texel) */
static const char k_fade_fs[] =
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " ivec2 px = ivec2(gl_FragCoord.xy);\n"
    " vec2 uv = (vec2(px) + 0.5) * pc.mv[0][0];\n"
    " vec4 w = TF(WS, px);\n"
    " float th = mix(0.05, 0.4, clamp(30.0 * vn(uv * 2.2 + vec2(17.0, 5.0)) - 10.0, 0.0, 1.0)) / S_ * DT * 60.0;\n"
    " w.ba = max(w.ba - th, 0.0);\n"
    " w.rg *= max(1.0 - 2.0 * th, 0.0);\n"
    " w.ba = min(w.ba, 1.0 - DRY);\n"
    " if (WIPE != 0u) w *= 1.0 - clamp(TL(WIPE, uv, 0.0).a, 0.0, 1.0);\n"
    " o = w;\n"
    "}\n";

/* the drops drawn into the water: a quad each, stretched along its way (not when a wiper pushes it) */
static const char k_drop_vs[] =
    "layout(location = 0) out vec2 vQ;\n"
    "layout(location = 1) flat out vec4 vD;\n"
    "layout(location = 2) flat out vec2 vDir;\n"
    "const vec2 K[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));\n"
    "void main() {\n"
    " int i = gl_InstanceIndex;\n"
    " ivec2 px = ivec2(i % 256, i / 256);\n"
    " vec4 a = TF(PA, px), b = TF(PB, px), c = TF(PCC, px);\n"
    " vQ = vec2(0.0); vD = vec4(0.0); vDir = vec2(0.0);\n"
    " if (b.y <= 0.0) { gl_Position = vec4(4.0, 4.0, 0.0, 1.0); return; }\n"
    " float r = c.x * (0.0006 + 0.0022 * b.x) * clamp(b.y, 0.0, 1.0) * (1.0 + 1.6 * b.w) * S_;\n"
    " vec2 v = a.zw;\n"
    " float sp = length(v);\n"
    " vec2 d = sp > 1e-6 ? v / sp : vec2(1.0, 0.0);\n"
    " float el = c.z > 1.5 ? 1.0 : 1.0 + min(sp * 40.0, 2.0);\n"
    " vec2 q = K[gl_VertexIndex] * 1.3;\n"
    " vec2 p = a.xy + d * (q.x * r * el) + vec2(-d.y, d.x) * (q.y * r);\n"
    " vQ = q;\n"
    " vD = vec4(b.x, b.w, float(i & 1023), 0.0);\n"
    " vDir = d * min(sp * 40.0, 1.0);\n"
    " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
/* a drop: its outline ragged by a noise (the more the fresher), its core full, its edge a ramp, a light halo; a fresh
   impact a ring; out its way x 10 x alpha, its water (a dome of its volume), alpha */
static const char k_drop_fs[] =
    "layout(location = 0) in vec2 vQ;\n"
    "layout(location = 1) flat in vec4 vD;\n"
    "layout(location = 2) flat in vec2 vDir;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " float fresh = clamp(vD.y * 0.5, 0.0, 1.0);\n"
    " float an = atan(vQ.y, vQ.x);\n"
    " float dd = length(vQ) * (1.0 + (vn(vec2(an * 1.6 + vD.z * 7.13, vD.z)) * 2.0 - 1.0) * (0.06 + 0.3 * fresh));\n"
    " float core = 1.0 - smoothstep(0.55, 1.0, dd);\n"
    " float halo = dd >= 1.0 ? 0.15 * (1.0 - smoothstep(1.0, 1.3, dd)) : 0.0;\n"
    " float al = max(core, halo);\n"
    " if (vD.y > 1.5) al *= mix(1.0, 0.15 + 0.85 * smoothstep(0.25, 0.7, dd), clamp(vD.y - 1.5, 0.0, 1.0));\n"
    " if (al <= 0.003) discard;\n"
    " float h = (0.35 + 0.65 * min(vD.x, 1.0)) * sqrt(clamp(1.0 - dd * dd, 0.0, 1.0));\n"
    " o = vec4(vDir * 10.0 * al, h * al, al);\n"
    "}\n";

/* 5. the final map (pc.mv[0][0]: the side's texel) */
static const char k_fin_fs[] =
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " vec2 uv = (gl_FragCoord.xy) * pc.mv[0][0];\n"
    " const float e = 0.0005;\n"
    " float hl = TL(WS, uv - vec2(e, 0.0), 1.5).b, hr = TL(WS, uv + vec2(e, 0.0), 1.5).b;\n"
    " float hd = TL(WS, uv - vec2(0.0, e), 1.5).b, hu = TL(WS, uv + vec2(0.0, e), 1.5).b;\n"
    " vec2 n = vec2(hl - hr, hd - hu) * 1.1;\n"
    " vec4 w = TL(WS, uv, 0.0);\n"
    " o = vec4(clamp(n * 0.5 + 0.5, 0.0, 1.0), clamp(w.b, 0.0, 1.0), clamp(w.a, 0.0, 1.0));\n"
    "}\n";

/* 6. the film and the fog */
static const char k_film_fs[] =
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " ivec2 px = ivec2(gl_FragCoord.xy);\n"
    " vec2 uv = (vec2(px) + 0.5) / 256.0;\n"
    " float f = 0.0;\n"
    " for (int k = 0; k < 16; k++) {\n"
    "  float r = 0.015 * sqrt((float(k) + 0.5) / 16.0), an = float(k) * 2.39996;\n"
    "  f += TL(WS, uv + r * vec2(cos(an), sin(an)), 4.5).b;\n"
    " }\n"
    " f = min(f * (2.0 / 16.0), 1.0 - DRY);\n"
    " vec4 prev = TF(FILM, px);\n"
    " float target = TL(SPP, uv, 0.0).g;\n"
    " float s5 = pc.gp.v[1].y;\n"
    " float fog = target > prev.g ? prev.g + (target - prev.g) * clamp(s5 * 0.1, 0.0, 1.0) : max(prev.g - 0.01 * s5, target);\n"
    /* the blade takes the film and the fog with the water (the spec's 9.4, 8: combined with the blade); the fog rises
       again at its own pace */
    " float wa = WIPE != 0u ? clamp(TL(WIPE, uv, 0.0).a, 0.0, 1.0) : 0.0;\n"
    " o = vec4(max(f, 0.0) * (1.0 - wa), fog * (1.0 - wa), 0.0, 1.0);\n"
    "}\n";

/* W. the wipers' buffer (pc.gp.v[12]: their count, one turned; v[16 + 4k]..v[19 + 4k]: wiper k's (k < 8) centre and r0,
   axis and r1, way at the sweep's start and the sweep, its angles at the last frame and now, the blade's half width, the
   glass's reach off its plane) */
static const char k_wipe_fs[] =
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " ivec2 px = ivec2(gl_FragCoord.xy);\n"
    " vec2 uv = (vec2(px) + 0.5) * pc.mv[0][0];\n"
    " int nw = int(pc.gp.v[12].x + 0.5);\n"
    " o = vec4(0.0);\n"
    " if (nw <= 0) return;\n"
    /* the texels of the glass and its dilated ring only (a normal of 0 elsewhere) */
    " vec4 a2 = TL(M2, uv, 0.0);\n"
    " if (dot(a2.rgb, a2.rgb) < 1e-4) return;\n"
    " vec4 a0 = TL(M0, uv, 0.0), a1 = TL(M1, uv, 0.0), a3 = TL(M3, uv, 0.0);\n"
    " vec3 p = gpos(a0, a1), n = normalize(a2.rgb * 2.0 - 1.0 + 1e-5);\n"
    " vec3 tu = normalize(a3.rgb * 2.0 - 1.0 + 1e-5);\n"
    " tu = normalize(tu - n * dot(tu, n) + 1e-5);\n"
    " vec3 tv = cross(n, tu);\n"
    " float mpu = max(a3.a * 2.0 * KMEAN, 1e-3);\n"
    " for (int k = 0; k < nw && k < 8; k++) {\n"
    "  vec4 A = pc.gp.v[16 + 4 * k], B = pc.gp.v[17 + 4 * k], D = pc.gp.v[19 + 4 * k];\n"
    "  vec3 dp;\n"
    "  float r, al;\n"
    "  if (!wipe_at(k, p, dp, r, al) || r < A.w - D.z || r > B.w + D.z) continue;\n"
    "  float hw = D.z / max(r, 0.05), mv = D.y - D.x;\n"
    "  float lo = min(D.x, D.y) - hw, hi = max(D.x, D.y) + hw;\n"
    "  float cov = smoothstep(lo - 0.3 * hw, lo, al) * (1.0 - smoothstep(hi, hi + 0.3 * hw, al))\n"
    "            * smoothstep(A.w - D.z, A.w, r) * (1.0 - smoothstep(B.w, B.w + D.z, r));\n"
    "  if (cov <= o.a) continue;\n"
    /* the way of a growing angle at the place, in the atlas a metre; the metres along it to just ahead of the blade */
    "  vec3 t3 = cross(B.xyz, dp) / max(r, 1e-4);\n"
    "  vec2 t2 = vec2(dot(t3, tu), dot(t3, tv)) / mpu;\n"
    "  float L = abs(mv) > 1e-6 ? sign(mv) * max(sign(mv) * (D.y - al) + 1.2 * hw, 0.0) * r\n"
    "                           : (al >= D.y ? D.y + 1.2 * hw - al : D.y - 1.2 * hw - al) * r;\n"
    "  o = vec4(t2 * L, (float(k) + clamp((r - A.w) / max(B.w - A.w, 1e-3), 0.0, 1.0)) / float(nw), cov);\n"
    " }\n"
    "}\n";

/* T. the traces (pc.mv[0][0]: the side's texel) */
static const char k_trc_fs[] =
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " ivec2 px = ivec2(gl_FragCoord.xy);\n"
    " vec2 uv = (vec2(px) + 0.5) * pc.mv[0][0];\n"
    " vec4 wp = TL(WIPE, uv, 0.0);\n"
    " vec4 pv = TF(TRC, px);\n"
    " float t = max(pv.r - 0.04 * pc.gp.v[1].y, 0.0);\n"
    " float ag = wp.a > 0.5 ? 0.0 : min(pv.g + pc.gp.v[1].x / 255.0, 1.0);\n"
    " if (wp.a > 0.02) {\n"
    "  float nw = max(floor(pc.gp.v[12].x + 0.5), 1.0), sl = wp.b * nw, k = floor(min(sl, nw - 0.001)), arm = sl - k;\n"
    "  float st = smoothstep(0.45, 0.85, vn(vec2(arm * 70.0, k * 13.7))) + 0.35 * smoothstep(0.6, 0.9, vn(vec2(arm * 260.0, k * 5.3 + 2.0)));\n"
    "  float wet = clamp(TL(WS, uv, 2.0).b * 4.0 + TL(FILM, uv, 0.0).r, 0.0, 1.0);\n"
    "  t = mix(t, clamp(st, 0.0, 1.0) * wet, clamp(wp.a, 0.0, 1.0));\n"
    " }\n"
    " t = min(t, 1.0 - DRY) * (1.0 - step(0.5, TL(M4, uv, 0.0).a));\n"
    " o = vec4(t, ag, 0.0, 1.0);\n"
    "}\n";

static VkShaderModule module_of(const char *body, int stage, int head, const char *what) {
    char err[1024], *text;
    size_t words = 0, cap = sizeof(k_head) + strlen(body) + 64;
    uint32_t *code;
    VkShaderModule m;
    text = malloc(cap);
    if (!text) return 0;
    if (head) {
        int n = snprintf(text, cap, k_head, VK_SAMPLERS, VC.frag_atomics ? 1 : 0);
        snprintf(text + n, cap - (size_t)n, "%s", body);
    } else {
        snprintf(text, cap, "%s", body);
    }
    code = vk_spirv(text, stage, 0, "main", &words, err, sizeof(err));
    free(text);
    if (!code) {
        pc_log("rain on the cars: the windscreen's %s does not compile: %s", what, err);
        return 0;
    }
    m = vk_shader_module(code, words);
    free(code);
    return m;
}

/* A pipeline into n targets of `format`: blend BL_NONE written, BL_ADD added, BL_OVER_MAX the colour over (its alpha
   premultiplied) and the alpha the larger. */
static VkPipeline gl_pipeline(VkShaderModule vs, VkShaderModule fs, VkFormat format, int n, int blend) {
    VkPipelineShaderStageCreateInfo st[2];
    VkPipelineVertexInputStateCreateInfo vi;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cba[3];
    VkPipelineColorBlendStateCreateInfo cb;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy;
    VkPipelineRenderingCreateInfo ri;
    VkGraphicsPipelineCreateInfo ci;
    VkFormat fmts[3] = {format, format, format};
    VkPipeline pipe = 0;
    int k;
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
    memset(cba, 0, sizeof(cba));
    for (k = 0; k < n; k++) {
        cba[k].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        if (blend == BL_ADD) {
            cba[k].blendEnable = VK_TRUE;
            cba[k].srcColorBlendFactor = cba[k].dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            cba[k].srcAlphaBlendFactor = cba[k].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            cba[k].colorBlendOp = cba[k].alphaBlendOp = VK_BLEND_OP_ADD;
        } else if (blend == BL_OVER_MAX) {
            cba[k].blendEnable = VK_TRUE;
            cba[k].srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            cba[k].dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cba[k].colorBlendOp = VK_BLEND_OP_ADD;
            cba[k].srcAlphaBlendFactor = cba[k].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            cba[k].alphaBlendOp = VK_BLEND_OP_MAX;
        }
    }
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = (uint32_t)n;
    cb.pAttachments = cba;
    memset(&dy, 0, sizeof(dy));
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    ri.colorAttachmentCount = (uint32_t)n;
    ri.pColorAttachmentFormats = fmts;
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

/* ---- the pictures ---- */

static void img_free(GlImg *m) {
    if (m->tex) vk_tex_unregister(m->tex);
    if (VC.device) {
        if (m->view0 && m->view0 != m->view) vkDestroyImageView(VC.device, m->view0, 0);
        if (m->view) vkDestroyImageView(VC.device, m->view, 0);
        if (m->image) vkDestroyImage(VC.device, m->image, 0);
    }
    vk_mem_free_now(&m->mem);
    memset(m, 0, sizeof(*m));
}

static int levels_of(int side) {
    int n = 1;
    while (side > 1) {
        side >>= 1;
        n++;
    }
    return n;
}

static int img_make(GlImg *m, int w, int h, int mips, VkFormat format, const char *name) {
    VkImageCreateInfo ci;
    VkImageViewCreateInfo vi;
    VkMemoryRequirements req;
    int levels = mips ? levels_of(w > h ? w : h) : 1;
    memset(m, 0, sizeof(*m));
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent.width = (uint32_t)w;
    ci.extent.height = (uint32_t)h;
    ci.extent.depth = 1;
    ci.mipLevels = (uint32_t)levels;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(VC.device, &ci, 0, &m->image) != VK_SUCCESS) {
        m->image = 0;
        return 0;
    }
    vk_core_name(VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)m->image, "the windscreen: %s %dx%d", name, w, h);
    vkGetImageMemoryRequirements(VC.device, m->image, &req);
    if (!vk_mem_image(&req, &m->mem)) {
        img_free(m);
        return 0;
    }
    vkBindImageMemory(VC.device, m->image, m->mem.memory, m->mem.offset);
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = m->image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = (uint32_t)levels;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(VC.device, &vi, 0, &m->view) != VK_SUCCESS) {
        m->view = 0;
        img_free(m);
        return 0;
    }
    if (levels > 1) {
        vi.subresourceRange.levelCount = 1;
        if (vkCreateImageView(VC.device, &vi, 0, &m->view0) != VK_SUCCESS) {
            m->view0 = 0;
            img_free(m);
            return 0;
        }
    } else {
        m->view0 = m->view;
    }
    m->w = w;
    m->h = h;
    m->levels = levels;
    m->format = format;
    m->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    m->tex = vk_tex_register(m->image, m->view, w, h, 0, 1);
    if (!m->tex) {
        img_free(m);
        return 0;
    }
    vk_tex_note(m->tex, "(the windscreen's water)");
    return 1;
}

static void barrier_lv(VkCommandBuffer cb, VkImage im, uint32_t base, uint32_t count, VkImageLayout from, VkImageLayout to,
                       VkPipelineStageFlags2 ss, VkAccessFlags2 sa, VkPipelineStageFlags2 dst, VkAccessFlags2 da) {
    VkImageMemoryBarrier2 b;
    VkDependencyInfo di;
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask = ss;
    b.srcAccessMask = sa;
    b.dstStageMask = dst;
    b.dstAccessMask = da;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.baseMipLevel = base;
    b.subresourceRange.levelCount = count;
    b.subresourceRange.layerCount = 1;
    memset(&di, 0, sizeof(di));
    di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cb, &di);
}

#define RD_STAGES (VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT)

/* Every level cleared to 0, then readable. */
static void img_clear(VkCommandBuffer cb, GlImg *m) {
    VkClearColorValue c;
    VkImageSubresourceRange r;
    if (!m->image) return;
    memset(&c, 0, sizeof(c));
    memset(&r, 0, sizeof(r));
    r.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.levelCount = (uint32_t)m->levels;
    r.layerCount = 1;
    barrier_lv(cb, m->image, 0, (uint32_t)m->levels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, RD_STAGES, 0,
               VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdClearColorImage(cb, m->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c, 1, &r);
    barrier_lv(cb, m->image, 0, (uint32_t)m->levels, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, RD_STAGES, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    m->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

/* Level 0 of the n pictures drawn into (kept, or cleared), the pipeline and the table bound, push constants pc. */
static void targets_begin(VkCommandBuffer cb, GlImg **m, int n, int clear, VkPipeline pipe, const VkPush *pc) {
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca[3];
    VkViewport v;
    VkRect2D r;
    VkDescriptorSet set;
    int k;
    memset(ca, 0, sizeof(ca));
    for (k = 0; k < n; k++) {
        barrier_lv(cb, m[k]->image, 0, 1, m[k]->layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   RD_STAGES | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        ca[k].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        ca[k].imageView = m[k]->view0;
        ca[k].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca[k].loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        ca[k].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = (uint32_t)m[0]->w;
    ri.renderArea.extent.height = (uint32_t)m[0]->h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = (uint32_t)n;
    ri.pColorAttachments = ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    set = vk_tex_set();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
    memset(&v, 0, sizeof(v));
    v.width = (float)m[0]->w;
    v.height = (float)m[0]->h;
    v.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &v);
    r.offset.x = r.offset.y = 0;
    r.extent.width = (uint32_t)m[0]->w;
    r.extent.height = (uint32_t)m[0]->h;
    vkCmdSetScissor(cb, 0, 1, &r);
    vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*pc), pc);
}

/* Done drawing: level 0 readable, or (mips) its levels made by halving and all readable. */
static void target_done(VkCommandBuffer cb, GlImg *m, int mips) {
    int k;
    if (!mips || m->levels <= 1) {
        barrier_lv(cb, m->image, 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, RD_STAGES, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        m->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        return;
    }
    barrier_lv(cb, m->image, 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
               VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier_lv(cb, m->image, 1, (uint32_t)m->levels - 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, RD_STAGES,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    for (k = 1; k < m->levels; k++) {
        VkImageBlit b;
        int w0 = m->w >> (k - 1), h0 = m->h >> (k - 1), w1 = m->w >> k, h1 = m->h >> k;
        memset(&b, 0, sizeof(b));
        b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.srcSubresource.mipLevel = (uint32_t)(k - 1);
        b.dstSubresource.mipLevel = (uint32_t)k;
        b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
        b.srcOffsets[1].x = w0 > 0 ? w0 : 1;
        b.srcOffsets[1].y = h0 > 0 ? h0 : 1;
        b.srcOffsets[1].z = 1;
        b.dstOffsets[1].x = w1 > 0 ? w1 : 1;
        b.dstOffsets[1].y = h1 > 0 ? h1 : 1;
        b.dstOffsets[1].z = 1;
        vkCmdBlitImage(cb, m->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);
        barrier_lv(cb, m->image, (uint32_t)k, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_BLIT_BIT,
                   VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    }
    barrier_lv(cb, m->image, 0, (uint32_t)m->levels, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, RD_STAGES, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    m->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

static uint32_t word_of(const GlImg *m, int mode) {
    int i = m->tex ? vk_tex_index(m->tex) : -1;
    return i >= 0 ? VK_TEX_WORD(i, VK_SAMPLER(0, mode)) : 0u;
}

static uint32_t map_word(unsigned tex) {
    int i = tex ? vk_tex_index(tex) : -1;
    return i >= 0 ? VK_TEX_WORD(i, VK_SAMPLER(0, 0)) : 0u;
}

static void gpu_free(void) {
    int k, j;
    img_free(&GL.srcm);
    img_free(&GL.projm);
    for (k = 0; k < 2; k++) {
        for (j = 0; j < 3; j++) img_free(&GL.p[k][j]);
        img_free(&GL.ws[k]);
        img_free(&GL.filmm[k]);
    }
    img_free(&GL.finm);
    img_free(&GL.wipem);
    img_free(&GL.trcm[0]);
    img_free(&GL.trcm[1]);
    /* (let go of with the passes: at a loss of the device or at the end, nothing in flight reads it) */
    if (VC.device) {
        if (GL.esc_buf) vkDestroyBuffer(VC.device, GL.esc_buf, 0);
        if (GL.esc_mem) vkFreeMemory(VC.device, GL.esc_mem, 0);
    }
    GL.esc_buf = 0;
    GL.esc_mem = 0;
    GL.esc_map = 0;
    GL.esc_addr = 0;
    memset(GL.esc_used, 0, sizeof(GL.esc_used));
    GL.ngot = 0;
    if (VC.device) {
        VkPipeline p[9] = {GL.src, GL.proj, GL.sim, GL.fade, GL.drop, GL.fin, GL.film, GL.wipe, GL.trc};
        VkShaderModule s[12] = {GL.tri_vs, GL.spl_vs, GL.drop_vs, GL.src_fs, GL.proj_fs, GL.sim_fs, GL.fade_fs, GL.drop_fs, GL.fin_fs, GL.film_fs,
                                GL.wipe_fs, GL.trc_fs};
        for (k = 0; k < 9; k++)
            if (p[k]) vkDestroyPipeline(VC.device, p[k], 0);
        for (k = 0; k < 12; k++)
            if (s[k]) vkDestroyShaderModule(VC.device, s[k], 0);
    }
    GL.src = GL.proj = GL.sim = GL.fade = GL.drop = GL.fin = GL.film = GL.wipe = GL.trc = 0;
    GL.tri_vs = GL.spl_vs = GL.drop_vs = GL.src_fs = GL.proj_fs = GL.sim_fs = GL.fade_fs = GL.drop_fs = GL.fin_fs = GL.film_fs = 0;
    GL.wipe_fs = GL.trc_fs = 0;
    GL.cleared = 0;
    GL.side = 0;
    GL.pc = GL.wc = GL.fc = GL.tc = 0;
    GL.trc_clear = 0;
}

/* The water's two big pictures at the glass's size (2048 r, a power of two from 512). */
static int water_make(int side) {
    int k;
    if (GL.side == side && GL.ws[0].image && GL.ws[1].image && GL.finm.image) return 1;
    for (k = 0; k < 2; k++) img_free(&GL.ws[k]);
    img_free(&GL.finm);
    GL.side = 0;
    if (img_make(&GL.ws[0], side, side, 1, VK_FORMAT_R16G16B16A16_SFLOAT, "the water's state") &&
        img_make(&GL.ws[1], side, side, 1, VK_FORMAT_R16G16B16A16_SFLOAT, "the water's state") &&
        img_make(&GL.finm, side, side, 1, VK_FORMAT_R8G8B8A8_UNORM, "the final map")) {
        GL.side = side;
        GL.cleared = 0;
        pc_log("rain on the cars: the windscreen's water %d x %d made", side, side);
        return 1;
    }
    for (k = 0; k < 2; k++) img_free(&GL.ws[k]);
    img_free(&GL.finm);
    return 0;
}

static int make_all(void) {
    int k, j;
    if (GL.sim && GL.p[1][2].image) return 1;
    if (GL.failed) return 0;
    GL.tri_vs = module_of(k_tri_vs, 0, 0, "triangle");
    GL.spl_vs = module_of(k_spl_vs, 0, 1, "spray's parcels");
    GL.drop_vs = module_of(k_drop_vs, 0, 1, "drops' quads");
    GL.src_fs = module_of(k_src_fs, 1, 1, "spray's source");
    GL.proj_fs = module_of(k_proj_fs, 1, 1, "spray's projection");
    GL.sim_fs = module_of(k_sim_fs, 1, 1, "drops' step");
    GL.fade_fs = module_of(k_fade_fs, 1, 1, "water's fading");
    GL.drop_fs = module_of(k_drop_fs, 1, 1, "drop");
    GL.fin_fs = module_of(k_fin_fs, 1, 1, "final map");
    GL.film_fs = module_of(k_film_fs, 1, 1, "film and fog");
    GL.wipe_fs = module_of(k_wipe_fs, 1, 1, "wipers' buffer");
    GL.trc_fs = module_of(k_trc_fs, 1, 1, "wipers' traces");
    if (GL.tri_vs && GL.spl_vs && GL.drop_vs && GL.src_fs && GL.proj_fs && GL.sim_fs && GL.fade_fs && GL.drop_fs && GL.fin_fs && GL.film_fs &&
        GL.wipe_fs && GL.trc_fs) {
        GL.src = gl_pipeline(GL.spl_vs, GL.src_fs, VK_FORMAT_R16G16B16A16_SFLOAT, 1, BL_ADD);
        GL.proj = gl_pipeline(GL.tri_vs, GL.proj_fs, VK_FORMAT_R8G8B8A8_UNORM, 1, BL_NONE);
        GL.sim = gl_pipeline(GL.tri_vs, GL.sim_fs, VK_FORMAT_R32G32B32A32_SFLOAT, 3, BL_NONE);
        GL.fade = gl_pipeline(GL.tri_vs, GL.fade_fs, VK_FORMAT_R16G16B16A16_SFLOAT, 1, BL_NONE);
        GL.drop = gl_pipeline(GL.drop_vs, GL.drop_fs, VK_FORMAT_R16G16B16A16_SFLOAT, 1, BL_OVER_MAX);
        GL.fin = gl_pipeline(GL.tri_vs, GL.fin_fs, VK_FORMAT_R8G8B8A8_UNORM, 1, BL_NONE);
        GL.film = gl_pipeline(GL.tri_vs, GL.film_fs, VK_FORMAT_R8G8B8A8_UNORM, 1, BL_NONE);
        GL.wipe = gl_pipeline(GL.tri_vs, GL.wipe_fs, VK_FORMAT_R16G16B16A16_SFLOAT, 1, BL_NONE);
        GL.trc = gl_pipeline(GL.tri_vs, GL.trc_fs, VK_FORMAT_R8G8B8A8_UNORM, 1, BL_NONE);
    }
    if (GL.src && GL.proj && GL.sim && GL.fade && GL.drop && GL.fin && GL.film && GL.wipe && GL.trc &&
        img_make(&GL.srcm, GL_SRC, GL_SRC, 0, VK_FORMAT_R16G16B16A16_SFLOAT, "the spray's source") &&
        img_make(&GL.projm, GL_PROJ, GL_PROJ, 0, VK_FORMAT_R8G8B8A8_UNORM, "the spray's projection") &&
        img_make(&GL.filmm[0], GL_FILM, GL_FILM, 0, VK_FORMAT_R8G8B8A8_UNORM, "the film and fog") &&
        img_make(&GL.filmm[1], GL_FILM, GL_FILM, 0, VK_FORMAT_R8G8B8A8_UNORM, "the film and fog") &&
        img_make(&GL.wipem, GL_WIPE, GL_WIPE, 0, VK_FORMAT_R16G16B16A16_SFLOAT, "the wipers' buffer") &&
        img_make(&GL.trcm[0], GL_TRACE, GL_TRACE, 1, VK_FORMAT_R8G8B8A8_UNORM, "the wipers' traces") &&
        img_make(&GL.trcm[1], GL_TRACE, GL_TRACE, 1, VK_FORMAT_R8G8B8A8_UNORM, "the wipers' traces")) {
        int ok = 1;
        for (k = 0; k < 2 && ok; k++)
            for (j = 0; j < 3 && ok; j++) ok = img_make(&GL.p[k][j], GL_PW, GL_PH, 0, VK_FORMAT_R32G32B32A32_SFLOAT, "the drops");
        if (ok) {
            pc_log("rain on the cars: the windscreen's passes made (%d drops' places)", GL_PN);
            GL.cleared = 0;
            return 1;
        }
    }
    GL.failed = 1;
    gpu_free();
    GL.failed = 1;
    pc_log("rain on the cars: the windscreen's passes cannot be made: no water on the glass");
    return 0;
}

/* The parameters' block of a pass: the frame's values and the pictures' words. */
typedef struct GlBlock {
    float v[56][4];
    uint32_t t[4][4];
} GlBlock;

static VkDeviceAddress gp_make(const GfxRainGlass *g, const uint32_t t[16]) {
    VkSpan sp = vk_arena(sizeof(GlBlock), 16);
    GlBlock *b;
    if (!sp.map) return 0;
    b = (GlBlock *)sp.map;
    memset(b, 0, sizeof(*b));
    b->v[0][0] = g->s;
    b->v[0][1] = g->kmean;
    b->v[0][2] = g->dt;
    b->v[0][3] = g->t;
    memcpy(b->v[1], g->steps, sizeof(b->v[1]));
    b->v[2][0] = g->I;
    b->v[2][1] = g->W;
    b->v[2][2] = g->D;
    b->v[2][3] = g->q;
    memcpy(b->v[3], g->lo, sizeof(g->lo));
    b->v[3][3] = (float)g->emit;
    memcpy(b->v[4], g->hi, sizeof(g->hi));
    b->v[4][3] = (float)g->ring;
    b->v[5][0] = g->A;
    b->v[5][1] = g->p_land;
    b->v[5][2] = g->p_speed;
    b->v[5][3] = g->p_fresh;
    b->v[6][0] = g->budget;
    b->v[6][1] = g->seed;
    memcpy(b->v[7], g->rain, sizeof(b->v[7]));
    memcpy(b->v[8], g->force, sizeof(b->v[8]));
    memcpy(b->v[9], g->air, sizeof(b->v[9]));
    memcpy(b->v[10], g->up, sizeof(b->v[10]));
    memcpy(b->v[11], g->mouth, sizeof(b->v[11]));
    b->v[13][0] = g->open;
    b->v[12][0] = (float)(g->nwipe < 0 ? 0 : g->nwipe > 8 ? 8 : g->nwipe);
    b->v[12][1] = g->wipe_moving ? 1.0f : 0.0f;
    memcpy(b->v[16], g->wipe, sizeof(g->wipe));
    memcpy(b->v[48], g->wipe_line, sizeof(g->wipe_line));
    memcpy(b->t, t, sizeof(b->t));
    return sp.addr;
}

/* ~Rain Car Drips: the frame slot's list of the drops gone off an open glass: what the slot's last frame wrote taken
   (that frame is done), the counter cleared, its address given to the drops' pass (the block's t[3].zw). */
#define ESC_STRIDE 2304u

/* The lists' buffer: the host's memory (coherent, cached when the device offers it), written by the drops' pass through
   its address. 0 when it cannot be made. */
static int esc_make(void) {
    VkBufferCreateInfo bi;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    VkMemoryAllocateFlagsInfo fi;
    VkBufferDeviceAddressInfo di;
    uint32_t type;
    void *m = 0;
    if (GL.esc_map) return 1;
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = (VkDeviceSize)ESC_STRIDE * VK_FRAMES;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(VC.device, &bi, 0, &GL.esc_buf) != VK_SUCCESS) {
        GL.esc_buf = 0;
        return 0;
    }
    vkGetBufferMemoryRequirements(VC.device, GL.esc_buf, &req);
    type = vk_core_memory_type(req.memoryTypeBits,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0);
    if (type == UINT32_MAX) type = vk_core_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    memset(&fi, 0, sizeof(fi));
    fi.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
    fi.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.pNext = &fi;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (type == UINT32_MAX || vkAllocateMemory(VC.device, &ai, 0, &GL.esc_mem) != VK_SUCCESS) {
        vkDestroyBuffer(VC.device, GL.esc_buf, 0);
        GL.esc_buf = 0;
        GL.esc_mem = 0;
        return 0;
    }
    vkBindBufferMemory(VC.device, GL.esc_buf, GL.esc_mem, 0);
    vk_core_name(VK_OBJECT_TYPE_DEVICE_MEMORY, (uint64_t)(uintptr_t)GL.esc_mem, "the drops gone off an open glass");
    if (vkMapMemory(VC.device, GL.esc_mem, 0, VK_WHOLE_SIZE, 0, &m) != VK_SUCCESS || !m) {
        vkDestroyBuffer(VC.device, GL.esc_buf, 0);
        vkFreeMemory(VC.device, GL.esc_mem, 0);
        GL.esc_buf = 0;
        GL.esc_mem = 0;
        return 0;
    }
    GL.esc_map = m;
    memset(&di, 0, sizeof(di));
    di.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    di.buffer = GL.esc_buf;
    GL.esc_addr = vkGetBufferDeviceAddress(VC.device, &di);
    memset(GL.esc_map, 0, (size_t)ESC_STRIDE * VK_FRAMES);
    memset(GL.esc_used, 0, sizeof(GL.esc_used));
    return GL.esc_addr != 0;
}

static void esc_slot(uint32_t t[16]) {
    int slot = vk_frame_slot(), k;
    uint8_t *b;
    if (slot < 0 || slot >= VK_FRAMES || !esc_make()) return;
    b = GL.esc_map + (size_t)slot * ESC_STRIDE;
    if (GL.esc_used[slot]) {
        uint32_t n;
        memcpy(&n, b, sizeof(n));
        if (n > 64u) n = 64u;
        for (k = 0; k < (int)n && GL.ngot < 64 * VK_FRAMES; k++) {
            memcpy(GL.got + (size_t)GL.ngot * 8, b + 16 + (size_t)k * 32, 32);
            GL.ngot++;
        }
    }
    memset(b, 0, 16);
    GL.esc_used[slot] = 1;
    {
        VkDeviceAddress a = GL.esc_addr + (VkDeviceAddress)slot * ESC_STRIDE;
        t[14] = (uint32_t)(a & 0xFFFFFFFFu);
        t[15] = (uint32_t)(a >> 32);
    }
}

int vk_glass_escaped(float *out, int cap) {
    int n = GL.ngot < cap ? GL.ngot : cap;
    if (n > 0 && out) memcpy(out, GL.got, (size_t)n * 8 * sizeof(float));
    GL.ngot = 0;
    return n > 0 ? n : 0;
}

/* A full pass into dst (n pictures), the block given. */
static void pass_tri(VkCommandBuffer cb, VkPipeline pipe, GlImg **dst, int n, VkDeviceAddress gp, int mips) {
    VkPush pc;
    int k;
    memset(&pc, 0, sizeof(pc));
    pc.mv[0] = 1.0f / (float)dst[0]->w;
    pc.p0 = gp;
    targets_begin(cb, dst, n, 0, pipe, &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    for (k = 0; k < n; k++) target_done(cb, dst[k], mips);
    GL.passes++;
}

int vk_glass_frame(VkCommandBuffer cb, const GfxRainGlass *g, uint32_t words[4]) {
    uint32_t t[16];
    GlImg *d[3];
    VkDeviceAddress gp;
    int side, k, j, nsp;
    float r;
    memset(words, 0, 4 * sizeof(uint32_t));
    if (!g || !g->maps[0]) {
        /* no glass: the big pictures let go of (made again for the next) */
        if (GL.side && VC.device && !cb) {
            vkDeviceWaitIdle(VC.device);
            for (k = 0; k < 2; k++) img_free(&GL.ws[k]);
            img_free(&GL.finm);
            GL.side = 0;
        }
        return 0;
    }
    if (!cb || !vk_live() || !make_all()) return 0;
    r = g->s > 1.0f ? 1.0f / g->s : 1.0f;
    side = 512;
    while (side < GL_WATER && (float)side * 1.41421356f < (float)GL_WATER * r) side <<= 1;
    if (!water_make(side)) return 0;
    if (!GL.cleared || g->reset) {
        img_clear(cb, &GL.srcm);
        img_clear(cb, &GL.projm);
        for (k = 0; k < 2; k++) {
            for (j = 0; j < 3; j++) img_clear(cb, &GL.p[k][j]);
            img_clear(cb, &GL.ws[k]);
            img_clear(cb, &GL.filmm[k]);
        }
        img_clear(cb, &GL.finm);
        img_clear(cb, &GL.wipem);
        img_clear(cb, &GL.trcm[0]);
        img_clear(cb, &GL.trcm[1]);
        GL.cleared = 1;
        GL.src_dirty = 0;
    }
    if (g->dt > 0.0f) {
        memset(t, 0, sizeof(t));
        for (k = 0; k < 5; k++) t[k] = map_word(g->maps[k]);
        /* 1. the spray's source */
        nsp = g->spray && g->nspray > 0 ? (g->nspray < GL_SPRAY_MAX ? g->nspray : GL_SPRAY_MAX) : 0;
        if (nsp > 0 || GL.src_dirty) {
            VkPush pc;
            VkSpan sp = nsp > 0 ? vk_arena((VkDeviceSize)nsp * 32, 16) : (VkSpan){0};
            if (nsp > 0 && !sp.map) nsp = 0;
            if (nsp > 0) memcpy(sp.map, g->spray, (size_t)nsp * 32);
            memset(&pc, 0, sizeof(pc));
            pc.p0 = gp_make(g, t);
            pc.p1 = nsp > 0 ? sp.addr : 0;
            d[0] = &GL.srcm;
            targets_begin(cb, d, 1, 1, GL.src, &pc);
            if (nsp > 0) vkCmdDraw(cb, 6, (uint32_t)nsp, 0, 0);
            vkCmdEndRendering(cb);
            target_done(cb, &GL.srcm, 0);
            GL.passes++;
            GL.src_dirty = nsp > 0;
        }
        /* 2. its projection into the atlas */
        t[11] = word_of(&GL.srcm, 0);
        gp = gp_make(g, t);
        d[0] = &GL.projm;
        pass_tri(cb, GL.proj, d, 1, gp, 0);
        /* W, T. the wipers' buffer and their traces */
        if (g->nwipe > 0) {
            gp = gp_make(g, t);
            d[0] = &GL.wipem;
            pass_tri(cb, GL.wipe, d, 1, gp, 0);
            t[12] = word_of(&GL.wipem, 0);
            t[13] = word_of(&GL.trcm[GL.tc], 0);
            t[5] = word_of(&GL.ws[GL.wc], 2);
            t[7] = word_of(&GL.filmm[GL.fc], 0);
            gp = gp_make(g, t);
            d[0] = &GL.trcm[GL.tc ^ 1];
            pass_tri(cb, GL.trc, d, 1, gp, 1);
            GL.tc ^= 1;
            GL.trc_clear = 1;
        } else if (GL.trc_clear) {
            img_clear(cb, &GL.trcm[0]);
            img_clear(cb, &GL.trcm[1]);
            GL.trc_clear = 0;
        }
        /* 3. the drops (an open glass's gone into the frame slot's list: the slot's last ones read first); the traces
           just made (their time since a blade passed: the arc behind it) */
        if (g->open_cockpit && VC.frag_atomics) esc_slot(t);
        t[13] = g->nwipe > 0 ? word_of(&GL.trcm[GL.tc], 0) : 0;
        t[5] = word_of(&GL.ws[GL.wc], 2);
        t[6] = word_of(&GL.projm, 0);
        t[7] = word_of(&GL.filmm[GL.fc], 0);
        for (j = 0; j < 3; j++) t[8 + j] = word_of(&GL.p[GL.pc][j], 0);
        gp = gp_make(g, t);
        for (j = 0; j < 3; j++) d[j] = &GL.p[GL.pc ^ 1][j];
        pass_tri(cb, GL.sim, d, 3, gp, 0);
        GL.pc ^= 1;
        if (t[14] || t[15]) {
            /* the list's writes seen by the processor once the frame is done */
            VkMemoryBarrier2 mb;
            VkDependencyInfo di;
            memset(&mb, 0, sizeof(mb));
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
            mb.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
            mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            mb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
            mb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
            memset(&di, 0, sizeof(di));
            di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            di.memoryBarrierCount = 1;
            di.pMemoryBarriers = &mb;
            vkCmdPipelineBarrier2(cb, &di);
            t[14] = t[15] = 0;
        }
        /* 4. the water: faded, then the drops drawn into it, its levels */
        t[5] = word_of(&GL.ws[GL.wc], 0);
        gp = gp_make(g, t);
        d[0] = &GL.ws[GL.wc ^ 1];
        pass_tri(cb, GL.fade, d, 1, gp, 0);
        GL.wc ^= 1;
        {
            VkPush pc;
            for (j = 0; j < 3; j++) t[8 + j] = word_of(&GL.p[GL.pc][j], 0);
            memset(&pc, 0, sizeof(pc));
            pc.p0 = gp_make(g, t);
            d[0] = &GL.ws[GL.wc];
            targets_begin(cb, d, 1, 0, GL.drop, &pc);
            vkCmdDraw(cb, 6, GL_PN, 0, 0);
            vkCmdEndRendering(cb);
            target_done(cb, &GL.ws[GL.wc], 1);
            GL.passes++;
        }
        /* 5. the final map */
        t[5] = word_of(&GL.ws[GL.wc], 2);
        gp = gp_make(g, t);
        d[0] = &GL.finm;
        pass_tri(cb, GL.fin, d, 1, gp, 1);
        /* 6. the film and the fog */
        t[6] = word_of(&GL.projm, 0);
        t[7] = word_of(&GL.filmm[GL.fc], 0);
        gp = gp_make(g, t);
        d[0] = &GL.filmm[GL.fc ^ 1];
        pass_tri(cb, GL.film, d, 1, gp, 0);
        GL.fc ^= 1;
    }
    words[0] = word_of(&GL.finm, 2);
    words[1] = word_of(&GL.filmm[GL.fc], 0);
    words[2] = g->nwipe > 0 ? word_of(&GL.trcm[GL.tc], 2) : 0;
    words[3] = map_word(g->maps[2]);
    return words[0] != 0;
}

unsigned vk_glass_passes(void) {
    return GL.passes;
}

void vk_glass_drop(void) {
    gpu_free();
    GL.failed = 0;
}

void vk_glass_shutdown(void) {
    gpu_free();
}
