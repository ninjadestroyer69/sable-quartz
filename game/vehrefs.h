/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

#include "fsutil.h"

/* The files a VEH and its HDV name, found as the game finds them (spec_shared.md 1 and 1.1). Shared by the catalogue
   (content.c), the physics (physics.c) and the PC harness: file access goes through fsutil.h only. */

/* ---- the game's recursive listing (spec_shared 1.1.3, 1.1.6) ----
   In each folder its sub-folders first (recursively), then its own files, each kind in the order the PC's file system
   lists them: NTFS, names compared with their letters upper-cased (port choice: the Vita's exFAT lists in creation
   order, so the names are sorted the PC's way). */
int vref_name_order(const char *a, const char *b);
typedef void (*VrefVisit)(void *ctx, const char *path, const char *name, const FsStamp *stamp);
/* Every file under root (absolute) in that order; stamp is 0 when the listing gives none. */
void vref_walk(const char *root, VrefVisit visit, void *ctx);

/* The name with ext added when it holds no dot anywhere, its folders included (spec_shared 1.1.4). */
void vref_with_ext(const char *name, const char *ext, char *out, size_t cap);

/* ---- the mod's VehiclesDir and its TBC registry (spec_shared 1.1.3), made when the mod is loaded ----
   vref_mod_begin empties the registry; vref_tbc_add takes every *.tbc under VehiclesDir in the game's listing order.
   The path given is kept as a pointer: it must stay valid until the next vref_mod_begin. */
void vref_mod_begin(const char *vehicles_abs);
void vref_tbc_add(const char *path);
/* VehiclesDir as an absolute folder ("" before any mod). */
const char *vref_vehicles_dir(void);
int vref_tbc_count(void);
/* TireBrand in session: the value cut at its last dot (not a leading one), compared without case with the registry's
   names (file name without folder, at most 63 characters, cut at its last dot); the first one wins. 0 when none. */
int vref_tbc_find(const char *brand, char *out, size_t cap);

/* ---- the references the VEH scan checks (spec_shared 1.1.2, 1.1.6) ---- */
enum { VREF_HDV = 1, VREF_GEN = 2 };
/* The names a file makes the scan look for, each with its default extension, NUL-separated in out (HDV: DamageFile,
   TireBrand, PhysicalModelFile, GearFile, Normal, RestrictorPlate in any section; GEN: MASFile). Lines as the game's
   reader leaves them: // outside quotes cut, blanks off both ends, the key glued to '=' (no case), an empty value is
   no line, a value keeps a blank it starts with. Returns the count (names past cap are dropped). */
int vref_parse_names(int kind, const char *text, char *out, size_t cap);
/* The same, read from the file now; -1 when it cannot be read. */
int vref_read_names(int kind, const char *path, char *out, size_t cap);
/* Where the names of a file come from (the catalogue's cache, else vref_read_names). */
typedef int (*VrefNames)(void *ctx, int kind, const char *path, char *out, size_t cap);

typedef struct VrefVeh {
    const char *hdv;      /* HDVehicle */
    const char *cameras;  /* Cameras ("" gives default.cam) */
    const char *head;     /* HeadPhysics */
    const char *sounds;   /* Sounds */
    const char *graphics; /* Graphics */
} VrefVeh;

/* Each HDV and GEN is checked once between vref_scan_begin and vref_scan_end (spec_shared 1.1.2, 1.1.6). */
void vref_scan_begin(void);
void vref_scan_end(void);
/* The scan's reference test of a VEH (spec_shared 1.1.6, point 3 after the class filter): HDVehicle and every file its
   base HDV names (from the HDV's folder), Cameras or default.cam, HeadPhysics, Sounds, Graphics and every MASFile of
   that GEN (from the GEN's folder); each from its folder up to vehicles_abs. 1 when all are found, else 0 with the
   first one missing in why. *need is set to the length of the highest folder a file was found in: under a VehiclesDir
   longer than that, the same VEH misses a file. names may be 0 (files read now). */
int vref_check_vehicle(const char *veh_dir, const char *vehicles_abs, const VrefVeh *veh, VrefNames names, void *ctx, char *why,
                       size_t wcap, size_t *need);
/* HDV and GEN files checked since vref_scan_begin. */
void vref_scan_counts(int *hdv, int *gen);
