/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "cartool.h"

/* Car Tool's wipers (port tool; PORTING "The wiper tool (the port's own)", docs/MODDING_WIPERS.md), its first module
   (cartool.h): rfpc +cartool, a car, Wipers; or rfpc +wipertool "<rFm>" "<VEH>" ["<track>"], from the launcher's Tools
   page as before. An editor: the player's car alone in Car Tool's studio, with a toolbar (the tools, the views), the
   wizard and the parts list on the left, the blades and their values on the right, the animation and a help line at
   the bottom. It sets the car's wipers, up to WIPER_BLADES blades: the car's own pieces (an instance of its model, or
   faces detached from one of its meshes), moved and turned if need be, or the port's drawn blades; their pivot, axis,
   angles, speed, delay and wiped surface; each change seen at once (no Apply), Play / Pause, the port's rain on the
   glass (Rain), undo and redo. Save writes the car's wiper file (wiperfile.h, plat_wipers_dir) and, for a car of a mod
   archive, the mod's files changed by it beside the file, which the launcher puts in its own archive of the Mods folder
   (Export). "Try in a race" drives the session of the words with the file being set, the editor again once it is
   left. */
extern const CarToolModule g_wiper_module;
