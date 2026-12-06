/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* A vehicle's upgrade file (its VEH's Upgrades=) as the game's reader takes it (sub_586E20; spec_son 19.1,
   spec_physique_inventaire 3.3): one reading for the physics (HDV= lines), the cockpit info (CPIT=), the sounds (SFX=),
   the models' tokens (GEN=) and the menus (names, prices, classes). No brace is counted. */

#define UP_TYPES 32      /* types of a file (the installation's largest: 32) */
#define UP_LEVELS 512    /* levels of all its types (the largest: 236) */
#define UP_TYPE_LEVELS 64 /* levels of a type the upgrade code can hold (sub_585640: "Only 64 levels allowed") */
#define UP_CLASSES 32
#define UP_PICKS 512
#define UP_CODE_BYTES 8  /* a vehicle's upgrade code: a replay's entry, the results' UpgradeCode, the setup's UpgradeSetting */

/* "Type=level": a line of an UpgradeClass's AIList or of a TrackConfig list. */
typedef struct UpPick {
    char type[48];
    int level;
} UpPick;

/* Each UpgradeType with its levels, numbered 0, 1, 2... in the order they first appear (a level named again is the same
   one), the levels of all types in one table (type_first, type_levels); each level's lists kept as the game's line
   normaliser leaves them, without their prefix, one per line: HDV= in text, CPIT= in ctext, SFX= in stext, GEN= in gtext
   (two lines a token: its name, then its value, empty when the line gives none); its name, Description (its lines
   appended), MinimumClass in ntext. Each UpgradeClass with its AIList. A type without any level is dropped, as the
   game drops it. */
typedef struct UpFile {
    int types, levels, classes, picks;
    int base_price, unlock_exp;       /* BaseVehiclePrice, UnlockExperience */
    char display_class[48];           /* DisplayClassOverride */
    int packages;                     /* the menus' "CLASS PACKAGES": more than 2 types and more than 1 class */
    char type[UP_TYPES][48];
    unsigned char incremental[UP_TYPES]; /* Incremental: its levels bought in order */
    float resale[UP_TYPES];           /* ResaleValue: the share of a level's price its sale gives back (0.5) */
    int type_first[UP_TYPES], type_levels[UP_TYPES];
    int price[UP_LEVELS], class_score[UP_LEVELS]; /* Price (0), ClassScore (-1: its Price) */
    size_t name_off[UP_LEVELS], desc_off[UP_LEVELS], minc_off[UP_LEVELS];
    size_t lev_off[UP_LEVELS], lev_len[UP_LEVELS];
    size_t cp_off[UP_LEVELS], cp_len[UP_LEVELS];
    size_t sf_off[UP_LEVELS], sf_len[UP_LEVELS];
    size_t gn_off[UP_LEVELS], gn_len[UP_LEVELS];
    char cls[UP_CLASSES][48];
    int cls_first[UP_CLASSES], cls_picks[UP_CLASSES], cls_max[UP_CLASSES]; /* MaxScoreForClass (-1 none) */
    UpPick pick[UP_PICKS];
    char *text, *ctext, *stext, *gtext, *ntext;
    size_t len, cap, clen, ccap, slen, scap, glen, gcap, nlen, ncap;
} UpFile;

/* Reads the file at path into u (its buffers kept for the next reading). An empty path or a file that cannot be read
   leaves u empty. */
void upfile_load(UpFile *u, const char *path);
/* Frees u's buffers (u itself is the caller's). */
void upfile_free(UpFile *u);
/* The type of that name (case ignored), -1 none. */
int upfile_type(const UpFile *u, const char *name);
/* A level's name, description and minimum class (""); lv: its index in the table (type_first + level). */
const char *upfile_level_name(const UpFile *u, int lv);
const char *upfile_level_desc(const UpFile *u, int lv);
const char *upfile_level_min_class(const UpFile *u, int lv);
/* The next GEN= token of a level's list from p (start: gtext + gn_off[lv]) up to end: its name and value; 0 at the end. */
const char *upfile_gen_next(const char *p, const char *end, char *token, size_t tcap, char *value, size_t vcap);

/* The upgrade code (sub_585CE0 packs it, sub_5866F0 unpacks it): for each type in the file's order, its level in as many
   bits as its levels need (sub_585640: 1 bit under 3 levels, 2 under 5, 3 under 9, 4 under 17, 5 under 33, else 6), from
   bit 0 of the first byte up, each level from its lowest bit. A type whose bits would pass the code's end ends it. */
int upfile_code_bits(int levels);
void upfile_code_pack(const UpFile *u, const int *levels, unsigned char *code, int bytes);
/* The levels the code gives to the types it holds (held under each type's last level, at least 0); returns how many
   types it holds, the following ones left as they were. */
int upfile_code_unpack(const UpFile *u, const unsigned char *code, int bytes, int *levels);
