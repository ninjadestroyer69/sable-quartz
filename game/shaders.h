/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"
#include "gfx.h"
#include "gmt.h"

/*
 * The game's materials as drawn (spec_shaders.md). A GMT material carries three shaders, one per level (DX7, DX8,
 * DX9), each with its own stages; the level kept follows Config.ini's ShaderLevel and the rule of spec 1.3. That level
 * gives the render states (6.1: double-sided 0x800, blending 0x20 / 0x40000, alpha test from a chroma stage with the
 * stage 0 reference and ">=", draw bucket from flags & 0x50120) and the program that draws it.
 *
 * Programs are ours, written from the behaviour the spec describes for each family of the game's shaders (4.2, 4.3),
 * compiled once when a track or car is loaded. A shader the core MAS does not define (a mod's GFX in ShadersDir) is
 * read like the game reads it and its HLSL 2.0 is compiled on the console; when that fails the game's own downgrade
 * applies (ShaderDowngrade, then the material's lower levels, then L0BumpT0 / L0DiffuseT0).
 */

/* Samplers of a material (RS_T0..RS_CUBE, gfx.h): up to four diffuse maps, the specular map, the bump map, the cube
   map. */

typedef struct RMat {
    int level;           /* shader level kept, 0..2 */
    int prog;            /* program, -1: the fixed pipeline draws the base stage */
    uint8_t bucket;      /* draw order 0..7 (spec 6.4) */
    uint8_t cull;        /* back faces removed: no 0x800 */
    uint8_t blend;       /* 0x20 or 0x40000: blending with src / dst */
    uint8_t test;        /* a chroma stage in the level: alpha test >= ref */
    uint8_t sky;         /* 0x100: sky buckets */
    uint8_t uv_sets;     /* uv pairs each vertex carries (1..4) */
    uint8_t tangents;    /* tangent and binormal carried */
    uint8_t base_uv;     /* uv pair of the base map (the fixed pipeline reads it) */
    int src, dst;        /* D3DBLEND */
    float ref;           /* alpha reference, 0..1 */
    float k;             /* blend percentage of the lerp or cube stage (c4.w) */
    float kz;            /* the bump stage's own float (c4.z: the mix of a block's two sets), 1 when its file has 0 */
    int stage[RS_COUNT]; /* GMT stage feeding each sampler, -1 */
    int8_t suv[RS_COUNT]; /* the uv pair each sampler reads: the stage's rank in the level (spec_shaders_restes 3, point 4) */
    int8_t stype[8];     /* the drawn level's stage types by rank (a mod's sampler sN of a SpecularPowerMap or Normalizer
                            stage reads the engine's generated map) */
    int first;           /* first stage of the level (a mod shader reads stage N on sampler sN) */
    float amb[4], dif[4], spc[4], emi[4];
    float power;
    /* The level bias of the level's stages by rank (stage first + k, 8 at most): the sampler that reads a stage takes
       its bias (D3DSAMP_MIPMAPLODBIAS = the engine's global bias, always 0, + the stage's; spec_materiaux_textures 5). */
    float bias[8];
    /* The addressing of the drawn level's stages by rank (gfx.h GFX_ADDR_SET ...; 0 the texture's own): the block's
       SamplerState of that sampler when it says Clamp or Mirror on an axis (spec_shaders 1.3, point 5); a Wrap-only
       line, or none, leaves the texture's own, as before. */
    uint8_t addr[8];
    /* The scene's lights (spec_eclairage.md): the material's flags (the bits that take the light's intensity once more,
       spec 7), its name has NIGHT_ (emissive white at night, spec 6), the program with omni lights (-1 none: made while
       a scene with omni lights loads, shaders_omni) and whether it replaces the program whenever the scene has a light
       on (the DX7 / DX8 second pass, spec 4.4) or only for an object with lights (DX9). */
    uint32_t mflags;
    uint8_t night;
    uint8_t omni_always;
    int prog_omni;
    /* The same program with skin (gfx.h GfxProgDesc.skin: the port's animated pit crew, crew.h), made by
       shader_skin_ready; -1 none. */
    int prog_skin;
} RMat;

/* The level bias of the map a material's sampler t (RS_T0..RS_CUBE) reads: its stage's, 0 without one. */
float shader_map_bias(const RMat *r, int t);

/* Once at start: Config.ini ShaderLevel, the shaders the GFX files of ShadersDir define (core MAS, then each *.GFX). */
void shaders_init(const char *root);
/* Port choice ~Series Refresh (apps.c series_refresh; PORTING "Change of series (port choice)"): every block, mod
   shader and program let go of (the programs given back to the backend, gfx_prog_free), so that the next load reads
   the new series' ShadersDir as a start on it would. Only while nothing drawn holds a program (no model, no track).
   out gets a line for the log. */
void shaders_series_reset(char *out, size_t cap);
/* Test word "coreasmod" (autotest.txt, before shaders_init): the core blocks drawn by the game's own shader files through
   the mods' path, to compare with the port's families (0 off; word: only the names that have it, "" all). */
void shaders_test_core_as_mod(const char *word);
int shaders_level(void);
/* Level (0..2) a material is drawn with (spec 1.3), for gmt.c's summary of the base stage. */
int shader_level_pick(const GmtMaterial *m);
/* Render states and program of a material at its level. Compiles the program the first time (load time). */
void shader_resolve(const GmtMaterial *m, RMat *out);
/* Port tool (test word "matsurvey", apps_material_survey): how a material came to the program it is drawn with, its
   levels from the highest the ShaderLevel allows down to the one drawn, why each one above was passed over, then the
   drawn shader and its program. out gets the text; the result is the mask of the reasons met (SV_*). */
enum {
    SV_UNKNOWN = 1,       /* a name with no GFX block (and not one of the engine's own) */
    SV_NOT_CREATED = 2,   /* a block the game does not create: no ShaderLevel, or one above Config.ini's ShaderLevel */
    SV_MOD_FILES = 4,     /* a mod block whose .VSH or .PSH is not found */
    SV_MOD_ASM = 8,       /* a mod block in assembler the port does not translate */
    SV_MOD_REFUSED = 16,  /* a mod block the machine's compiler refuses */
    SV_PROG_FAILED = 32,  /* a port family's program that could not be made */
    SV_BASIC = 64,        /* drawn without a program (the base map alone) */
    SV_INLINE = 128       /* File=asm / File=hlsl: the block has no text, Direct3D's fixed pipeline draws */
};
int shader_survey(const GmtMaterial *m, const RMat *r, char *out, size_t cap);
/* The same tool: 1 when the material's program is a mod's (its sampler sN reads stage N of the level). */
int shader_survey_mod(const RMat *r);
/* The wet look's lines (race.c "wet:", track.c track_wet_survey): what draws the material for the wet look (~Wet Track
   Look): 0 no program (the fixed pipeline, the base map alone), 1 the port's program that reads it, 2 the port's
   program that does not (unlit, DX7 without direction, or the machine has no wet look), 3 a mod's own shader (none). */
int shader_wet_kind(const RMat *r);
/* The rain on the cars' survey (matsurvey with matrace, spin.c rain_survey_part): how the material's draws take the rain
   on the cars (~Rain Car Wetness, gfx.h gfx_prog_reads_rain): -1 no program (the fixed pipeline, the base map alone:
   none), 0 none, 1 its own program, 2 drawn over by the backend; and the name of the level's shader drawn. */
int shader_rain_kind(const RMat *r);
const char *shader_drawn_name(const GmtMaterial *m, const RMat *r);
/* Vertex layout: position, normal, colour (the GMT's ARGB word), uv_sets pairs, then tangent and binormal. */
int rvert_stride(const RMat *r);
/* Interleaved vertices of a primitive for that layout; off (or 0) is subtracted from the positions. */
void rvert_write(const GmtPrim *p, const RMat *r, const float *off, uint8_t *dst);
/* Byte offset of the base stage's uv pair in the layout (the fixed pipeline's texture coordinates). */
int rvert_base_uv(const RMat *r);
/* Byte offsets in the layout of the colour (4 bytes: b g r a, the GMT's ARGB word) and of uv pair 0 (the sky's
   vertices written again, spec_ciel 3.1, 4.3, 4.4). */
int rvert_color_at(const RMat *r);
int rvert_uv0_at(const RMat *r);

/* One scene's camera and lighting, before its draws. view and proj are GL column-major; sun points to the sun in
   world space; colours 0..1; fog mode 0 none, 1 linear, 2 exp, 3 exp2. */
typedef struct RFrame {
    float view[16];
    float proj[16];
    float sun_dir[3];
    float ambient[3];
    float sun_color[3];
    float fog[4];        /* in, out, density, mode */
    float fog_color[3];
} RFrame;
void shader_frame(const RFrame *f);
/* Fog off or back on for the next materials (the game's scene keeps it on, the sky's buckets too: spec_ciel 2.4). */
void shader_fog(int on);
/* Another projection for the next materials of this frame (the sky's: near 1 m, far 10 000 m, spec_ciel 2.3). */
void shader_projection(const float proj[16]);

/* How a material is lit (the bright of shader_bind): by the scene, as the game; unlit (a lit lamp, the mirror: the
   port's); lit by the scene with the instruments' backlight as the least of its own light (port choice ~Lit
   Instruments: an instrument's face or a display; a switch, softer). */
enum { SHADE_SCENE = 0, SHADE_UNLIT = 1, SHADE_BACKLIT = 2, SHADE_BACKLIT_SOFT = 3 };
/* ~Lit Instruments: the instruments' backlight of the view (shader_frame): the choice's value at night times how dark
   the view's light is by the game's own measure; 0 none (the choice off, or daylight). */
float shader_backlight(void);
/* The material's block of light for a frame, as the game computes it for its shaders (spec_shaders 13.3): what the
   port's programs take as Camb, Cdir, Cspec and what a mod's shader reads in c12, c13, c15 (pixel c0, c1, c3). */
void shader_light_block(const RMat *r, const RFrame *f, int bright, float amb[4], float dif[4], float spc[4]);
/* The scene's ambient's part of the block's ambient amb (shader_light_block's; GfxMatParams.la, ~Directional Light):
   the material's ambient x the scene's x the intensity, held to amb (whose rest is the material's glow); 0 unlit. */
void shader_light_scene_part(const RMat *r, const RFrame *f, int bright, const float amb[4], float la[4]);
/* Material binding: program, uniforms, textures (tex[RS_*], 0 for none). tint multiplies the result (rgba); bright
   (SHADE_*) draws it unlit (a lit lamp) or backlit. Returns 0 when the material has no program: the caller draws it with
   the fixed pipeline. */
int shader_bind(const RMat *r, const unsigned tex[RS_COUNT], const float tint[4], int bright);
/* The same for an object lit by the scene's omni lights (spec_eclairage 3, 4): `omni` 1 when the scene has a light on,
   `list` its object's lights (0 or none: none). The program with omni lights is taken when the material has one and
   either the list has a light or the material's family always takes it then (DX7 / DX8). */
struct OmniList;
int shader_bind_lit(const RMat *r, const unsigned tex[RS_COUNT], const float tint[4], int bright, int omni, const struct OmniList *list);
/* A material's program with omni lights would be taken now (shader_bind_lit's rule): the caller keeps its list. */
int shader_omni_used(const RMat *r, int omni, int lights);
/* While a scene with omni lights loads (track.c, before its materials): the materials resolved take a program with
   omni lights too. */
void shaders_omni(int on);
/* The model-view of the next draws (GL column-major). */
void shader_modelview(const float mv[16]);
/* Vertex arrays of the bound buffer for the bound material, base = byte offset of the first vertex. */
void shader_arrays(const RMat *r, size_t base);
/* The port's animated pit crew (crew.h): the material's program with skin (gfx.h GfxProgDesc.skin), made at load into
   r->prog_skin, 0 when it cannot be made (the crew then turns its vertices on the processor). shader_bind_skin binds it
   as shader_bind does (no omni lights); its vertex is the material's layout followed by the joints and their weights,
   4 bytes each (rvert_stride + 8 bytes), shader_arrays_skin points those arrays; shader_bones gives the palette of the
   next draws (gfx_prog_bones). */
int shader_skin_ready(RMat *r);
int shader_bind_skin(const RMat *r, const unsigned tex[RS_COUNT], const float tint[4]);
void shader_arrays_skin(const RMat *r, size_t base);
void shader_bones(const float *rows, int n);
/* Back to the fixed pipeline (2D, the fixed fallback). */
void shader_unbind(void);

/* The effects' program (particles.c, spec_effets 2.3): textured quads in world space, vertex colour, the frame's camera
   and fog, a factor tint (rgba). shader_effect_ready makes it (load time); bind returns 0 when it cannot be made;
   arrays: the vertices of the bound buffer from byte base, 28 bytes each (position 3 floats, normal 4 bytes, colour
   b g r a bytes, uv 2 floats): the materials' layout with one uv pair. */
int shader_effect_ready(void);
/* noshade: the system's Shader has NoShade (the engine's L0NOLIGHTING: Direct3D's fixed fog on the eye depth with the
   scene's mode); else L0NONDIRECTIONALT0 (the vertex shader's linear fog on the radial distance). */
int shader_effect_bind(unsigned tex, const float tint[4], int noshade);
void shader_effect_arrays(size_t base);

/* The headlights' projection (spec_phares 6.5, lights.c): the program of a receiver's layout (made by shader_resolve,
   shader_proj_ready), the projection of the projectors' pass (the view's with their depth planes) and, per receiving
   material, its binding: base its base map (white when 0), spec its specular map (the material's specular stage's
   texture, 0 none: the beam as a light's gloss reads it where the material's own program does), gloss 0 for a receiver
   that takes no gloss from the lamps (a car's inside, which its body hides from them), ptex the projected map. The arrays are then shader_arrays(r, base) and the model-view shader_modelview, as for the material's own
   program. 0 when no program. */
void shader_proj_ready(const RMat *r);
void shader_proj_frame(const float proj[16]);
int shader_proj_bind(const RMat *r, unsigned base, unsigned spec, int gloss, unsigned ptex, const GfxProjParams *pp);

/* The shadows' projection (spec_ombres 6.4, 6.5; shadows.c): the program of the family f.shadow (blot: with the fixed
   blot under a car; blur: the 5 readings of Shadow Blur), made by shader_shadow_ready (load time) or at its first use.
   shader_shadow_frame: the projection of the shadows' pass and the scene's fog (in, out, density, mode) and its colour;
   shader_shadow_bind: the program with its block and its maps (map the shadow map, blot_tex the blot). A receiver's
   arrays are then shader_arrays(r, base) of its own material and its model-view shader_modelview. 0 when no program. */
int shader_shadow_ready(int blot, int blur);
void shader_shadow_frame(const float proj[16], const float fog[4], const float fog_color[3]);
int shader_shadow_bind(int blot, int blur, unsigned map, unsigned blot_tex, const GfxShadowParams *sp);

/* The port's dynamic sky (sky.h, gfx.h GfxProgFeat.sky): shader_sky_ready makes its program (load time; 0 when the
   machine makes none: the Vita's backend, a failed program); shader_sky_bind binds it with the frame's block, the sky's
   block and its noise atlas (sky_noise_tex). The dome's arrays are then shader_arrays(r, base) of its own material and
   its model-view shader_modelview. 0 when no program. */
int shader_sky_ready(void);
int shader_sky_bind(const GfxSkyParams *sp, unsigned noise);
/* The same for each kind of the sky's family (gfx.h GfxProgFeat.sky: 1 the dome, 2 the clouds' shadow map, 3 the drops
   on the screen, 4 the rain in the air); tex: the map its T0 reads (the noise atlas, the screen's copy). */
int shader_sky_kind_ready(int kind);
int shader_sky_kind_bind(int kind, const GfxSkyParams *sp, unsigned tex);
/* The vertex layout of the bound sky program's quad (sky.c). */
void shader_sky_arrays(const GfxLayout *l);
/* The sun's cascades being drawn (track.c track_sun_shadows, ~Dynamic Shadows): a mod's program also takes its
   model-view (the backend draws its depth from it). */
void shader_caster_pass(int on);
/* How the port's maps (the sun's cascades, the cars' cover map: gfx.h gfx_sun_cascade_begin, gfx_car_cover_begin) take
   a part of material r through the depth program alone, as the backend draws the depth of its program (spin.c's caster
   pass): -1 r has no program that binds (its part goes through the basic program, as its whole draw falls back to
   it); 0 its program's depth is never cut (a mod's, whose registers the depth does not run, or no uv pair for its base
   map); 1 cut by its base map's alpha (its own program, tested, or blended into the cover map), *uv the byte of that
   uv pair in a vertex of r. */
int shader_caster_cut(const RMat *r, int *uv);
/* 1 while a program is bound (shader_bind and its kin; shader_unbind leaves none). */
int shader_bound(void);
/* The materials bound from now on are a car's (1: spin.c, its parts in the main view and their blended ones) or not (0):
   their surfaces take the rain only where nothing of the cars covers them (~Rain Car Shelter, GfxMatParams.car). */
void shader_car_draw(int on);
/* The track's material bound next is a road of its TDF (1: track.c material_states, a material the TDF's paved blocks
   name; the wet look takes it as asphalt whatever its colour, GfxMatParams.road) or not (0). */
void shader_road_draw(int on);

/* Load-time summary for the logs: programs compiled, failures, compile time, the cache's reads and writes. */
const char *shaders_status(void);
/* Time spent making programs so far (compiles and cache reads), microseconds. */
uint64_t shaders_compile_us(void);

/* The texture unit each sampler of a program takes: its rank among the samplers the program reads (RS_T0..RS_CUBE
   order), -1 for one it does not read. The backends bind the samplers so. */
void shader_prog_units(const GfxProgDesc *k, int unit[RS_COUNT]);
