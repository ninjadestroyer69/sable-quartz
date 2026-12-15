/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "matreg.h"
#include "port.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game's generic materials (the table at 0x742990, spec_modeles_voiture 6.1), renamed after a car's load. */
static const char *const k_generic[] = {"WCCARBODY", "WCSPINNER", "WCWINDOW", "WCRIMS", "WCDRIVER", "WCARMS", "WCWING",
                                        "WCHELMET", "WCPITBODY", "WCPITHELMET", "WCLOLLIPOP", "WCREFUELER", "WCEXTRA0",
                                        "WCEXTRA1", "WCEXTRA2", "WCEXTRA3", "WCEXTRA4", "WCEXTRA5", "WCEXTRA6", "WCEXTRA7",
                                        "WCEXTRA8", "WCEXTRA9", "PITBOX"};

/* An entry: the name it is found by, the first definition read (its used stages only), the references. */
typedef struct Entry {
    char name[72];
    GmtMaterial *def; /* up to stages[stage_count] (the fields past the stages kept below) */
    int stage_count, base, level;
    int refs;
    int used; /* 0: a free place */
} Entry;

static Entry *g_e;
static int g_n, g_cap;
static unsigned g_gen = 1; /* bumped when the table is emptied: references of before are let go of nothing */
static unsigned g_taken; /* materials that took another GMT's definition */
static size_t g_bytes;
/* port tool: told of each material that takes another GMT's definition (its name, its own base map, the one drawn) */
static void (*g_note)(const char *name, const char *own, const char *drawn);

void matreg_note(void (*fn)(const char *name, const char *own, const char *drawn)) {
    g_note = fn;
}

#define ID_OF(i) ((int)(((g_gen & 0x3FFu) << 20) | (unsigned)((i) + 1)))

static size_t def_bytes(int stages) {
    return offsetof(GmtMaterial, stages) + (size_t)stages * sizeof(GmtStage);
}

/* A stage flagged 0x100: the material and its map take a suffix unique to the load (spec_modeles_voiture 4.8). */
static int unique_load(const GmtMaterial *m) {
    int s;
    for (s = 0; s < m->stage_count && s < GMT_MAX_STAGES; s++) {
        if (m->stages[s].flags & 0x100u) return 1;
    }
    return 0;
}

static int find(const char *name) {
    int i;
    for (i = 0; i < g_n; i++) {
        if (g_e[i].used && strcmp(g_e[i].name, name) == 0) return i;
    }
    return -1;
}

static void hold_add(MatRegHold *hold, int i) {
    if (!hold) return;
    if (hold->n >= hold->cap) {
        int cap = hold->cap ? hold->cap * 2 : 32;
        int *grown = realloc(hold->ids, (size_t)cap * sizeof(int));
        if (!grown) return;
        hold->ids = grown;
        hold->cap = cap;
    }
    hold->ids[hold->n++] = ID_OF(i);
    g_e[i].refs++;
}

static int add(const GmtMaterial *m) {
    int i, stages = m->stage_count < 0 ? 0 : m->stage_count > GMT_MAX_STAGES ? GMT_MAX_STAGES : m->stage_count;
    GmtMaterial *def = malloc(def_bytes(stages));
    if (!def) return -1;
    memcpy(def, m, def_bytes(stages));
    for (i = 0; i < g_n && g_e[i].used; i++) {
    }
    if (i == g_n) {
        if (g_n >= g_cap) {
            int cap = g_cap ? g_cap * 2 : 256;
            Entry *grown = realloc(g_e, (size_t)cap * sizeof(Entry));
            if (!grown) {
                free(def);
                return -1;
            }
            g_e = grown;
            g_cap = cap;
        }
        g_n++;
    }
    memset(&g_e[i], 0, sizeof(g_e[i]));
    snprintf(g_e[i].name, sizeof(g_e[i].name), "%s", m->name);
    g_e[i].def = def;
    g_e[i].stage_count = m->stage_count;
    g_e[i].base = m->base;
    g_e[i].level = m->level;
    g_e[i].used = 1;
    g_bytes += def_bytes(stages);
    return i;
}

static int is_generic_livery_mat(const char *name) {
    static const char *const k[] = {
        "wccarbody", "wcspinner", "wcwindow", "wcrims", "wcdriver", "wcarms", "wcwing", "wchelmet",
        "wcpitbody", "wcpithelmet", "wclollipop", "wcrefueler",
        "wcextra0", "wcextra1", "wcextra2", "wcextra3", "wcextra4", "wcextra5", "wcextra6", "wcextra7", "wcextra8", "wcextra9", 0};
    int i;
    for (i = 0; k[i]; i++) {
        if (strcasecmp(name, k[i]) == 0) return 1;
    }
    return 0;
}

int matreg_mesh(GmtMesh *mesh, MatRegHold *hold) {
    int k, taken = 0;
    if (!mesh) return 0;
    for (k = 0; k < mesh->material_count; k++) {
        GmtMaterial *m = &mesh->materials[k];
        int i;
        if (!m->name[0] || unique_load(m)) continue;
        i = find(m->name);
        if (i < 0) {
            /* The first material of its name: registered, drawn as read. */
            i = add(m);
            if (i >= 0) hold_add(hold, i);
            continue;
        }
        {
            /* Known already: the first definition replaces this one (sub_5D92A0 drops the one just read). */
            const Entry *e = &g_e[i];
            int stages = e->stage_count < 0 ? 0 : e->stage_count > GMT_MAX_STAGES ? GMT_MAX_STAGES : e->stage_count;
            /* Generic livery materials keep this car's own uv_set/stage definition when the GMT defines it,
               so a car doesn't inherit another car's mapping (multi-texture liveries). */
            if (is_generic_livery_mat(m->name) && m->uv_set != 0) {
                hold_add(hold, i);
                continue;
            }
            if (memcmp(m, e->def, def_bytes(stages)) != 0 || m->stage_count != e->stage_count || m->base != e->base ||
                m->level != e->level) {
                char own[sizeof(m->texture)];
                snprintf(own, sizeof(own), "%s", m->texture);
                memcpy(m, e->def, def_bytes(stages));
                m->stage_count = e->stage_count;
                m->base = e->base;
                m->level = e->level;
                taken++;
                g_taken++;
                if (g_note) g_note(m->name, own, m->texture);
            }
            hold_add(hold, i);
        }
    }
    return taken;
}

/* The materials whose image follows the compound (spec_objets_etat 3; sub_590CB0 looks them up by these names). */
static const char *const k_tread[] = {"TREAD", "TREADMED", "TREADLOW"};

void matreg_car_end(int tag) {
    size_t g;
    for (g = 0; g < sizeof(k_generic) / sizeof(k_generic[0]); g++) {
        int i = find(k_generic[g]);
        /* Renamed whoever registered it (sub_589120 looks the name up): no later load finds it again. */
        if (i >= 0) snprintf(g_e[i].name, sizeof(g_e[i].name), "%s#%03d", k_generic[g], tag);
    }
    /* ~Tread Per Car (port.h): the tread materials renamed the same way, so that the next car's own definition is
       registered (its own textures) instead of taking this one's. The game keeps them global by name. */
    for (g = 0; port_on(PORT_TREAD_PER_CAR) && g < sizeof(k_tread) / sizeof(k_tread[0]); g++) {
        int i = find(k_tread[g]);
        if (i >= 0) snprintf(g_e[i].name, sizeof(g_e[i].name), "%s#%03d", k_tread[g], tag);
    }
}

void matreg_release(MatRegHold *hold) {
    int k;
    if (!hold) return;
    for (k = 0; k < hold->n; k++) {
        unsigned id = (unsigned)hold->ids[k];
        int i = (int)(id & 0xFFFFFu) - 1;
        if ((id >> 20) != (g_gen & 0x3FFu) || i < 0 || i >= g_n || !g_e[i].used) continue;
        if (--g_e[i].refs <= 0) {
            int stages = g_e[i].stage_count < 0 ? 0 : g_e[i].stage_count > GMT_MAX_STAGES ? GMT_MAX_STAGES : g_e[i].stage_count;
            g_bytes -= def_bytes(stages);
            free(g_e[i].def);
            memset(&g_e[i], 0, sizeof(g_e[i]));
        }
    }
    free(hold->ids);
    hold->ids = 0;
    hold->n = hold->cap = 0;
    /* Nothing held any more: the table starts again (and so do the ids). */
    for (k = 0; k < g_n && !g_e[k].used; k++) {
    }
    if (k == g_n) {
        g_n = 0;
        g_gen++;
    }
}

void matreg_line(char *out, size_t cap) {
    int i, live = 0;
    for (i = 0; i < g_n; i++) live += g_e[i].used;
    snprintf(out, cap, "materials: %d registered by name (%u KiB), %u drawn with an earlier GMT's definition so far", live,
             (unsigned)(g_bytes / 1024u), g_taken);
}
