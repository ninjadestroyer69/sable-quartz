/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The game's own content (port choice ~Mods Folder Only, modfs.h; PORTING "Mods folder only (port choice)"): what a
   clean rFactor 1.255 installation has under the four folders of its catalogue, rFm (the series), GameData\Vehicles
   (the cars, their upgrades), GameData\Locations (the tracks) and GameData\Talent (the drivers' talents). Its six
   series (OWChallenge06, NSCRS06, SRGrandPrix05, Panoz, Lienz2006, ANY_DEV_ONLY), their cars (with those the 1.250 and
   1.255 updates brought: FBMW07, rF3...) and their tracks (Lienz with them), each folder and each file by its name:
   game/stocklist_names.c, written by tools/stocklist.py from such an installation. Names only, never a byte of a game
   file (AGENTS.md, "Clean room"); no size and no fingerprint either: the port's own changes to the stock files of an
   Open-rFactor copy (the rain tyres' TBC, the rain treads' MAS) keep their names, and a stock file a mod changed is
   still the game's file, read as the game reads it.

   Everything else under those four folders (a mod's folder, a VEH or a GDB added in a stock folder, a skin's folder, an
   rFm, a talent file) is a mod installed loose; the rest of the game's folder (UIData, GameData\Sounds, Shared,
   Commentary, the music, the videos...) is common to every mod and not covered. Paths are relative to the game's
   root, '/' or '\' between their segments, the names compared without case (ASCII: no stock name has another
   character). Plain C, no state: the port (modfs.c) and Open-rFactor.exe (its Mods page, its installation) share it. */

enum {
    STOCK_OUTSIDE = 0, /* not under one of the four folders, or one of them itself (always read) */
    STOCK_GAME = 1,    /* a folder or a file of the game's own content */
    STOCK_NOT = 2      /* anything else under them: a mod's */
};

/* What a path relative to the game's root is ("." segments skipped, ".." taken back; a path that leaves the root is
   STOCK_OUTSIDE). */
int stock_path(const char *rel);
/* 1 when the entries of the folder rel may be a mod's: rel is one of the four folders or under one. */
int stock_listed(const char *rel);
/* The four folders, i from 0 ("rFm", "GameData/Vehicles", "GameData/Locations", "GameData/Talent"); 0 past them. */
const char *stock_tree(int i);
/* The list's size: its folders, its files. */
void stock_counts(int *dirs, int *files);

/* The list (stocklist_names.c): every folder's whole path from the root in the installation's case, sorted by that
   path in ASCII capitals, with its files' range in k_stock_files (each folder's sorted the same way). */
typedef struct StockDir {
    const char *path;
    int first, count;
} StockDir;
extern const StockDir k_stock_dirs[];
extern const int k_stock_dir_n;
extern const char *const k_stock_files[];
extern const int k_stock_file_n;
