/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The simulation's own mathematical functions (simmath.c; PORTING "Mathematical functions of the simulation"). The
   C library's sinf, powf... differ from one machine to the other (newlib on the Vita, the UCRT and compiler-rt on the
   PC) by a bit here and there, and the simulation, chaotic, takes such a bit much further. These are compiled from
   one C source everywhere, so the console and the PC compute the same bits.

   The files of the simulation (physics.c, mbody.c, ai.c, race.c, weather.c, objects.c: everything the steps compute
   and read again) include this header after every other one and call sim_sinf... The C library's names are
   poisoned after it: in those files a call of the system's sinf does not compile. Being other names, these calls are
   never replaced by the compilers' built-in functions either (constant folding with the compiler's own library,
   sinf + cosf turned into sincosf, pow (x, 2) into a product...).

   The functions IEEE 754 defines exactly (sqrtf, fabsf, floorf, ceilf, truncf, roundf, rintf, lrintf, fmodf,
   copysignf and their double versions) give the same bits on every machine: they stay the C library's. fminf and
   fmaxf do not: with two zeros of opposite signs newlib returns the second (x < y ? x : y), the PC's compiler the first.
   They are here, inline, with newlib's rule (the Vita's results unchanged; cheaper than newlib's call, which
   classifies both arguments first).

   The drawing, the sound, the HUD and the replay's interpolation keep the C library's functions: nothing they compute
   goes back into the simulation. */

#include <math.h>

float sim_sinf(float x);
float sim_cosf(float x);
float sim_tanf(float x);
float sim_asinf(float x);
float sim_acosf(float x);
float sim_atanf(float x);
float sim_atan2f(float y, float x);
float sim_expf(float x);
float sim_exp2f(float x);
float sim_logf(float x);
float sim_log10f(float x);
float sim_powf(float x, float y);

double sim_sin(double x);
double sim_cos(double x);
double sim_tan(double x);
double sim_asin(double x);
double sim_acos(double x);
double sim_atan(double x);
double sim_atan2(double y, double x);
double sim_exp(double x);
double sim_exp2(double x);
double sim_log(double x);
double sim_log10(double x);
double sim_pow(double x, double y);

/* newlib's fminf / fmaxf / fmin / fmax: a NaN gives the other argument, then x < y ? x : y (x > y ? x : y). */
static inline float sim_fminf(float x, float y) {
    return isnan(x) ? y : isnan(y) ? x : x < y ? x : y;
}

static inline float sim_fmaxf(float x, float y) {
    return isnan(x) ? y : isnan(y) ? x : x > y ? x : y;
}

static inline double sim_fmin(double x, double y) {
    return isnan(x) ? y : isnan(y) ? x : x < y ? x : y;
}

static inline double sim_fmax(double x, double y) {
    return isnan(x) ? y : isnan(y) ? x : x > y ? x : y;
}

#if defined(__GNUC__)
#pragma GCC poison fminf fmaxf /* fmin and fmax are also names of fields and variables of the simulation */
#pragma GCC poison sinf cosf tanf asinf acosf atanf atan2f expf exp2f logf log10f powf
#pragma GCC poison sin cos tan asin acos atan atan2 exp exp2 log log10 pow
#pragma GCC poison sincosf sinhf coshf tanhf asinhf acoshf atanhf expm1f log1pf hypotf cbrtf
#pragma GCC poison sincos sinh cosh tanh asinh acosh atanh expm1 log1p hypot cbrt
#endif
