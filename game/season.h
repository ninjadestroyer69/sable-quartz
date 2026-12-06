/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
/* The championship as the game runs it (spec_championnat.md; sub_472A10, sub_46F260, sub_46EAA0, sub_472E30,
   sub_46E7E0, sub_4E6A60, sub_4C8EB0 as landmarks): the keys looked up in the event's GDB, the season's block of the rFm
   and the rFm's root (sub_5BE880), the points of a car, what a session carries to the season, the season's advance,
   the drivers' standings and the season's status. Common code: no file of the game is written here. */
#include "career.h"

#include <stddef.h>

/* The files the lookups read: the rFm (its full path), the current track's GDB and the season of the lookups (the
   championship's, else none: the rFm's root). Read again only when a path changes. */
void season_lookup_set(const char *rfm_path, const char *gdb_path, const char *season_name);
/* A key's value as text (first found in the GDB's event block, the season's block, the rFm's root; direct children
   only, without case). 0 when none. */
const char *season_key(const char *key);
/* A section's children (SceneOrder, SeasonScoringInfo...): their count, and child i's name and value ("" none). -1
   when the section is not found. */
int season_section(const char *name);
const char *season_child_name(int section, int i);
const char *season_child_value(int section, int i);
/* A key of a block child: the GDB's Max Vehicles Per Class and the like. */
int season_gdb_section(const char *name);
/* A key of the current event's block of the GDB only (sub_476CD0 without a section: Max Vehicles), as text; 0 none. */
const char *season_gdb_key(const char *name);

/* The races of the season: the lines of SceneOrder (0 without one). */
int season_race_count(void);
/* The event of race r: SceneOrder's line r; "" when there is none. */
const char *season_race_event(int r);

/* A car of the session for the points (sub_46EAA0) and the season (sub_46F260). */
typedef struct SeasonCar {
    int place;        /* in the session's order, 1 the first; 0 no car */
    int class_place;  /* among the cars of its class */
    int laps;         /* laps completed */
    int status;       /* 0 running, 1 finished, 2 retired, 3 disqualified */
    float best;       /* best lap, s (<= 0 none) */
    int laps_led;     /* laps completed with the first place at the line */
    float power;      /* the vehicle's value +14332 (maximum power), 0 unknown: the cars are taken as equal */
    char cls[32];     /* its class (FastestLap by class) */
} SeasonCar;
/* The points of car i (cars in the order of the session's vehicle slots, which breaks the ties): session kind 7 the
   race (place, minimum of laps, OtherScoringInfo's bonuses), 5 the qualifying (PolePosition), 0 otherwise; by_class:
   the class place and the class's fastest lap (<ClassPoints>). */
float season_points(const SeasonCar *cars, int n, int i, int kind, int by_class);

/* What a session carries to the season (sub_472A10, only while RaceOver is 0): each entry's car (car_of_entry[e], -1
   none; e < SEASON_PLAYER the opponents, SEASON_PLAYER the player) gives its place: the qualifying its grid, pole and
   pole points; the race its finish, points and the grid back to the draw's order. After a race (RaceSession 7) every
   active entry's PointsPosition. RaceOver = 1. Returns 1 when something was carried. */
int season_carry(CareerSeason *s, int kind, const SeasonCar *cars, int n, const int *car_of_entry);
/* One step of the weekend (sub_472E30): RaceSession 1 to 6 goes on by one; at 7, the race carried if it was not
   (carry, may be 0), then the next race (CurrentRace + 1, status 3 after the last, RaceSession 1). */
void season_advance(CareerSeason *s, int races, int (*carry)(CareerSeason *s, void *ctx), void *ctx);

/* The drivers' standings (sub_4E6A60(1)): "Name\tTeam\tPoints" for the player then the A active opponents' entries
   0..A-1, a text already there (without case) left out, sorted by the third column read as an integer (atol, which
   stops at the thousands' comma), the first kept on ties. team(veh_file) gives the VEH's Team. Returns the rows. */
int season_standings(const CareerSeason *s, const char *(*team)(const char *veh_file, void *ctx), void *ctx, char (*rows)[200], int cap);
/* SEASONSTATUS (sub_4C8EB0): "N/A", "Not Started", "k / n Races Completed", "Finished". */
void season_status(const CareerSeason *s, char *out, size_t cap);
/* The position of the player among the active entries (PointsPosition), and the constructors' position of a team
   (sub_46E670: 1 + the other teams, by name, with strictly more points; a team's points sum the entries whose team
   contains its name, sub_46E5E0). */
int season_constructor_position(const CareerSeason *s, const char *team_name, const char *(*team)(const char *veh_file, void *ctx), void *ctx);
