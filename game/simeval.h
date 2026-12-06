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

