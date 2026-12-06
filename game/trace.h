/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RFV_TRACE_H
#define RFV_TRACE_H

/* The game's trace files (util.cpp; spec_finitions_pc 2.2). The command line's "trace=N" sets the level and opens
   <LogDir>trace.txt (the folder made if missing; the port's under its own folder, plat_own_root), which starts with
   "\nTRACE LEVEL = N"; a level of 0 or less writes nothing. Each trace is written when its level is at most N, flushed at
   once, on a line of its own that starts with the source file (its last 12 characters' worth, after the last slash) and
   line, "\n%-12.12s%5d: ", then the message; with "+logtime" too the system's seconds before them, "\n%7.1fs: ...". The
   game traces its modules at level 2 ("Entered Game::Enter()" and the like) and its errors at level 1; the port traces
   its own functions at the same levels, with its own files and lines. From level 3, <LogDir>tracedyn.txt gets one
   character for each stage of every frame of the loop, so that its last one says where a frame stopped; the file is
   started again (emptied) each time it reaches 15 000 bytes. */

void trace_init(const char *game_root, const char *command_line);
int trace_level(void);
void trace_at(int level, const char *file, int line, const char *fmt, ...);
/* The start of a frame of the loop (sub_5BD4A0): tracedyn.txt closed under level 3, else opened again (emptied) when it
   has reached 15 000 bytes. */
void trace_frame(void);
/* A stage of the frame into tracedyn.txt, from level 3. */
void trace_stage(char c);

#define TRACE(level, ...)                                                                                                \
    do {                                                                                                                 \
        if (trace_level() >= (level)) trace_at((level), __FILE__, __LINE__, __VA_ARGS__);                               \
    } while (0)

#endif
