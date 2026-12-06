/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* Player profiles (spec_menus_avant_piste 3): a profile is SaveDir\<name>\<name>.PLR (SaveDir = UserData), found by a
   recursive search of *.PLR under SaveDir. These are the copies on the console (ux0:data/rfvita/UserData), never the
   PC's files.

   The current profile's player file is kept in memory as its lines and edited line by line: a key's value is replaced
   inside its quotes, its comment, the other lines, their order and the line ends (CRLF) staying as they were. A key the
   file lacks is added at the end of its section (a section the file lacks is added at its end), or at the end of the
   file when the caller does not know the section. profile_save writes the file only when a line changed, through
   write_file (a .tmp put in place). */

/* ---- the profiles on the card ---- */

/* Every *.PLR under UserData, at any depth, the dedicated servers' own left out (profile_is_server); ordered by name
   without case (the game's finder on NTFS). Returns the count. */
int profile_scan(const char *root);
/* A dedicated server's own profile, which no profile list shows: DedicatedServer\DedicatedServer.plr, the game's
   dedicated program's, and the launcher's other servers' DedicatedServer<N>\DedicatedServer<N>.plr (the file's name
   without its extension the same as its folder's). */
int profile_is_server(const char *stem, const char *folder);
int profile_count(void);
/* The name: the PLR file's name without its extension. */
const char *profile_name(int index);
/* The PLR's full path. */
const char *profile_path(int index);
/* The profile of that name, compared without case; -1. */
int profile_find(const char *name);

/* ---- the current profile ---- */

/* Loads that profile's PLR (the scan's path, else UserData/<name>/<name>.PLR); 0 when it cannot be read (no profile is
   current then). */
int profile_open(const char *root, const char *name);
/* The current profile's name, "" without one. */
const char *profile_current(void);
/* Its player file's path ("" without one): the scan's, or UserData/<name>/<name>.PLR for a profile the lists leave out
   (the dedicated server's DedicatedServer). */
const char *profile_current_path(void);
/* 1 when the PLR has a line for this key (compared without case). */
int profile_has_key(const char *key);
/* The value as written, quotes removed (the comment left out). 0 when the key is missing. */
int profile_get(const char *key, char *out, size_t cap);
/* Text values ("Helmet", "Vehicle File"...): written in quotes. section ("DRIVER", "SCENE", "Graphic Options") places
   a missing key; 0 for "unknown". Returns 1 when the line changed. */
int profile_set_text(const char *section, const char *key, const char *value);
/* Numbers: in the form of the line replaced (as many decimals as it had, an integer for an integer line); a new line
   takes an integer when the value is whole, else 5 decimals (the player file's float form). Returns 1 when the line
   changed (the same text written again changes nothing). */
int profile_set_number(const char *section, const char *key, float value);
/* The number as profile_set_number would write it for this key (to compare with the file before writing). */
void profile_format_number(const char *key, float value, char *out, size_t cap);
/* Writes the PLR when a line changed since it was read or written; the hook follows each write (the game writes
   FavoriteAndFixedSetups.gal with the player file). */
int profile_save(void);
void profile_set_save_hook(void (*fn)(void));
/* The engine's header line of the game's text files (the first line of Config.ini, "//[[...]]", else of the current
   player file): new files start with it. "" when neither has one. */
const char *profile_header_line(const char *root);

/* ---- creating and deleting (sub_4EB2B0; deletion M) ---- */

enum { PROFILE_CREATED = 1, PROFILE_EXISTS = -1, PROFILE_FAILED = 0 };
/* A new profile: UserData\<name>\ and its PLR. The player file is the current profile's (its options stay those in
   use, as the game writes its player object under the new name), with in [ DRIVER ] the birth date and location
   typed, an empty Season and a new Unique ID; without a current profile (first start), a file with the [ SCENE ] and
   [ DRIVER ] sections only (every other key at the game's default). The name is compared without case with every
   profile (PROFILE_EXISTS). The new profile is not opened. */
int profile_create(const char *root, const char *name, const char *birth, const char *location, const char *game);
/* Deletes the profile: its folder and everything in it when the folder bears its name (UserData\<name>\), else the PLR
   alone. The current profile is closed if it was that one. */
int profile_delete(const char *root, const char *name);
