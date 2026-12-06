/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The game's display mode from Config.ini (option UseConfigVideoMode, off by default; spec_pc_video 2.1, 2.2, 9.13;
 * docs/PORTING_PC.md 7.5). The game keeps no width or height in Config.ini: VideoMode is an index in a list of the
 * adapter's modes it builds with Direct3D 9 at each start, and rF Config.exe wrote the index from the same list. That
 * list is built again the game's way by platforms/pc/shared/orf_vidmode.c (the rule written once, for rfpc and for the
 * Open-rFactor launcher, which writes VideoMode in a copy as rF Config.exe did); here, the game's checks on it:
 *   - the adapter VideoDriver must exist, and its identifier written as the game writes it must be VideoGUID, else the
 *     game would run rF Config.exe and stop;
 *   - VideoMode beyond the list: the game would run rF Config.exe and stop.
 * Nothing of this changes Config.ini.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "display.h"
#include "orf_vidmode.h"
#include "pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int pc_config_video_mode(PcVideoMode *out, char *why, size_t cap) {
    const DisplayKeys *keys = display_keys();
    OrfVideoMode *list = 0;
    OrfAdapter id;
    int count, ok = 0;
    memset(out, 0, sizeof(*out));
    if (why && cap) why[0] = 0;
    count = orf_game_modes(keys->video_driver, keys->min_res[0], keys->min_res[1], keys->max_res[0], &list, &id);
    if (count == -1) {
        snprintf(why, cap, "Direct3D 9 not available");
        return 0;
    }
    if (count == -2) {
        snprintf(why, cap, "no adapter %d (the game: \"No Device\", then rF Config.exe)", keys->video_driver);
        return 0;
    }
    snprintf(out->adapter, sizeof(out->adapter), "%s", id.name);
    snprintf(out->guid, sizeof(out->guid), "%s", id.guid);
    if (strcmp(id.guid, keys->video_guid) != 0) {
        snprintf(why, cap, "adapter %d is %s, VideoGUID %s (the game would run rF Config.exe and stop)", keys->video_driver, id.guid,
                 keys->video_guid[0] ? keys->video_guid : "empty");
        count = 0;
        goto done;
    }
    out->count = count;
    if (count == 0) {
        snprintf(why, cap, "no video modes found for this driver (the game stops)");
        goto done;
    }
    if (keys->video_mode < 0 || keys->video_mode >= count) {
        snprintf(why, cap, "VideoMode %d is not in the game's %d modes (the game would run rF Config.exe and stop)", keys->video_mode, count);
        goto done;
    }
    out->index = keys->video_mode;
    out->w = (int)list[keys->video_mode].w;
    out->h = (int)list[keys->video_mode].h;
    out->refresh = (int)list[keys->video_mode].refresh;
    out->windowed = keys->windowed != 0;
    /* The adapter's screen, for SDL to find among its displays. */
    out->screen_x = id.screen_x;
    out->screen_y = id.screen_y;
    out->screen_known = id.screen_known;
    ok = 1;
done:
    if (pc_setting_int("UseConfigVideoMode", 0) >= 2 || !ok) {
        /* The list itself (tests: UseConfigVideoMode=2 writes it whole to the log). */
        int k;
        char line[160];
        size_t len = 0;
        for (k = 0; k < count; k++) {
            len += (size_t)snprintf(line + len, sizeof(line) - len, "%s%d:%ux%u@%u", len ? " " : "", k, list[k].w, list[k].h, list[k].refresh);
            if (len > 120 || k + 1 == count) {
                pc_log("rfpc: UseConfigVideoMode: the game's modes %s", line);
                len = 0;
            }
        }
    }
    free(list);
    return ok;
}
