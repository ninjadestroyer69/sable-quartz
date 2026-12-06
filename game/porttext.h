/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The port's own texts in the game's language (port choice ~Translated Port Texts; manual, "The port's texts in the
   game's language"). The lines the port adds to the game's pages (the multiplayer's: the creation page's boxes, the
   list's last line, the download box, the vote page's Request Replay, the port's messages and refusals) are written in
   English in the code; a small dictionary of the port gives each one in the game's eight languages, chosen by the game's
   own dictionary file (its name starts with the language: French, Deutsch, Italian, Spanish, Portuguese-BR, Czech,
   English-UK, English-USA), English when the language is another one or the text is not in it. The texts come in the
   game's code page (850), as its dictionary's do, so the menus' fonts draw their accents and their capitals as the game
   draws its own. The game's texts stay its dictionary's (lang_tr).

   port_tr: a text of the port's (its English as the key); the key itself when the choice is 0, the language has no
   entry, or a translation's printf conversions would differ from the key's (a format is never given other arguments).
   port_ui_tr: any text a page shows: the game's dictionary's when it has it (lang_tr), else the port's (port_tr); a text
   already translated comes back as it is. The themes' drawing calls it for the texts of the pages. */
const char *port_tr(const char *english);
const char *port_ui_tr(const char *text);

/* Test word "porttexts" (main.c, at the menus): each text of the port's dictionary in each of the eight languages,
   measured in the font and the room of the place it is drawn in (its printf conversions given long values), logged; the
   count of the texts that do not fit. log may be 0. */
int port_texts_check(float (*width)(const char *font, const char *text), void (*log)(const char *line));
