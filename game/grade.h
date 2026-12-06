/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RFV_GRADE_H
#define RFV_GRADE_H

/* The colour grading's laws (the PC's ~Grade Curve, ~Grade Saturation, ~Grade Sun, ~Grade Light Colour, ~Bloom,
   ~Glare; docs/PORTING.md "The colour grading, bloom and glare"): the behaviour of an Assetto Corsa weather mod's
   picture chain (Pure LCS) as the project's clean-room specification describes it in words, grafted after the port's
   own tone curve (GT7) as the variation of that chain with the scene, never its absolute look. Not the game's: the game
   draws its picture without any of it. Common code, on the processor (sky.c sky_post_frame), once a frame; the
   backend's pass of the world (gfx.h GfxPost) draws what it gives. The Vita has none (no picture of floating point). */

#include "gfx.h"

/* The seven weights of the scene's light index (GfxGradeIn.w), each a ramp of it */
enum { GRADE_A, GRADE_N, GRADE_J, GRADE_V, GRADE_S, GRADE_L, GRADE_T, GRADE_WEIGHTS };

/* The frame's inputs (GfxGradeIn): the sun's height (sine), the natural light the scene is lit by (lux: lights.c
   lights_scene_lux), the clouds' cover (0..1), the rain (0..1), the sun's share through the clouds at the camera, the
   camera inside the car (1) or not. */
void grade_inputs(GfxGradeIn *g, float sun_sine, float lux, float cover, float rain, float sun_share, int inside);
/* The exponent q of the scene's light index X = 0.03 (L_day / L_A)^q (fixed once from the light law of lights.c). */
float grade_index_power(void);
/* What the backend draws of it this frame (GfxGrade) from the inputs: curve the value of ~Grade Curve (0 none, 1 the
   shape, 2 the whole), sat ~Grade Saturation's, sun ~Grade Sun's, bloom ~Bloom's, glare ~Glare's, hunt ~Sky Grading's
   colourfulness (1 without it), dt the frame's time (s): R and the facing of the sun's terms are made again when their
   inputs moved, at most every 0.25 s (the table that holds R is baked no more often: vk_tone.c). */
void grade_frame(GfxGrade *out, const GfxGradeIn *g, int curve, int sat, int sun, int bloom, int glare, float hunt, float dt);
/* ~Grade Light Colour: ~Sky Grading's degree of adaptation by the mod's law (at most about 0.12), with the share of the
   sun's colour (0..1, around its luminance) in the scene's white and the warm shift of the white aimed at (red times
   1 + warm, blue times 1 - warm). */
float grade_light(const GfxGradeIn *g, float *sun_colour, float *warm);

#endif
