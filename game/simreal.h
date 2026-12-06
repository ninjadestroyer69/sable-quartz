/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The real type of what the game keeps in double outside the multibody (spec_multicorps 20): the player's car (its
   tyres, drivetrain, aerodynamics, aids, bent wheels, the driver's head, the efforts it gives the multibody's bodies)
   and the free objects' bodies. A build choice, the port's line PORT_PLAYER_FLOAT (port.h): PHYS_DOUBLE builds it in
   double, as the game (the PC's build: cmake/sources.cmake, RFV_DEFINITIONS_PC); without it, float, the Vita's (the
   lighter: a difference of rounding only). What the game keeps in float (the AI's object and controller, the objects'
   definitions, the track's triangles, the collision object of every vehicle, the commands) stays float on both
   machines; a value of the files the game reads in double is read again in double for the player (physics.c kv_pr).

   preal is that type; PR(x) a constant of it, written as a double literal (PR(0.45)): in float the same value as the
   literal with an f (checked for every constant: tools/simreal_check.py), in double the game's constant. PR_SQRT...
   are the functions of that type: the C library's exact ones (sqrt, fabs, floor) and simmath.h's others.

   The functions are simmath.h's and math.h's: a file of the simulation includes simmath.h (last, as it says) and this
   header. */

#ifdef PHYS_DOUBLE
typedef double preal;
#define PR_FLOAT 0
#define PR(x) ((double)(x))
/* rpm to rad/s as the game's readers convert the player's rpm keys (x pi / 30, in double: spec_freins_moteur 2.1); in
   float the port's division by its float 30 / pi, as before. */
#define PR_RPM_W(x) ((x) * (3.14159265358979323846 / 30.0))
#define PR_SQRT sqrt
#define PR_FABS fabs
#define PR_FLOOR floor
#define PR_CEIL ceil
#define PR_FMOD fmod
#define PR_SIN sim_sin
#define PR_COS sim_cos
#define PR_TAN sim_tan
#define PR_ASIN sim_asin
#define PR_ACOS sim_acos
#define PR_ATAN sim_atan
#define PR_ATAN2 sim_atan2
#define PR_EXP sim_exp
#define PR_EXP2 sim_exp2
#define PR_LOG sim_log
#define PR_POW sim_pow
#define PR_FMIN sim_fmin
#define PR_FMAX sim_fmax
#else
typedef float preal;
#define PR_FLOAT 1
#define PR(x) ((float)(x))
#define PR_RPM_W(x) ((x) / 9.5492966f)
#define PR_SQRT sqrtf
#define PR_FABS fabsf
#define PR_FLOOR floorf
#define PR_CEIL ceilf
#define PR_FMOD fmodf
#define PR_SIN sim_sinf
#define PR_COS sim_cosf
#define PR_TAN sim_tanf
#define PR_ASIN sim_asinf
#define PR_ACOS sim_acosf
#define PR_ATAN sim_atanf
#define PR_ATAN2 sim_atan2f
#define PR_EXP sim_expf
#define PR_EXP2 sim_exp2f
#define PR_LOG sim_logf
#define PR_POW sim_powf
#define PR_FMIN sim_fminf
#define PR_FMAX sim_fmaxf
#endif

/* A float of the game in the player's double code (spec_multicorps 29): a constant the game loads as a float (in double
   its value is the float's: PR_F32(0.95) is 0.949999988079071), or a value it stores in a float and reads again (the
   aids' points); in float the float itself, to the bit (PR_F32(0.95) is PR(0.95); tools/simreal_check.py counts its
   literals with the PR constants). */
#define PR_F32(x) ((preal)(float)(x))

/* A field the player's car keeps in preal and an AI's object in float (spec_multicorps 20): the port's Car holds both
   kinds of vehicle, so such a field is a pair, the float one (f, what the AI computes with and what the rest of the
   game reads) and the player's (p). In float the two names are one field (a union: the Vita pays nothing); in double
   two, the player's step computing with p and giving f its rounding at each step's end (physics.c, pl_publish). */
#if PR_FLOAT
#define PR_PAIR(f, p) union { f; p; }
#else
#define PR_PAIR(f, p) struct { f; p; }
#endif

/* The player's value of a pair set beside its float, where both come from the files (the setup's constants: the game
   reads them with %lf and keeps them in double for the player, spec_multicorps 20): in double p takes v, the game's
   reading; in float nothing, the pair being one field, which the float's assignment wrote. v is not evaluated in
   float: it has no side effect. PR_PL_N copies n of them from an array. */
#if PR_FLOAT
#define PR_PL(p, v) ((void)0)
#define PR_PL_N(p, v, n) ((void)0)
#else
#define PR_PL(p, v) ((void)((p) = (v)))
#define PR_PL_N(p, v, n) do { int pr_j_; for (pr_j_ = 0; pr_j_ < (n); pr_j_++) (p)[pr_j_] = (v)[pr_j_]; } while (0)
#endif

/* The AI's files' evaluation (PORT_AI_FLOAT_EVAL, port.h): AI_EVAL_DOUBLE has physics.c and ai.c evaluate their float
   expressions in double (clang's eval_method(double)), as the game's x87 at 53 bits; 1 here when they are in float. */
#ifdef AI_EVAL_DOUBLE
#define AI_FLOAT_EVAL 0
#else
#define AI_FLOAT_EVAL 1
#endif

/* A double constant of the game in an expression of the AI's (its preparation's 9.81, spec_multicorps 28): with
   AI_EVAL_DOUBLE the double, which the game's x87 at 53 bits takes as it is; in float its float, the literal with an f
   to the bit (tools/simreal_check.py counts them with the PR constants). */
#if AI_FLOAT_EVAL
#define AI_D(x) ((float)(x))
#else
#define AI_D(x) ((double)(x))
#endif
