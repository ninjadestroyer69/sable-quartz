/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The cars as a tree (cartree.h): the list the launcher's steering per car and Car Tool share. */
#include "cartree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MIDDOT " \xC2\xB7 "

static void copy(char *dst, size_t cap, const char *src) {
    size_t n = src ? strlen(src) : 0;
    if (!cap) return;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = 0;
}

static int node_add(CarTree *t, int kind, int parent, int car, const char *text) {
    CarNode *p = realloc(t->node, (size_t)(t->n + 1) * sizeof(*p));
    CarNode *n;
    if (!p) return -1;
    t->node = p;
    n = &t->node[t->n];
    memset(n, 0, sizeof(*n));
    n->kind = kind;
    n->parent = parent;
    n->depth = parent >= 0 ? t->node[parent].depth + 1 : 0;
    n->car = car;
    copy(n->text, sizeof(n->text), text);
    return t->n++;
}

static void car_node(CarTree *t, int parent, int c) {
    char x[200];
    const CarTreeCar *car = &t->car[c];
    if (car->example && car->example[0] && strcasecmp(car->example, car->name) != 0) snprintf(x, sizeof(x), "%s" MIDDOT "%s", car->name, car->example);
    else copy(x, sizeof(x), car->name);
    node_add(t, 1, parent, c, x);
}

int ct_contains(const char *hay, const char *needle) {
    size_t n = strlen(needle), i;
    for (i = 0; hay[i]; i++) {
        if (strncasecmp(hay + i, needle, n) == 0) return 1;
    }
    return !n;
}

static void search_apply(CarTree *t) {
    int i;
    for (i = 0; i < t->n; i++) t->node[i].hidden = t->search[0] != 0;
    if (!t->search[0]) return;
    for (i = 0; i < t->n; i++) {
        CarNode *n = &t->node[i];
        int match = ct_contains(n->text, t->search) || (n->kind == 1 && t->car[n->car].hdv && ct_contains(t->car[n->car].hdv, t->search));
        if (match) {
            int p, k;
            n->hidden = 0;
            for (p = n->parent; p >= 0; p = t->node[p].parent) {
                t->node[p].hidden = 0;
                t->node[p].expanded = 1;
            }
            if (n->kind == 0) {
                for (k = i + 1; k < t->n && t->node[k].depth > n->depth; k++) t->node[k].hidden = 0;
            }
        }
    }
}

static void visible_build(CarTree *t) {
    int i;
    free(t->vis);
    t->vis = malloc((size_t)(t->n + 1) * sizeof(int));
    t->nvis = 0;
    if (!t->vis) return;
    for (i = 0; i < t->n; i++) {
        int p, shown = !t->node[i].hidden;
        for (p = t->node[i].parent; p >= 0 && shown; p = t->node[p].parent) shown = t->node[p].expanded && !t->node[p].hidden;
        if (shown) t->vis[t->nvis++] = i;
    }
}

void ct_build(CarTree *t, const char *const *mod, int nmods, const CarTreeCar *car, int n, const char *other) {
    int m, c;
    free(t->car);
    t->car = n > 0 ? malloc((size_t)n * sizeof(*car)) : 0;
    t->ncars = t->car ? n : 0;
    if (t->car) memcpy(t->car, car, (size_t)n * sizeof(*car));
    t->n = 0;
    t->sel = -1;
    for (m = 0; m < nmods && m < 32; m++) {
        int any = 0, h;
        for (c = 0; c < t->ncars; c++) any |= (t->car[c].in_mod >> m) & 1;
        if (!any) continue;
        h = node_add(t, 0, -1, -1, mod[m]);
        for (c = 0; c < t->ncars; c++) {
            if ((t->car[c].in_mod >> m) & 1) car_node(t, h, c);
        }
    }
    {
        int oth = -1, folder = -1;
        char last[128] = "";
        for (c = 0; c < t->ncars; c++) {
            const char *f = t->car[c].folder ? t->car[c].folder : "";
            if (t->car[c].in_mod) continue;
            if (oth < 0) oth = node_add(t, 0, -1, -1, other);
            if (folder < 0 || strcmp(last, f) != 0) {
                copy(last, sizeof(last), f);
                folder = node_add(t, 0, oth, -1, last);
            }
            car_node(t, folder, c);
        }
    }
    search_apply(t);
    visible_build(t);
}

int ct_search(CarTree *t, const char *search) {
    int i;
    if (!search || !strcmp(search, t->search)) return 0;
    copy(t->search, sizeof(t->search), search);
    for (i = 0; i < t->n; i++) t->node[i].expanded = 0;
    search_apply(t);
    visible_build(t);
    t->sel = -1;
    return 1;
}

int ct_has_children(const CarTree *t, int node) {
    return node + 1 < t->n && t->node[node + 1].parent == node;
}

void ct_expand(CarTree *t, int row) {
    if (row < 0 || row >= t->nvis || !ct_has_children(t, t->vis[row])) return;
    t->sel = t->vis[row];
    t->node[t->vis[row]].expanded ^= 1;
    visible_build(t);
}

void ct_select(CarTree *t, int row) {
    if (row >= 0 && row < t->nvis) t->sel = t->vis[row];
}

int ct_selected(const CarTree *t) {
    int i;
    for (i = 0; i < t->nvis; i++) {
        if (t->vis[i] == t->sel) return i;
    }
    return -1;
}

int ct_car(const CarTree *t) {
    return t->sel >= 0 && t->sel < t->n && t->node[t->sel].kind == 1 ? t->node[t->sel].car : -1;
}

void ct_select_car(CarTree *t, int car) {
    int i;
    for (i = 0; i < t->n; i++) {
        if (t->node[i].kind == 1 && t->node[i].car == car) {
            t->sel = i;
            return;
        }
    }
}

void ct_expand_all(CarTree *t) {
    int i;
    for (i = 0; i < t->n; i++) t->node[i].expanded = 1;
    visible_build(t);
}

void ct_free(CarTree *t) {
    free(t->node);
    free(t->vis);
    free(t->car);
    memset(t, 0, sizeof(*t));
    t->sel = -1;
}
