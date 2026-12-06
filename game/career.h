/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"
#include "rfm.h"
#include "settings.h"

#include <stddef.h>
#include <stdint.h>

#define UPG_TYPES 32
#define UPG_LEVELS 64 /* a type's levels at most (the upgrade code's, sub_585640) */

#define UPG_CLASSES 32

typedef struct UpgradeLevel {
    char name[64];
    char description[256];
    char prerequisite[64]; /* none: the game's reader reads no such key (sub_586E20) */
    char min_class[48];
    int price;
    int class_score; /* ClassScore: its score toward the configured class; -1 (default) its Price */
} UpgradeLevel;

typedef struct UpgradeType {
    char name[48];
    UpgradeLevel *levels; /* level_count of them, in the set's pool */
    int level_count;
    int incremental; /* Incremental: its levels bought in order; an installed level counts the levels 1 to it */
    float resale;    /* ResaleValue: the share of a level's Price its sale gives back (0.5 by default) */
} UpgradeType;

/* UpgradeClass="Hammer6" { AIList { Spoiler=0 ... } }: a class and the level of each type it allows. */
typedef struct UpgradeClass {
    char name[48];
    char types[UPG_TYPES][48];
    int levels[UPG_TYPES];
    int count;
    int max_score; /* MaxScoreForClass; -1 (default): the Prices of its AIList's levels (sub_585C00) */
} UpgradeClass;

/* A vehicle's upgrade file for the menus, as the game's reader takes it (upfile.h: no brace counted). */
typedef struct UpgradeSet {
    char path[PATH_CAP];
    int base_price;
    UpgradeType types[UPG_TYPES];
    int type_count;
    char display_class[48]; /* DisplayClassOverride */
    UpgradeClass classes[UPG_CLASSES];
    int class_count;
    UpgradeLevel *pool; /* every type's levels */
    int packages;       /* the tree's "CLASS PACKAGES": more than 2 types and more than 1 class (sub_586E20's flag) */
} UpgradeSet;

typedef struct OwnedUpgrade {
    char type[48];
    int installed;
    uint32_t mask[2];
} OwnedUpgrade;

typedef struct OwnedVehicle {
    int id;
    char file[192];
    char skin[64];
    int meters_driven;
    int money_spent;
    int free_vehicle;
    float seat[2];
    float mirror[2];
    OwnedUpgrade upgrades[UPG_TYPES];
    int upgrade_count;
} OwnedVehicle;

/* One driver of a season (spec_championnat 1.4): [OPPONENTnn] is the opponent entry nn, [PLAYER] the player's. The
   entry of a car is also its vehicle slot in the game (orig_grid); points as the game keeps them (floats). */
#define SEASON_RACES 48
#define SEASON_ENTRIES (GAME_OPPONENTS_MAX + 1) /* 103 opponents, then the player */
#define SEASON_PLAYER GAME_OPPONENTS_MAX
typedef struct SeasonEntry {
    char name[128];
    char veh_file[256]; /* as the .cch writes it: relative to the game folder, capitals, '\' */
    char rcd_file[128];
    int finish_pos[SEASON_RACES];   /* -1 not run */
    float finish_pts[SEASON_RACES]; /* -1 not run */
    float points;   /* SeasonPoints */
    int points_pos; /* PointsPosition: entries with strictly more points */
    int poles;      /* PolesTaken */
    int orig_grid;  /* OriginalGridPosition: the draw's rank (the player: N) */
    int cur_grid;   /* CurrentGridPosition: the next grid, 0-based */
    int control;    /* ControlType: 0 the player, 1 AI, -1 none */
    unsigned char active;
} SeasonEntry;

/* One [CAREERSEASON] block of the career file (spec_reglages E.3): the season's state, its 26 championship options
   (GAMEOPT_*, RACECOND_*, MECHFAIL_rate, in the order of settings_season_key; have = present in the file) and its
   entries (SEASON_ENTRIES, allocated with the season). */
typedef struct CareerSeason {
    char name[64];
    int status;        /* 0 new, 2 running, 3 over */
    int race_session;  /* RaceSession: the session of the weekend, 1-4 practice, 5 qualifying, 6 warm-up, 7 race */
    int race_over;     /* RaceOver: the session was carried to the season */
    int current_race;  /* CurrentRace, 0 the first */
    int player_vehicle; /* [VEHICLE] ID */
    float set[SEASON_KEYS];
    unsigned char have[SEASON_KEYS];
    SeasonEntry *entry;
} CareerSeason;

/* [PLAYERTRACKSTAT] (spec_carriere 3.6): a track and its ClassRecord lines ("*" and each class as configured). */
typedef struct CareerClassRecord {
    char cls[64];
    int laps;
    float best, qual, race;
} CareerClassRecord;
typedef struct CareerTrack {
    char name[96];
    char file[256];
    CareerClassRecord *rec;
    int rec_count;
} CareerTrack;

/* The 12 pairs of multipliers (spec_carriere 1.2), each its Exp then its Money (mult[2 k], mult[2 k + 1]). */
enum {
    CAREER_PAY_LAP, CAREER_PAY_FINE, CAREER_PAY_CHAMP, CAREER_PAY_POLE_SINGLE, CAREER_PAY_POLE_CAREER, CAREER_PAY_POLE_MULTI,
    CAREER_PAY_WIN_SINGLE, CAREER_PAY_WIN_CAREER, CAREER_PAY_WIN_MULTI, CAREER_PAY_POINTS_SINGLE, CAREER_PAY_POINTS_CAREER,
    CAREER_PAY_POINTS_MULTI, CAREER_PAYS
};

/* The career file (<rFm>.cch) is written as the game writes it (spec_reglages E.3, spec_menus_avant_piste 4.1): CR LF
   line ends, the engine's header line, [CAREER] with its keys in the order read (every key the game writes, in its
   order, for a new career), the [VEHICLE] blocks each ended by an empty line, the [CAREERSEASON] blocks, the
   [PLAYERTRACKSTAT] blocks as read, and one empty line at the end. A file read and written again without a change is
   the same, byte for byte. */
typedef struct Career {
    char path[PATH_CAP];
    /* The game folder: [VEHICLE] File= and SinglePlayerVehicle= are relative to it ("GAMEDATA\VEHICLES\..."). */
    char game_root[PATH_CAP];
    int experience;
    int money;
    int cur_season;    /* CurSeasIndex (0 in a new career, as the game writes it); names a season only when < season_count */
    int aborted;       /* AbortedSeasons */
    char single_player_vehicle[192];
    /* SinglePlayerFilter (the opponents' classes, "|2006|NSCRS|StockCar" or "rF3") and MultiPlayerFilter, as written. */
    char sp_filter[1024];
    char mp_filter[1024];
    /* The owned vehicles in the file's order: no bound, as the game's list (its ISI_BABYFACTORY buys every vehicle of
       a mod). A purchase or a load may move the list: a pointer into it is not kept across one. */
    OwnedVehicle *vehicles;
    int vehicle_count, vehicle_cap;
    /* The seasons in the file's order: no bound, as the game's list. */
    CareerSeason *seasons;
    int season_count, season_cap;
    char *head;   /* lines before [CAREER] (the game's header line) */
    /* [CAREER]'s other keys (spec_carriere 3.1), written in the game's order from these fields (a key the game does
       not know is lost, as in the game). */
    float ai_realism;
    int sp_ai_strength, mp_ai_strength;
    int total_laps, total_races, total_races_ai, total_champ, total_wins, total_poles, total_lap_records;
    float total_points, avg_start, avg_finish, avg_dist, avg_opp;
    /* The multipliers (each key x BaseCreditMult), set when the career is loaded (career_set_mults). */
    float mult[2 * CAREER_PAYS];
    /* [PLAYERTRACKSTAT] blocks in the file's order. */
    CareerTrack *tracks;
    int track_count, track_cap;
} Career;


typedef struct VehicleDeal {
    const char *path;
    const char *stem;
    int base_price;
    int unlock_experience;
} VehicleDeal;

/* Reads the upgrade file at path into set (its levels' pool made again: the set is the caller's, zeroed before its first
   reading). 0 when it cannot be read. */
int upgrades_load(const char *path, UpgradeSet *set);
/* "Class as configured" of a vehicle (APP_TEXTVALUE_CARCLASS, sub_4C9310 -> sub_476190): the upgrade file's
   DisplayClassOverride, else the class its installed levels score (upgrades_score_class), else the last element of the
   VEH's Category ("Misc" without one). owned 0: every type at its level 0. */
const char *upgrades_class(const UpgradeSet *set, const OwnedVehicle *owned, const char *category);
/* The class the installed levels score (sub_585940): the score sums each type's installed level (and, for an
   Incremental type, every level from 1 up to it), each its ClassScore, else its Price; a level with a MinimumClass moves
   the class reached on to the next class of that name after it in the file; then, from the class reached, the class
   (the first on ties) whose MaxScoreForClass is nearest to the score, among it and those after the list's cursor (after
   the last class a MinimumClass found; none after it when the last one sought was not found). "" without a class. */
const char *upgrades_score_class(const UpgradeSet *set, const OwnedVehicle *owned);
/* The upgrade code of levels given per type of the set, in the file's order (sub_585CE0, upfile_code_pack's rule). */
void upgrades_code_pack(const UpgradeSet *set, const int *levels, unsigned char *code);
/* The levels a car's multiplayer record carries (sub_52C6E0, spec_multijoueur 9.4): the owned car's installed levels
   (every type 0 for a car not owned), or, with the server's Fixed Upgrades and an owned car, the levels of the class
   package its installed levels score (upgrades_score_class: that class's AIList, 0 for a type it does not name).
   levels: one per type of the set; package: the class's name ("" none). Returns the class's index, -1 none. */
int upgrades_net_levels(const UpgradeSet *set, const OwnedVehicle *owned, int fixed, int *levels, const char **package);

/* <root>/UserData/<player>/<rfm stem>.cch; a new career gets the rFm starting money, experience and vehicles, and the
   filters given (sp_filter: every class of the rFm's vehicles, as Select All writes them; mp_filter: the player file's
   multiplayer filter). Returns 2 for a new career (written at once), 1 for one read. */
int career_open(Career *career, const char *root, const char *player, const Rfm *rfm, const VehicleDeal *deals, int deal_count,
                const char *sp_filter, const char *mp_filter);
/* Writes the whole file back in the game's form: [CAREER], [VEHICLE], [CAREERSEASON] (the current one with the settings'
   championship options), the sections kept as read and the final empty line, CR LF. */
int career_save(const Career *career);
void career_close(Career *career);
const CareerSeason *career_current_season(const Career *career);
CareerSeason *career_current_season_rw(Career *career);
/* The settings' championship options into the current season (in memory; the game puts them there before each write). */
void career_season_from_settings(Career *career);
/* A [CAREER] integer counter (TotalChampionships...) plus delta. */
void career_counter_add(Career *career, const char *key, int delta);
/* Experience and credits plus d, saturated to the 32-bit integers (sub_46EDB0, sub_46EDE0). */
void career_add_exp(Career *career, int d);
void career_add_money(Career *career, int d);
/* The x87 conversion of a float (sub_433340): to the nearest, ties to even; out of the integers, INT32_MIN. */
int career_round(float v);
/* A pair of multipliers paid on v (spec_carriere 2.1): Experience += round(Exp x v), then Money += round(Money x v). */
void career_pay(Career *career, int pair, float v);
/* The multipliers of a career load (sub_4738D0): key(name) gives a key's text through the lookup (0 none). */
void career_set_mults(Career *career, const char *(*key)(const char *name));
/* A session closed (sub_474690): the track's block (made when absent), the "*" record and the class's, laps L and the
   best lap t (> 0), qualifying (kind 5) and race (kind 7) times; TotalLaps += L. */
void career_track_session(Career *career, const char *track, const char *track_file, const char *cls, int laps, float best, int kind);
/* The current season's championship options into the settings (a new season's values without one). */
void career_season_to_settings(const Career *career);
/* One opponent of a new season: its driver (the VEH's Driver1, else Driver) and its VEH as the .cch writes it. */
typedef struct SeasonDrawn {
    const char *driver;
    const char *veh_file;
} SeasonDrawn;
/* CREATE SEASON (sub_472BE0, sub_4727F0; spec_championnat 1.2, 1.3): the first running season (status 2) of that name
   is removed (no counter); a new one is added last and becomes the current one: status 2, race 0, the championship
   options of the settings, the player (name cut to 31 characters, the owned vehicle's File=, grid N, control 0) and
   the opponents drawn (entry k: its driver and VEH, grid k, control 1), N = opponents. Not saved: the game writes the
   file when a session of the championship is left. */
int career_create_season(Career *career, const char *name, int vehicle_id, const char *player, const char *veh_file, int opponents,
                         const SeasonDrawn *drawn, int drawn_n);
/* The active opponents of a season (sub_46E590): entries 0..A-1 are the field. */
int career_season_opponents(const CareerSeason *season);
/* A number as the career file and the standings write it (sub_5BD740, sub_5BD6C0): one decimal, ".0" taken off, with
   "," between thousands when asked ("1,480", "12.5", "-1"). */
void career_number(float value, int thousands, char *out, size_t cap);
OwnedVehicle *career_owned(Career *career, const char *veh_path);
/* A vehicle path as the .cch writes it (spec_menus_avant_piste 4.1): relative to the game folder, '\' separated
   ("GameData\Vehicles\Hammer\..."); the file's paths are compared to it without case. */
void career_relative_file(const Career *career, const char *veh_path, char *out, size_t cap);
/* The full path of a .cch vehicle path (under the game folder, '/' separated). */
void career_full_path(const Career *career, const char *file, char *out, size_t cap);
/* SinglePlayerVehicle= becomes this vehicle: the value read stays as written when it names it, a new one is written
   in capitals like the game's. Returns 1 when it changed. */
int career_set_player_vehicle(Career *career, const char *veh_path);
/* The seasons not over (status other than 3) whose player drives this vehicle: its [PLAYER] VehFile against the owned
   vehicle's File=, without case (sub_4CEF70). */
int career_seasons_using(const Career *career, const char *veh_file);
/* Sell Car forced (APP_BUTTON_CAREER_SELLVEHICLEFORCE, sub_471110 / sub_470350): each such season is removed from the
   career; no counter (AbortedSeasons is never raised by the game) and CurSeasIndex is left as it is (spec_championnat
   6.5, 13 No. 12 and 13). */
void career_remove_seasons_using(Career *career, const char *veh_file);
/* The season of that name and status (-1 any), -1 when none. */
int career_season_index(const Career *career, const char *name, int status);
/* The [PLAYERTRACKSTAT] blocks in the order the statistics page shows them (tracks by name, each track's ClassRecord
   lines by class, without case: the game's sort): fn(ctx, track, 0) opens a track, fn(ctx, track, record) for each of
   its ClassRecord lines. */
void career_track_stats(const Career *career, void (*fn)(void *ctx, const char *track, const CareerClassRecord *rec), void *ctx);
int career_buy_vehicle(Career *career, const VehicleDeal *deal, char *msg, size_t cap);
int career_sell_vehicle(Career *career, const VehicleDeal *deal, const UpgradeSet *set, char *msg, size_t cap);
int career_selling_price(const OwnedVehicle *owned, int base_price, const UpgradeSet *set);
int career_level_owned(const OwnedVehicle *owned, const char *type, int level);
int career_level_installed(const OwnedVehicle *owned, const char *type);
/* The upgrade buttons (spec_physique_inventaire 3.4). Buy (sub_46FA70, sub_46FBB0): any level of a type not owned, its
   whole Price, when the credits cover it; an Incremental type's levels 1 to the one below owned first. The level is then
   owned and installed. Sell (sub_46E880, sub_46FC20): an owned level other than 0, of a type whose ResaleValue is above
   0, for its Price x ResaleValue; the installed level becomes the highest still owned. Install (sub_46E910,
   sub_46E9D0): an owned level that is not the installed one. msg: the game's message of a refusal, "" otherwise. Each
   returns 1 when the action is done (the career written), 0 when refused. The test alone (the button greyed while it
   fails, sub_4CF2A0): career_upgrade_test. */
int career_buy_upgrade(Career *career, const VehicleDeal *deal, const UpgradeSet *set, int type, int level, char *msg, size_t cap);
int career_sell_upgrade(Career *career, const VehicleDeal *deal, const UpgradeSet *set, int type, int level, char *msg, size_t cap);
int career_install_upgrade(Career *career, const VehicleDeal *deal, const UpgradeSet *set, int type, int level, char *msg, size_t cap);
/* action 0 buy, 1 sell, 2 install: 1 when the game would take it, else 0 with its message. */
int career_upgrade_test(const Career *career, const VehicleDeal *deal, const UpgradeSet *set, int action, int type, int level, char *msg, size_t cap);
/* The level class cls gives a type (its AIList; a type it does not name: level 0). */
int upgrades_class_level(const UpgradeSet *set, int cls, const char *type);
/* A class package (the tree's "CLASS PACKAGES", spec_physique_inventaire 3.4). Its price (sub_4E1420): for each type the
   class's level, an Incremental type's levels 0 to it, those the owned car does not own, each its Price. The tests
   (sub_46FC90 buy, sub_46FE10 sell, sub_46FEF0 install; action 0, 1, 2) and the action (the career written): buy, some
   type not owned at its class level and the credits covering each such type's cost in turn (an Incremental type's
   levels 0 to it, owned or not), then each of those levels bought and installed; sell, each type's class level that can
   be sold; install, every type owned at its class level and some type not installed at it, then each installed. */
int career_package_price(const Career *career, const VehicleDeal *deal, const UpgradeSet *set, int cls);
int career_package_test(const Career *career, const VehicleDeal *deal, const UpgradeSet *set, int action, int cls);
int career_package_action(Career *career, const VehicleDeal *deal, const UpgradeSet *set, int action, int cls);
