/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"

/*
 * A shader written in Direct3D's assembler (spec_shaders_restes 5): the game assembles vs.1.1 and ps.1.1 to ps.1.4 with
 * D3DXAssembleShader, after the GFX's defines and conditionals. The port turns the text (its conditionals already
 * resolved, hlsl.c) into an HLSL text with the same registers, which the mods' path then takes like any HLSL shader
 * (the game's registers, Direct3D's alpha test and fixed fog, the backends' CG and GLSL):
 *  - constants c0... read the game's registers (one array, c[a0.x + n] as an index); a ps.1.x constant is held to
 *    [-1, 1], a def gives its own value;
 *  - pixel: t0...t5 the texture registers (tex samples stage N at TEXCOORDn, texcoord gives the coordinate held to
 *    [0, 1] with alpha 1, the texm3x... and texdp3... forms, texreg2..., texkill), v0 v1 the colours held to [0, 1],
 *    r0...r5 the temporaries, r0 the colour out; ps.1.4's phases, texld and texcrd;
 *  - vertex: v0...v15 the inputs by their dcl (DirectX 8's fixed places without one), r0...r11, a0, oPos, oD0, oD1,
 *    oT0...oT7, oFog, oPts; the m4x4... macros, lit, dst, exp, log, frc, slt, sge, rcp, rsq;
 *  - modifiers: _x2 _x4 _x8 _d2 _d4 _d8 _sat on the result, -, 1-, _bias, _bx2, _x2 on a source, selectors and write
 *    masks, co-issued instructions (+).
 * stage_type[n] is the type of stage n (StageState, ShDef.stype: 11 cube, 4 / 10 a reflection or sphere map) so that a
 * sampler is declared as the stage's texture is. Returns the text (malloc'ed) or 0 with the reason in err (an
 * instruction the port does not translate: the material then takes its lower level, PORT_REFUSED_SHADER_DOWN).
 */
char *asm_to_hlsl(const char *text, const char *entry, const int8_t stage_type[8], char *err, size_t errcap);
