/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
/* The game's draw of the opponents (sub_471B20 "GenerateOpponents", sub_47C580, sub_46CD80, sub_471480; spec_carriere.md
   4): for Test Day, Quick Race and Grand Prix at each weekend, Add AI (one car) and CREATE SEASON. Common code: the
   caller gives the candidates; the game's rand() is gamerand.h, the talents' noise the effects' shared table. */

/* A candidate: a vehicle of the base whose classes pass the filter with "!NO_AI" (no unlock test), in the base's
   order. */
typedef struct OppCandidate {
    int item;                /* the caller's index (catalogue) */
    const char *path;        /* the VEH, compared without case */
    const char *classes;     /* Classes */
    const char *description; /* Description, else "#" Number " " Team */
    const char *driver;      /* Driver1, else Driver ("" none) */
} OppCandidate;

/* Max Vehicles Per Class of the event's GDB: a class and its most. */
typedef struct OppCap {
    char cls[48];
    int most;
} OppCap;

/* The talent of a driver: 1 and its QualifyingAbility when the talent files have a block of that name. */
typedef int (*OppTalent)(const char *driver, float *qualifying, void *ctx);

/* Draws n opponents (n >= 0; 0 without a candidate) among the candidates: taken are the vehicles already in the field
   (paths), plr_vehicle the player file's Vehicle File (+1 more weight for it). out[k] (n of them) receives indices into
   cands, in the final order (rank 0 the best qualifier). Returns the count drawn. */
int opponents_draw(const OppCandidate *cands, int nc, int n, const char *const *taken, int nt, const char *plr_vehicle,
                   const OppCap *caps, int ncaps, OppTalent talent, void *ctx, int *out);
