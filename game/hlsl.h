/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"
#include "gfx.h"

/* A ShaderName block of a GFX file (spec_shaders 1.5): what the drawing needs of its first pass. */
typedef struct ShDef {
    char name[48];
    char down[48];          /* ShaderDowngrade */
    int level;              /* ShaderLevel 0..2, -1 without */
    int core;               /* from coreshaders.mas: drawn by the port's own programs */
    int passes;
    char vs_entry[64], vs_file[64];
    char ps_entry[64], ps_file[64];
    int vs_hlsl, ps_hlsl;   /* Language=HLSL */
    int vs_asm, ps_asm;     /* Language=Asm (asm.c turns it into HLSL) */
    char *vs_defs, *ps_defs; /* Define=(NAME, value) as #define lines, as many as the block gives ("" none) */
    /* The pixel shader's stages (StageState=(n, type, op) of the pass drawn, spec_shaders 1.5): their types (1 diffuse,
       2 specular, 3 opacity, 4 reflection, 5 bump, 9 specular power, 10 sphere, 11 cube, 14 normalizer, 15 math) and
       operations (1 replace, 2 add, 3 modulate, 4 shader, 5 lerp, 6 diffuse, 7 blend, 9 multiply-add, 11 lerp by the
       vertex alpha), in stage order; sampler sN reads stage N of the material's level (spec_shaders_restes 3, point 4). */
    int8_t stype[8], sop[8];
    int nst;
    /* SamplerState=(n, U, V, W) of the pixel shader of the pass drawn: the addressing of sampler n (gfx.h GFX_ADDR_SET
       with GFX_ADDR_WRAP, CLAMP or MIRROR per axis), copied by the game into the stage n of the material's level
       (sub_5F97C0, sub_607DA0, applied by sub_602C40); 0 without the line. */
    uint8_t saddr[8];
    int vs_omni;            /* the vertex shader's constants have OmniLight: the engine writes the omni registers */
} ShDef;

/* shaders.c */
const ShDef *shader_def(const char *name);
/* The first block the game creates (in the order it reads the GFX files) whose vertex (pixel: 1) entry is `entry`: the
   one whose file and defines make that shader for every block that names it; 0 none. */
const ShDef *shader_entry_owner(const char *entry, int pixel);
int shaders_read_file(const char *name, uint8_t **out, size_t *size);
void shaders_log(const char *text);

struct RMat;
struct RFrame;

/*
 * A mod's DX9 shader (HLSL 2.0 .VSH / .PSH named by its GFX block; the user's choice for shaders the core MAS does not
 * define), read like the game reads it and analysed here, in common code; each backend translates it into its own
 * language (the Vita: CG for the console's compiler, gfx_vitagl_prog.c; the PC: GLSL). The analysis:
 *  - the conditionals (#if, #ifdef...) resolved with the GFX's Define=(NAME, value) lines, so that the text read
 *    further is the one the game compiles;
 *  - the constants the game fills by register: "type name : register(cN)" globals of each stage and the samplers
 *    "sampler2D s : register(sN)" (stage N of the material's level on unit N); what the game puts in each register:
 *    spec_shaders 13.2 (hlsl_modelview, hlsl_material);
 *  - the integer and boolean registers (register(iN), register(bN)) made constants of the value the game gives them
 *    in a scene without omni lights: i0 = (0, 0, 1, 0);
 *  - the vertex entry's inputs and their semantic, bound to the port's arrays (POSITION, NORMAL, COLOR0, TEXCOORD0-3,
 *    TANGENT, BINORMAL);
 *  - what Direct3D 9 does after the pixel shader, which no machine of the port has as a fixed stage, written as an
 *    entry of the same language around the mod's (the backends compile that entry, vs_entry / ps_entry): the alpha
 *    test of a material with a chroma stage (">=" its reference), then the fixed fog (the FOG factor the vertex shader
 *    writes, clamped: colour = f x colour + (1 - f) x fog colour, spec_shaders 13.4). The port's two registers are
 *    past the 32 a ps_2_0 shader can name: HLSL_PS_FOG (the fog's colour, .a 1 when the view's fog is on) and
 *    HLSL_PS_TEST (the alpha reference, 0 without a test);
 *  - with the port's choice PORT_MOD_DEPTH_VERTEX (a machine whose pixel programs cannot write a depth): a depth the
 *    pixel shader only passes on from a value its vertex shader computed (the mod's light flares) is given to the
 *    vertices instead, by an entry around the vertex shader's; `depth` says what became of a DEPTH output.
 * A shader written in assembler, or one the backend refuses, gives no program and the material downgrades like the
 * game.
 */
#define HL_CONSTS 48
#define HLSL_PS_FOG 32
#define HLSL_PS_TEST 33
/* The vertex shader's i0 (the omni loop's count) as a float register of the port's, past the 256 of vs_2_0. */
#define HLSL_VS_I0 400

typedef struct HlslConst {
    char name[48];
    int reg;      /* register number */
    int regs;     /* registers it spans (float4x4: 4) */
    int pixel;    /* 1 in the pixel shader */
    int sampler;  /* sN */
    int comps;    /* components declared (16 for a matrix) */
} HlslConst;

typedef struct HlslShader {
    const ShDef *def;
    char *vs, *ps;           /* the texts to compile, 0-terminated: conditionals resolved, the port's entries added */
    size_t vs_size, ps_size;
    char vs_entry[64], ps_entry[64]; /* the entries to compile: the GFX's, or the port's around them */
    char vs_inner[64], ps_inner[64]; /* the mod's own entry when the port's is around it, "" otherwise */
    HlslConst c[HL_CONSTS];
    int count;
    int attr_index[16];      /* the port's array (0 position .. 8 binormal; -1 none) of each vertex input */
    char attr_name[16][48];
    int attrs;
    int fog;                 /* the fixed fog is applied by ps_entry (the vertex shader writes FOG) */
    int depth;               /* the pixel shader's DEPTH output: 0 none, 1 written by the pixel shader, 2 given to the
                                vertices by vs_entry (the backend drops the pixel's) */
} HlslShader;

/* The shader of a GFX block, read and analysed; 0 when its files are missing (logged) or it is not HLSL. */
HlslShader *hlsl_read(const ShDef *def);
/* Why the last hlsl_read gave 0 (port tool, test word "matsurvey"): HLSL_WHY_FILES its .VSH or .PSH not found,
   HLSL_WHY_ASM its assembler not translated, HLSL_WHY_NONE neither HLSL nor assembler; 0 after a shader read. */
enum { HLSL_WHY_FILES = 1, HLSL_WHY_ASM = 2, HLSL_WHY_NONE = 3 };
int hlsl_read_why(void);
void hlsl_free(HlslShader *s);

/* Parsers the analysis and the backends share. A global "[const] type name[ [n] ] : register(xN);" line: 1 when the
   line is one (static and struct lines are not). */
typedef struct HlslGlobal {
    char type[48], name[48];
    int count, reg;
    char kind; /* 'c' or 's' */
} HlslGlobal;
int hlsl_global(const char *line, HlslGlobal *g);
/* Each input of the entry `entry` in `text` that carries a semantic: fn(ctx, name, semantic, colon, end), where
   [colon, end) is its ": SEMANTIC" text (the caller may blank it). */
void hlsl_inputs(char *text, const char *entry, void (*fn)(void *ctx, const char *name, const char *sem, char *colon, char *end), void *ctx);
/* 1 when c may be part of an identifier. */
int hlsl_ident_char(char c);

/* The constants of the game's registers for a draw (spec 1.5): matrices, eye, fog, material lighting. */
/* fog_on: the view's fog applies to this material (the sky's too, spec_ciel 2.4); ref: the alpha reference of its test, 0 none. */
void hlsl_material(GfxProg *p, const struct RMat *r, const struct RFrame *f, int bright, int fog_on, float ref);
void hlsl_modelview(GfxProg *p, const float mv[16], const struct RFrame *f);
/* The omni registers of a draw (spec_eclairage 3): scene_omni 1 while the scene has an omni light on, list the object's
   (0: none). */
struct OmniList;
void hlsl_omni(GfxProg *p, const ShDef *def, int scene_omni, const struct OmniList *list);
