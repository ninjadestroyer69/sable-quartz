/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The Config.ini rFactor.exe writes when it starts and cannot open one (spec_pc_video 1.9; docs/PORTING_PC.md,
   "Installer and launcher"): a player who never started the game has none, and the game makes it at its first start,
   before it reads it. Written once here for rfpc (plat_pc_fs.c: at its start, in an Open-rFactor copy that has none, as
   the game does), the installation (install.c: the copy of an installation without one gets it at once, an update
   repairs a copy without one) and the launcher (settings.c: its Config.ini settings start from it). Never in the
   player's own installation. Plain C, no other dependency (rfpc and Open-rFactor.exe both compile it). */

#include <stddef.h>

/* The file's bytes as the game writes it: its file layer's header line, then [COMPONENTS] with the game's defaults in
   the order it writes them, [INSTALL], [AUTOLAUNCH] and [VERSION]; lines ended by CR LF (a text file), no line end
   after the last. Returns the length (the text is cut to cap - 1 bytes, with a 0 after it); about 1.4 KB. */
size_t orf_config_default(char *out, size_t cap);
