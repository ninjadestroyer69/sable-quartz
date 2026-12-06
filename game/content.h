/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "rfm.h"

#include <stddef.h>

/* Keys kept from a .veh (27) or a .gdb (9); a value the file does not give is "". */
#define CONTENT_KEYS 27

/* Raw .veh / .gdb key values kept for the .uit description templates and the career rules. Every string lives in the
   catalog's string pool (shared when equal) and stays put until the next content_scan: pointers can be kept. */
typedef struct CatalogItem {
    const char *path;
    const char *stem;
    const char *classes;
    const char *category;
    const char *team;
    const char *label;
    const char *upgrades;
    const char *vals[CONTENT_KEYS];
    int base_price;
    int unlock_experience;
    int is_track;
    /* The scan's reference test (spec_shared 1.1.6), made under GameData\Vehicles: -1 when a file is missing (ref_why
       says which), else the length of the highest folder a file was found in (a VehiclesDir longer than that misses
       one). accepted: the VEH is in the lists of the mod of the last content_filter. */
    int ref_need;
    const char *ref_why;
    int accepted;
    /* A track is a scene (setup.cpp, spec_petits_systemes 5): scn_len is the length of its SCN file name (with .scn),
       no_gdb that no GDB of the same name is beside it (path is then the GDB it would have, and its fields are empty). */
    int scn_len, no_gdb;
} CatalogItem;

typedef struct TreeRow {
    const char *text;
    int depth;
    int team_first;
} TreeRow;

/* Every .veh under GameData\Vehicles and every .gdb under GameData\Locations, as many as are installed, in the game's
   scan order (sub-folders first, vehrefs.c); content_filter then keeps what the rFm's scan accepts. */
typedef struct Catalog {
    CatalogItem *vehicles;
    int vehicle_count;
    CatalogItem *tracks;
    int track_count;
    /* Vehicles and tracks passing the current rFm filters, in display order. */
    int *visible;
    int visible_count;
    int *visible_tracks;
    int visible_track_count;
    TreeRow *rows;
    int row_count, row_cap;
    /* Venue folders (comma path) over event leaves; a leaf's team_first is its visible track index. */
    TreeRow *track_rows;
    int track_row_count, track_row_cap;
    int row_pick;
    int vehicle_pick;
    int track_pick;
    int only_owned;
} Catalog;

typedef int (*OwnedTest)(void *ctx, const CatalogItem *vehicle);

Catalog *content_scan(const char *install_root);
/* One line on the last scan: files, time, memory held by the catalog. */
void content_scan_report(char *out, size_t cap);
/* Loading a mod (spec_shared 1.1.3, 1.1.6): its VehiclesDir (the rFm's ConfigOverrides, else Config.ini) and TBC
   registry for the physics (vehrefs.h), the VEH its scan accepts, then the visible lists. */
void content_filter(Catalog *catalog, const Rfm *rfm, OwnedTest owned, void *ctx);
/* 1 when the mod of the last content_filter accepts the vehicle (spec_shared 1.1.6): under its VehiclesDir, a file name
   of at most 23 characters not taken by a VEH accepted before it, its Vehicle Filter, every reference found. A VEH
   left out is in no list (cars, opponents, showroom, career). */
int content_vehicle_accepted(const CatalogItem *vehicle);
/* One line on the last content_filter: VEH accepted and left out by cause. */
void content_filter_report(char *out, size_t cap);
const char *content_field(const CatalogItem *item, const char *key);
/* Visible-index range [first, end) of the cars under a team row. */
int content_team_range(const Catalog *catalog, int row, int *first, int *end);
int content_row_car_count(const Catalog *catalog);
const CatalogItem *content_row_car(const Catalog *catalog, int index);
const CatalogItem *content_selected_vehicle(const Catalog *catalog);
const CatalogItem *content_selected_track(const Catalog *catalog);
int content_select_vehicle(Catalog *catalog, const char *path);

/* A skin of a vehicle (spec_modeles_voiture 6.4.1). Strings live in the catalog's pool. */
typedef struct SkinEntry {
    const char *label;   /* the .txt's description=, else the image name without its extension */
    const char *path;    /* the image relative to the .veh folder, with its extension: "NSC06_01.dds", "Skins\Foo.tga" */
    const char *painter; /* the .txt's painter=, "" */
    const char *lines;   /* the .txt's other non-empty lines as normalized, each ended by '\n' */
} SkinEntry;

/* The skins of a catalog vehicle, in the order the game finds them. Built the first time they are asked for (a port
   choice: the game builds them all with the catalog), then kept until the next scan. Returns the count. */
int content_skins(const CatalogItem *vehicle, const SkinEntry **entries);
/* Lists built so far, their total and longest build time in microseconds (port measure). */
void content_skin_stats(int *lists, unsigned *total_us, unsigned *max_us);
