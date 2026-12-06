/* SPDX-License-Identifier: GPL-3.0-or-later */
/* No include guard: race.c includes it before each group of its functions that the game runs at 53 bits, and
   simeval_end.h after the group.

   The simulation's evaluation (PORT_AI_FLOAT_EVAL, port.h): with AI_EVAL_DOUBLE (the PC's build, RFV_DEFINITIONS_PC)
   every float expression after this point is evaluated in double and rounded to float where it is stored (an
   assignment, a cast, an argument, a return), as the game's x87 at 53 bits of mantissa does in its simulation, which
   stores the AI and the contacts in float (spec_multicorps 19, 20, 23); without it in float (the Vita). Included last,
   after simmath.h and simreal.h, by the files the game runs at 53 bits (physics.c, ai.c, objects.c), and around the
   functions of race.c it runs in its world pass (sub_4625A0's tree); the game runs weather.c's update and the rest of
   race.c from its frame, at Direct3D's 24 bits: they stay in float (PORTING "Multibody in double precision on the PC",
   seventh part). */

#ifdef AI_EVAL_DOUBLE
#pragma clang fp eval_method(double)
/* The exact operations work on the value as evaluated, as the x87's fabs, fsqrt, frndint, fprem and comparisons do on
   its registers: no rounding to float of their argument, their result kept until stored. */
#define fabsf(x) fabs(x)
#define sqrtf(x) sqrt(x)
#define floorf(x) floor(x)
#define ceilf(x) ceil(x)
#define fmodf(x, y) fmod(x, y)
#define rintf(x) rint(x)
#define lrintf(x) lrint(x)
#define sim_fminf(x, y) sim_fmin(x, y)
#define sim_fmaxf(x, y) sim_fmax(x, y)
/* The transcendental functions as the game's simulation computes them (spec_multicorps 23): the x87's own fsin, fcos,
   fptan and fpatan on the value as evaluated, their result to 64 bits whatever the precision control, kept in the
   register; the run-time library's asin, acos and pow in their SSE2 forms, a double result, kept the same way. The
   port's: the double functions of simmath.c (within 1 ulp of double) of the value as evaluated, rounded to float only
   where stored. The game's simulation has no exponential or logarithm of its own (no f2xm1 or fyl2x in its trees): the
   port's ones, and exp2, in double the same way. */
#define sim_sinf(x) sim_sin(x)
#define sim_cosf(x) sim_cos(x)
#define sim_tanf(x) sim_tan(x)
#define sim_asinf(x) sim_asin(x)
#define sim_acosf(x) sim_acos(x)
#define sim_atanf(x) sim_atan(x)
#define sim_atan2f(y, x) sim_atan2(y, x)
#define sim_expf(x) sim_exp(x)
#define sim_exp2f(x) sim_exp2(x)
#define sim_logf(x) sim_log(x)
#define sim_log10f(x) sim_log10(x)
#define sim_powf(x, y) sim_pow(x, y)
#endif
