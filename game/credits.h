/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "menu.h"

/* EXIT GAME's credits (APP_ANIMATION_CREDITS, spec_menus_avant_piste 2.2; sub_4E2830, sub_4E2320 as landmarks): the
   lines of OptionsDir\credits.txt scroll up the gizmo's box; "More Credits" (Toggle Credits) shows the mod's,
   OptionsDir\<rFm file name without extension>CREDITS.txt. <GRAPHIK> takes the next line as a picture of the menu's MAS
   files (uilogo.mas), <TITEL> and <UNTERTITEL> the next line as a title and a subtitle (the attribute's second and
   third fonts, M), any other line is text (first font); a line "<your name here>" becomes the name of a profile drawn
   at random. */
void credits_draw(const Gizmo *g, const Attribute *a, int w, int h);
/* The page was opened: the credits start again from the bottom of the box. */
void credits_reset(void);
/* The menu themes (the credits widget's lines): the list the page shows, loaded as credits_draw loads it (the game's,
   or the mod's after Toggle Credits: *mod 1), and its lines: kind 0 text, 1 title, 2 subtitle, 3 a picture of the
   menu's files (its name; w, h its size, 0 when the files do not have it). */
int credits_lines(int *mod);
const char *credits_line(int i, int *kind, int *w, int *h);
