/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The cars as a tree: the one list of the cars of the launcher's steering per car (steer_manager.c, over its scan
   orf_cars.c) and of Car Tool's (cartool.c, over the game's catalogue: carlist.c). Each series with its cars (a car: its
   name, then one of its vehicles when it is another name), in the caller's order of the cars (both sort them by their
   first folder under VehiclesDir, their second, then their name, without case); the cars in no series under the
   caller's "Other cars (in no series)", by their first folder. The search keeps the rows whose text or HDV holds it (no
   case), with their groups open and a group's cars; the rows shown are those of open groups. Pure: no file, no text of
   its own (the caller gives the words in its language). */

/* A car as the tree takes it: the caller's strings, kept while the tree is. */
typedef struct CarTreeCar {
    const char *name;    /* the HDV's name without its extension */
    const char *example; /* one of its vehicles (Description or Team), "" none */
    const char *folder;  /* its first folder under VehiclesDir (a car in no series is listed under it) */
    const char *hdv;     /* its HDV (the search reads it) */
    unsigned in_mod;     /* bit m: one of its vehicles is in series m */
} CarTreeCar;

typedef struct CarNode {
    int kind; /* 0 a group, 1 a car */
    int parent, depth, car, expanded, hidden;
    char text[200];
} CarNode;

typedef struct CarTree {
    CarNode *node;
    int n;
    int *vis, nvis; /* the rows shown: their nodes */
    int sel;        /* the node chosen, -1 none */
    char search[200];
    CarTreeCar *car; /* the cars given (a copy of the array, their strings the caller's) */
    int ncars;
} CarTree;

#define CAR_TREE_INIT {0, 0, 0, 0, -1, "", 0, 0}

/* needle in hay, no case (an empty needle: 1) */
int ct_contains(const char *hay, const char *needle);
/* The tree of n cars (in their order) under nmods series named mod[m]; other: the group of the cars in no series. */
void ct_build(CarTree *t, const char *const *mod, int nmods, const CarTreeCar *car, int n, const char *other);
/* The search given (1 when it changed: the groups closed again, the search applied, nothing chosen). */
int ct_search(CarTree *t, const char *search);
int ct_has_children(const CarTree *t, int node);
void ct_expand(CarTree *t, int row); /* a group's row opened or closed (and chosen) */
void ct_select(CarTree *t, int row);
int ct_selected(const CarTree *t);   /* the row chosen, -1 */
int ct_car(const CarTree *t);        /* the car chosen, -1 */
void ct_select_car(CarTree *t, int car);
void ct_expand_all(CarTree *t); /* every group open (the tests' list) */
void ct_free(CarTree *t);
