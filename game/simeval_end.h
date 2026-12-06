/* SPDX-License-Identifier: GPL-3.0-or-later */
/* No include guard: the end of a group of functions that simeval.h opened (race.c). After it the expressions are
   evaluated in their own types, as the game's x87 at Direct3D's 24 bits outside its world pass (spec_multicorps 19,
   23), and the C library's names and simmath.h's float functions are their own again. */

#ifdef AI_EVAL_DOUBLE
#pragma clang fp eval_method(source)
#undef fabsf
#undef sqrtf
#undef floorf
#undef ceilf
#undef fmodf
#undef rintf
#undef lrintf
#undef sim_fminf
#undef sim_fmaxf
#undef sim_sinf
#undef sim_cosf
#undef sim_tanf
#undef sim_asinf
#undef sim_acosf
#undef sim_atanf
#undef sim_atan2f
#undef sim_expf
#undef sim_exp2f
#undef sim_logf
#undef sim_log10f
#undef sim_powf
#endif
