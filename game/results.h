/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The results files of the game (spec_menus_seance_options 3; sub_4871F0, sub_487730, sub_48C600, sub_48B6D0, sub_48D5C0,
   sub_463490 as landmarks): one XML file per session in <LogDir>Results\ (AAAA_MM_JJ_hh_mm_ss-NN<S>.xml, S = ST, S1..S4,
   SQ, SW, SR), a BatchTemplate<S>.ini beside it, the oldest files of the same session kind removed past Number Race
   Results. On the Vita the folder is the same relative path under the port's data (ux0:data/rfvita/UserData/LOG/Results).
   Everything is kept in memory during the session (a few KB: the timing points of the cars) and written only when the
   session closes (next session, restart, leaving the track): nothing per frame. */

typedef struct ResultsWeekend {
    const char *root;            /* the data folder (the game's root) */
    const char *setting;         /* "Practice", "Race Weekend", ... */
    const char *player_file;     /* the profile */
    const char *mod;             /* the rFm file */
    const char *season;
    const char *venue, *course, *event; /* GDB VenueName, TrackName, EventName */
    float track_length;          /* the AIW lap, m */
    int race_laps;               /* the race's laps (0 none) */
    float race_time;             /* the race's minutes (0 none) */
    int mech_fail_rate, damage_mult;
    float fuel_mult, tire_mult;
    const char *vehicles_allowed;
    int parc_ferme, fixed_setups, free_settings, fixed_upgrades;
    int conn_type, conn_up, conn_down; /* Multiplayer.ini: Net Connection Type, Upstream / Downstream Rated KBPS */
    int multi_session;           /* Multi-session Results: 1 one file for the weekend, written when it is left */
    int keep;                    /* Number Race Results */
    int disconnected;            /* Disconnected Results: cars that left the session are still listed */
} ResultsWeekend;

/* The weekend is loaded: its header, dated now. */
void results_weekend_open(const ResultsWeekend *w);
/* A multiplayer session (net.c): the header's network fields, <ServerName> and <MOTD> (spec_menus_seance_options 3,
   spec_multijoueur 1.3), written while the server's name is set; 0 off line. */
void results_network(const char *server, const char *motd);
/* A session begins (kind: 0 test day, 1-4 practice, 5 qualifying, 6 warm-up, 7 race), its lap limit (0 none) and
   minutes: its block is dated now, its stream and its cars start empty. */
void results_session_open(int kind, int laps, float minutes);
/* A car of the session: slot 0 the player, 1 + n the AI cars in the order they were added (slots never move). Its VEH
   gives VehFile, VehName, CarType, CarClass, CarNumber, TeamName (read now). */
void results_car(int slot, const char *name, const char *veh_path, int player);
/* Its UpgradeCode (sub_48C600 -> sub_47FB50: the vehicle's levels as the upgrade code, 8 bytes written in order). */
void results_car_code(int slot, const unsigned char *code);
/* Its penalty mass of the multiplayer (/setmass, kg): <PenaltyMass> after the finish status when above 0 (sub_48C600). */
void results_car_ballast(int slot, float kg);
/* The car left the session (Boot): listed with Connected 0 when Disconnected Results is 1, else left out. */
void results_car_gone(int slot);
/* A driver swap of the multiplayer (spec_multijoueur 6.2): the car of slot from is the same vehicle as the car of slot
   to on this machine from now on (the player's car handed over and shown as a field car, or a field car taken as the
   player's): to takes from's laps and their times, its lap in progress, its stops, its driver changes and drivers;
   from's entry is gone (no second line for the car). */
void results_car_take(int to, int from);
/* A timing point: point 0 the line, 1 and 2 the sector lines; et the session clock, its double (race_clock), when the
   point is scored; cross the crossing's time (the step instant less the part of its tick before the line, sub_595580).
   At the line the lap the car just ended gets its entry (time < 0 when the lap was not timed: the lap out of the
   garage), fuel the tank's fraction and place the car's place. A score line is added to the stream for every point: the
   stream's et the clock's double, the crossing's et its float, as the game's (sub_486760, sub_46A5C0). */
void results_cross(int slot, int point, double et, double cross, float time, float fuel, int place);
/* A remote car's laps done before this machine saw it (a client that joined during the session: the car's record gave
   its count, spec_multijoueur 9.4): its results' list given that many laps without a time first, so that each lap this
   machine sees keeps its number, as on the car's own machine. */
void results_lap_pad(int slot, int laps);
/* Called at every timing point (the replay's timing events): the car's slot, the point, the crossing's time (a double),
   the time into the lap at it (-1 none), the laps the car has done. */
void results_on_cross(void (*fn)(int slot, int point, double et, float into, int lap));
/* A pit stop or a return to the garage. */
void results_pit(int slot);
/* The driver changes of a car in the session (sub_47F770): <NumDriverChanges>, written when not 0. */
void results_driver_changes(int slot, int n);
/* The drivers of a car (the vehicle's names, the first the one it starts with) and the one at the wheel now (sub_47F770);
   each lap ended at the line keeps the driver of that moment, for the results' <Swap> (sub_48C600). */
void results_drivers(int slot, const char (*names)[64], int n, int cur);
/* 1 when the car's entry already holds these drivers, the first at the wheel (or when the session lists no such car:
   nothing to give); 0 otherwise. */
int results_drivers_same(int slot, const char (*names)[64], int n);
/* A line of the session's stream other than a timing point: kind "Score", "Penalty" or "Incident", et the session
   clock's double (the game writes dbl_9D5C80 itself, sub_486760), the text as the game logs it (escaped here). */
void results_stream(const char *kind, double et, const char *text);
/* The car's lap entries so far (for the monitor's lap view): number, start (< 0 unknown), time (< 0 none), sectors. */
typedef struct ResultsLap {
    float et, time, s1, s2, fuel;
    short place;
    char pit;
    signed char driver; /* the driver at the wheel when the lap ended (results_drivers) */
    unsigned ctl; /* the lap's control and aids word (spec_controle_ia 3.4) | RESULTS_CTL_SET; 0 when not given */
} ResultsLap;
#define RESULTS_CTL_SET 0x80000000u
/* The control and aids word of the lap the car just ended at the line (results_cross point 0): bit 0 the AI drove, bit 1
   the player drove, the aids' highest levels (race.c). The car's ControlAndAids then follow its laps (sub_48C600). */
void results_lap_control(int slot, unsigned word);
/* The car's laps that have no word yet given one (step 5: the laps its driver drove before the server's AI held his car,
   docs/MULTIPLAYER.md; the port's, the game's server unloads a departed driver's car). */
void results_lap_control_fill(int slot, unsigned word);
int results_laps(int slot, const ResultsLap **laps);
/* The car's number (its VEH's Number), "" when the session does not list it (the menu themes' standings). */
const char *results_car_number(int slot);

/* A car's final state, in the session's order. */
typedef struct ResultsDriver {
    int slot;
    int position, class_position;
    int grid, class_grid;        /* race only, 0 otherwise */
    int laps, status, dnf_why;   /* status: 0 none, 1 finished, 2 DNF, 3 DQ */
    float best, finish_t;
    float points, class_points;  /* <Points>, <ClassPoints> (season.h season_points) */
    char aids[192];              /* ControlAndAids text: "PlayerControl,TC=1,...", "AIControl" */
} ResultsDriver;
/* The session closes (Next Session, restart, the race restarted from the monitor before the green, leaving the
   track): Stream, MostLapsCompleted and a Driver per car. With a clock of 5 s or less nothing is kept or written.
   Otherwise BatchTemplate<S>.ini is written and, with Multi-session Results 0, the session's file. Returns 1 when a
   file was written. */
int results_session_close(const ResultsDriver *d, int n, float clock);
/* The weekend is left: with Multi-session Results 1 its single file (every session closed so far). */
void results_weekend_close(void);
/* The last file written ("" none) for the test log. */
const char *results_last_file(void);
