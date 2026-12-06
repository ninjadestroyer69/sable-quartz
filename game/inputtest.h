/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* Port tool (test words of autotest.txt, never on the console; spec_pc_entrees 7.6): the game's input codes and force
   feedback checked in the emulator and on the PC.
   - "padcodes": once, the decoding of the game's pairs on a controller and a keyboard given by the test (a wheel named
     like a G27 in slot 0 with X, Y, RZ and slider 1, a diagonal hat, button 18 down, the key A down, slot 2 empty), every
     answer against the spec; then every frame, each change of a game code of the real devices ("pad: <code> <name> type
     <t> value <v>"; on the Vita the pad as slot 0);
   - "capturetest": once, the wait of the controls page on the game's path with given devices (a pedal at rest at its
     top, a centred wheel axis, a combined axis, Escape, a binding in use overwritten with Enter, a reserved key), each
     binding and Center against the spec; nothing is written, the bindings and Centers are given back;
   - "ffblog" or "ffblog=<controller file>": the spec's worked example (5.5) checked with the file's keys, then every
     frame of a session the force feedback's stages and effects in the log (ffb_test_log; a virtual wheel when no device
     has force feedback);
   - "ffbslider" or "ffbslider=<v>": once, the force feedback strength slider (spec_pc_entrees 18): its range, its value
     read from the profile's controller file, then the bar at -1 to 1 and the left arrow across 0, each time the keys it
     writes (FFB Gain, the signs of input max and pull factor), the value read back from them and the lines of the file
     on the disk, checked against the rule; at the end the keys given back, or the slider left at v. It writes the
     profile's controller file: run it on a copy.
   - "padsim=T:X[:THR[:BRK]],...": while driving, the game's slot 1 (JOY1) is a pad given by the test (named as an XInput
     pad, its axes X Y Z RX RY S0 S1 and its motors X and Y, the platform's devices left aside: with "nopad" nothing real
     is read or moved), its left stick X at X (-1..1) from T seconds of game time after the green (a race's; else the
     first driving frame; before it, everything at rest), its
     triggers on Z as DirectInput combines them (RT the throttle THR towards 0, LT the brake BRK towards 65,535: the
     profile xfg's Accelerate Z-, Brake Z+) and on S1, S0; each item keeps the earlier values it does not give. The pad's
     steering column (padsteer.h) is tried with it, "padlog" its state;
   - "padline[=S[:T]]": the same pad driven round the lap from the green by a simulated driver (the stick from the AI's
     dry line, pure pursuit, T 1 a thumb that pushes it fully over whenever the steering misses; the triggers from the
     game's Brake Help speeds times S, 1 by default; the gears by the revs): a line each lap ("padline: lap N time ...")
     and every half second. */
void inputtest_words(const char *text, void (*log)(const char *line));
/* "padline": the driver's gear change of this frame (+1 up, -1 down, 0 none; main.c gives it to the race's input). */
int inputtest_shift(void);
/* Once a frame in the main loop, after the pad's reading (root: the game's folder). */
void inputtest_frame(const char *root);
