/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's own content: a path's lookup in the list (stocklist.h). Two binary searches over the tables of
   stocklist_names.c: the path among the folders, else its folder among them and its name among that folder's files. */
#include "stocklist.h"

#include <stddef.h>
#include <string.h>

#define KEY_CAP 1024

static const char *const k_trees[] = {"rFm", "GameData/Vehicles", "GameData/Locations", "GameData/Talent"};

static unsigned up(unsigned c) {
    return c >= 'a' && c <= 'z' ? c - 32 : c == '\\' ? '/' : c;
}

/* The key (n bytes, already in capitals) against a name of the list: <0, 0, >0 as the list's order. */
static int cmp_key(const char *key, size_t n, const char *s) {
    size_t i;
    for (i = 0; i < n; i++) {
        unsigned a = (unsigned char)key[i], b = up((unsigned char)s[i]);
        if (a != b) return a < b ? -1 : 1;
    }
    return s[n] ? -1 : 0;
}

static int dir_find(const char *key, size_t n) {
    int lo = 0, hi = k_stock_dir_n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2, c = cmp_key(key, n, k_stock_dirs[mid].path);
        if (!c) return mid;
        if (c < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    return -1;
}

static int file_find(const StockDir *d, const char *key, size_t n) {
    int lo = d->first, hi = d->first + d->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2, c = cmp_key(key, n, k_stock_files[mid]);
        if (!c) return 1;
        if (c < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    return 0;
}

/* The path in capitals, '/' between its segments, without "." and with ".." taken back; the segments' count and their
   starts (at most 64 kept: deeper paths are no stock path). -1 when it leaves the root or does not fit. */
static int normalise(const char *rel, char *out, size_t cap, size_t *len, size_t *starts, int max) {
    size_t at = 0;
    int nseg = 0;
    const char *p = rel ? rel : "";
    while (*p) {
        size_t n = 0, k;
        while (*p == '/' || *p == '\\') p++;
        if (!*p) break;
        while (p[n] && p[n] != '/' && p[n] != '\\') n++;
        if (n == 1 && p[0] == '.') {
            p += n;
            continue;
        }
        if (n == 2 && p[0] == '.' && p[1] == '.') {
            if (!nseg) return -1;
            nseg--;
            at = nseg ? starts[nseg] - 1 : 0;
            p += n;
            continue;
        }
        if (nseg >= max || at + n + 2 > cap) return -1;
        if (nseg) out[at++] = '/';
        starts[nseg++] = at;
        for (k = 0; k < n; k++) out[at++] = (char)up((unsigned char)p[k]);
        p += n;
    }
    out[at] = 0;
    *len = at;
    return nseg;
}

/* How many segments the tree a normalised path is under takes (1 rFm, 2 GameData\...), 0 none. */
static int tree_depth(const char *key, const size_t *starts, int nseg) {
    int t;
    for (t = 0; t < (int)(sizeof(k_trees) / sizeof(k_trees[0])); t++) {
        const char *tr = k_trees[t];
        int depth = strchr(tr, '/') ? 2 : 1;
        size_t n = strlen(tr), i;
        if (nseg < depth) continue;
        for (i = 0; i < n && up((unsigned char)tr[i]) == (unsigned char)key[i]; i++) {
        }
        if (i == n && (key[n] == '/' || key[n] == 0)) return depth;
    }
    (void)starts;
    return 0;
}

int stock_path(const char *rel) {
    char key[KEY_CAP];
    size_t starts[64], len, slash;
    int nseg = normalise(rel, key, sizeof(key), &len, starts, 64), depth, d;
    if (nseg < 0) {
        /* too deep or too long for a stock path: under a tree, a mod's; else nothing of the list */
        char head[64];
        size_t hl;
        const char *p = rel ? rel : "";
        int hn;
        size_t k = 0;
        while (*p && k + 1 < sizeof(head)) head[k++] = *p++;
        head[k] = 0;
        hn = normalise(head, key, sizeof(key), &hl, starts, 64);
        return hn > 0 && tree_depth(key, starts, hn) ? STOCK_NOT : STOCK_OUTSIDE;
    }
    depth = tree_depth(key, starts, nseg);
    if (!depth || nseg == depth) return STOCK_OUTSIDE;
    if (dir_find(key, len) >= 0) return STOCK_GAME;
    slash = starts[nseg - 1] - 1;
    d = dir_find(key, slash);
    if (d >= 0 && file_find(&k_stock_dirs[d], key + slash + 1, len - slash - 1)) return STOCK_GAME;
    return STOCK_NOT;
}

int stock_listed(const char *rel) {
    char key[KEY_CAP];
    size_t starts[64], len;
    int nseg = normalise(rel, key, sizeof(key), &len, starts, 64);
    return nseg > 0 && tree_depth(key, starts, nseg) > 0;
}

const char *stock_tree(int i) {
    return i >= 0 && i < (int)(sizeof(k_trees) / sizeof(k_trees[0])) ? k_trees[i] : 0;
}

void stock_counts(int *dirs, int *files) {
    if (dirs) *dirs = k_stock_dir_n;
    if (files) *files = k_stock_file_n;
}
