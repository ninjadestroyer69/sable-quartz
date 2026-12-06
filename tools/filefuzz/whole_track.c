/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The fuzz targets of the scene file (SCN) and of the AI's waypoints (AIW) as the track reads them: track.c itself, built
   into tools/filefuzz with everything it reaches beyond the readers answered by stubs (tools/filefuzz/build.py makes them
   from the headers: nothing drawn, no file found but the input). The readers are the shipped ones, their static
   functions reached by including the file. */
#include "../../game/track.c"

/* A scene file's text as track_load reads it (parse_scn: the instances, the views, the lights, the groups, IncludeFile
   through the stubbed reader). */
int ff_scn(const char *text) {
    int count = 0;
    /* (the requests in track.c's own growing table, as track_load gives it) */
    parse_scn(text, "GameData/Locations/Fuzz", &g_reqs, &count);
    scg_names_free();
    return count >= 0;
}

/* The AIW's waypoints, the grid, the pits and the teleports (parse_aiw), then the line count the AI reads them with. */
int ff_aiw(const char *text) {
    parse_aiw(text);
    return track_line_count() >= 0;
}
