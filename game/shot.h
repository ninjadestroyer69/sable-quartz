/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The Screenshot command (spec_commandes 12.3; sub_48EFD0, sub_5CD000, sub_604BD0), read at every frame, in the menus
   too: the whole picture of the next swap (the HUD and the menus included) written as GRAB_nnn.<ext> in UserData's
   ScreenShots folder (the port's own copy of UserData), the first free number from 000; the format by the player file's
   Screenshot File Type: 0 (default) and 2 JPG, 1 BMP, 3 PNG, 4 DDS. The sound Ambient\screenshot.wav plays when the
   session's sounds are loaded, else "Screen Saved" is said once the file is written. The encoding and the writing run
   on a thread of their own, the picture going on meanwhile. */
void shot_request(const char *game_root);
/* Once a frame (main thread): a finished screenshot's message and its thread joined. Returns the path written ("" none)
   for the log. */
const char *shot_poll(void);
