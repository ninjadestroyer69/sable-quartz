/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "vehrefs.h"

#include "common.h"

#include <strings.h>

/* ---- the game's recursive listing ---- */

int vref_name_order(const char *a, const char *b) {
    const unsigned char *p = (const unsigned char *)a, *q = (const unsigned char *)b;
    for (;; p++, q++) {
        int x = *p, y = *q;
        if (x >= 'a' && x <= 'z') x -= 'a' - 'A';
        if (y >= 'a' && y <= 'z') y -= 'a' - 'A';
        if (x != y) return x - y;
        if (!x) break;
    }
    return strcmp(a, b);
}

typedef struct WalkEntry {
    const char *name;
    FsStamp stamp;
    int stamped;
} WalkEntry;

static int entry_order(const void *a, const void *b) {
    return vref_name_order(((const WalkEntry *)a)->name, ((const WalkEntry *)b)->name);
}

static void walk_dir(const char *dir, VrefVisit visit, void *ctx, int depth) {
    const char *names, *name;
    const unsigned char *is_dir;
    const FsStamp *stamps = 0;
    WalkEntry *subs, *files;
    char *block;
    size_t bytes = 0;
    int count = fs_listing_stamps(dir, &names, &is_dir, &stamps), i, nd = 0, nf = 0;
    if (count <= 0 || depth > 32) return;
    /* The listing's buffers are reused by the next call when the listings are not cached: the names are copied. */
    for (i = 0, name = names; i < count; i++, name += strlen(name) + 1) bytes += strlen(name) + 1;
    block = xmalloc(bytes);
    memcpy(block, names, bytes);
    subs = xmalloc((size_t)count * sizeof(WalkEntry));
    files = xmalloc((size_t)count * sizeof(WalkEntry));
    for (i = 0, name = block; i < count; i++, name += strlen(name) + 1) {
        WalkEntry *e;
        if (!name[0] || str_eq(name, ".") || str_eq(name, "..")) continue;
        e = is_dir[i] ? &subs[nd++] : &files[nf++];
        e->name = name;
        e->stamped = stamps != 0;
        if (stamps) e->stamp = stamps[i];
    }
    qsort(subs, (size_t)nd, sizeof(WalkEntry), entry_order);
    qsort(files, (size_t)nf, sizeof(WalkEntry), entry_order);
    for (i = 0; i < nd; i++) {
        char child[PATH_CAP];
        snprintf(child, sizeof(child), "%s/%s", dir, subs[i].name);
        walk_dir(child, visit, ctx, depth + 1);
    }
    for (i = 0; i < nf; i++) {
        char child[PATH_CAP];
        snprintf(child, sizeof(child), "%s/%s", dir, files[i].name);
        visit(ctx, child, files[i].name, files[i].stamped ? &files[i].stamp : 0);
    }
    free(subs);
    free(files);
    free(block);
}

void vref_walk(const char *root, VrefVisit visit, void *ctx) {
    if (root && root[0] && visit) walk_dir(root, visit, ctx, 0);
}

void vref_with_ext(const char *name, const char *ext, char *out, size_t cap) {
    if (!name) name = "";
    if (ext && ext[0] && name[0] && !strchr(name, '.')) snprintf(out, cap, "%s%s", name, ext);
    else snprintf(out, cap, "%s", name);
}

/* ---- VehiclesDir and the TBC registry ---- */

typedef struct VrefTbc {
    const char *path;
    char name[64];
} VrefTbc;

static VrefTbc *g_tbc;
static int g_tbc_n, g_tbc_cap;
static char g_vabs[PATH_CAP];

void vref_mod_begin(const char *vehicles_abs) {
    size_t n;
    str_copy(g_vabs, sizeof(g_vabs), vehicles_abs ? vehicles_abs : "");
    n = strlen(g_vabs);
    while (n > 1 && (g_vabs[n - 1] == '/' || g_vabs[n - 1] == '\\')) g_vabs[--n] = 0;
    g_tbc_n = 0;
}

void vref_tbc_add(const char *path) {
    const char *base = path, *p;
    VrefTbc *e;
    char *dot, *c;
    if (!path || !path[0]) return;
    for (p = path; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    if (g_tbc_n >= g_tbc_cap) {
        g_tbc_cap = g_tbc_cap ? g_tbc_cap * 2 : 256;
        g_tbc = xrealloc(g_tbc, (size_t)g_tbc_cap * sizeof(VrefTbc));
    }
    e = &g_tbc[g_tbc_n++];
    e->path = path;
    /* At most 63 characters, then cut at the last dot, upper case; two files of one name are both kept. */
    str_copy(e->name, sizeof(e->name), base);
    dot = strrchr(e->name, '.');
    if (dot) *dot = 0;
    for (c = e->name; *c; c++) {
        if (*c >= 'a' && *c <= 'z') *c = (char)(*c - ('a' - 'A'));
    }
}

const char *vref_vehicles_dir(void) {
    return g_vabs;
}

int vref_tbc_count(void) {
    return g_tbc_n;
}

int vref_tbc_find(const char *brand, char *out, size_t cap) {
    char want[160];
    char *dot;
    int i;
    str_copy(want, sizeof(want), brand ? brand : "");
    dot = strrchr(want, '.');
    if (dot && dot > want) *dot = 0;
    if (!want[0]) return 0;
    for (i = 0; i < g_tbc_n; i++) {
        if (strcasecmp(g_tbc[i].name, want) == 0) {
            str_copy(out, cap, g_tbc[i].path);
            return 1;
        }
    }
    return 0;
}

/* ---- the scan's references ---- */

static const struct {
    const char *key;
    const char *ext;
} k_hdv_keys[] = {
    {"DamageFile", ".INI"}, {"TireBrand", ".TBC"}, {"PhysicalModelFile", ".PM"},
    {"GearFile", ".INI"},   {"Normal", ".INI"},    {"RestrictorPlate", ".INI"},
};

static int blank(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

int vref_parse_names(int kind, const char *text, char *out, size_t cap) {
    const char *p = text;
    size_t used = 0;
    int count = 0;
    while (p && *p) {
        char line[512], name[300];
        char *s, *e, *eq, *c;
        const char *ext = 0;
        size_t n = 0;
        int quoted = 0, k;
        while (*p && *p != '\n') {
            if (n + 1 < sizeof(line)) line[n++] = *p;
            p++;
        }
        if (*p) p++;
        line[n] = 0;
        for (c = line; *c; c++) {
            if (*c == '"') {
                quoted = !quoted;
            } else if (!quoted && c[0] == '/' && c[1] == '/') {
                *c = 0;
                break;
            }
        }
        for (s = line; blank(*s); s++) {
        }
        for (e = s + strlen(s); e > s && blank(e[-1]); e--) {
        }
        *e = 0;
        eq = strchr(s, '=');
        if (!eq || !eq[1]) continue;
        *eq = 0;
        if (kind == VREF_HDV) {
            for (k = 0; k < (int)(sizeof(k_hdv_keys) / sizeof(k_hdv_keys[0])); k++) {
                if (strcasecmp(s, k_hdv_keys[k].key) == 0) ext = k_hdv_keys[k].ext;
            }
        } else if (kind == VREF_GEN && strcasecmp(s, "MASFile") == 0) {
            ext = ".MAS";
        }
        if (!ext) continue;
        vref_with_ext(eq + 1, ext, name, sizeof(name));
        n = strlen(name) + 1;
        if (used + n > cap) break;
        memcpy(out + used, name, n);
        used += n;
        count++;
    }
    return count;
}

int vref_read_names(int kind, const char *path, char *out, size_t cap) {
    uint8_t *data = 0;
    size_t size = 0;
    int n;
    if (!read_file(path, &data, &size)) return -1;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    n = vref_parse_names(kind, (const char *)data, out, cap);
    free(data);
    return n;
}

/* The characters a relative name adds to the folder it is found in ("/" before each of its parts). */
static size_t rel_span(const char *want) {
    size_t total = 0, seg = 0;
    const char *p;
    for (p = want;; p++) {
        if (!*p || *p == '/' || *p == '\\') {
            if (seg) total += seg + 1;
            seg = 0;
            if (!*p) break;
        } else {
            seg++;
        }
    }
    return total;
}

/* veh_ref_find, and the length of the folder the name was found in kept in *need when shorter. */
static int find_ref(const char *start, const char *vehicles_abs, const char *name, const char *ext, char *out, size_t cap, size_t *need) {
    char want[200];
    size_t span, len;
    vref_with_ext(name, ext, want, sizeof(want));
    if (!want[0] || !veh_ref_find(start, vehicles_abs, want, 0, out, cap)) return 0;
    span = rel_span(want);
    len = strlen(out);
    if (need && len >= span && len - span < *need) *need = len - span;
    return 1;
}

typedef struct VrefMemo {
    char *path;
    char *why;
    size_t need;
    int ok;
} VrefMemo;

static VrefMemo *g_memo;
static int g_memo_n, g_memo_cap;
static int *g_memo_slots; /* index + 1, 0 empty */
static int g_memo_slot_cap;
static int g_memo_kind[3];

static unsigned memo_hash(const char *s) {
    unsigned h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static void memo_rehash(int cap) {
    int i;
    free(g_memo_slots);
    g_memo_slots = xmalloc((size_t)cap * sizeof(int));
    memset(g_memo_slots, 0, (size_t)cap * sizeof(int));
    g_memo_slot_cap = cap;
    for (i = 0; i < g_memo_n; i++) {
        unsigned h = memo_hash(g_memo[i].path) & (unsigned)(cap - 1);
        while (g_memo_slots[h]) h = (h + 1) & (unsigned)(cap - 1);
        g_memo_slots[h] = i + 1;
    }
}

static VrefMemo *memo_find(const char *path) {
    unsigned h;
    if (!g_memo_slot_cap) return 0;
    h = memo_hash(path) & (unsigned)(g_memo_slot_cap - 1);
    while (g_memo_slots[h]) {
        VrefMemo *m = &g_memo[g_memo_slots[h] - 1];
        if (strcmp(m->path, path) == 0) return m;
        h = (h + 1) & (unsigned)(g_memo_slot_cap - 1);
    }
    return 0;
}

static VrefMemo *memo_add(const char *path, int ok, size_t need, const char *why) {
    VrefMemo *m;
    unsigned h;
    if ((g_memo_n + 1) * 2 > g_memo_slot_cap) memo_rehash(g_memo_slot_cap ? g_memo_slot_cap * 2 : 1024);
    if (g_memo_n >= g_memo_cap) {
        g_memo_cap = g_memo_cap ? g_memo_cap * 2 : 512;
        g_memo = xrealloc(g_memo, (size_t)g_memo_cap * sizeof(VrefMemo));
    }
    m = &g_memo[g_memo_n];
    m->path = xstrdup(path);
    m->why = xstrdup(why ? why : "");
    m->need = need;
    m->ok = ok;
    h = memo_hash(path) & (unsigned)(g_memo_slot_cap - 1);
    while (g_memo_slots[h]) h = (h + 1) & (unsigned)(g_memo_slot_cap - 1);
    g_memo_slots[h] = ++g_memo_n;
    return m;
}

void vref_scan_begin(void) {
    vref_scan_end();
}

void vref_scan_end(void) {
    int i;
    for (i = 0; i < g_memo_n; i++) {
        free(g_memo[i].path);
        free(g_memo[i].why);
    }
    free(g_memo);
    free(g_memo_slots);
    g_memo = 0;
    g_memo_slots = 0;
    g_memo_n = g_memo_cap = g_memo_slot_cap = 0;
    memset(g_memo_kind, 0, sizeof(g_memo_kind));
}

void vref_scan_counts(int *hdv, int *gen) {
    if (hdv) *hdv = g_memo_kind[VREF_HDV];
    if (gen) *gen = g_memo_kind[VREF_GEN];
}

/* An HDV or a GEN found for a VEH: every name it lists, from its own folder up (once per file and scan). */
static int file_names_found(int kind, const char *path, const char *vehicles_abs, VrefNames names, void *ctx, char *why, size_t wcap,
                            size_t *need) {
    VrefMemo *m = memo_find(path);
    if (!m) {
        static char list[4096];
        char dir[PATH_CAP], miss[PATH_CAP] = "";
        size_t got = (size_t)-1;
        int n = names ? names(ctx, kind, path, list, sizeof(list)) : vref_read_names(kind, path, list, sizeof(list)), ok = 1, i;
        const char *q = list;
        parent_of(path, dir, sizeof(dir));
        if (n < 0) {
            ok = 0;
            snprintf(miss, sizeof(miss), "%s unreadable", kind == VREF_HDV ? "HDV" : "GEN");
        }
        for (i = 0; ok && i < n; i++, q += strlen(q) + 1) {
            char found[320];
            if (!find_ref(dir, vehicles_abs, q, 0, found, sizeof(found), &got)) {
                ok = 0;
                snprintf(miss, sizeof(miss), "%s not found (%s)", kind == VREF_HDV ? "file of the HDV" : "MAS of the GEN", q);
            }
        }
        m = memo_add(path, ok, got, miss);
        g_memo_kind[kind]++;
    }
    if (!m->ok) {
        str_copy(why, wcap, m->why);
        return 0;
    }
    if (m->need < *need) *need = m->need;
    return 1;
}

static int missing(char *why, size_t wcap, const char *what, const char *name) {
    if (why && wcap) snprintf(why, wcap, "%s not found (%s)", what, name ? name : "");
    return 0;
}

int vref_check_vehicle(const char *veh_dir, const char *vehicles_abs, const VrefVeh *veh, VrefNames names, void *ctx, char *why,
                       size_t wcap, size_t *need) {
    char path[PATH_CAP];
    size_t best = (size_t)-1;
    const char *cam;
    if (why && wcap) why[0] = 0;
    if (need) *need = 0;
    if (!veh->hdv || !veh->hdv[0]) {
        if (why && wcap) str_copy(why, wcap, "no HDVehicle");
        return 0;
    }
    if (!find_ref(veh_dir, vehicles_abs, veh->hdv, ".HDV", path, sizeof(path), &best)) return missing(why, wcap, "HDV", veh->hdv);
    if (!file_names_found(VREF_HDV, path, vehicles_abs, names, ctx, why, wcap, &best)) return 0;
    cam = veh->cameras && veh->cameras[0] ? veh->cameras : "default.cam";
    if (!find_ref(veh_dir, vehicles_abs, cam, ".CAM", path, sizeof(path), &best)) return missing(why, wcap, "camera", cam);
    if (!find_ref(veh_dir, vehicles_abs, veh->head, ".INI", path, sizeof(path), &best)) return missing(why, wcap, "HeadPhysics", veh->head);
    if (!find_ref(veh_dir, vehicles_abs, veh->sounds, ".SFX", path, sizeof(path), &best)) return missing(why, wcap, "Sounds", veh->sounds);
    if (!find_ref(veh_dir, vehicles_abs, veh->graphics, ".GEN", path, sizeof(path), &best)) return missing(why, wcap, "GEN", veh->graphics);
    if (!file_names_found(VREF_GEN, path, vehicles_abs, names, ctx, why, wcap, &best)) return 0;
    if (need) *need = best;
    return 1;
}
