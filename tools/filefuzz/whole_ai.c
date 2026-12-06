/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The fuzz target of the AI's own reading of the AIW (aiw_lines: each waypoint's width and score, the header's keys the
   AI reads itself), ai.c itself built into tools/filefuzz (build.py's stubs answer the rest; the file read is the
   input, filefuzz's read_file), after track.c's reader of the same text (ff_aiw) gave the lines it walks. */
#include "../../game/ai.c"

int ff_aiw_ai(void) {
    str_copy(g_gdb_path, sizeof(g_gdb_path), "GameData/Locations/Fuzz/Fuzz.gdb");
    aiw_lines();
    aiw_free();
    return 1;
}
