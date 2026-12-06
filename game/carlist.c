/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Car Tool's list of the cars (carlist.h): the launcher's rule (orf_cars.c, the cars as its lists show them) read from
   the game's catalogue (content.h: every VEH of the copy, its mods' archives and folders included as modfs.c shows
   them) and its series (rfm.h). */
#include "carlist.h"

#include "apps.h"
#include "content.h"
#include "fsutil.h"
#include "rfm.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the rest of path under dir (either separator, no case), 0 when it is not under it */
static const char *under(const char *path, const char *dir) {
    size_t n = strlen(dir), i;
    if (!n) return 0;
    while (n > 0 && (dir[n - 1] == '\\' || dir[n - 1] == '/')) n--;
    for (i = 0; i < n; i++) {
        int a = (unsigned char)path[i], b = (unsigned char)dir[i];
        if (a == '/') a = '\\';
        if (b == '/') b = '\\';
        if (tolower(a) != tolower(b)) return 0;
    }
    if (path[n] == 0) return path + n;
    if (path[n] != '\\' && path[n] != '/') return 0;
    while (path[n] == '\\' || path[n] == '/') n++;
    return path + n;
}

static void base_name(const char *path, char *out, size_t cap) {
    const char *b = path, *s;
    char *dot;
    for (s = path; *s; s++) {
        if (*s == '/' || *s == '\\') b = s + 1;
    }
    str_copy(out, cap, b);
    dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
}

/* a folder of the game named relative to its root ("GameData\Vehicles\"), full */
static void game_dir(const char *root, const char *rel, char *out, size_t cap) {
    char r[PATH_CAP];
    size_t n;
    str_copy(r, sizeof(r), rel);
    n = strlen(r);
    while (n > 0 && (r[n - 1] == '\\' || r[n - 1] == '/')) r[--n] = 0;
    if (!resolve_from(root, r, out, cap)) snprintf(out, cap, "%s/%s", root, r);
}

typedef struct Series {
    const Rfm *rfm;
    char vdir[PATH_CAP];
    int all; /* its filter takes every vehicle ("*") */
} Series;

static int cmp_car(const void *a, const void *b) {
    const CarToolCar *x = a, *y = b;
    int r = strcasecmp(x->folder, y->folder);
    if (!r) r = strcasecmp(x->second, y->second);
    if (!r) r = strcasecmp(x->name, y->name);
    return r;
}

static int filter_all(const char *f) {
    while (*f == ' ' || *f == '\t') f++;
    if (*f != '*') return 0;
    for (f++; *f == ' ' || *f == '\t'; f++) {
    }
    return !*f;
}

int carlist_build(CarList *l) {
    const Catalog *cat = apps_catalog();
    const RfmList *rl = apps_rfm_list();
    const char *root = apps_root();
    Series *ser;
    int nser = 0, i, cap = 0, last = -1;
    char base[PATH_CAP], rel[PATH_CAP];
    int *pick_m; /* the series a car's loaded vehicle was taken for (CARLIST_MODS: one taking every vehicle, -1 none) */
    memset(l, 0, sizeof(*l));
    if (!cat || !rl || !root) return 0;
    rfm_config_ini_value(root, "VehiclesDir", "GameData\\Vehicles\\", rel, sizeof(rel));
    game_dir(root, rel, base, sizeof(base));
    ser = calloc((size_t)rl->count + 1, sizeof(*ser));
    if (!ser) return 0;
    /* the series of the list (Mod Name, a filter that does not take every vehicle), then those that take every one */
    for (i = 0; i < rl->count; i++) {
        const Rfm *r = &rl->items[i];
        Series *s = &ser[nser];
        if (!r->vehicle_filter[0]) continue;
        s->rfm = r;
        s->all = filter_all(r->vehicle_filter);
        if (r->vehicles_dir[0]) game_dir(root, r->vehicles_dir, s->vdir, sizeof(s->vdir));
        else str_copy(s->vdir, sizeof(s->vdir), base);
        if (!s->all) {
            if (l->nmods >= CARLIST_MODS) continue;
            str_copy(l->mod[l->nmods], sizeof(l->mod[0]), r->name[0] ? r->name : r->file);
            l->nmods++;
        }
        nser++;
    }
    pick_m = 0;
    fs_cache_begin();
    for (i = 0; i < cat->vehicle_count; i++) {
        const CatalogItem *v = &cat->vehicles[i];
        const char *hname = content_field(v, "HDVehicle"), *vdir = base, *in;
        char dir[PATH_CAP], hdv[PATH_CAP], hrel[PATH_CAP];
        CarToolCar *c = 0;
        int k, mi;
        if (!hname || !hname[0]) continue;
        /* its VehiclesDir: the longest of the copy's and its series' that holds it */
        for (k = 0; k < nser; k++) {
            if (under(v->path, ser[k].vdir) && strlen(ser[k].vdir) > strlen(vdir)) vdir = ser[k].vdir;
        }
        if (!under(v->path, vdir)) continue;
        parent_of(v->path, dir, sizeof(dir));
        if (!veh_ref_find(dir, vdir, hname, ".hdv", hdv, sizeof(hdv))) continue;
        in = under(hdv, root);
        str_copy(hrel, sizeof(hrel), in ? in : hdv);
        for (k = 0; hrel[k]; k++) {
            if (hrel[k] == '/') hrel[k] = '\\';
        }
        /* its car: the vehicles of a folder come together, the last one first */
        if (last >= 0 && strcasecmp(l->car[last].hdv, hrel) == 0) c = &l->car[last];
        for (k = 0; !c && k < l->n; k++) {
            if (strcasecmp(l->car[k].hdv, hrel) == 0) c = &l->car[k];
        }
        if (!c) {
            const char *f = under(hdv, base), *ex;
            if (l->n == cap) {
                int nc = cap ? cap * 2 : 256;
                CarToolCar *p = realloc(l->car, (size_t)nc * sizeof(*p));
                int *q;
                if (p) l->car = p;
                q = p ? realloc(pick_m, (size_t)nc * sizeof(*q)) : 0;
                if (q) pick_m = q;
                if (!p || !q) break;
                cap = nc;
            }
            c = &l->car[l->n];
            memset(c, 0, sizeof(*c));
            pick_m[l->n] = -1;
            str_copy(c->hdv, sizeof(c->hdv), hrel);
            base_name(hdv, c->name, sizeof(c->name));
            /* its folders under VehiclesDir: the first (its group when no series takes it), the second */
            if (f) {
                const char *b = f, *e = strpbrk(b, "\\/");
                if (e) {
                    snprintf(c->folder, sizeof(c->folder), "%.*s", (int)(e - b), b);
                    b = e + 1;
                    e = strpbrk(b, "\\/");
                    if (e) snprintf(c->second, sizeof(c->second), "%.*s", (int)(e - b), b);
                }
            }
            if (!c->folder[0]) base_name(base, c->folder, sizeof(c->folder));
            ex = content_field(v, "Description");
            if (!ex || !ex[0]) ex = v->team;
            str_copy(c->example, sizeof(c->example), ex ? ex : "");
            str_copy(c->veh, sizeof(c->veh), v->path);
            str_copy(c->vdir, sizeof(c->vdir), vdir);
            last = l->n++;
        } else {
            last = (int)(c - l->car);
        }
        c->vehicles++;
        /* its series; the vehicle it is loaded by: one of the first series that takes one, else of a series taking every
           vehicle */
        for (k = 0, mi = 0; k < nser; k++) {
            const Series *s = &ser[k];
            int takes = under(v->path, s->vdir) && rfm_filter_match(s->rfm->vehicle_filter, v->classes ? v->classes : "");
            int rank = s->all ? CARLIST_MODS : mi;
            if (takes && !s->all && mi < 32) c->in_mod |= 1u << mi;
            if (takes && (pick_m[last] < 0 || rank < pick_m[last])) {
                pick_m[last] = rank;
                str_copy(c->rfm, sizeof(c->rfm), s->rfm->file);
                str_copy(c->veh, sizeof(c->veh), v->path);
                str_copy(c->vdir, sizeof(c->vdir), vdir);
            }
            if (!s->all) mi++;
        }
    }
    fs_cache_end();
    free(pick_m);
    free(ser);
    if (l->n > 1) qsort(l->car, (size_t)l->n, sizeof(*l->car), cmp_car);
    return 1;
}

void carlist_free(CarList *l) {
    free(l->car);
    memset(l, 0, sizeof(*l));
}
