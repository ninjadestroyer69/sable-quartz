/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"

/* Car Tool's list of the cars (carlist.c; PORTING "Car Tool (the port's own)"): every car of the copy, its mods'
   archives and folders included, as the launcher's lists show them (orf_cars.h's rule, read here from the game's own
   catalogue and series): a car is one HDV, every VEH that drives it; its series are the installed rFm files (but those
   whose Vehicle Filter takes every vehicle, "*") whose Vehicle Filter one of its vehicles passes (its Classes, rfm.c's
   rule) under the rFm's VehiclesDir; sorted by its first folder under VehiclesDir, its second, then its name, without
   case. Each with the vehicle Car Tool loads: one that the first of its series takes (a car of no series: one that a
   series taking every vehicle takes, else its first). */

#define CARLIST_MODS 32

typedef struct CarToolCar {
    char name[128];       /* the HDV's name without its extension */
    char example[160];    /* one of its vehicles (Description, else Team), as the list shows it beside the name */
    char folder[128];     /* its first folder under VehiclesDir (a car of no series is listed under it) */
    char second[128];     /* its second one (the sort) */
    char hdv[PATH_CAP];   /* its HDV under the game's folder ("GameData\Vehicles\...") */
    char veh[PATH_CAP];   /* the vehicle Car Tool loads: its VEH, full path */
    char vdir[PATH_CAP];  /* the VehiclesDir its files are looked for under, full path */
    char rfm[64];         /* the series it is loaded under: its rFm file name ("" none takes it) */
    unsigned in_mod;      /* bit m: one of its vehicles is in series m of the list */
    int vehicles;
} CarToolCar;

typedef struct CarList {
    CarToolCar *car;
    int n;
    char mod[CARLIST_MODS][80]; /* the series, by their Mod Name */
    int nmods;
} CarList;

/* The list read from the game's catalogue and series (apps.c): 1 done. */
int carlist_build(CarList *l);
void carlist_free(CarList *l);
