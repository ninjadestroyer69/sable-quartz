/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The game's language (spec_langue ; PORTING "Language of the game (the game's rule)"). Every text the game passes
   through its dictionary goes through lang_tr at the same point: the dictionary's text for `key`, else `key` itself (an
   English text kept as it is). The pointer stays valid until the next lang_load. A program without lang.c (the physics
   harness) gets `key`: lang_tr lives in common.c, lang.c only installs the dictionary's lookup. */
const char *lang_tr(const char *key);
void lang_set_lookup(const char *(*lookup)(const char *key));
/* A compound's name as the garage and the pit menu show it: lang_tr, but the game's rain compound ("Wet Compound") by one
   word of the dictionary's language with ~Rain Tyre Name (port.h). lang.c gives the dictionary file's name
   (lang_set_file; "" none: English). Both live in common.c, as lang_tr. */
const char *lang_compound(const char *name);
void lang_set_file(const char *name);
/* The dictionary file's name lang_set_file was given, without its folder ("French.dic"; "" none: English): its
   language (porttext.c, theme.c). */
const char *lang_file(void);

/* Reads the dictionary as the game does at start and at each mod loaded (spec_langue 1.1 to 1.6): LanguagesDir +
   LanguagesFile (the current rFm's ConfigOverrides, else Config.ini; defaults "Support\Languages" without its
   backslash and "GAME.DIC"), else GAME.DIC of that folder, else GAME.DIC of OptionsDir; none of them: an empty table
   (English). Lines, quotes, rejected entries, the C library's sort and the binary search as the game's. root = the game
   folder; log may be 0 (one line: file, entries, bytes, time, mean lookup). */
void lang_load(const char *root, void (*log)(const char *line));
/* One file as the dictionary, nothing else tried (tests). 1 when it opened (else the table is empty). */
int lang_load_file(const char *path);
/* Port's test word of autotest.txt "langdic=<file of the game folder>": that file stands for LanguagesDir +
   LanguagesFile in this load and every later one (an emulator's data without Config.ini); read again now. */
void lang_test_words(const char *autotest_text, const char *root, void (*log)(const char *line));
/* __OSC_LOCALE_STRING (spec_langue 1.7): its text when the dictionary gives a non-empty one, else "". */
const char *lang_locale(void);
/* The game's test of APP_Button_SeasonPreview: the key's text (or the key itself) is "American", case ignored. */
int lang_locale_american(void);
/* The C library's capitals under the dictionary's locale (LC_CTYPE): ASCII always; the bytes 128 to 255 by the code
   page the locale names (1252 or 1250), untouched in the C locale (no locale, or one the port does not know: logged). */
void lang_upper(char *text);
/* Lookups since the last call (the prof line). */
long lang_lookups_take(void);

/* The game's code page (850, spec_langue 3): the byte of a Unicode character, 0 when the page has none; the Unicode
   character of a byte (bytes under 128 are ASCII). latin = a byte of the Windows page 1252 (the PC's keyboard). */
int cp850_from_unicode(unsigned u);
unsigned cp850_to_unicode(unsigned char c);
int cp850_from_cp1252(unsigned char c);
