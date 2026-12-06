/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "season.h"

#include "common.h"
#include "fsutil.h"
#include "lang.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---------- the game's text files as trees (sub_5BE880's lookup) ----------
   A line "Name = Value" or "Name" is a node; a "{" makes the node before it a parent until its "}"; "//" starts a
   comment. Names and values are trimmed; the lookup compares names without case. */
typedef struct GNode {
    char *name, *value;
    int parent, child, last, next;
} GNode;

typedef struct GTree {
    GNode *n;
    int count, cap;
    char path[PATH_CAP];
    char *text;
} GTree;

static GTree g_rfm, g_gdb;
static char g_season_name[128];

static void tree_free(GTree *t) {
    free(t->n);
    free(t->text);
    memset(t, 0, sizeof(*t));
}

static int tree_add(GTree *t, int parent, char *name, char *value) {
    GNode *n;
    if (t->count >= t->cap) {
        t->cap = t->cap ? t->cap * 2 : 256;
        t->n = xrealloc(t->n, (size_t)t->cap * sizeof(GNode));
    }
    n = &t->n[t->count];
    n->name = name;
    n->value = value;
    n->parent = parent;
    n->child = n->last = n->next = -1;
    if (parent >= 0) {
        if (t->n[parent].last >= 0) t->n[t->n[parent].last].next = t->count;
        else t->n[parent].child = t->count;
        t->n[parent].last = t->count;
    }
    return t->count++;
}

static char *trim_in_place(char *s) {
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

static void tree_load(GTree *t, const char *path) {
    uint8_t *data = 0;
    size_t size = 0;
    char *p;
    int parent = -1, last = -1;
    tree_free(t);
    str_copy(t->path, sizeof(t->path), path ? path : "");
    if (!path || !path[0] || !read_file(path, &data, &size) || !data) return;
    t->text = xmalloc(size + 1);
    memcpy(t->text, data, size);
    t->text[size] = 0;
    free(data);
    for (p = t->text; p && *p;) {
        char *nl = strchr(p, '\n'), *line, *c, *eq;
        int quoted = 0;
        if (nl) *nl = 0;
        for (c = p; *c; c++) {
            if (*c == '"') quoted = !quoted;
            else if (!quoted && c[0] == '/' && c[1] == '/') {
                *c = 0;
                break;
            }
        }
        line = trim_in_place(p);
        while (*line) {
            if (*line == '{') {
                if (last >= 0) parent = last;
                last = -1;
                line = trim_in_place(line + 1);
                continue;
            }
            if (*line == '}') {
                last = parent;
                parent = parent >= 0 ? t->n[parent].parent : -1;
                line = trim_in_place(line + 1);
                continue;
            }
            {
                /* A node, up to a brace on the same line (handled at the next turn). */
                char *brace = line, keep;
                int q = 0;
                for (; *brace; brace++) {
                    if (*brace == '"') q = !q;
                    else if (!q && (*brace == '{' || *brace == '}')) break;
                }
                keep = *brace;
                *brace = 0;
                eq = strchr(line, '=');
                if (eq) {
                    *eq = 0;
                    last = tree_add(t, parent, trim_in_place(line), trim_in_place(eq + 1));
                } else {
                    last = tree_add(t, parent, trim_in_place(line), 0);
                }
                if (!keep) break;
                *brace = keep;
                line = brace;
            }
        }
        p = nl ? nl + 1 : 0;
    }
}

static int tree_child(const GTree *t, int parent, const char *name) {
    int i = parent >= 0 ? t->n[parent].child : -1;
    if (parent < 0) {
        for (i = 0; i < t->count; i++) {
            if (t->n[i].parent < 0 && strcasecmp(t->n[i].name, name) == 0) return i;
        }
        return -1;
    }
    for (; i >= 0; i = t->n[i].next) {
        if (strcasecmp(t->n[i].name, name) == 0) return i;
    }
    return -1;
}

/* The GDB's event block: its first top-level node that has children. */
static int gdb_event(void) {
    int i;
    for (i = 0; i < g_gdb.count; i++) {
        if (g_gdb.n[i].parent < 0 && g_gdb.n[i].child >= 0) return i;
    }
    return -1;
}

/* The season's block of the rFm: the first "Season" at its root whose value is the season's name, without case. */
static int rfm_season_block(void) {
    int i;
    if (!g_season_name[0]) return -1;
    for (i = 0; i < g_rfm.count; i++) {
        if (g_rfm.n[i].parent < 0 && strcasecmp(g_rfm.n[i].name, "Season") == 0 && g_rfm.n[i].value &&
            strcasecmp(g_rfm.n[i].value, g_season_name) == 0)
            return i;
    }
    return -1;
}

void season_lookup_set(const char *rfm_path, const char *gdb_path, const char *season_name) {
    if (strcmp(g_rfm.path, rfm_path ? rfm_path : "") != 0) tree_load(&g_rfm, rfm_path);
    if (strcmp(g_gdb.path, gdb_path ? gdb_path : "") != 0) tree_load(&g_gdb, gdb_path);
    str_copy(g_season_name, sizeof(g_season_name), season_name ? season_name : "");
}

/* sub_5BE880: the event's block, the season's, the rFm's root. tree: 0 the GDB, 1 the rFm. */
static int lookup(const char *name, int *tree) {
    int ev = gdb_event(), sb, i;
    if (ev >= 0 && (i = tree_child(&g_gdb, ev, name)) >= 0) {
        *tree = 0;
        return i;
    }
    sb = rfm_season_block();
    if (sb >= 0 && (i = tree_child(&g_rfm, sb, name)) >= 0) {
        *tree = 1;
        return i;
    }
    i = tree_child(&g_rfm, -1, name);
    *tree = 1;
    return i;
}

const char *season_key(const char *key) {
    int tree, i = lookup(key, &tree);
    const GTree *t = tree ? &g_rfm : &g_gdb;
    return i >= 0 && t->n[i].value ? t->n[i].value : 0;
}

/* A section is encoded as (tree << 30) | node. */
int season_section(const char *name) {
    int tree, i = lookup(name, &tree);
    if (i < 0) return -1;
    return (tree << 30) | i;
}

int season_gdb_section(const char *name) {
    int ev = gdb_event(), i = ev >= 0 ? tree_child(&g_gdb, ev, name) : -1;
    return i;
}

/* sub_476CD0 without a section (sub_476C70(0)): a key of the current event's block only, as text; 0 when none. */
const char *season_gdb_key(const char *name) {
    int i = season_gdb_section(name);
    return i >= 0 && g_gdb.n[i].value ? g_gdb.n[i].value : 0;
}

static const GNode *section_child(int section, int k) {
    const GTree *t;
    int i, n = 0;
    if (section < 0) return 0;
    t = (section >> 30) ? &g_rfm : &g_gdb;
    i = section & 0x3FFFFFFF;
    if (i >= t->count) return 0;
    for (i = t->n[i].child; i >= 0; i = t->n[i].next, n++) {
        if (n == k) return &t->n[i];
    }
    return 0;
}

const char *season_child_name(int section, int i) {
    const GNode *c = section_child(section, i);
    return c ? c->name : "";
}

const char *season_child_value(int section, int i) {
    const GNode *c = section_child(section, i);
    return c && c->value ? c->value : "";
}

static int section_count(int section) {
    int n = 0;
    while (section_child(section, n)) n++;
    return n;
}

int season_race_count(void) {
    int s = season_section("SceneOrder");
    return s < 0 ? 0 : section_count(s);
}

const char *season_race_event(int r) {
    int s = season_section("SceneOrder");
    return s < 0 || r < 0 ? "" : season_child_name(s, r);
}

/* ---------- points (sub_46EAA0, sub_46EA10) ---------- */

static float other_scoring(const char *key) {
    int s = season_section("OtherScoringInfo"), n, k;
    if (s < 0) return 0;
    n = section_count(s);
    for (k = 0; k < n; k++) {
        if (strcasecmp(season_child_name(s, k), key) == 0) return (float)atof(season_child_value(s, k));
    }
    return 0;
}

/* The minimum of laps (sub_46EA10): Min Lap Percentage (60) of the laps of the car at the first place (the second's
   when that slot is empty), less by the root of the power ratio for a slower car; at least 1. */
static int min_laps(const SeasonCar *cars, int n, int i) {
    const char *v = season_key("Min Lap Percentage");
    float pct = (v ? (float)atof(v) : 60.0f) / 100.0f, L = 0;
    int k, lead = -1;
    for (k = 0; k < n && lead < 0; k++) {
        if (cars[k].place == 1) lead = k;
    }
    for (k = 0; k < n && lead < 0; k++) {
        if (cars[k].place == 2) lead = k;
    }
    if (lead >= 0) {
        L = (float)cars[lead].laps;
        if (cars[i].power > 0 && cars[lead].power > 0 && cars[i].power < cars[lead].power) L *= sqrtf(cars[i].power / cars[lead].power);
    }
    k = (int)(L * pct);
    return k < 1 ? 1 : k;
}

float season_points(const SeasonCar *cars, int n, int i, int kind, int by_class) {
    const SeasonCar *c = &cars[i];
    int place = by_class ? c->class_place : c->place;
    float pts = 0, v;
    int s, k;
    if (i < 0 || i >= n) return 0;
    if (kind == 5) return place == 1 ? other_scoring("PolePosition") : 0;
    if (kind != 7) return 0;
    if (c->status == 3) return 0;
    s = season_section("SeasonScoringInfo");
    if (s >= 0 && c->laps >= min_laps(cars, n, i)) {
        /* The line of the place's rank; the keys' names do not count. */
        int row = place - 1 < 0 ? 0 : place - 1;
        if (section_child(s, row)) pts = (float)atof(season_child_value(s, row));
    }
    if (season_section("OtherScoringInfo") >= 0) {
        if ((v = other_scoring("MostLapsLead")) != 0) {
            /* The car with the most laps led; ties: the first; nobody led: the first car (0 > -1). */
            int best = -1, most = -1;
            for (k = 0; k < n; k++) {
                if (cars[k].place <= 0) continue;
                if (cars[k].laps_led > most) {
                    most = cars[k].laps_led;
                    best = k;
                }
            }
            if (best == i) pts += v;
        }
        if ((v = other_scoring("AnyLapsLead")) != 0 && c->laps_led > 0) pts += v;
        if ((v = other_scoring("FastestLap")) != 0 && c->best > 0) {
            int faster = 0;
            for (k = 0; k < n && !faster; k++) {
                if (cars[k].place <= 0 || !(cars[k].best > 0) || !(cars[k].best < c->best)) continue;
                if (by_class && strcasecmp(cars[k].cls, c->cls) != 0) continue;
                faster = 1;
            }
            if (!faster) pts += v;
        }
    }
    return pts;
}

/* ---------- the season ---------- */

static void entry_carry(CareerSeason *s, SeasonEntry *e, int kind, const SeasonCar *car, float pts) {
    int race = s->current_race;
    if (kind == 5) {
        e->cur_grid = car->place - 1;
        if (car->place == 1) e->poles++;
        e->points += pts;
    } else if (kind == 7) {
        if (race >= 0 && race < SEASON_RACES) {
            e->finish_pos[race] = car->place;
            e->finish_pts[race] = pts;
        }
        e->points += pts;
        e->cur_grid = e->orig_grid;
    }
}

int season_carry(CareerSeason *s, int kind, const SeasonCar *cars, int n, const int *car_of_entry) {
    int e, k;
    if (!s || !s->entry || s->race_over) return 0;
    /* The player's entry (active or not), then each active opponent. */
    for (k = -1; k < SEASON_PLAYER; k++) {
        int idx = k < 0 ? SEASON_PLAYER : k, c;
        SeasonEntry *en = &s->entry[idx];
        if (k >= 0 && !en->active) continue;
        c = car_of_entry[idx];
        if (c < 0 || c >= n || cars[c].place <= 0) continue;
        entry_carry(s, en, kind, &cars[c], season_points(cars, n, c, kind, 0));
    }
    if (s->race_session == 7) {
        for (e = 0; e < SEASON_ENTRIES; e++) {
            SeasonEntry *a = &s->entry[e];
            int more = 0;
            if (!a->active) continue;
            for (k = 0; k < SEASON_ENTRIES; k++) {
                if (k != e && s->entry[k].active && s->entry[k].points > a->points) more++;
            }
            a->points_pos = more;
        }
    }
    s->race_over = 1;
    return 1;
}

void season_advance(CareerSeason *s, int races, int (*carry)(CareerSeason *s, void *ctx), void *ctx) {
    if (!s) return;
    if (s->race_session >= 1 && s->race_session <= 6) {
        s->race_session++;
        s->race_over = 0;
        return;
    }
    if (!s->race_over && carry) carry(s, ctx);
    if (s->race_over) {
        s->current_race++;
        if (s->current_race >= races) s->status = 3;
        s->race_session = 1;
        s->race_over = 0;
    }
}

int season_standings(const CareerSeason *s, const char *(*team)(const char *veh_file, void *ctx), void *ctx, char (*rows)[200], int cap) {
    int a, i, n = 0, out = 0;
    char (*tmp)[200];
    unsigned char *used;
    if (!s || !s->entry || cap <= 0) return 0;
    a = career_season_opponents(s);
    tmp = xmalloc((size_t)(a + 1) * sizeof(*tmp));
    for (i = 0; i <= a; i++) {
        const SeasonEntry *e = i == 0 ? &s->entry[SEASON_PLAYER] : &s->entry[i - 1];
        char tm[32], pts[48], line[200];
        int k, dup = 0;
        str_copy(tm, sizeof(tm), team ? team(e->veh_file, ctx) : "");
        career_number(e->points, 1, pts, sizeof(pts));
        snprintf(line, sizeof(line), "%s\t%s\t%s", e->name, tm, pts);
        for (k = 0; k < n && !dup; k++) dup = strcasecmp(tmp[k], line) == 0;
        if (!dup) str_copy(tmp[n++], sizeof(tmp[0]), line);
    }
    /* Each turn takes the row with the largest third column read by atol, the first on ties. */
    used = xmalloc((size_t)(n > 0 ? n : 1));
    memset(used, 0, (size_t)(n > 0 ? n : 1));
    for (; out < n && out < cap; out++) {
        int best = -1;
        long bv = 0;
        for (i = 0; i < n; i++) {
            const char *third;
            long v;
            if (used[i]) continue;
            third = strchr(tmp[i], '\t');
            third = third ? strchr(third + 1, '\t') : 0;
            v = third ? atol(third + 1) : 0;
            if (best < 0 || v > bv) {
                best = i;
                bv = v;
            }
        }
        used[best] = 1;
        str_copy(rows[out], sizeof(rows[0]), tmp[best]);
    }
    free(used);
    free(tmp);
    return out;
}

void season_status(const CareerSeason *s, char *out, size_t cap) {
    int races = season_race_count();
    /* Each text through the dictionary (sub_4C8EB0; spec_langue 2.2). */
    str_copy(out, cap, lang_tr("N/A"));
    if (!s) return;
    if (s->status == 3) {
        str_copy(out, cap, lang_tr("Finished"));
    } else if ((s->status == 1 || s->status == 2) && races > 0) {
        if (s->current_race <= 0 && s->race_session == 1) str_copy(out, cap, lang_tr("Not Started"));
        else snprintf(out, cap, "%d / %d %s", s->current_race, races, lang_tr("Races Completed"));
    }
}

static int contains_ci(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (!n) return 1;
    for (; *hay; hay++) {
        if (strncasecmp(hay, needle, n) == 0) return 1;
    }
    return 0;
}

/* sub_46E5E0: the points of the entries (player then the active opponents' range) whose team contains the name. */
static float team_points(const CareerSeason *s, const char *name, const char *(*team)(const char *, void *), void *ctx) {
    int a = career_season_opponents(s), i;
    float p = 0;
    for (i = 0; i <= a; i++) {
        const SeasonEntry *e = i == 0 ? &s->entry[SEASON_PLAYER] : &s->entry[i - 1];
        if (contains_ci(team ? team(e->veh_file, ctx) : "", name)) p += e->points;
    }
    return p;
}

int season_constructor_position(const CareerSeason *s, const char *team_name, const char *(*team)(const char *veh_file, void *ctx), void *ctx) {
    int a, i, k, pos = 1;
    float mine;
    if (!s || !s->entry) return 0;
    a = career_season_opponents(s);
    mine = team_points(s, team_name, team, ctx);
    /* Each other team (by its name, without case) counted once. */
    for (i = 0; i <= a; i++) {
        const SeasonEntry *e = i == 0 ? &s->entry[SEASON_PLAYER] : &s->entry[i - 1];
        char ti[64];
        int seen = 0;
        str_copy(ti, sizeof(ti), team ? team(e->veh_file, ctx) : "");
        if (strcasecmp(ti, team_name) == 0) continue;
        for (k = 0; k < i && !seen; k++) {
            const SeasonEntry *f = k == 0 ? &s->entry[SEASON_PLAYER] : &s->entry[k - 1];
            seen = strcasecmp(team ? team(f->veh_file, ctx) : "", ti) == 0;
        }
        if (!seen && team_points(s, ti, team, ctx) > mine) pos++;
    }
    return pos;
}
