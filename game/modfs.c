/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "modfs.h"

#include "common.h"
#include "modarc.h"
#include "plat.h"
#include "stocklist.h"

#include <stdarg.h>
#include <zlib.h>

/* The mod archives mounted under the game's folder (modfs.h; PORTING "Mod archives (port choice)"). This file is the
   layer of plat.h's reading functions (plat_open, plat_read, plat_pread, plat_seek, plat_close, plat_stat,
   plat_dir_open, plat_dir_read, plat_dir_close) over the machine's own (plat_sys_*): with nothing mounted each is the
   machine's call and nothing else.

   The index: one tree of the archives' files and folders under the game's root (a node per name, its children in the
   order NTFS lists names, a hash of (folder, name without case) for the lookups), made once at the mount and only read
   afterwards, by any thread.
   A member opened: a stored one is a window on a handle of its own on the archive (the machine's handle, so that its
   number is one no other file has; the window's start and size kept in a small table under a mutex); a compressed one
   is its file in the cache, unpacked at its first opening under a mutex of its own, then the machine's handle on that
   file. A folder listed: the machine's listing of the folder when there is one, the archives' names it does not hold
   merged into it in NTFS's order; a folder only the archives have takes a handle on the Mods folder's listing, never
   read, for its number.
   Mods folder only (~Mods Folder Only): the machine's files and folders under the catalogue's four folders that are
   not the game's own (stocklist.h) are left out before anything else: a file's opening or stat does not ask the
   machine for them (the archives' file of that path is read, or none), a folder's listing drops them (a folder of
   theirs is listed from the archives alone), the conflicts and the series' archive never count them.
   A folder of Mods (~Mod Folders, modfs.h): an archive whose list is the folder's walk (modarc.h ARC_DIR), mounted
   with the archives in their order by the same rules; its members are its files, opened, stat'ed and read where they
   are (the machine's own handle, no window, no cache), so that a file changed since the mount is read as it is now;
   only the names (a file added or removed) wait for the next mount. Nothing is ever written there. */

/* ---- the index ---- */

typedef struct Node {
    uint32_t name;          /* offset in g.pool, page 1252 bytes */
    int32_t parent, child, next;
    int32_t arc, entry;     /* a file: the archive and entry read (the rule's, for the series in use); a folder: the
                               archive that made it, entry -1 */
    int32_t base_arc, base_entry; /* a file: the last archive in alphabetical order that has it (made-over entries aside) */
    int32_t over_arc, over_entry; /* an entry made over another archive's file at this path (modarc.h ArcOver), -1 none */
    uint8_t is_dir;
    uint8_t game;           /* the game's folder has a file or folder of that name (read before the archive) */
    uint8_t first;          /* the series' archive's file (modfs_select): read before the game's own */
} Node;

typedef struct Arc {
    char path[PATH_CAP];
    char name[256];
    char cache[PATH_CAP];
    int kind;
    uint64_t size;
    PlatTime mtime;
    ArcList list;
    ArcMount mounts[ARC_MOUNTS_MAX];
    int mount_n;
    int32_t *node;          /* per entry: its node under the game's folder, -1 when it has none */
    uint8_t *ready;         /* per entry: its cache file checked or written in this run (under g.unpack) */
    int cache_made;         /* its cache folder and its stamp written in this run (under g.unpack) */
    int files, stored, packed, unread, shadowed, replaced;
    int aside;              /* entries made over another archive's file that is not at their path: not mounted */
    int veh, gdb, rfm;
    double walk_ms;         /* a folder (ARC_DIR): its walk */
    int showroom;           /* a pack of Mods/Showrooms: mounted only as Mods/Showrooms/<its name>/ (modfs_showroom) */
    char rel[MODFS_SESSION_PATH]; /* a session's copy of a server's archive (modfs_session): its path under Mods */
    int view;               /* protocol 22: the session's view it is mounted under (g.views), -1 none */
    int hidden;             /* its members under GameData and rFm the view hides */
} Arc;

static struct {
    int live;
    char root[PATH_CAP];
    char mods[PATH_CAP];
    char cache[PATH_CAP];
    Arc *arcs;
    int arc_n;
    Node *nodes;
    int node_n, node_cap;
    char *pool;
    size_t pool_n, pool_cap;
    uint32_t *slots;
    uint32_t slot_cap;
    ThreadMutex lock;       /* the windows' tables, the kept lines */
    ThreadMutex unpack;     /* the cache */
    char *notes;            /* lines kept for modfs_flush */
    size_t notes_n, notes_cap;
    uint64_t unpack_us, unpack_bytes;
    unsigned unpack_files;
    uint64_t pend_us, pend_bytes;   /* the zip members unpacked since the last modfs_flush */
    unsigned pend_files;
    int sel;                /* the series' archive (modfs_select), -1 none */
    int first_n;            /* its files read before the game's own */
    unsigned gen;           /* changed each time modfs_select changes a file read */
    int menus;              /* ~Mod Menus: the series' archive's files under UIData read first too (modfs_set_menus) */
    int mode;               /* ~Mod Archives at the mount (the remount reads with the same) */
    int folders;            /* the folders of Mods read as mods (modfs_set_folders: ~Mod Folders, offline) */
    int folders_was;        /* folders at the last mount */
    int folder_n;           /* the folders of Mods that may be mods, at the last mount (mounted or not) */
    int folder_mounted;     /* of them, those mounted */
    /* The multiplayer session's archives (modfs_session): their paths under Mods, in the server's order; the rFm of the
       last modfs_select (the series' archive chosen again when the session changes) */
    char sess[MODFS_SESSION_MAX][MODFS_SESSION_PATH];
    int sess_n;
    char sel_rfm[PATH_CAP];
    /* protocol 22: the session's views (modfs_session), their keys owned here */
    struct {
        char rel[MODFS_SESSION_PATH];
        int parts_first, parts_n;
        uint64_t *keep;
        int nkeep;
        uint64_t sum;
    } views[MODFS_VIEWS];
    int view_n;
} g = {.sel = -1, .folders = 1};

/* ---- the index's lock ----
   The index is made at the start and again when a download added an archive (modfs_remount, netdl.h): its readers on
   any thread hold this lock while they use it (a lookup, a member's opening, a folder's merge), the remount while it
   makes it again. The machine's own calls are made outside it. Made at the first mount with ~Mod Archives on. */
static ThreadMutex g_idx;
static int g_idx_on, g_mutexes;

static void idx_lock(void) {
    if (g_idx_on) thread_mutex_lock(&g_idx);
}

static void idx_unlock(void) {
    if (g_idx_on) thread_mutex_unlock(&g_idx);
}

/* ---- Mods folder only (~Mods Folder Only, modfs.h) ----
   Set once at the start (modfs_only_mods), before any other thread reads a file, then only read. */
static struct {
    int on;
    char root[PATH_CAP];
} g_only;

/* The part of a path after a root, 0 when it is not under it (without case, either slash). */
static const char *path_under(const char *root, const char *path) {
    const char *r = root, *p = path;
    if (!path || !root[0]) return 0;
    for (; *r; r++, p++) {
        unsigned a = (unsigned char)*r, b = (unsigned char)*p;
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (name_fs_upper(a) != name_fs_upper(b)) return 0;
    }
    if (*p && *p != '/' && *p != '\\') return 0;
    return p;
}

int modfs_loose_ignored(const char *path) {
    const char *rel;
    if (!g_only.on) return 0;
    rel = path_under(g_only.root, path);
    return rel && stock_path(rel) == STOCK_NOT;
}

/* The machine's own file or folder at path, as the port sees it: none when ~Mods Folder Only leaves it out. */
static int loose_open(const char *path, int flags) {
    return modfs_loose_ignored(path) ? -1 : plat_sys_open(path, flags);
}

static int loose_stat(const char *path, PlatStat *out) {
    return modfs_loose_ignored(path) ? -1 : plat_sys_stat(path, out);
}

/* The folder at path is one whose entries ~Mods Folder Only may leave out: 1 and its path under the root in rel. */
static int only_listed(const char *path, char *rel, size_t cap) {
    const char *r;
    if (!g_only.on || !(r = path_under(g_only.root, path)) || !stock_listed(r)) return 0;
    str_copy(rel, cap, r);
    return 1;
}

/* An entry of the folder rel (only_listed) left out. */
static int entry_left_out(const char *rel, const char *name) {
    char p[PATH_CAP];
    snprintf(p, sizeof(p), "%s/%s", rel, name);
    return stock_path(p) == STOCK_NOT;
}

/* ---- names ---- */

static unsigned hash_ci(const char *s, int32_t parent) {
    unsigned h = 2166136261u ^ ((unsigned)(parent + 1) * 0x9E3779B1u);
    while (*s) {
        h ^= name_fs_upper((unsigned char)*s++);
        h *= 16777619u;
    }
    return h;
}

/* A page 1252 byte as NTFS orders names: its Unicode character in capitals (the volume's upcase table). */
static unsigned nt_key(unsigned char c) {
    static const uint16_t k_1252[32] = {0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                        0x2039, 0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
    unsigned u = c >= 0x80 && c < 0xA0 ? k_1252[c - 0x80] : c;
    if (u >= 'a' && u <= 'z') return u - 32;
    if (u >= 0xE0 && u <= 0xFE && u != 0xF7) return u - 32;
    if (u == 0xFF) return 0x178;
    if (u == 0xB5) return 0x39C;
    if (u == 0x161 || u == 0x153 || u == 0x17E) return u - 1;
    return u;
}

static int nt_order(const char *a, const char *b) {
    const unsigned char *p = (const unsigned char *)a, *q = (const unsigned char *)b;
    for (;; p++, q++) {
        unsigned x = nt_key(*p), y = nt_key(*q);
        if (x != y) return x < y ? -1 : 1;
        if (!*p) break;
    }
    return strcmp(a, b);
}

static const char *node_name(int n) {
    return g.pool + g.nodes[n].name;
}

static void slots_grow(void) {
    uint32_t cap = g.slot_cap ? g.slot_cap * 2 : 4096, i;
    uint32_t *s = xmalloc((size_t)cap * sizeof(uint32_t));
    memset(s, 0, (size_t)cap * sizeof(uint32_t));
    for (i = 1; i < (uint32_t)g.node_n; i++) {
        uint32_t h = hash_ci(node_name((int)i), g.nodes[i].parent) & (cap - 1);
        while (s[h]) h = (h + 1) & (cap - 1);
        s[h] = i + 1;
    }
    free(g.slots);
    g.slots = s;
    g.slot_cap = cap;
}

/* The child of a folder by its name (name_fs_cmp), -1 when none. */
static int child_of(int parent, const char *name) {
    uint32_t h;
    if (!g.slot_cap) return -1;
    h = hash_ci(name, parent) & (g.slot_cap - 1);
    while (g.slots[h]) {
        int n = (int)g.slots[h] - 1;
        if (g.nodes[n].parent == parent && name_fs_cmp(node_name(n), name) == 0) return n;
        h = (h + 1) & (g.slot_cap - 1);
    }
    return -1;
}

static int node_add(int parent, const char *name, int is_dir, int arc) {
    size_t len = strlen(name) + 1;
    Node *n;
    uint32_t h;
    if (g.node_n >= g.node_cap) {
        g.node_cap = g.node_cap ? g.node_cap * 2 : 1024;
        g.nodes = xrealloc(g.nodes, (size_t)g.node_cap * sizeof(Node));
    }
    if (g.pool_n + len > g.pool_cap) {
        while (g.pool_n + len > g.pool_cap) g.pool_cap = g.pool_cap ? g.pool_cap * 2 : 16384;
        g.pool = xrealloc(g.pool, g.pool_cap);
    }
    memcpy(g.pool + g.pool_n, name, len);
    n = &g.nodes[g.node_n];
    memset(n, 0, sizeof(*n));
    n->name = (uint32_t)g.pool_n;
    g.pool_n += len;
    n->parent = parent;
    n->child = -1;
    n->next = -1;
    n->arc = arc;
    n->entry = -1;
    n->base_arc = arc;
    n->base_entry = -1;
    n->over_arc = n->over_entry = -1;
    n->is_dir = (uint8_t)is_dir;
    if (parent >= 0) {
        n->next = g.nodes[parent].child;
        g.nodes[parent].child = g.node_n;
    }
    g.node_n++;
    if ((uint32_t)g.node_n * 2 >= g.slot_cap) slots_grow();
    else {
        h = hash_ci(name, parent) & (g.slot_cap - 1);
        while (g.slots[h]) h = (h + 1) & (g.slot_cap - 1);
        g.slots[h] = (uint32_t)g.node_n;
    }
    return g.node_n - 1;
}

/* The part of a path after the game's root, 0 when it is not under it (without case, either slash). */
static const char *under_root(const char *path) {
    const char *r = g.root, *p = path;
    if (!path) return 0;
    for (; *r; r++, p++) {
        unsigned a = (unsigned char)*r, b = (unsigned char)*p;
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (name_fs_upper(a) != name_fs_upper(b)) return 0;
    }
    if (*p && *p != '/' && *p != '\\') return 0;
    return p;
}

/* The node a path names (0 the game's root), -1 when the archives have none. */
static int node_of(const char *path) {
    const char *p = under_root(path);
    int cur = 0;
    char seg[PATH_CAP_SEG];
    if (!p) return -1;
    while (*p) {
        size_t n = 0;
        while (*p == '/' || *p == '\\') p++;
        if (!*p) break;
        while (p[n] && p[n] != '/' && p[n] != '\\') n++;
        if (n >= sizeof(seg)) return -1;
        memcpy(seg, p, n);
        seg[n] = 0;
        p += n;
        if (strcmp(seg, ".") == 0) continue;
        if (strcmp(seg, "..") == 0) {
            if (cur == 0) return -1;
            cur = g.nodes[cur].parent;
            continue;
        }
        if (!g.nodes[cur].is_dir) return -1;
        cur = child_of(cur, seg);
        if (cur < 0) return -1;
    }
    return cur;
}

/* A node's path under the game's root ("GameData/Vehicles/x"). */
static void node_rel(int n, char *out, size_t cap) {
    int chain[64], k = 0;
    size_t at = 0;
    out[0] = 0;
    while (n > 0 && k < 64) {
        chain[k++] = n;
        n = g.nodes[n].parent;
    }
    while (k-- > 0 && at < cap) at += (size_t)snprintf(out + at, cap - at, "%s%s", at ? "/" : "", node_name(chain[k]));
}

/* ---- the log's kept lines ---- */

static void note(const char *fmt, ...) {
    char line[700];
    size_t n;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    n = strlen(line) + 1;
    thread_mutex_lock(&g.lock);
    if (g.notes_n + n <= 256 * 1024) {
        if (g.notes_n + n > g.notes_cap) {
            size_t cap = g.notes_cap ? g.notes_cap * 2 : 4096;
            char *p;
            while (cap < g.notes_n + n) cap *= 2;
            p = realloc(g.notes, cap);
            if (p) {
                g.notes = p;
                g.notes_cap = cap;
            }
        }
        if (g.notes_n + n <= g.notes_cap) {
            memcpy(g.notes + g.notes_n, line, n);
            g.notes_n += n;
        }
    }
    thread_mutex_unlock(&g.lock);
}

void modfs_flush(ModfsLog log) {
    char *text;
    size_t n, at;
    if (!g.live || !log) return;
    thread_mutex_lock(&g.unpack);
    if (g.pend_files) {
        unsigned files = g.pend_files;
        uint64_t bytes = g.pend_bytes, us = g.pend_us;
        g.pend_files = 0;
        g.pend_bytes = g.pend_us = 0;
        note("mods: %u compressed members unpacked into the cache since the last line (%.1f MiB, %.1f ms; those of 1 MiB and more "
             "above); in this run %u files, %.1f MiB, %.1f ms",
             files, (double)bytes / 1048576.0, (double)us / 1000.0, g.unpack_files, (double)g.unpack_bytes / 1048576.0,
             (double)g.unpack_us / 1000.0);
    }
    thread_mutex_unlock(&g.unpack);
    thread_mutex_lock(&g.lock);
    text = g.notes;
    n = g.notes_n;
    g.notes = 0;
    g.notes_n = g.notes_cap = 0;
    thread_mutex_unlock(&g.lock);
    for (at = 0; at < n; at += strlen(text + at) + 1) log(text + at);
    free(text);
}

int modfs_count(void) {
    return g.live ? g.arc_n : 0;
}

/* ---- an archive's bytes through the machine's handle ---- */

typedef struct SysIo {
    int fd;
} SysIo;

static int sys_pread(void *ctx, void *buf, size_t n, uint64_t at) {
    SysIo *s = ctx;
    uint8_t *p = buf;
    while (n) {
        size_t k = n > (4u << 20) ? (4u << 20) : n;
        if (plat_sys_pread(s->fd, p, k, at) != (int)k) return 0;
        p += k;
        at += k;
        n -= k;
    }
    return 1;
}

static int io_open(const Arc *a, SysIo *s, ArcIo *io) {
    int64_t size;
    s->fd = plat_sys_open(a->path, PLAT_O_READ);
    if (s->fd < 0) return 0;
    size = plat_sys_seek(s->fd, 0, PLAT_SEEK_END);
    io->ctx = s;
    io->pread = sys_pread;
    io->size = size > 0 ? (uint64_t)size : 0;
    return 1;
}

/* A folder's member (ARC_DIR): its file's path where it is (the folder's walk gave its name, kept). */
static int member_path(const Arc *a, int entry, char *out, size_t cap) {
    const ArcEntry *e = entry >= 0 && entry < a->list.n ? &a->list.e[entry] : 0;
    if (!e || !e->name) return 0;
    return (size_t)snprintf(out, cap, "%s/%s", a->path, e->name) < cap;
}

/* A folder's member's CRC-32, read now from its file and kept in its entry (the folder's walk gives none): an entry
   made over it (modarc.h ArcOver: the launcher's rain tyres) is read only over that very file, as over an archive's. */
static void dir_crc(Arc *a, int entry) {
    char path[PATH_CAP];
    uint8_t *buf;
    uLong c = crc32(0L, Z_NULL, 0);
    uint64_t got = 0;
    int fd, n;
    if (!member_path(a, entry, path, sizeof(path)) || (fd = plat_sys_open(path, PLAT_O_READ)) < 0) return;
    buf = xmalloc(1 << 16);
    while ((n = plat_sys_read(fd, buf, 1 << 16)) > 0) {
        c = crc32(c, buf, (uInt)n);
        got += (uint64_t)n;
    }
    plat_sys_close(fd);
    free(buf);
    if (n < 0 || got != a->list.e[entry].size) return;
    a->list.e[entry].crc = (uint32_t)c;
    a->list.e[entry].has_crc = 1;
}

/* ---- the cache ---- */

static uint64_t fnv64_ci(const char *s) {
    uint64_t h = 1469598103934665603ull;
    while (*s) {
        h ^= name_fs_upper((unsigned char)*s++);
        h *= 1099511628211ull;
    }
    return h;
}

static void stamp_text(const Arc *a, char *out, size_t cap) {
    snprintf(out, cap, "Open-rFactor mod archive cache 1\nname=%s\nsize=%llu\nmtime=%04u-%02u-%02u %02u:%02u:%02u.%06u\n", a->name,
             (unsigned long long)a->size, a->mtime.year, a->mtime.month, a->mtime.day, a->mtime.hour, a->mtime.minute,
             a->mtime.second, a->mtime.microsecond);
}

static void sys_mkdirs(const char *path) {
    char tmp[PATH_CAP];
    char *p;
    str_copy(tmp, sizeof(tmp), path);
    for (p = strchr(tmp, '/'); p; p = strchr(p + 1, '/')) {
        *p = 0;
        if (strchr(tmp, '/')) plat_mkdir(tmp);
        *p = '/';
    }
    plat_mkdir(tmp);
}

/* The files of one of the cache's folders removed, then the folder itself when gone is set (only under the cache's
   mods folder: never a path elsewhere). Returns the bytes removed. */
static uint64_t cache_wipe(const char *dir, int gone) {
    PlatDirEntry ent;
    char path[PATH_CAP];
    uint64_t bytes = 0;
    int d;
    if (!g.cache[0] || strncmp(dir, g.cache, strlen(g.cache)) != 0) return 0;
    d = plat_sys_dir_open(dir);
    if (d >= 0) {
        while (plat_sys_dir_read(d, &ent) > 0) {
            if (ent.st.is_dir) continue;
            snprintf(path, sizeof(path), "%s/%s", dir, ent.name);
            if (plat_remove(path) >= 0) bytes += ent.st.size;
        }
        plat_sys_dir_close(d);
    }
    if (gone) plat_rmdir(dir);
    return bytes;
}

static int read_small(const char *path, char *out, size_t cap) {
    int fd = plat_sys_open(path, PLAT_O_READ), n;
    if (fd < 0) return 0;
    n = plat_sys_read(fd, out, cap - 1);
    plat_sys_close(fd);
    if (n < 0) n = 0;
    out[n] = 0;
    return 1;
}

static void cache_path(const Arc *a, int entry, char *out, size_t cap, int tmp) {
    snprintf(out, cap, "%s/%x%s", a->cache, (unsigned)entry, tmp ? ".tmp" : "");
}

/* Under g.unpack: the archive's cache folder and its stamp, once in a run. */
static int cache_make(Arc *a) {
    char path[PATH_CAP], text[PATH_CAP + 200];
    int fd, ok;
    if (a->cache_made) return 1;
    /* No stamp of this archive: whatever the folder holds is not its (a cache made before a crash, a stamp removed). */
    cache_wipe(a->cache, 0);
    sys_mkdirs(a->cache);
    stamp_text(a, text, sizeof(text));
    snprintf(path, sizeof(path), "%s/archive.txt", a->cache);
    fd = plat_sys_open(path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    ok = fd >= 0 && plat_write(fd, text, strlen(text)) == (int)strlen(text);
    if (fd >= 0) plat_sys_close(fd);
    a->cache_made = ok;
    return ok;
}

/* The sink that writes an archive's entries into its cache. */
typedef struct CacheSink {
    Arc *a;
    int fd;
    int want;      /* the entry asked for (a 7z block writes the others it holds too) */
    unsigned files;
    uint64_t bytes;
} CacheSink;

static int cs_begin(void *ctx, int entry) {
    CacheSink *c = ctx;
    char tmp[PATH_CAP];
    if (c->a->node[entry] < 0 || c->a->ready[entry]) return 0;
    cache_path(c->a, entry, tmp, sizeof(tmp), 1);
    c->fd = plat_sys_open(tmp, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    return 1;
}

static int cs_write(void *ctx, const void *p, size_t n) {
    CacheSink *c = ctx;
    const uint8_t *b = p;
    while (n && c->fd >= 0) {
        int k = plat_write(c->fd, b, n);
        if (k <= 0) return 0;
        b += k;
        n -= (size_t)k;
    }
    return c->fd >= 0;
}

static void cs_end(void *ctx, int entry, int ok) {
    CacheSink *c = ctx;
    char tmp[PATH_CAP], path[PATH_CAP];
    cache_path(c->a, entry, tmp, sizeof(tmp), 1);
    cache_path(c->a, entry, path, sizeof(path), 0);
    if (c->fd >= 0) plat_sys_close(c->fd);
    c->fd = -1;
    plat_remove(path);
    if (ok && plat_rename(tmp, path) >= 0) {
        c->a->ready[entry] = 1;
        c->files++;
        c->bytes += c->a->list.e[entry].size;
    } else {
        plat_remove(tmp);
    }
}

/* Under g.unpack: the entry's cache file is there (checked once in a run), else unpacked now. */
static int cache_ready(Arc *a, int entry) {
    const ArcEntry *e = &a->list.e[entry];
    char path[PATH_CAP], err[200] = "";
    PlatStat st;
    SysIo s;
    ArcIo io;
    CacheSink c;
    ArcSink sink;
    uint64_t t0, mem = 0;
    int ok;
    if (a->ready[entry]) return 1;
    cache_path(a, entry, path, sizeof(path), 0);
    /* A file of the cache counts only under a stamp that is this archive's (read at the mount, or written in this run). */
    if (a->cache_made && plat_sys_stat(path, &st) == 0 && !st.is_dir && st.size == e->size) {
        a->ready[entry] = 1;
        return 1;
    }
    if (!cache_make(a) || !io_open(a, &s, &io)) {
        note("mods: %s: %s cannot be unpacked into the cache %s (the cache or the archive cannot be opened)", a->name, e->name ? e->name : "",
             a->cache);
        return 0;
    }
    memset(&c, 0, sizeof(c));
    c.a = a;
    c.fd = -1;
    c.want = entry;
    sink.ctx = &c;
    sink.begin = cs_begin;
    sink.write = cs_write;
    sink.end = cs_end;
    t0 = thread_now_us();
    if (a->kind == ARC_ZIP) ok = arc_unpack_zip(&a->list, &io, entry, &sink, err, sizeof(err));
    else ok = arc_unpack_7z(&a->list, &io, e->folder, &sink, 512ull << 20, &mem, err, sizeof(err));
    plat_sys_close(s.fd);
    t0 = thread_now_us() - t0;
    g.unpack_us += t0;
    g.unpack_bytes += c.bytes;
    g.unpack_files += c.files;
    if (a->kind == ARC_ZIP) {
        char rel[PATH_CAP];
        node_rel(a->node[entry], rel, sizeof(rel));
        g.pend_files += c.files;
        g.pend_bytes += c.bytes;
        g.pend_us += t0;
        if (!ok || e->size >= (1u << 20))
            note("mods: %s: %s (%.1f MiB) unpacked into the cache in %.1f ms%s%s", a->name, rel, (double)e->size / 1048576.0,
                 (double)t0 / 1000.0, ok ? "" : ": failed, ", err);
    } else
        note("mods: %s: block %u unpacked into the cache in %.1f ms: %u files, %.1f MiB, the decoder held %.1f MiB%s%s", a->name,
             (unsigned)e->folder, (double)t0 / 1000.0, c.files, (double)c.bytes / 1048576.0, (double)mem / 1048576.0,
             ok ? "" : "; failed: ", err);
    return a->ready[entry];
}

/* ---- the windows: stored members and merged folders ---- */

#define WINS_MAX 512
typedef struct Win {
    int fd;      /* the machine's handle, -1 free */
    uint64_t base, size, pos;
} Win;

typedef struct DirWin {
    int fd;
    PlatDirEntry *items;
    int n, at;
} DirWin;

static Win g_win[WINS_MAX];
static int g_win_top;   /* slots in use are below it */
static int g_wins;      /* windows open */
static DirWin g_dwin[64];
static int g_dwin_top, g_dwins;

static Win *win_of(int fd) {
    int i;
    for (i = 0; i < g_win_top; i++) {
        if (g_win[i].fd == fd) return &g_win[i];
    }
    return 0;
}

static DirWin *dwin_of(int fd) {
    int i;
    for (i = 0; i < g_dwin_top; i++) {
        if (g_dwin[i].fd == fd) return &g_dwin[i];
    }
    return 0;
}

static Win *win_find(int fd) {
    Win *w;
    if (!g_wins) return 0;
    thread_mutex_lock(&g.lock);
    w = win_of(fd);
    thread_mutex_unlock(&g.lock);
    return w;
}

static int member_open(int n) {
    const Node *node = &g.nodes[n];
    Arc *a = &g.arcs[node->arc];
    const ArcEntry *e = &a->list.e[node->entry];
    if (!e->readable) return -1;
    if (a->kind == ARC_DIR) {
        /* a folder's file, opened where it is: what the modder saved last */
        char path[PATH_CAP];
        return member_path(a, node->entry, path, sizeof(path)) ? plat_sys_open(path, PLAT_O_READ) : -1;
    }
    if ((a->kind == ARC_ZIP && e->method == ARC_STORED) || e->size == 0) {
        SysIo s;
        ArcIo io;
        uint64_t data = 0;
        int i;
        if (!io_open(a, &s, &io)) return -1;
        if (e->size && !(data = arc_zip_data(&io, e))) {
            plat_sys_close(s.fd);
            return -1;
        }
        thread_mutex_lock(&g.lock);
        for (i = 0; i < WINS_MAX && i < g_win_top && g_win[i].fd >= 0; i++) {
        }
        if (i < WINS_MAX) {
            g_win[i].fd = s.fd;
            g_win[i].base = data;
            g_win[i].size = e->size;
            g_win[i].pos = 0;
            if (i == g_win_top) g_win_top++;
            g_wins++;
        }
        thread_mutex_unlock(&g.lock);
        if (i >= WINS_MAX) {
            plat_sys_close(s.fd);
            return -1;
        }
        return s.fd;
    } else {
        char path[PATH_CAP];
        int ok;
        thread_mutex_lock(&g.unpack);
        ok = cache_ready(a, node->entry);
        thread_mutex_unlock(&g.unpack);
        if (!ok) return -1;
        cache_path(a, node->entry, path, sizeof(path), 0);
        return plat_sys_open(path, PLAT_O_READ);
    }
}

/* ---- plat.h's reading functions ---- */

/* The node of a file the series' archive gives before the game's own (modfs_select), -1 none. */
static int first_node(const char *path) {
    int n;
    if (!g.first_n) return -1;
    n = node_of(path);
    return n > 0 && !g.nodes[n].is_dir && g.nodes[n].first ? n : -1;
}

int modfs_from_archive(const char *path) {
    PlatStat st;
    int n, r;
    if (!g.live) return 0;
    idx_lock();
    r = g.live && first_node(path) > 0;
    idx_unlock();
    if (r) return 1;
    if (loose_stat(path, &st) == 0) return 0;
    idx_lock();
    n = g.live ? node_of(path) : -1;
    r = n > 0 && !g.nodes[n].is_dir;
    idx_unlock();
    return r;
}

int modfs_archive_of(const char *path, char *name, size_t cap) {
    return modfs_archive_file(path, name, cap, 0, 0);
}

int modfs_archive_file(const char *path, char *name, size_t cap, char *file, size_t fcap) {
    PlatStat st;
    int n, r = 0;
    if (cap) name[0] = 0;
    if (fcap) file[0] = 0;
    if (!g.live) return 0;
    idx_lock();
    n = g.live ? first_node(path) : -1;
    if (n <= 0 && g.live) {
        if (loose_stat(path, &st) == 0) {
            idx_unlock();
            return 0;
        }
        n = node_of(path);
        if (n > 0 && g.nodes[n].is_dir) n = -1;
    }
    if (n > 0) {
        if (g.nodes[n].arc >= 0 && g.nodes[n].arc < g.arc_n) {
            str_copy(name, cap, g.arcs[g.nodes[n].arc].name);
            if (fcap) str_copy(file, fcap, g.arcs[g.nodes[n].arc].path);
        }
        r = 1;
    }
    idx_unlock();
    return r;
}

int plat_open(const char *path, int flags) {
    int fd, n, live;
    if (!g_idx_on || (flags & ~PLAT_O_READ)) return plat_sys_open(path, flags);
    idx_lock();
    live = g.live;
    if (live && (n = first_node(path)) > 0 && (fd = member_open(n)) >= 0) {
        idx_unlock();
        return fd;
    }
    idx_unlock();
    fd = loose_open(path, flags);
    if (fd >= 0 || !live) return fd;
    idx_lock();
    if (g.live) {
        n = node_of(path);
        if (n > 0 && !g.nodes[n].is_dir) fd = member_open(n);
    }
    idx_unlock();
    return fd;
}

int plat_read(int fd, void *buf, size_t size) {
    Win *w = win_find(fd);
    int r;
    if (!w) return plat_sys_read(fd, buf, size);
    if (w->pos >= w->size) return 0;
    if (size > w->size - w->pos) size = (size_t)(w->size - w->pos);
    r = plat_sys_pread(fd, buf, size, w->base + w->pos);
    if (r > 0) w->pos += (uint64_t)r;
    return r;
}

int plat_pread(int fd, void *buf, size_t size, uint64_t offset) {
    Win *w = win_find(fd);
    if (!w) return plat_sys_pread(fd, buf, size, offset);
    if (offset >= w->size) return 0;
    if (size > w->size - offset) size = (size_t)(w->size - offset);
    return plat_sys_pread(fd, buf, size, w->base + offset);
}

int64_t plat_seek(int fd, int64_t offset, int whence) {
    Win *w = win_find(fd);
    int64_t base;
    if (!w) return plat_sys_seek(fd, offset, whence);
    base = whence == PLAT_SEEK_CUR ? (int64_t)w->pos : whence == PLAT_SEEK_END ? (int64_t)w->size : 0;
    if (base + offset < 0) return -1;
    w->pos = (uint64_t)(base + offset);
    return (int64_t)w->pos;
}

int plat_close(int fd) {
    if (g_wins) {
        Win *w;
        thread_mutex_lock(&g.lock);
        w = win_of(fd);
        if (w) {
            w->fd = -1;
            g_wins--;
            while (g_win_top > 0 && g_win[g_win_top - 1].fd < 0) g_win_top--;
        }
        thread_mutex_unlock(&g.lock);
    }
    return plat_sys_close(fd);
}

static void time_copy(const ArcTime *t, PlatTime *out) {
    memset(out, 0, sizeof(*out));
    out->year = t->year;
    out->month = t->month;
    out->day = t->day;
    out->hour = t->hour;
    out->minute = t->minute;
    out->second = t->second;
}

/* A node's stat: a file's size and date, its archive's date as its creation (so that a changed archive changes every
   stamp the catalogue keeps of its files). */
static void node_stat(int n, PlatStat *out) {
    const Node *node = &g.nodes[n];
    const Arc *a = node->arc >= 0 ? &g.arcs[node->arc] : 0;
    memset(out, 0, sizeof(*out));
    out->is_dir = node->is_dir;
    if (a) out->ctime = a->mtime;
    if (node->is_dir) {
        if (a) out->mtime = a->mtime;
        return;
    }
    out->size = a->list.e[node->entry].size;
    time_copy(&a->list.e[node->entry].mtime, &out->mtime);
    if (!out->mtime.year) out->mtime = a->mtime;
    /* a folder's file: its own date as its creation too (a file changed changes its stamp, not the others') */
    if (a->kind == ARC_DIR) out->ctime = out->mtime;
}

/* plat_stat's: a folder's file stat'ed where it is now (its size and dates as the modder left them since the mount),
   the rest as the index has it. */
static void node_stat_now(int n, PlatStat *out) {
    const Node *node = &g.nodes[n];
    char path[PATH_CAP];
    if (!node->is_dir && node->arc >= 0 && g.arcs[node->arc].kind == ARC_DIR && member_path(&g.arcs[node->arc], node->entry, path, sizeof(path)) &&
        plat_sys_stat(path, out) == 0 && !out->is_dir)
        return;
    node_stat(n, out);
}

int plat_stat(const char *path, PlatStat *out) {
    int r, n, live;
    if (!g_idx_on) return plat_sys_stat(path, out);
    idx_lock();
    live = g.live;
    if (live && (n = first_node(path)) > 0) {
        node_stat_now(n, out);
        idx_unlock();
        return 0;
    }
    idx_unlock();
    r = loose_stat(path, out);
    if (r == 0 || !live) return r;
    idx_lock();
    if (g.live && (n = node_of(path)) > 0) {
        node_stat_now(n, out);
        r = 0;
    }
    idx_unlock();
    return r;
}

/* The names of a listing, for the merge: a small hash of them without case. */
static int listed(const PlatDirEntry *items, int n, const uint32_t *slots, uint32_t cap, const char *name) {
    uint32_t h = hash_ci(name, 0) & (cap - 1);
    while (slots[h]) {
        if (name_fs_cmp(items[slots[h] - 1].name, name) == 0) return 1;
        h = (h + 1) & (cap - 1);
    }
    (void)n;
    return 0;
}

static int dir_open_idx(const char *path);

int plat_dir_open(const char *path) {
    int r;
    if (!g_idx_on) return plat_sys_dir_open(path);
    idx_lock();
    r = dir_open_idx(path);
    idx_unlock();
    return r;
}

static int dir_open_idx(const char *path) {
    PlatDirEntry *real = 0, *items;
    PlatDirEntry ent;
    uint32_t *slots, cap = 16;
    int fd = -1, n, nr = 0, rcap = 0, nv = 0, c, i, j, k, filt, gone;
    char rel[PATH_CAP];
    n = g.live ? node_of(path) : -1;
    if (n >= 0 && (!g.nodes[n].is_dir || g.nodes[n].child < 0)) n = -1;
    /* ~Mods Folder Only: a folder whose entries may be a mod's installed loose (left out), or such a folder itself
       (listed from the archives alone, or not there). */
    filt = only_listed(path, rel, sizeof(rel));
    if (n < 0 && !filt) return plat_sys_dir_open(path);
    gone = filt && stock_path(rel) == STOCK_NOT;
    if (gone && n < 0) return -1;
    if (!gone) fd = plat_sys_dir_open(path);
    if (fd >= 0) {
        while (plat_sys_dir_read(fd, &ent) > 0) {
            if (filt && entry_left_out(rel, ent.name)) continue;
            if (nr == rcap) {
                rcap = rcap ? rcap * 2 : 64;
                real = xrealloc(real, (size_t)rcap * sizeof(PlatDirEntry));
            }
            real[nr++] = ent;
        }
    } else {
        /* A folder only the archives have: a handle of the machine's for its number (the Mods folder's listing,
           never read). */
        if (n < 0) return -1;
        fd = plat_sys_dir_open(g.mods);
        if (fd < 0) fd = plat_sys_dir_open(g.root);
        if (fd < 0) return -1;
    }
    if (n >= 0)
        for (c = g.nodes[n].child; c >= 0; c = g.nodes[c].next) nv++;
    while (cap < (uint32_t)nr * 2 + 2) cap *= 2;
    slots = xmalloc(cap * sizeof(uint32_t));
    memset(slots, 0, cap * sizeof(uint32_t));
    for (i = 0; i < nr; i++) {
        uint32_t h = hash_ci(real[i].name, 0) & (cap - 1);
        while (slots[h]) h = (h + 1) & (cap - 1);
        slots[h] = (uint32_t)i + 1;
    }
    /* The machine's entries in their order, the archives' new names merged in NTFS's order (the children are kept in
       it): a listing of the files unpacked there, on NTFS. */
    items = xmalloc((size_t)(nr + nv + 1) * sizeof(PlatDirEntry));
    i = 0;
    k = 0;
    c = n >= 0 ? g.nodes[n].child : -1;
    while (c >= 0 || i < nr) {
        while (c >= 0 && listed(real, nr, slots, cap, node_name(c))) c = g.nodes[c].next;
        if (c >= 0 && (i >= nr || nt_order(node_name(c), real[i].name) < 0)) {
            PlatDirEntry *e = &items[k++];
            str_copy(e->name, sizeof(e->name), node_name(c));
            node_stat(c, &e->st);
            c = g.nodes[c].next;
        } else if (i < nr) {
            /* A name both have: the machine's entry, with the archive's size and dates when the series' archive's file
               is the one read. */
            int f = n >= 0 && g.first_n ? child_of(n, real[i].name) : -1;
            items[k] = real[i++];
            if (f >= 0 && g.nodes[f].first && !g.nodes[f].is_dir) node_stat(f, &items[k].st);
            k++;
        }
    }
    free(slots);
    free(real);
    thread_mutex_lock(&g.lock);
    for (j = 0; j < 64 && j < g_dwin_top && g_dwin[j].fd >= 0; j++) {
    }
    if (j < 64) {
        g_dwin[j].fd = fd;
        g_dwin[j].items = items;
        g_dwin[j].n = k;
        g_dwin[j].at = 0;
        if (j == g_dwin_top) g_dwin_top++;
        g_dwins++;
    }
    thread_mutex_unlock(&g.lock);
    if (j >= 64) {
        free(items);
        plat_sys_dir_close(fd);
        return -1;
    }
    return fd;
}

int plat_dir_read(int dir, PlatDirEntry *out) {
    DirWin *d = 0;
    if (g_dwins) {
        thread_mutex_lock(&g.lock);
        d = dwin_of(dir);
        thread_mutex_unlock(&g.lock);
    }
    if (!d) return plat_sys_dir_read(dir, out);
    if (d->at >= d->n) return 0;
    *out = d->items[d->at++];
    return 1;
}

int plat_dir_close(int dir) {
    if (g_dwins) {
        DirWin *d;
        PlatDirEntry *items = 0;
        thread_mutex_lock(&g.lock);
        d = dwin_of(dir);
        if (d) {
            items = d->items;
            d->fd = -1;
            d->items = 0;
            g_dwins--;
            while (g_dwin_top > 0 && g_dwin[g_dwin_top - 1].fd < 0) g_dwin_top--;
        }
        thread_mutex_unlock(&g.lock);
        free(items);
    }
    return plat_sys_dir_close(dir);
}

/* ---- the mount ---- */

typedef struct Found {
    char name[256];
    char key[264];          /* its place in the archives' order: its name; a folder's name and ".zip" (below) */
    PlatStat st;
    char rel[MODFS_SESSION_PATH]; /* a session's copy (modfs_session): its path under Mods; after every other archive */
} Found;

/* ---- a folder of Mods read as an archive (~Mod Folders; modfs.h) ---- */

/* Open-rFactor's own folders in Mods, never a mod: Set aside (what the launcher moved away: the archives it converted,
   the folders it packed, the mods it tidied) and Downloading (the downloads' parts, netdl.c). */
static const char *own_folder(const char *name) {
    if (name[0] == '.') return "a folder whose name starts with a dot (a version control's, the system's)";
    if (name_fs_cmp(name, "Set aside") == 0) return "the launcher's folder of what it set aside";
    if (name_fs_cmp(name, "Downloading") == 0) return "the downloads' folder of their parts";
    if (name_fs_cmp(name, "Showrooms") == 0) return "the showrooms' folder (a pack there is a showroom only, the one ~Showroom names)";
    if (name_fs_cmp(name, MODFS_SERVERS) == 0)
        return "the servers' copies (an archive there is read only in a session of the server whose archive it is: modfs_session)";
    return 0;
}

static void arc_time_of(const PlatTime *t, ArcTime *out) {
    out->year = t->year;
    out->month = t->month;
    out->day = t->day;
    out->hour = t->hour;
    out->minute = t->minute;
    out->second = t->second;
}

typedef struct DirWalk {
    ArcBuild b;
    char rel[PATH_CAP];
    size_t root_n;          /* the folder's own path's length (a member's path is it, '/', its name) */
    int files, skipped;
    uint64_t bytes;
} DirWalk;

/* The folder abs (its name rel so far in w->rel) into the list, depth first: each folder, then each file, as the walk
   meets them. A folder whose name starts with a dot (.git, .svn: a version control's) is not the mod's: left out. */
static void dir_walk(DirWalk *w, const char *abs, int depth) {
    PlatDirEntry *items = 0, ent;
    size_t base = strlen(w->rel);
    int n = 0, cap = 0, i, d;
    if (depth > 32 || (d = plat_sys_dir_open(abs)) < 0) return;
    while (plat_sys_dir_read(d, &ent) > 0) {
        if (!strcmp(ent.name, ".") || !strcmp(ent.name, "..")) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            items = xrealloc(items, (size_t)cap * sizeof(PlatDirEntry));
        }
        items[n++] = ent;
    }
    plat_sys_dir_close(d);
    for (i = 0; i < n; i++) {
        const PlatDirEntry *e = &items[i];
        ArcTime t;
        size_t len = strlen(e->name);
        if ((e->st.is_dir && e->name[0] == '.') || w->root_n + 1 + base + 1 + len + 1 > PATH_CAP) {
            w->skipped++;
            continue;
        }
        snprintf(w->rel + base, sizeof(w->rel) - base, "%s%s", base ? "/" : "", e->name);
        memset(&t, 0, sizeof(t));
        arc_time_of(&e->st.mtime, &t);
        arc_dir_add(&w->b, w->rel, e->st.size, &t, e->st.is_dir);
        if (e->st.is_dir) {
            char sub[PATH_CAP];
            snprintf(sub, sizeof(sub), "%s/%s", abs, e->name);
            dir_walk(w, sub, depth + 1);
        } else {
            w->files++;
            w->bytes += e->st.size;
        }
        w->rel[base] = 0;
    }
    free(items);
}

/* A folder of Mods listed as an archive (a->path, a->name set): 1, its list made; 0 with why. */
static int folder_list(Arc *a, char *why, size_t cap) {
    DirWalk *w = xmalloc(sizeof(DirWalk));
    uint64_t t0 = thread_now_us();
    int ok;
    memset(w, 0, sizeof(*w));
    w->root_n = strlen(a->path);
    arc_dir_begin(&w->b, &a->list);
    dir_walk(w, a->path, 0);
    ok = arc_dir_end(&w->b);
    a->walk_ms = (double)(thread_now_us() - t0) / 1000.0;
    a->size = w->bytes;
    if (!ok) snprintf(why, cap, "no memory for its list");
    else if (!w->files) snprintf(why, cap, "an empty folder (no file in it)");
    else a->list.set_aside += w->skipped;
    ok = ok && w->files;
    free(w);
    return ok;
}

/* ---- the showrooms of Mods/Showrooms (modfs.h modfs_showroom; docs/MODS.md, "Showrooms") ----
   A pack there is a zip, a 7z or a folder holding a Vview.scn somewhere (any depth, any case): the folder of its
   shallowest Vview.scn is the showroom's base. A folder is read in place (nothing mounted); an archive is mounted with
   the others, its base's files alone, as <root>/Mods/Showrooms/<its name without its extension>/: never under the
   game's folders, so never a mod. Made at each mount, read afterwards. */
typedef struct Room {
    char name[256];         /* its file's or folder's name, an archive's without its extension (~Showroom names it) */
    char base[PATH_CAP];    /* the folder of its Vview.scn: a folder's on the disk, an archive's as mounted */
} Room;
static Room *g_room;
static int g_room_n, g_room_cap;

static void room_add(const char *name, const char *base) {
    if (g_room_n == g_room_cap) {
        g_room_cap = g_room_cap ? g_room_cap * 2 : 8;
        g_room = xrealloc(g_room, (size_t)g_room_cap * sizeof(Room));
    }
    str_copy(g_room[g_room_n].name, sizeof(g_room[0].name), name);
    str_copy(g_room[g_room_n].base, sizeof(g_room[0].base), base);
    g_room_n++;
}

static int room_of(const char *name) {
    int i;
    for (i = 0; i < g_room_n; i++) {
        if (name_fs_cmp(g_room[i].name, name) == 0) return i;
    }
    return -1;
}

static int is_vview(const char *name) {
    return name_fs_cmp(name, "Vview.scn") == 0;
}

/* The folder of the shallowest Vview.scn under abs (a folder pack's walk, its own folders' names starting with a dot
   left out as a mod's are), depth first; *best the depth found so far (the caller's: larger than any). */
static void room_walk(const char *abs, int depth, char *out, size_t cap, int *best) {
    PlatDirEntry ent;
    char sub[PATH_CAP];
    int d, found = 0;
    if (depth > 16 || depth >= *best || (d = plat_sys_dir_open(abs)) < 0) return;
    while (plat_sys_dir_read(d, &ent) > 0) {
        if (!ent.st.is_dir && is_vview(ent.name)) found = 1;
    }
    plat_sys_dir_close(d);
    if (found) {
        str_copy(out, cap, abs);
        *best = depth;
        return;
    }
    if ((d = plat_sys_dir_open(abs)) < 0) return;
    while (plat_sys_dir_read(d, &ent) > 0) {
        if (!ent.st.is_dir || ent.name[0] == '.' || strlen(abs) + 1 + strlen(ent.name) + 1 > sizeof(sub)) continue;
        snprintf(sub, sizeof(sub), "%s/%s", abs, ent.name);
        room_walk(sub, depth + 1, out, cap, best);
    }
    plat_sys_dir_close(d);
}

/* An archive's shallowest Vview.scn: its entry, -1 none. */
static int room_entry(const ArcList *l) {
    int i, best = -1, best_depth = 1 << 30;
    for (i = 0; i < l->n; i++) {
        const char *n = l->e[i].name, *b, *c;
        int depth = 0;
        if (l->e[i].is_dir || !n) continue;
        b = strrchr(n, '/');
        b = b ? b + 1 : n;
        if (!is_vview(b)) continue;
        for (c = n; *c; c++) depth += *c == '/';
        if (depth < best_depth) {
            best = i;
            best_depth = depth;
        }
    }
    return best;
}

/* The archives' order (alphabetical, without case: the last one is read where two hold the same file). A folder takes
   the place of the zip it is packed into (the launcher's Repack: <name>.zip), before an archive of that very name
   (left for it): a folder's conflicts are the ones its zip will have. */
static int found_order(const void *a, const void *b) {
    const Found *x = a, *y = b;
    int c;
    if (!x->rel[0] != !y->rel[0]) return x->rel[0] ? 1 : -1;
    c = nt_order(x->key, y->key);
    if (c) return c;
    if (x->st.is_dir != y->st.is_dir) return x->st.is_dir ? -1 : 1;
    return nt_order(x->name, y->name);
}

/* 1 when the archive's name without its extension is the folder's (an archive left for a folder of its name). */
static int twin_of(const char *archive, const char *folder) {
    char stem[256], *dot;
    str_copy(stem, sizeof(stem), archive);
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    return name_fs_cmp(stem, folder) == 0;
}

static int name_in_list(const char *name, const char *list) {
    const char *p = list;
    char one[256];
    while (p && *p) {
        const char *e = strchr(p, '|');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        while (n && (*p == ' ' || *p == '\t')) {
            p++;
            n--;
        }
        while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        if (n && n < sizeof(one)) {
            memcpy(one, p, n);
            one[n] = 0;
            if (name_fs_cmp(one, name) == 0) return 1;
        }
        p = e ? e + 1 : p + strlen(p);
    }
    return 0;
}

static int ends_with_ci(const char *s, const char *ext) {
    size_t n = strlen(s), e = strlen(ext);
    return n > e && name_fs_cmp(s + n - e, ext) == 0;
}

/* Conflicts kept for the log. */
typedef struct Clash {
    int over, under; /* archives: the one read, the one hidden (-1 the game's folder) */
    char path[200];
} Clash;
static Clash *g_clash;
static int g_clash_n, g_clash_cap, g_clash_game, g_clash_arcs;

static void clash(int over, int under, int node) {
    char rel[PATH_CAP];
    if (over < 0) g_clash_game++;
    else g_clash_arcs++;
    if (g_clash_n >= 200) return;
    if (g_clash_n == g_clash_cap) {
        g_clash_cap = g_clash_cap ? g_clash_cap * 2 : 32;
        g_clash = xrealloc(g_clash, (size_t)g_clash_cap * sizeof(Clash));
    }
    node_rel(node, rel, sizeof(rel));
    g_clash[g_clash_n].over = over;
    g_clash[g_clash_n].under = under;
    str_copy(g_clash[g_clash_n].path, sizeof(g_clash[0].path), rel);
    g_clash_n++;
}

/* Entries made over another archive's file (modarc.h ArcOver) set aside, kept for the log. */
typedef struct Aside {
    int arc, under;          /* the archive set aside, the one whose file is at its path (-1 none) */
    uint64_t size, under_size;
    uint32_t crc, under_crc;
    int under_crc_known;
    char path[200];
} Aside;
static Aside *g_aside;
static int g_aside_n, g_aside_cap, g_aside_all;

/* The node of a path under the game's root ('/' between its segments), -1 when the archives mounted so far have none. */
static int node_find(const char *rel) {
    char seg[PATH_CAP_SEG];
    const char *p = rel;
    int cur = 0;
    while (*p && cur >= 0) {
        size_t n = 0;
        while (*p == '/') p++;
        while (p[n] && p[n] != '/') n++;
        if (!n) break;
        if (n >= sizeof(seg) || !g.nodes[cur].is_dir) return -1;
        memcpy(seg, p, n);
        seg[n] = 0;
        p += n;
        cur = child_of(cur, seg);
    }
    return cur;
}

/* An entry made over another archive's file (ArcOver: that file's size and CRC) fits the member (arc, entry): that very
   file. */
static int over_fits(int oa, int oe, int arc, int entry) {
    const ArcOver *o = arc_over(&g.arcs[oa].list, oe);
    const ArcEntry *u = arc >= 0 && arc != oa && entry >= 0 ? &g.arcs[arc].list.e[entry] : 0;
    /* a folder's file: its CRC read now, once (the walk gives none) */
    if (o && u && !u->has_crc && u->size == o->size && g.arcs[arc].kind == ARC_DIR) dir_crc(&g.arcs[arc], entry);
    return o && u && u->size == o->size && u->has_crc && u->crc == o->crc;
}

/* An entry made over another archive's file that does not fit the file read at its path (under: that file's archive,
   -1 none), kept for the log. */
static void aside_note(int ai, int entry, int under, int under_entry, const char *rel) {
    const ArcOver *o = arc_over(&g.arcs[ai].list, entry);
    const ArcEntry *u = under >= 0 && under_entry >= 0 ? &g.arcs[under].list.e[under_entry] : 0;
    Aside *s;
    g.arcs[ai].aside++;
    g_aside_all++;
    if (g_aside_n >= 200 || !o) return;
    if (g_aside_n == g_aside_cap) {
        g_aside_cap = g_aside_cap ? g_aside_cap * 2 : 16;
        g_aside = xrealloc(g_aside, (size_t)g_aside_cap * sizeof(Aside));
    }
    s = &g_aside[g_aside_n++];
    memset(s, 0, sizeof(*s));
    s->arc = ai;
    s->under = u ? under : -1;
    s->size = o->size;
    s->crc = o->crc;
    if (u) {
        s->under_size = u->size;
        s->under_crc = u->crc;
        s->under_crc_known = u->has_crc;
    }
    str_copy(s->path, sizeof(s->path), rel);
}

/* One archive's entries made over another archive's file (modarc.h ArcOver), after every archive's other entries: each
   is kept at the node of its path, read only over that very file (resolve). Without a file of another archive at its
   path it is set aside. */
static void mount_overs(int ai) {
    Arc *a = &g.arcs[ai];
    int i;
    for (i = 0; a->list.nover && i < a->list.n; i++) {
        const ArcEntry *e = &a->list.e[i];
        char rel[PATH_CAP];
        int c;
        if (e->is_dir || !arc_over(&a->list, i) || !arc_map(a->mounts, a->mount_n, e->name, rel, sizeof(rel))) continue;
        name_from_system(rel, sizeof(rel));
        c = node_find(rel);
        if (c <= 0 || g.nodes[c].is_dir || g.nodes[c].base_arc < 0 || g.nodes[c].base_arc == ai) {
            aside_note(ai, i, -1, -1, rel);
            continue;
        }
        /* Of two archives made over the same path, the last in alphabetical order. */
        clash(ai, g.nodes[c].base_arc, c);
        g.nodes[c].over_arc = ai;
        g.nodes[c].over_entry = i;
        a->node[i] = c;
        a->files++;
        if (a->kind == ARC_ZIP && e->method == ARC_STORED) a->stored++;
        else a->packed++;
        if (!e->readable) a->unread++;
    }
}

uint64_t modfs_keep_key(const char *rel, uint64_t size, uint32_t crc) {
    uint64_t h = 1469598103934665603ull;
    int k;
    while (*rel) {
        h ^= name_fs_upper((unsigned char)*rel++);
        h *= 1099511628211ull;
    }
    for (k = 0; k < 8; k++) {
        h ^= (uint8_t)(size >> (8 * k));
        h *= 1099511628211ull;
    }
    for (k = 0; k < 4; k++) {
        h ^= (uint8_t)(crc >> (8 * k));
        h *= 1099511628211ull;
    }
    return h;
}

static int key_cmp(const void *x, const void *y) {
    uint64_t a = *(const uint64_t *)x, b = *(const uint64_t *)y;
    return a < b ? -1 : a > b;
}

/* Protocol 22: the session's view an archive of Mods is read under (modfs_session's views: the player's archive of the
   server's name), -1 none. */
static int arc_view(const Arc *a) {
    char p[PATH_CAP];
    int v;
    if (a->kind == ARC_DIR || a->rel[0] || a->showroom) return -1;
    for (v = 0; v < g.view_n; v++) {
        snprintf(p, sizeof(p), "%s/%s", g.mods, g.views[v].rel);
        if (name_fs_cmp(a->path, p) == 0) return v;
    }
    return -1;
}

/* Whether a view hides an entry of its archive: under GameData or rFm (the session's reading of the tracks, cars and
   series), not one of the server's members it has the same. */
static int view_hides(int v, const ArcEntry *e, const char *rel) {
    uint64_t key;
    if (v < 0 || !(strncasecmp(rel, "GameData/", 9) == 0 || strncasecmp(rel, "rFm/", 4) == 0)) return 0;
    if (e->is_dir) return 1;
    key = modfs_keep_key(rel, e->size, e->crc);
    return !e->has_crc || !bsearch(&key, g.views[v].keep, (size_t)g.views[v].nkeep, sizeof(uint64_t), key_cmp);
}

/* One archive's entries put in the tree (in the archives' alphabetical order: a later one replaces an earlier one's
   file of the same path; the entries made over another archive's file wait for mount_overs). In a session, the members
   its view hides (protocol 22) are not put there. */
static void mount_entries(int ai) {
    Arc *a = &g.arcs[ai];
    int i;
    a->view = arc_view(a);
    a->hidden = 0;
    for (i = 0; i < a->list.n; i++) {
        const ArcEntry *e = &a->list.e[i];
        const ArcOver *o = a->list.nover ? arc_over(&a->list, i) : 0;
        char rel[PATH_CAP], seg[PATH_CAP_SEG];
        const char *p;
        int cur = 0;
        if (o && !e->is_dir) continue;
        if (!arc_map(a->mounts, a->mount_n, e->name, rel, sizeof(rel))) continue;
        if (view_hides(a->view, e, rel)) {
            a->hidden += !e->is_dir;
            continue;
        }
        /* The game's bytes (page 1252), as the machine's listings give names (name_from_system; a folder's names are
           a listing's already). */
        if (a->kind != ARC_DIR) name_from_system(rel, sizeof(rel));
        a->node[i] = 0;
        p = rel;
        while (*p) {
            size_t n = 0;
            int last, c;
            while (*p == '/') p++;
            while (p[n] && p[n] != '/') n++;
            if (!n || n >= sizeof(seg)) break;
            memcpy(seg, p, n);
            seg[n] = 0;
            p += n;
            while (*p == '/') p++;
            last = !*p;
            c = child_of(cur, seg);
            if (!last || e->is_dir) {
                if (c < 0) c = node_add(cur, seg, 1, ai);
                else if (!g.nodes[c].is_dir) {
                    /* A file of an earlier archive where this one has a folder: the folder is read. */
                    clash(ai, g.nodes[c].arc, c);
                    g.arcs[g.nodes[c].arc].replaced++;
                    g.nodes[c].is_dir = 1;
                    g.nodes[c].child = -1;
                    g.nodes[c].arc = g.nodes[c].base_arc = ai;
                    g.nodes[c].entry = g.nodes[c].base_entry = -1;
                }
                cur = c;
                if (last) a->node[i] = c;
                continue;
            }
            if (c < 0) {
                c = node_add(cur, seg, 0, ai);
            } else {
                if (g.nodes[c].arc != ai || g.nodes[c].is_dir) {
                    clash(ai, g.nodes[c].arc, c);
                    if (g.nodes[c].arc >= 0 && g.nodes[c].arc != ai && !g.nodes[c].is_dir) g.arcs[g.nodes[c].arc].replaced++;
                }
                g.nodes[c].is_dir = 0;
                g.nodes[c].child = -1;
                g.nodes[c].arc = ai;
            }
            g.nodes[c].entry = i;
            g.nodes[c].base_arc = ai;
            g.nodes[c].base_entry = i;
            a->node[i] = c;
            a->files++;
            if (a->kind == ARC_ZIP && e->method == ARC_STORED) a->stored++;
            else a->packed++;
            if (!e->readable) a->unread++;
            if (ends_with_ci(seg, ".veh")) a->veh++;
            else if (ends_with_ci(seg, ".gdb")) a->gdb++;
            else if (ends_with_ci(seg, ".rfm")) a->rfm++;
        }
    }
}

/* Each folder's children in NTFS's order. */
static void sort_children(void) {
    int *list = 0, cap = 0, n, i, c;
    for (i = 0; i < g.node_n; i++) {
        if (!g.nodes[i].is_dir) continue;
        n = 0;
        for (c = g.nodes[i].child; c >= 0; c = g.nodes[c].next) {
            if (n == cap) {
                cap = cap ? cap * 2 : 256;
                list = xrealloc(list, (size_t)cap * sizeof(int));
            }
            list[n++] = c;
        }
        if (n < 2) continue;
        {
            /* An insertion sort by nt_order, stable (a folder holds a few hundred names at most in practice). */
            int x, y;
            for (x = 1; x < n; x++) {
                int v = list[x];
                for (y = x - 1; y >= 0 && nt_order(node_name(list[y]), node_name(v)) > 0; y--) list[y + 1] = list[y];
                list[y + 1] = v;
            }
        }
        g.nodes[i].child = list[0];
        for (c = 0; c + 1 < n; c++) g.nodes[list[c]].next = list[c + 1];
        g.nodes[list[n - 1]].next = -1;
    }
    free(list);
}

/* The archives' names the game's folder has itself (its file or folder is read first): marked and listed, folder by
   folder, from the machine's listings of the folders both have. */
static void game_clashes(int n, const char *path) {
    PlatDirEntry ent;
    char rel[PATH_CAP];
    int d = plat_sys_dir_open(path), c, filt = only_listed(path, rel, sizeof(rel));
    if (d < 0) return;
    while (plat_sys_dir_read(d, &ent) > 0) {
        c = child_of(n, ent.name);
        if (c < 0) continue;
        /* (~Mods Folder Only: a mod's file installed loose is not the game's: the archive's is read) */
        if (filt && entry_left_out(rel, ent.name)) continue;
        g.nodes[c].game = 1;
        if (!g.nodes[c].is_dir || !ent.st.is_dir) {
            clash(-1, g.nodes[c].arc, c);
            if (g.nodes[c].arc >= 0) g.arcs[g.nodes[c].arc].shadowed++;
        }
    }
    plat_sys_dir_close(d);
    for (c = g.nodes[n].child; c >= 0; c = g.nodes[c].next) {
        if (g.nodes[c].is_dir && g.nodes[c].game && g.nodes[c].child >= 0) {
            char sub[PATH_CAP];
            snprintf(sub, sizeof(sub), "%s/%s", path, node_name(c));
            game_clashes(c, sub);
        }
    }
}

/* The session's path k's archive mounted now (its place in g.arcs), -1 none. */
static int sess_arc_at(int k) {
    char p[PATH_CAP];
    int i;
    snprintf(p, sizeof(p), "%s/%s", g.mods, g.sess[k]);
    for (i = 0; i < g.arc_n; i++)
        if (!g.arcs[i].showroom && g.arcs[i].kind != ARC_DIR && name_fs_cmp(g.arcs[i].path, p) == 0) return i;
    return -1;
}

/* The session's archives (modfs_session) mounted now, in the session's order: their places in g.arcs; head (may be 0):
   each one's group (protocol 22: a view's part is its archive's, any other its own). */
static int sess_arcs_g(int *idx, int *head, int cap) {
    int n = 0, k, v;
    for (k = 0; k < g.sess_n && n < cap; k++) {
        int i = sess_arc_at(k);
        if (i < 0) continue;
        idx[n] = i;
        if (head) {
            head[n] = i;
            for (v = 0; v < g.view_n; v++) {
                const int f = g.views[v].parts_first;
                if (k >= f && k < f + g.views[v].parts_n) {
                    int w;
                    for (w = 0; w < g.sess_n && strcmp(g.sess[w], g.views[v].rel) != 0; w++) {
                    }
                    if (w < g.sess_n && (w = sess_arc_at(w)) >= 0) head[n] = w;
                }
            }
        }
        n++;
    }
    return n;
}

static int sess_arcs(int *idx, int cap) {
    return sess_arcs_g(idx, 0, cap);
}

/* What a node's reading is: the game's loose file (-1, -1), else its archive's member. */
static void node_read(const Node *n, int *arc, int *entry) {
    if (n->game && !n->first) {
        *arc = *entry = -1;
    } else {
        *arc = n->arc;
        *entry = n->entry;
    }
}

/* A path's kind for the readers that keep what they read (ModfsChange). */
static void change_kind(int n, ModfsChange *out) {
    char rel[PATH_CAP];
    const char *dot;
    if (!out) return;
    node_rel(n, rel, sizeof(rel));
    dot = strrchr(rel, '.');
    if (strncasecmp(rel, "GameData/Vehicles/", 18) == 0 || strncasecmp(rel, "GameData/Locations/", 19) == 0 || strncasecmp(rel, "rFm/", 4) == 0 ||
        (dot && (strcasecmp(dot, ".veh") == 0 || strcasecmp(dot, ".gdb") == 0 || strcasecmp(dot, ".rfm") == 0)))
        out->catalog++;
    if (dot && (strcasecmp(dot, ".wav") == 0 || strcasecmp(dot, ".mp3") == 0 || strcasecmp(dot, ".sfx") == 0)) out->sounds++;
    if (strncasecmp(rel, "UIData/", 7) == 0) out->ui++;
    if (dot && strcasecmp(dot, ".mas") == 0) out->mas++;
}

/* Each file's member for the series' archive sel (-1 none; PORTING "Mod archives (port choice)"): the series' archive's
   own first, read before the game's file of the same path; else the last archive in alphabetical order (the game's
   file, when there is one, read first). Then an entry made over another archive's file (the launcher's rain tyres)
   above that member when it is that very file. Above both, in a multiplayer session (modfs_session), the session's
   archives: the server's own, read wherever they have a file (UIData aside: the menus stay the player's) before the
   series' archive and every other archive, by the server's own rule among them (the last in the session's order: its
   series' archive, else the last by name) and with the game's folder (the session's series' archive before the game's
   file of the same path, any other after it, as the server reads them). Returns the files whose reading changed (out:
   of which kinds). */
static int resolve(int sel, ModfsChange *out) {
    int32_t *se = 0, *ss = 0, *sa = 0, *ahead = 0;
    int i, changed = 0, sidx[MODFS_SESSION_MAX], shead[MODFS_SESSION_MAX], sn = sess_arcs_g(sidx, shead, MODFS_SESSION_MAX), k;
    if (sn) {
        /* (each session's archive's group: a view's parts read as its archive, protocol 22) */
        ahead = xmalloc((size_t)(g.arc_n ? g.arc_n : 1) * sizeof(int32_t));
        for (i = 0; i < g.arc_n; i++) ahead[i] = i;
        for (k = 0; k < sn; k++) ahead[sidx[k]] = shead[k];
    }
    if (sn) {
        int ui = child_of(0, "UIData");
        ss = xmalloc((size_t)g.node_n * sizeof(int32_t));
        sa = xmalloc((size_t)g.node_n * sizeof(int32_t));
        for (i = 0; i < g.node_n; i++) ss[i] = sa[i] = -1;
        /* (in the session's order: the last one read where two have a file) */
        for (k = 0; k < sn; k++) {
            const Arc *a = &g.arcs[sidx[k]];
            for (i = 0; i < a->list.n; i++) {
                int c = a->node[i], up = c;
                if (c <= 0 || a->list.e[i].is_dir || g.nodes[c].is_dir || (a->list.nover && arc_over(&a->list, i))) continue;
                while (up > 0 && g.nodes[up].parent > 0) up = g.nodes[up].parent;
                if (ui > 0 && up == ui) continue;
                ss[c] = i;
                sa[c] = sidx[k];
            }
        }
    }
    if (sel >= 0) {
        const Arc *a = &g.arcs[sel];
        se = xmalloc((size_t)g.node_n * sizeof(int32_t));
        for (i = 0; i < g.node_n; i++) se[i] = -1;
        for (i = 0; i < a->list.n; i++) {
            int c = a->node[i];
            if (c > 0 && !a->list.e[i].is_dir && !g.nodes[c].is_dir && !(a->list.nover && arc_over(&a->list, i))) se[c] = i;
        }
        if (!g.menus) {
            /* ~Mod Menus 0 (the player's choice, 28 November 2026): the menus stay the game's whatever the series,
               every file under UIData read as without a series' archive. */
            int ui = child_of(0, "UIData");
            for (i = 1; ui > 0 && i < g.node_n; i++) {
                int up = i;
                if (se[i] < 0) continue;
                while (g.nodes[up].parent > 0) up = g.nodes[up].parent;
                if (up == ui) se[i] = -1;
            }
        }
    }
    g.first_n = 0;
    for (i = 1; i < g.node_n; i++) {
        Node *n = &g.nodes[i];
        int arc, entry, first, ra, re, na, ne;
        if (n->is_dir) continue;
        if (sa && sa[i] >= 0) {
            arc = sa[i];
            entry = ss[i];
            first = ahead[sa[i]] == sel ? n->game : 0;
        } else if (se && se[i] >= 0) {
            arc = sel;
            entry = se[i];
            first = n->game;
        } else {
            arc = n->base_arc;
            entry = n->base_entry;
            first = 0;
        }
        if (n->over_arc >= 0 && over_fits(n->over_arc, n->over_entry, arc, entry)) {
            arc = n->over_arc;
            entry = n->over_entry;
        }
        node_read(n, &ra, &re);
        n->arc = arc;
        n->entry = entry;
        n->first = (uint8_t)first;
        g.first_n += first;
        node_read(n, &na, &ne);
        if (ra != na || re != ne) {
            changed++;
            change_kind(i, out);
        }
    }
    free(se);
    free(ss);
    free(sa);
    free(ahead);
    if (out) out->files += changed;
    return changed;
}

/* The archive that holds a series' rFm file (its path under the game's root): the one whose member is read there
   without a series chosen; -1 when the game's folder has that file itself or no archive has it. */
static int series_arc(const char *rfm_path) {
    int n = rfm_path && rfm_path[0] ? node_of(rfm_path) : -1, sidx[MODFS_SESSION_MAX], shead[MODFS_SESSION_MAX], sn, k, i;
    if (n <= 0 || g.nodes[n].is_dir) return -1;
    /* in a multiplayer session, the session's archive that has it (the server's series' archive; protocol 22: a view's
       part is its archive's) */
    sn = sess_arcs_g(sidx, shead, MODFS_SESSION_MAX);
    for (k = sn - 1; k >= 0; k--) {
        const Arc *a = &g.arcs[sidx[k]];
        for (i = 0; i < a->list.n; i++)
            if (a->node[i] == n && !a->list.e[i].is_dir) return shead[k];
    }
    if (g.nodes[n].game || g.nodes[n].base_arc < 0) return -1;
    return g.nodes[n].base_arc;
}

static int select_idx(const char *rfm_path, ModfsLog log, ModfsChange *out);

int modfs_select(const char *rfm_path, ModfsLog log, ModfsChange *out) {
    int r;
    idx_lock();
    r = select_idx(rfm_path, log, out);
    idx_unlock();
    return r;
}

static int select_idx(const char *rfm_path, ModfsLog log, ModfsChange *out) {
    char line[700];
    ModfsChange c;
    uint64_t t0 = thread_now_us();
    int sel, was;
    memset(&c, 0, sizeof(c));
    if (out) *out = c;
    if (!g.live) return -1;
    str_copy(g.sel_rfm, sizeof(g.sel_rfm), rfm_path ? rfm_path : "");
    sel = series_arc(rfm_path);
    if (sel == g.sel) return sel;
    was = g.sel;
    g.sel = sel;
    resolve(sel, &c);
    if (c.files) g.gen++;
    c.us = (unsigned)(thread_now_us() - t0);
    if (out) *out = c;
    if (log) {
        if (sel >= 0)
            snprintf(line, sizeof(line),
                     "mods: the series' archive (its rFm %s): %s, read before the game's folder and the other archives (%d of its files "
                     "before the game's own); %d files read from another place than before (%s): %d of the catalogue's, %d sounds, "
                     "%d MAS, %d of UIData; %.2f ms",
                     rfm_path, g.arcs[sel].name, g.first_n, c.files, was >= 0 ? g.arcs[was].name : "no series' archive", c.catalog, c.sounds,
                     c.mas, c.ui, (double)c.us / 1000.0);
        else
            snprintf(line, sizeof(line),
                     "mods: no series' archive (the series' rFm %s is not an archive's): the game's folder first, then the last archive in "
                     "alphabetical order; %d files read from another place than before (%s): %d of the catalogue's, %d sounds, %d MAS, %d "
                     "of UIData; %.2f ms",
                     rfm_path && rfm_path[0] ? rfm_path : "-", c.files, was >= 0 ? g.arcs[was].name : "none", c.catalog, c.sounds, c.mas, c.ui,
                     (double)c.us / 1000.0);
        log(line);
    }
    return sel;
}

/* ---- the multiplayer session's archives (modfs.h modfs_session; docs/MULTIPLAYER.md, "Same name, other content") ---- */

int modfs_session(const char *const *paths, int n, const ModfsView *views, int nviews, ModfsLog log, ModfsChange *out) {
    char line[1200], names[700];
    ModfsChange c;
    int k, i, same, remount = 0, sel, was, sidx[MODFS_SESSION_MAX], sn, vsame;
    size_t at = 0;
    uint64_t t0 = thread_now_us();
    memset(&c, 0, sizeof(c));
    if (out) *out = c;
    if (n < 0) n = 0;
    if (n > MODFS_SESSION_MAX) n = MODFS_SESSION_MAX;
    if (nviews < 0 || !views || !n) nviews = 0;
    if (nviews > MODFS_VIEWS) nviews = MODFS_VIEWS;
    idx_lock();
    same = n == g.sess_n;
    for (k = 0; same && k < n; k++) same = strcmp(paths[k], g.sess[k]) == 0;
    /* protocol 22: the views the same (their archive, their parts, their keys' digest) */
    vsame = nviews == g.view_n;
    for (k = 0; vsame && k < nviews; k++)
        vsame = strcmp(views[k].rel, g.views[k].rel) == 0 && views[k].parts_first == g.views[k].parts_first &&
                views[k].parts_n == g.views[k].parts_n && views[k].nkeep == g.views[k].nkeep && views[k].sum == g.views[k].sum;
    if (same && vsame) {
        idx_unlock();
        return 0;
    }
    if (!vsame) {
        /* a view that comes, changes or goes: the player's archive mounted again with its members hidden, or all of them */
        for (k = 0; k < g.view_n; k++) free(g.views[k].keep);
        memset(g.views, 0, sizeof(g.views));
        g.view_n = 0;
        for (k = 0; k < nviews; k++) {
            str_copy(g.views[k].rel, sizeof(g.views[k].rel), views[k].rel);
            g.views[k].parts_first = views[k].parts_first;
            g.views[k].parts_n = views[k].parts_n;
            g.views[k].nkeep = views[k].nkeep > 0 && views[k].keep ? views[k].nkeep : 0;
            g.views[k].keep = xmalloc(sizeof(uint64_t) * (size_t)(g.views[k].nkeep ? g.views[k].nkeep : 1));
            if (g.views[k].nkeep) memcpy(g.views[k].keep, views[k].keep, sizeof(uint64_t) * (size_t)g.views[k].nkeep);
            qsort(g.views[k].keep, (size_t)g.views[k].nkeep, sizeof(uint64_t), key_cmp);
            g.views[k].sum = views[k].sum;
            g.view_n++;
        }
        remount = 1;
    }
    /* a server's copy (Mods/Servers/...) to mount, or one mounted that leaves the session: the index is made again */
    for (k = 0; k < n && !remount; k++) {
        if (!strchr(paths[k], '/')) continue;
        for (i = 0; i < g.arc_n && name_fs_cmp(g.arcs[i].rel, paths[k]) != 0; i++) {
        }
        remount = i == g.arc_n;
    }
    for (i = 0; i < g.arc_n && !remount; i++) {
        if (!g.arcs[i].rel[0]) continue;
        for (k = 0; k < n && name_fs_cmp(g.arcs[i].rel, paths[k]) != 0; k++) {
        }
        remount = k == n;
    }
    for (k = 0; k < n; k++) str_copy(g.sess[k], sizeof(g.sess[k]), paths[k]);
    g.sess_n = n;
    for (k = 0; k < n && at < sizeof(names); k++) at += (size_t)snprintf(names + at, sizeof(names) - at, "%s%s", k ? ", " : "", paths[k]);
    if (!n) str_copy(names, sizeof(names), "none");
    if (remount || !g.live) {
        idx_unlock();
        if (log) {
            snprintf(line, sizeof(line), "mods: the session's archives: %s (a server's copy to mount or to leave, or a view of an archive "
                     "(%d): the archives mounted again)", names, g.view_n);
            log(line);
        }
        return -1;
    }
    was = g.sel;
    sel = series_arc(g.sel_rfm);
    g.sel = sel;
    resolve(sel, &c);
    if (c.files) g.gen++;
    c.us = (unsigned)(thread_now_us() - t0);
    sn = sess_arcs(sidx, MODFS_SESSION_MAX);
    idx_unlock();
    if (out) *out = c;
    if (log) {
        snprintf(line, sizeof(line),
                 "mods: the session's archives: %s (%d mounted), read before the series' archive and the other archives, by the "
                 "server's rule (UIData aside); the series' archive %s (was %s); %d files read from another place than before: %d of the "
                 "catalogue's, %d sounds, %d MAS, %d of UIData; %.2f ms",
                 names, sn, sel >= 0 ? g.arcs[sel].name : "none", was >= 0 && was < g.arc_n ? g.arcs[was].name : "none", c.files, c.catalog,
                 c.sounds, c.mas, c.ui, (double)c.us / 1000.0);
        log(line);
    }
    return c.files;
}

int modfs_session_has(const char *path) {
    int n, r = 0, k, sidx[MODFS_SESSION_MAX], sn;
    if (!g_idx_on) return 0;
    idx_lock();
    if (g.live && g.sess_n && (n = node_of(path)) > 0 && !g.nodes[n].is_dir) {
        sn = sess_arcs(sidx, MODFS_SESSION_MAX);
        for (k = 0; k < sn && !r; k++) r = g.nodes[n].arc == sidx[k] && (g.nodes[n].first || !g.nodes[n].game);
    }
    idx_unlock();
    return r;
}

/* modfs_member_deflated (modfs.h), under the index's lock: the node's member when it is a zip's deflated one. */
static int deflated_of(int nd, ModfsRaw *out) {
    const Node *node = &g.nodes[nd];
    const Arc *a;
    const ArcEntry *e;
    SysIo s;
    ArcIo io;
    uint64_t at;
    if (node->is_dir || node->arc < 0 || node->arc >= g.arc_n) return 0;
    a = &g.arcs[node->arc];
    if (node->entry < 0 || node->entry >= a->list.n) return 0;
    e = &a->list.e[node->entry];
    if (a->kind != ARC_ZIP || e->method != ARC_DEFLATE || !e->readable || !e->has_crc || !io_open(a, &s, &io)) return 0;
    at = arc_zip_data(&io, e);
    plat_sys_close(s.fd);
    if (!at || at + e->packed > io.size) return 0;
    str_copy(out->archive, sizeof(out->archive), a->path);
    out->at = at;
    out->packed = e->packed;
    out->size = e->size;
    out->crc = e->crc;
    return 1;
}

int modfs_member_deflated(const char *path, ModfsRaw *out) {
    PlatStat st;
    int nd, r = 0;
    memset(out, 0, sizeof(*out));
    if (!g_idx_on) return 0;
    /* The rule plat_open follows: the series' archive's file first, then the machine's own file, then the archives'. */
    idx_lock();
    nd = g.live ? first_node(path) : -1;
    if (nd > 0) {
        r = deflated_of(nd, out);
        idx_unlock();
        return r;
    }
    idx_unlock();
    if (loose_stat(path, &st) == 0) return 0;
    idx_lock();
    nd = g.live ? node_of(path) : -1;
    if (nd > 0) r = deflated_of(nd, out);
    idx_unlock();
    return r;
}

/* modfs_member_crc (modfs.h), under the index's lock: the node's member's size and CRC-32 when it is a zip's. */
static int member_crc_of(int nd, uint64_t *size, uint32_t *crc) {
    const Node *node = &g.nodes[nd];
    const Arc *a;
    const ArcEntry *e;
    if (node->is_dir || node->arc < 0 || node->arc >= g.arc_n) return 0;
    a = &g.arcs[node->arc];
    if (node->entry < 0 || node->entry >= a->list.n) return 0;
    e = &a->list.e[node->entry];
    if (a->kind != ARC_ZIP || !e->readable || !e->has_crc) return 0;
    *size = e->size;
    *crc = e->crc;
    return 1;
}

int modfs_member_crc(const char *path, uint64_t *size, uint32_t *crc) {
    PlatStat st;
    int nd, r = 0;
    if (!g_idx_on) return 0;
    /* (the rule plat_open follows, as modfs_member_deflated) */
    idx_lock();
    nd = g.live ? first_node(path) : -1;
    if (nd > 0) {
        r = member_crc_of(nd, size, crc);
        idx_unlock();
        return r;
    }
    idx_unlock();
    if (loose_stat(path, &st) == 0) return 0;
    idx_lock();
    nd = g.live ? node_of(path) : -1;
    if (nd > 0) r = member_crc_of(nd, size, crc);
    idx_unlock();
    return r;
}

/* modfs_peek's sink: the wanted entry's first bytes, then a stop. */
typedef struct PeekSink {
    int want;
    uint8_t *p;
    size_t n, cap;
} PeekSink;

static int pk_begin(void *ctx, int entry) {
    return ((PeekSink *)ctx)->want == entry;
}

static int pk_write(void *ctx, const void *p, size_t n) {
    PeekSink *k = ctx;
    size_t m = n < k->cap - k->n ? n : k->cap - k->n;
    memcpy(k->p + k->n, p, m);
    k->n += m;
    return k->n < k->cap;
}

static void pk_end(void *ctx, int entry, int ok) {
    (void)ctx;
    (void)entry;
    (void)ok;
}

static size_t peek_idx(const char *path, void *buf, size_t n);

size_t modfs_peek(const char *path, void *buf, size_t n) {
    size_t r;
    idx_lock();
    r = peek_idx(path, buf, n);
    idx_unlock();
    return r;
}

static size_t peek_idx(const char *path, void *buf, size_t n) {
    int nd = g.live ? first_node(path) : -1, fd, r;
    if (nd <= 0) {
        fd = loose_open(path, PLAT_O_READ);
        if (fd >= 0 || !g.live) {
            r = fd >= 0 ? plat_sys_read(fd, buf, n) : 0;
            if (fd >= 0) plat_sys_close(fd);
            return r > 0 ? (size_t)r : 0;
        }
        nd = node_of(path);
        if (nd <= 0 || g.nodes[nd].is_dir) return 0;
    }
    {
        Arc *a = &g.arcs[g.nodes[nd].arc];
        int entry = g.nodes[nd].entry, ready;
        const ArcEntry *e = &a->list.e[entry];
        thread_mutex_lock(&g.unpack);
        ready = a->ready[entry];
        thread_mutex_unlock(&g.unpack);
        if (a->kind == ARC_ZIP && e->method != ARC_STORED && e->size && !ready) {
            PeekSink k;
            ArcSink sink;
            SysIo s;
            ArcIo io;
            char err[200];
            if (!e->readable || !io_open(a, &s, &io)) return 0;
            k.want = entry;
            k.p = buf;
            k.n = 0;
            k.cap = n;
            sink.ctx = &k;
            sink.begin = pk_begin;
            sink.write = pk_write;
            sink.end = pk_end;
            arc_unpack_zip(&a->list, &io, entry, &sink, err, sizeof(err));
            plat_sys_close(s.fd);
            return k.n;
        }
        fd = member_open(nd);
        if (fd < 0) return 0;
        r = plat_read(fd, buf, n);
        plat_close(fd);
        return r > 0 ? (size_t)r : 0;
    }
}

/* A file's CRC-32 through the given open (0 when it cannot be read). */
static int crc_of(int fd, int sys, uint32_t *crc) {
    static uint8_t buf[1 << 16];
    uLong c = crc32(0L, Z_NULL, 0);
    int n;
    if (fd < 0) return 0;
    while ((n = sys ? plat_sys_read(fd, buf, sizeof(buf)) : plat_read(fd, buf, sizeof(buf))) > 0) c = crc32(c, buf, (uInt)n);
    if (sys) plat_sys_close(fd);
    else plat_close(fd);
    *crc = (uint32_t)c;
    return 1;
}

void modfs_check(ModfsLog log) {
    char line[900], rel[PATH_CAP], path[PATH_CAP];
    int i, both = 0, same = 0, arc_read = 0, game_read = 0, other = 0, unread = 0;
    if (!g.live || !log) return;
    for (i = 1; i < g.node_n; i++) {
        const Node *n = &g.nodes[i];
        const ArcEntry *e;
        uint32_t got = 0, loose = 0;
        int have_loose;
        if (n->is_dir || !n->game || n->arc < 0 || n->entry < 0) continue;
        both++;
        node_rel(i, rel, sizeof(rel));
        snprintf(path, sizeof(path), "%s/%s", g.root, rel);
        e = &g.arcs[n->arc].list.e[n->entry];
        have_loose = crc_of(plat_sys_open(path, PLAT_O_READ), 1, &loose);
        if (!crc_of(plat_open(path, PLAT_O_READ), 0, &got)) {
            unread++;
            continue;
        }
        if (have_loose && e->has_crc && loose == e->crc) {
            same++;
            continue;
        }
        if (e->has_crc && got == e->crc) arc_read++;
        else if (have_loose && got == loose) game_read++;
        else other++;
        snprintf(line, sizeof(line), "modcheck: %s: read %s (CRC %08x; %s's member %08x, the game's file %08x)", rel,
                 e->has_crc && got == e->crc ? "the archive's" : have_loose && got == loose ? "the game's" : "NEITHER", (unsigned)got,
                 g.arcs[n->arc].name, (unsigned)e->crc, (unsigned)loose);
        log(line);
    }
    snprintf(line, sizeof(line),
             "modcheck: series' archive %s: %d names both the archives and the game's folder have: %d the same bytes, %d different read from "
             "the archive, %d different read from the game's folder, %d read from neither, %d not read",
             g.sel >= 0 ? g.arcs[g.sel].name : "none", both, same, arc_read, game_read, other, unread);
    log(line);
}

void modfs_set_menus(int on) {
    g.menus = on != 0;
}

void modfs_set_folders(int mode) {
    g.folders = mode > 0 ? 1 : mode < 0 ? -1 : 0;
}

int modfs_folders(void) {
    return g.folders > 0;
}

int modfs_folder_count(void) {
    return g.folder_n;
}

int modfs_folders_mounted(void) {
    return g.live ? g.folder_mounted : 0;
}

void modfs_folders_fresh(void) {
    /* (the menus' thread, while nothing loads: a reader keeping a file's directory checks it at its next lookup) */
    if (g.live && g.folder_mounted) g.gen++;
}

int modfs_from_folder(const char *path) {
    PlatStat st;
    int n, r;
    if (!g.live || !g.folder_mounted) return 0;
    idx_lock();
    n = g.live ? first_node(path) : -1;
    if (n <= 0 && g.live) {
        idx_unlock();
        if (loose_stat(path, &st) == 0) return 0;
        idx_lock();
        n = g.live ? node_of(path) : -1;
    }
    r = n > 0 && !g.nodes[n].is_dir && g.nodes[n].arc >= 0 && g.nodes[n].arc < g.arc_n && g.arcs[g.nodes[n].arc].kind == ARC_DIR;
    idx_unlock();
    return r;
}

/* rfm_file in an rFm folder of abs or of its folders, at most depth folders down (a mod's content starts at most 3
   folders down, modarc.h arc_mounts); the game's content folders are not walked (an rFm is never in them). */
static int rfm_under(const char *abs, const char *rfm_file, int depth) {
    PlatDirEntry ent;
    char *subs = 0;
    int d, ns = 0, i, hit = 0;
    if (depth < 0 || (d = plat_sys_dir_open(abs)) < 0) return 0;
    while (!hit && plat_sys_dir_read(d, &ent) > 0) {
        if (!ent.st.is_dir || ent.name[0] == '.') continue;
        if (name_fs_cmp(ent.name, "rFm") == 0) {
            char f[PATH_CAP];
            PlatStat st;
            snprintf(f, sizeof(f), "%s/%s/%s", abs, ent.name, rfm_file);
            hit = plat_sys_stat(f, &st) == 0 && !st.is_dir;
        } else if (name_fs_cmp(ent.name, "GameData") && name_fs_cmp(ent.name, "UIData") && name_fs_cmp(ent.name, "Vehicles") &&
                   name_fs_cmp(ent.name, "Locations")) {
            subs = xrealloc(subs, (size_t)(ns + 1) * 256);
            str_copy(subs + (size_t)ns * 256, 256, ent.name);
            ns++;
        }
    }
    plat_sys_dir_close(d);
    for (i = 0; !hit && i < ns; i++) {
        char sub[PATH_CAP];
        snprintf(sub, sizeof(sub), "%s/%s", abs, subs + (size_t)i * 256);
        hit = rfm_under(sub, rfm_file, depth - 1);
    }
    free(subs);
    return hit;
}

int modfs_folder_has(const char *root, const char *file, char *folder, size_t cap) {
    PlatDirEntry ent;
    char mods[PATH_CAP];
    int d, hit = 0;
    if (cap) folder[0] = 0;
    if (!root || !root[0] || !file || !file[0]) return 0;
    snprintf(mods, sizeof(mods), "%s/Mods", root);
    if ((d = plat_sys_dir_open(mods)) < 0) return 0;
    while (!hit && plat_sys_dir_read(d, &ent) > 0) {
        char abs[PATH_CAP];
        if (!ent.st.is_dir || !strcmp(ent.name, ".") || !strcmp(ent.name, "..") || own_folder(ent.name)) continue;
        snprintf(abs, sizeof(abs), "%s/%s", mods, ent.name);
        if ((hit = rfm_under(abs, file, 4)) != 0) str_copy(folder, cap, ent.name);
    }
    plat_sys_dir_close(d);
    return hit;
}

unsigned modfs_generation(void) {
    return g.gen;
}

const char *modfs_selected(void) {
    return g.live && g.sel >= 0 ? g.arcs[g.sel].name : "";
}

/* The cache's folders of archives no longer mounted (gone from Mods, turned off) removed; returns the bytes. */
static uint64_t cache_sweep(ModfsLog log) {
    PlatDirEntry ent;
    char line[PATH_CAP + 160], gone_dirs[16][32];
    uint64_t total = 0;
    int d = plat_sys_dir_open(g.cache), ng = 0, k;
    if (d < 0) return 0;
    while (plat_sys_dir_read(d, &ent) > 0) {
        char key[PATH_CAP];
        int keep = 0;
        if (!ent.st.is_dir || strlen(ent.name) != 16 || strspn(ent.name, "0123456789abcdef") != 16) continue;
        snprintf(key, sizeof(key), "%s/%s", g.cache, ent.name);
        for (k = 0; k < g.arc_n && !keep; k++) keep = strcmp(key, g.arcs[k].cache) == 0;
        if (!keep && ng < 16) str_copy(gone_dirs[ng++], sizeof(gone_dirs[0]), ent.name);
    }
    plat_sys_dir_close(d);
    for (k = 0; k < ng; k++) {
        char dir[PATH_CAP];
        uint64_t gone;
        snprintf(dir, sizeof(dir), "%s/%s", g.cache, gone_dirs[k]);
        gone = cache_wipe(dir, 1);
        total += gone;
        snprintf(line, sizeof(line), "mods: cache %s of an archive no longer in Mods (or turned off): removed (%.1f MiB)", dir,
                 (double)gone / 1048576.0);
        log(line);
    }
    return total;
}

/* The windows' and the cache's locks, once (a mount, or ~Mods Folder Only's listings without an archive). */
static int mutexes_make(void) {
    if (g_mutexes) return 1;
    if (thread_mutex_create(&g.lock, "modfs") != 0 || thread_mutex_create(&g.unpack, "modfs unpack") != 0) return 0;
    g_mutexes = 1;
    return 1;
}

/* ~Mods Folder Only's walk: the folder abs (rel under the root) of the game's own content, its entries that are not
   (the top-most only: a mod's folder once) logged, its own folders walked. */
static void only_walk(const char *abs, const char *rel, int depth, ModfsLog log, int *items) {
    PlatDirEntry ent;
    char *names = 0;
    unsigned char *dirs = 0;
    size_t used = 0, cap = 0;
    int d = plat_sys_dir_open(abs), n = 0, i;
    const char *p;
    if (d < 0) return;
    while (plat_sys_dir_read(d, &ent) > 0) {
        size_t len = strlen(ent.name) + 1;
        if (!strcmp(ent.name, ".") || !strcmp(ent.name, "..")) continue;
        if (used + len > cap) {
            while (used + len > cap) cap = cap ? cap * 2 : 4096;
            names = xrealloc(names, cap);
        }
        memcpy(names + used, ent.name, len);
        used += len;
        dirs = xrealloc(dirs, (size_t)n + 1);
        dirs[n++] = (unsigned char)ent.st.is_dir;
    }
    plat_sys_dir_close(d);
    for (i = 0, p = names; i < n; i++, p += strlen(p) + 1) {
        char crel[PATH_CAP], cabs[PATH_CAP], line[PATH_CAP + 200];
        int k;
        snprintf(crel, sizeof(crel), "%s/%s", rel, p);
        k = stock_path(crel);
        if (k == STOCK_NOT) {
            (*items)++;
            if (*items <= 1000 && log) {
                snprintf(line, sizeof(line), "mods: %s%s: not in Mods: ignored (%s installed loose; ~Mods Folder Only)", crel, dirs[i] ? "/" : "",
                         dirs[i] ? "a folder" : "a file");
                log(line);
            }
        } else if (k == STOCK_GAME && dirs[i] && depth < 16) {
            snprintf(cabs, sizeof(cabs), "%s/%s", abs, p);
            only_walk(cabs, crel, depth + 1, log, items);
        }
    }
    free(names);
    free(dirs);
}

int modfs_only_mods(const char *root, int on, ModfsLog log) {
    char line[PATH_CAP + 400];
    uint64_t t0 = thread_now_us();
    int items = 0, t, dirs = 0, files = 0;
    const char *tree;
    g_only.on = 0;
    if (!root || !root[0]) return 0;
    if (!on) {
        if (log) log("mods: ~Mods Folder Only 0: every loose file of the game's folder is read, as the game");
        return 0;
    }
    /* The index's lock (plat_open and the others take this layer's path from now on) and the windows' (the listings
       of the catalogue's folders are this layer's). */
    if (!g_idx_on && thread_mutex_create(&g_idx, "modfs index") == 0) g_idx_on = 1;
    if (!g_idx_on || !mutexes_make()) {
        if (log) log("mods: ~Mods Folder Only: the file layer's locks cannot be made: every loose file is read");
        return 0;
    }
    str_copy(g_only.root, sizeof(g_only.root), root);
    g_only.on = 1;
    for (t = 0; (tree = stock_tree(t)) != 0; t++) {
        char abs[PATH_CAP];
        snprintf(abs, sizeof(abs), "%s/%s", root, tree);
        only_walk(abs, tree, 0, log, &items);
    }
    stock_counts(&dirs, &files);
    if (items > 1000 && log) {
        snprintf(line, sizeof(line), "mods: %d more items installed loose not in Mods: ignored", items - 1000);
        log(line);
    }
    if (log) {
        snprintf(line, sizeof(line),
                 "mods: ~Mods Folder Only 1: %d item%s installed loose ignored; under rFm, GameData/Vehicles, GameData/Locations and "
                 "GameData/Talent only the game's own content (a clean rFactor 1.255's %d folders and %d files) and the archives of "
                 "Mods are read (Open-rFactor.exe's Mods page tidies a loose mod into Mods); %.1f ms",
                 items, items == 1 ? "" : "s", dirs, files, (double)(thread_now_us() - t0) / 1000.0);
        log(line);
    }
    return items;
}

static int mount_idx(const char *root, int mode, const char *disabled, ModfsLog log);

int modfs_mount(const char *root, int mode, const char *disabled, ModfsLog log) {
    int r;
    if (g.live || !root || !root[0] || mode <= 0) return 0;
    /* The index's lock, before any other thread reads a file (the remount after a download needs it, modfs_remount). */
    if (!g_idx_on && thread_mutex_create(&g_idx, "modfs index") == 0) g_idx_on = 1;
    g.mode = mode;
    idx_lock();
    r = mount_idx(root, mode, disabled, log);
    idx_unlock();
    return r;
}

int modfs_remount(const char *root, const char *disabled, const char *rfm_path, ModfsLog log) {
    char line[200];
    const char *why;
    int r, i;
    uint64_t t0 = thread_now_us();
    if (!g_idx_on || g.mode <= 0) return -1;
    idx_lock();
    if (g.live) {
        /* The index and the archives' lists let go of (the windows opened keep their machine's handles; a member's
           cache stays where its archive's stamp keeps it). */
        for (i = 0; i < g.arc_n; i++) {
            arc_list_free(&g.arcs[i].list);
            free(g.arcs[i].node);
            free(g.arcs[i].ready);
        }
        free(g.arcs);
        free(g.nodes);
        free(g.pool);
        free(g.slots);
        g.arcs = 0;
        g.arc_n = 0;
        g.nodes = 0;
        g.node_n = g.node_cap = 0;
        g.pool = 0;
        g.pool_n = g.pool_cap = 0;
        g.slots = 0;
        g.slot_cap = 0;
        g.sel = -1;
        g.first_n = 0;
        g.live = 0;
    }
    why = g.folders_was != g.folders ? (g.folders > 0 ? "the folders of Mods brought back, offline" : "the folders of Mods left out: online")
                                     : "a download added one, or the session's archives changed";
    r = mount_idx(root, g.mode, disabled, log);
    g.gen++;
    if (rfm_path && rfm_path[0]) select_idx(rfm_path, log, 0);
    for (i = 0; i < g.arc_n; i++)
        if (g.arcs[i].view >= 0) {
            /* protocol 22: the player's archive read as the server's of that name */
            char vl[700];
            snprintf(vl, sizeof(vl),
                     "mods: %s read as the server's archive of that name for the session: %d of its files mounted, %d under "
                     "GameData and rFm hidden (the server's has them otherwise or not at all), %d part(s) of the server's read above it",
                     g.arcs[i].name, g.arcs[i].files, g.arcs[i].hidden, g.views[g.arcs[i].view].parts_n);
            log(vl);
        }
    idx_unlock();
    snprintf(line, sizeof(line), "mods: the archives mounted again (%s): %d archive%s, %.1f ms", why, r, r == 1 ? "" : "s",
             (double)(thread_now_us() - t0) / 1000.0);
    log(line);
    return r;
}

static void rooms_mount(Found *rf, int nr, int mode, ModfsLog log);

static int mount_idx(const char *root, int mode, const char *disabled, ModfsLog log) {
    Found *found = 0, *rf = 0;  /* (rf: the showrooms' folder's entries) */
    Arc *pre = 0;           /* the folders' lists, by their place in found */
    PlatDirEntry ent;
    char line[900];
    int d, nf = 0, fcap = 0, i, rar = 0, off = 0, skipped7 = 0, bad = 0, twin = 0, nr = 0, rcap = 0, rooms;
    uint64_t t0 = thread_now_us(), cache_bytes = 0;
    unsigned cache_files = 0;
    size_t index_bytes;
    if (g.live || !root || !root[0] || mode <= 0) return 0;
    str_copy(g.root, sizeof(g.root), root);
    snprintf(g.mods, sizeof(g.mods), "%s/Mods", root);
    snprintf(g.cache, sizeof(g.cache), "%s/mods", plat_cache_dir());
    g.folder_n = g.folder_mounted = 0;
    g.folders_was = g.folders;
    d = plat_sys_dir_open(g.mods);
    if (d >= 0) {
        while (plat_sys_dir_read(d, &ent) > 0) {
            int kind;
            if (ent.st.is_dir) {
                /* a folder of Mods: a mod being edited, offline (~Mod Folders); the port's own folders are none */
                const char *own;
                if (!strcmp(ent.name, ".") || !strcmp(ent.name, "..")) continue;
                if ((own = own_folder(ent.name)) != 0) {
                    snprintf(line, sizeof(line), "mods: %s/: not a mod: %s", ent.name, own);
                    log(line);
                    continue;
                }
                g.folder_n++;
                if (g.folders <= 0) {
                    snprintf(line, sizeof(line), "mods: %s/: a folder, not read: %s", ent.name,
                             g.folders == 0 ? "the multiplayer reads the archives of Mods only (a folder is a mod offline)"
                                            : "~Mod Folders 0");
                    log(line);
                    continue;
                }
                kind = ARC_DIR;
            } else {
                kind = arc_kind_of_name(ent.name);
                if (kind == ARC_NONE) continue;
            }
            if (nf == fcap) {
                fcap = fcap ? fcap * 2 : 16;
                found = xrealloc(found, (size_t)fcap * sizeof(Found));
            }
            str_copy(found[nf].name, sizeof(found[nf].name), ent.name);
            snprintf(found[nf].key, sizeof(found[nf].key), "%s%s", ent.name, kind == ARC_DIR ? ".zip" : "");
            found[nf].st = ent.st;
            found[nf].rel[0] = 0;
            nf++;
        }
        plat_sys_dir_close(d);
    }
    /* The session's copies of a server's archives (modfs_session: Mods/Servers/<its fingerprint>/<its name>, its name
       kept), mounted after every other archive while the session lasts, never offline. */
    for (i = 0; i < g.sess_n; i++) {
        char sp[PATH_CAP];
        PlatStat st;
        const char *base = strrchr(g.sess[i], '/');
        if (!base) continue;
        snprintf(sp, sizeof(sp), "%s/%s", g.mods, g.sess[i]);
        if (plat_sys_stat(sp, &st) != 0 || st.is_dir || arc_kind_of_name(base + 1) == ARC_NONE) continue;
        if (nf == fcap) {
            fcap = fcap ? fcap * 2 : 16;
            found = xrealloc(found, (size_t)fcap * sizeof(Found));
        }
        str_copy(found[nf].name, sizeof(found[nf].name), base + 1);
        str_copy(found[nf].key, sizeof(found[nf].key), g.sess[i]);
        found[nf].st = st;
        str_copy(found[nf].rel, sizeof(found[nf].rel), g.sess[i]);
        nf++;
    }
    /* The showrooms' folder (Mods/Showrooms): its folders and archives, each read as a showroom only (rooms_mount). */
    g_room_n = 0;
    {
        char sdir[PATH_CAP];
        snprintf(sdir, sizeof(sdir), "%s/Showrooms", g.mods);
        d = plat_sys_dir_open(sdir);
        if (d >= 0) {
            while (plat_sys_dir_read(d, &ent) > 0) {
                if (ent.st.is_dir ? ent.name[0] == '.' : arc_kind_of_name(ent.name) == ARC_NONE) continue;
                if (nr == rcap) {
                    rcap = rcap ? rcap * 2 : 8;
                    rf = xrealloc(rf, (size_t)rcap * sizeof(Found));
                }
                str_copy(rf[nr].name, sizeof(rf[nr].name), ent.name);
                str_copy(rf[nr].key, sizeof(rf[nr].key), ent.name);
                rf[nr].st = ent.st;
                nr++;
            }
            plat_sys_dir_close(d);
        }
    }
    if (!nf && !nr) {
        /* No archive: nothing mounted, nothing held; the cache of archives gone is removed. */
        uint64_t gone = cache_sweep(log);
        snprintf(line, sizeof(line), "mods: no archive%s in %s (~Mod Archives %d): nothing mounted%s", g.folders > 0 ? " or folder" : "", g.mods, mode,
                 gone ? ", the cache of the archives gone removed" : "");
        log(line);
        return 0;
    }
    if (!mutexes_make()) {
        free(found);
        free(rf);
        return 0;
    }
    /* The archives in alphabetical order (without case): the last one is read where two hold the same file. */
    if (nf > 1) qsort(found, (size_t)nf, sizeof(Found), found_order);
    g.arcs = xmalloc((size_t)(nf + nr ? nf + nr : 1) * sizeof(Arc));
    memset(g.arcs, 0, (size_t)(nf + nr ? nf + nr : 1) * sizeof(Arc));
    /* The folders walked first (their lists made, their content found), so that an archive of a folder's name (left for
       it) is known before its place in the order (a MyMod.7z comes before the folder MyMod, read as MyMod.zip). */
    for (i = 0; i < nf; i++) {
        Arc *a;
        char err[200] = "";
        if (!found[i].st.is_dir) continue;
        if (disabled && name_in_list(found[i].name, disabled)) {
            snprintf(line, sizeof(line), "mods: %s/: turned off (DisabledMods), not mounted", found[i].name);
            log(line);
            off++;
            found[i].st.size = 0;
            continue;
        }
        if (!pre) {
            pre = xmalloc((size_t)nf * sizeof(Arc));
            memset(pre, 0, (size_t)nf * sizeof(Arc));
        }
        a = &pre[i];
        snprintf(a->path, sizeof(a->path), "%s/%s", g.mods, found[i].name);
        str_copy(a->name, sizeof(a->name), found[i].name);
        a->mtime = found[i].st.mtime;
        a->kind = ARC_DIR;
        found[i].st.size = 0;
        /* a folder: its walk is its list; its files are read where they are (member_open), never cached */
        if (!folder_list(a, err, sizeof(err))) {
            snprintf(line, sizeof(line), "mods: %s/: not mounted: %s", a->name, err[0] ? err : "an empty folder (no file in it)");
            log(line);
            arc_list_free(&a->list);
            bad++;
            continue;
        }
        a->mount_n = arc_mounts(&a->list, a->name, a->mounts, ARC_MOUNTS_MAX);
        if (!a->mount_n) {
            snprintf(line, sizeof(line),
                     "mods: %s/: not mounted: no game content found (no GameData, rFm or UIData folder, no Vehicles or Locations "
                     "folder, no VEH or GDB file)",
                     a->name);
            log(line);
            arc_list_free(&a->list);
            bad++;
            continue;
        }
        found[i].st.size = 1;   /* (a folder mounted: its place in the order below) */
    }
    slots_grow();
    node_add(-1, "", 1, -1);
    for (i = 0; i < nf; i++) {
        Arc *a = &g.arcs[g.arc_n];
        char path[PATH_CAP], err[200] = "", stem[256], *dot;
        SysIo s;
        ArcIo io;
        uint8_t head[8];
        int kind = found[i].st.is_dir ? ARC_DIR : arc_kind_of_name(found[i].name), k, f;
        if (kind == ARC_DIR) {
            if (!found[i].st.size) continue;
            *a = pre[i];
            a->node = xmalloc((size_t)(a->list.n ? a->list.n : 1) * sizeof(int32_t));
            a->ready = xmalloc((size_t)(a->list.n ? a->list.n : 1));
            for (k = 0; k < a->list.n; k++) a->node[k] = -1;
            memset(a->ready, 0, (size_t)(a->list.n ? a->list.n : 1));
            g.arc_n++;
            g.folder_mounted++;
            mount_entries(g.arc_n - 1);
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", g.mods, found[i].rel[0] ? found[i].rel : found[i].name);
        if (!found[i].rel[0] && disabled && name_in_list(found[i].name, disabled)) {
            snprintf(line, sizeof(line), "mods: %s: turned off (DisabledMods), not mounted", found[i].name);
            log(line);
            off++;
            continue;
        }
        /* An archive of the name of a folder mounted (its name without its extension): the folder is read, being
           edited; the multiplayer reads the archive. */
        for (f = found[i].rel[0] ? nf : 0; f < nf && !(found[f].st.is_dir && found[f].st.size && twin_of(found[i].name, found[f].name)); f++) {
        }
        if (f < nf) {
            snprintf(line, sizeof(line),
                     "mods: %s: not mounted: the folder %s/ of the same name is read in its place (a mod being edited, offline; the "
                     "multiplayer reads this archive)",
                     found[i].name, found[f].name);
            log(line);
            twin++;
            continue;
        }
        memset(a, 0, sizeof(*a));
        str_copy(a->path, sizeof(a->path), path);
        str_copy(a->name, sizeof(a->name), found[i].name);
        str_copy(a->rel, sizeof(a->rel), found[i].rel);
        a->size = found[i].st.size;
        a->mtime = found[i].st.mtime;
        if (!io_open(a, &s, &io)) {
            snprintf(line, sizeof(line), "mods: %s: cannot be opened, not mounted", a->name);
            log(line);
            bad++;
            continue;
        }
        if (io.size >= 8 && sys_pread(&s, head, 8, 0) && arc_kind(head, 8) != ARC_NONE) kind = arc_kind(head, 8);
        if (kind == ARC_RAR) {
            plat_sys_close(s.fd);
            snprintf(line, sizeof(line),
                     "mods: %s: a RAR archive is not read (the UnRAR licence does not allow it in a GPL program): unpack it and pack it "
                     "again as .zip or .7z (Open-rFactor.exe's Mods page packs a folder)",
                     a->name);
            log(line);
            rar++;
            continue;
        }
        if (kind == ARC_7Z && mode < 2) {
            plat_sys_close(s.fd);
            snprintf(line, sizeof(line), "mods: %s: 7z archives are not read on this machine (~Mod Archives %d: zip only), not mounted",
                     a->name, mode);
            log(line);
            skipped7++;
            continue;
        }
        if (!arc_list(&a->list, &io, err, sizeof(err))) {
            plat_sys_close(s.fd);
            arc_list_free(&a->list);
            snprintf(line, sizeof(line), "mods: %s: not mounted: %s", a->name, err);
            log(line);
            bad++;
            continue;
        }
        plat_sys_close(s.fd);
        str_copy(stem, sizeof(stem), a->name);
        dot = strrchr(stem, '.');
        if (dot) *dot = 0;
        a->kind = a->list.kind;
        a->mount_n = arc_mounts(&a->list, stem, a->mounts, ARC_MOUNTS_MAX);
        if (!a->mount_n) {
            snprintf(line, sizeof(line),
                     "mods: %s: not mounted: no game content found (no GameData, rFm or UIData folder, no Vehicles or Locations "
                     "folder, no VEH or GDB file)",
                     a->name);
            log(line);
            arc_list_free(&a->list);
            bad++;
            continue;
        }
        /* (a session's copy keyed by its path: an archive of Mods may have its name) */
        snprintf(a->cache, sizeof(a->cache), "%s/%016llx", g.cache, (unsigned long long)fnv64_ci(a->rel[0] ? a->rel : a->name));
        a->node = xmalloc((size_t)(a->list.n ? a->list.n : 1) * sizeof(int32_t));
        a->ready = xmalloc((size_t)(a->list.n ? a->list.n : 1));
        for (k = 0; k < a->list.n; k++) a->node[k] = -1;
        memset(a->ready, 0, (size_t)(a->list.n ? a->list.n : 1));
        g.arc_n++;
        mount_entries(g.arc_n - 1);
    }
    /* The showrooms after the mods: their own paths, which no mod's file reaches (arc_mounts maps none under Mods). */
    rooms = g.arc_n;
    rooms_mount(rf, nr, mode, log);
    rooms = g.arc_n - rooms;
    free(rf);
    free(found);
    free(pre);
    for (i = 0; i < g.arc_n; i++) mount_overs(i);
    /* (a folder's names kept: its files are opened by them) */
    for (i = 0; i < g.arc_n; i++) {
        if (g.arcs[i].kind != ARC_DIR) arc_list_drop_names(&g.arcs[i].list);
    }
    sort_children();
    game_clashes(0, g.root);
    /* Each file's member without a series chosen (modfs_select chooses one once the profile's series is known); an
       entry made over another archive's file that is not the one read at its path is set aside for the log. */
    resolve(-1, 0);
    for (i = 1; i < g.node_n; i++) {
        const Node *n = &g.nodes[i];
        if (!n->is_dir && n->over_arc >= 0 && n->arc != n->over_arc) {
            char rel[PATH_CAP];
            node_rel(i, rel, sizeof(rel));
            aside_note(n->over_arc, n->over_entry, n->base_arc, n->base_entry, rel);
        }
    }
    /* The cache: each archive's folder kept when its stamp is the archive's, emptied when it changed; the folders of
       archives no longer there removed. */
    {
        char text[PATH_CAP + 200], kept[PATH_CAP + 200];
        for (i = 0; i < g.arc_n; i++) {
            Arc *a = &g.arcs[i];
            char path[PATH_CAP];
            if (a->kind == ARC_DIR) continue;
            snprintf(path, sizeof(path), "%s/archive.txt", a->cache);
            stamp_text(a, text, sizeof(text));
            if (read_small(path, kept, sizeof(kept))) {
                if (strcmp(text, kept) != 0) {
                    uint64_t gone = cache_wipe(a->cache, 0);
                    snprintf(line, sizeof(line), "mods: %s: changed since its cache was made: its cache emptied (%.1f MiB)", a->name,
                             (double)gone / 1048576.0);
                    log(line);
                } else {
                    a->cache_made = 1;
                    d = plat_sys_dir_open(a->cache);
                    if (d >= 0) {
                        while (plat_sys_dir_read(d, &ent) > 0) {
                            if (!ent.st.is_dir && strcmp(ent.name, "archive.txt") != 0) {
                                cache_files++;
                                cache_bytes += ent.st.size;
                            }
                        }
                        plat_sys_dir_close(d);
                    }
                }
            }
        }
        cache_sweep(log);
    }
    for (i = 0; i < g.arc_n; i++) {
        Arc *a = &g.arcs[i];
        char where[600];
        size_t at = 0;
        int m;
        for (m = 0; m < a->mount_n && at < sizeof(where); m++)
            at += (size_t)snprintf(where + at, sizeof(where) - at, "%s\"%s\" as %s%s", m ? ", " : "", a->mounts[m].from[0] ? a->mounts[m].from : "its top",
                                   a->mounts[m].to[0] ? "" : "the game's folder", a->mounts[m].to);
        if (a->showroom) {
            /* (rooms_mount said what it is; its files only here) */
            snprintf(line, sizeof(line), "mods: Showrooms/%s: %s, %.1f MiB, %d file%s mounted as %s (a showroom only, never a mod)", a->name,
                     a->kind == ARC_7Z ? "7z" : "zip", (double)a->size / 1048576.0, a->files, a->files == 1 ? "" : "s", where);
        } else if (a->kind == ARC_DIR) {
            snprintf(line, sizeof(line),
                     "mods: %s/: folder, %.1f MiB, %d file%s mounted (read in place, as they are at each opening: a mod being edited, "
                     "offline; walked in %.1f ms), %s; brings %d VEH, %d GDB, %d rFm",
                     a->name, (double)a->size / 1048576.0, a->files, a->files == 1 ? "" : "s", a->walk_ms, where, a->veh, a->gdb, a->rfm);
        } else if (a->kind == ARC_7Z) {
            uint64_t most = 0;
            uint32_t f;
            int streamed = 1;
            for (f = 0; f < a->list.folders; f++) {
                int s1;
                uint64_t mb = arc_7z_block_memory(&a->list, f, &s1);
                if (mb > most) most = mb;
                if (!s1) streamed = 0;
            }
            snprintf(line, sizeof(line),
                     "mods: %s: 7z, %.1f MiB, %d file%s mounted (%u block%s, decoded %s, at most %.1f MiB held to decode one), %s; brings %d VEH, %d GDB, %d rFm",
                     a->name, (double)a->size / 1048576.0, a->files, a->files == 1 ? "" : "s", a->list.folders, a->list.folders == 1 ? "" : "s",
                     streamed ? "as streams" : "in memory for some", (double)most / 1048576.0, where, a->veh, a->gdb, a->rfm);
        } else {
            snprintf(line, sizeof(line), "mods: %s: zip, %.1f MiB, %d file%s mounted (stored %d, read in place; compressed %d, unpacked once into the cache), %s; brings %d VEH, %d GDB, %d rFm",
                     a->name, (double)a->size / 1048576.0, a->files, a->files == 1 ? "" : "s", a->stored, a->packed, where, a->veh, a->gdb, a->rfm);
        }
        log(line);
        if (a->unread) {
            snprintf(line, sizeof(line), "mods: %s: %d files not read (%s)", a->name, a->unread, a->list.why);
            log(line);
        }
        if (a->list.set_aside) {
            if (a->kind == ARC_DIR)
                snprintf(line, sizeof(line), "mods: %s/: %d entries left out (a folder whose name starts with a dot, such as .git; __MACOSX; a path "
                         "too long)", a->name, a->list.set_aside);
            else
                snprintf(line, sizeof(line), "mods: %s: %d entries set aside by their names (a \"..\" segment, __MACOSX)", a->name, a->list.set_aside);
            log(line);
        }
        if (a->aside) {
            snprintf(line, sizeof(line),
                     "mods: %s: %d file%s made over another archive's file not read without a series chosen: that file is not the one "
                     "read at %s path (the archive changed, was turned off or removed, or its series' archive gives another)",
                     a->name, a->aside, a->aside == 1 ? "" : "s", a->aside == 1 ? "its" : "their");
            log(line);
        }
    }
    for (i = 0; i < g_aside_n; i++) {
        const Aside *s = &g_aside[i];
        char now[300];
        if (s->under < 0)
            snprintf(now, sizeof(now), "no other archive has that file");
        else if (s->under_crc_known)
            snprintf(now, sizeof(now), "%s's is %llu bytes, CRC %08x", g.arcs[s->under].name, (unsigned long long)s->under_size, (unsigned)s->under_crc);
        else
            snprintf(now, sizeof(now), "%s's is %llu bytes, without a CRC", g.arcs[s->under].name, (unsigned long long)s->under_size);
        snprintf(line, sizeof(line), "mods: %s: %s not read without a series chosen: made over a file of %llu bytes, CRC %08x; %s", g.arcs[s->arc].name, s->path,
                 (unsigned long long)s->size, (unsigned)s->crc, now);
        log(line);
    }
    if (g_aside_all > g_aside_n) {
        snprintf(line, sizeof(line), "mods: %d more files made over another archive's file not read without a series chosen", g_aside_all - g_aside_n);
        log(line);
    }
    free(g_aside);
    g_aside = 0;
    g_aside_n = g_aside_cap = g_aside_all = 0;
    if (g_clash_game || g_clash_arcs) {
        snprintf(line, sizeof(line),
                 "mods: conflicts: %d names of the archives the game's folder has itself (the game's file is read, the archive's while "
                 "its series is chosen), %d files in two archives (the last in alphabetical order is read, the series' archive's while "
                 "its series is chosen)%s",
                 g_clash_game, g_clash_arcs, g_clash_n >= 200 ? "; the first 200:" : ":");
        log(line);
        for (i = 0; i < g_clash_n; i++) {
            const Clash *c = &g_clash[i];
            /* An archive with an rFm is read first while its series is chosen (modfs_select). */
            const char *when = c->under >= 0 && g.arcs[c->under].rfm ? " (but while its series is chosen)" : "";
            if (c->over < 0)
                snprintf(line, sizeof(line), "mods: conflict: %s: the game's folder has it, %s's is not read%s", c->path,
                         c->under >= 0 ? g.arcs[c->under].name : "?", when);
            else
                snprintf(line, sizeof(line), "mods: conflict: %s: %s's is read, %s's is not%s", c->path, g.arcs[c->over].name,
                         c->under >= 0 ? g.arcs[c->under].name : "?", when);
            log(line);
        }
    }
    /* the counts too: a remount (modfs_remount) lists its own conflicts, not added to these */
    free(g_clash);
    g_clash = 0;
    g_clash_n = g_clash_cap = g_clash_game = g_clash_arcs = 0;
    index_bytes = (size_t)g.node_cap * sizeof(Node) + g.pool_cap + (size_t)g.slot_cap * sizeof(uint32_t) + (size_t)(nf ? nf : 1) * sizeof(Arc);
    for (i = 0; i < g.arc_n; i++) {
        const Arc *a = &g.arcs[i];
        index_bytes += (size_t)a->list.n * (sizeof(ArcEntry) + 2);
        if (a->kind == ARC_7Z || a->kind == ARC_DIR) index_bytes += a->list.bytes - (size_t)a->list.n * sizeof(ArcEntry);
    }
    snprintf(line, sizeof(line),
             "mods: %s: %d archive%s mounted (%d turned off, %d RAR not read, %d 7z not read here, %d not mounted), of them %d folder%s (%d "
             "archive%s left for a folder of the same name; %d folder%s of Mods %s), %d showroom%s in Mods/Showrooms (%d of them archives "
             "mounted as showrooms), %d names in the index, %.1f KiB; cache %s: %u files, %.1f MiB; %.1f ms",
             g.mods, g.arc_n - rooms, g.arc_n - rooms == 1 ? "" : "s", off, rar, skipped7, bad, g.folder_mounted, g.folder_mounted == 1 ? "" : "s", twin,
             twin == 1 ? "" : "s", g.folder_n, g.folder_n == 1 ? "" : "s", g.folders > 0 ? "read as mods, offline" : "not read: the archives only",
             g_room_n, g_room_n == 1 ? "" : "s", rooms, g.node_n - 1, (double)index_bytes / 1024.0, g.cache, cache_files, (double)cache_bytes / 1048576.0,
             (double)(thread_now_us() - t0) / 1000.0);
    log(line);
    g.live = g.arc_n > 0;
    if (!g.live) {
        free(g.nodes);
        free(g.pool);
        free(g.slots);
        free(g.arcs);
        g.nodes = 0;
        g.pool = 0;
        g.slots = 0;
        g.arcs = 0;
        g.node_n = g.node_cap = 0;
        g.slot_cap = 0;
        g.pool_n = g.pool_cap = 0;
    }
    return g.arc_n;
}

/* The showrooms of Mods/Showrooms (the rooms above): its folders first, each read in place, then its archives, each
   mounted as <root>/Mods/Showrooms/<its name without its extension>/ with its base's files alone (its Vview.scn's
   folder and what is under it). Of two packs of the same name the folder is read, else the first archive in
   alphabetical order. The log gets one line per pack. */
static void rooms_mount(Found *rf, int nr, int mode, ModfsLog log) {
    char line[PATH_CAP + 400], sdir[PATH_CAP];
    int pass, i;
    if (nr > 1) qsort(rf, (size_t)nr, sizeof(Found), found_order);
    snprintf(sdir, sizeof(sdir), "%s/Showrooms", g.mods);
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < nr; i++) {
            char stem[256], base[PATH_CAP], err[200] = "", *dot;
            if ((rf[i].st.is_dir ? 0 : 1) != pass) continue; /* pass 0 the folders, 1 the archives */
            str_copy(stem, sizeof(stem), rf[i].name);
            if (pass) {
                dot = strrchr(stem, '.');
                if (dot) *dot = 0;
            }
            if (room_of(stem) >= 0) {
                snprintf(line, sizeof(line), "mods: Showrooms/%s: not read: another pack of the name %s is (a folder before an archive)", rf[i].name, stem);
                log(line);
                continue;
            }
            if (!pass) {
                /* a folder: read in place, its shallowest Vview.scn's folder its base */
                char dir[PATH_CAP];
                int best = 1 << 30;
                snprintf(dir, sizeof(dir), "%s/%s", sdir, rf[i].name);
                base[0] = 0;
                room_walk(dir, 0, base, sizeof(base), &best);
                if (!base[0]) {
                    snprintf(line, sizeof(line), "mods: Showrooms/%s/: not a showroom: no Vview.scn in it", rf[i].name);
                } else {
                    room_add(stem, base);
                    snprintf(line, sizeof(line), "mods: Showrooms/%s/: a showroom, read in place: its Vview.scn in %s", rf[i].name, base);
                }
                log(line);
                continue;
            }
            {
                Arc *a = &g.arcs[g.arc_n];
                SysIo s;
                ArcIo io;
                uint8_t head[8];
                char key[300], from[192], seg[256];
                int kind = arc_kind_of_name(rf[i].name), k, e;
                memset(a, 0, sizeof(*a));
                snprintf(a->path, sizeof(a->path), "%s/%s", sdir, rf[i].name);
                str_copy(a->name, sizeof(a->name), rf[i].name);
                a->size = rf[i].st.size;
                a->mtime = rf[i].st.mtime;
                a->showroom = 1;
                if (!io_open(a, &s, &io)) {
                    snprintf(line, sizeof(line), "mods: Showrooms/%s: cannot be opened, not read", a->name);
                    log(line);
                    continue;
                }
                if (io.size >= 8 && sys_pread(&s, head, 8, 0) && arc_kind(head, 8) != ARC_NONE) kind = arc_kind(head, 8);
                if (kind == ARC_RAR || (kind == ARC_7Z && mode < 2)) {
                    plat_sys_close(s.fd);
                    snprintf(line, sizeof(line), "mods: Showrooms/%s: not read: %s", a->name,
                             kind == ARC_RAR ? "a RAR archive is not read (the UnRAR licence does not allow it in a GPL program)"
                                             : "7z archives are not read on this machine (~Mod Archives 1: zip only)");
                    log(line);
                    continue;
                }
                if (!arc_list(&a->list, &io, err, sizeof(err))) {
                    plat_sys_close(s.fd);
                    arc_list_free(&a->list);
                    snprintf(line, sizeof(line), "mods: Showrooms/%s: not read: %s", a->name, err);
                    log(line);
                    continue;
                }
                plat_sys_close(s.fd);
                a->kind = a->list.kind;
                e = room_entry(&a->list);
                if (e < 0) {
                    arc_list_free(&a->list);
                    snprintf(line, sizeof(line), "mods: Showrooms/%s: not a showroom: no Vview.scn in it", a->name);
                    log(line);
                    continue;
                }
                /* its base, the folder of its Vview.scn, as Mods/Showrooms/<stem>/ */
                str_copy(from, sizeof(from), a->list.e[e].name);
                dot = strrchr(from, '/');
                if (dot) dot[1] = 0;
                else from[0] = 0;
                str_copy(a->mounts[0].from, sizeof(a->mounts[0].from), from);
                snprintf(a->mounts[0].to, sizeof(a->mounts[0].to), "Mods/Showrooms/%s/", stem);
                a->mount_n = 1;
                snprintf(key, sizeof(key), "Showrooms/%s", a->name);
                snprintf(a->cache, sizeof(a->cache), "%s/%016llx", g.cache, (unsigned long long)fnv64_ci(key));
                a->node = xmalloc((size_t)(a->list.n ? a->list.n : 1) * sizeof(int32_t));
                a->ready = xmalloc((size_t)(a->list.n ? a->list.n : 1));
                for (k = 0; k < a->list.n; k++) a->node[k] = -1;
                memset(a->ready, 0, (size_t)(a->list.n ? a->list.n : 1));
                g.arc_n++;
                mount_entries(g.arc_n - 1);
                /* the path the readers give: the game's bytes, as the index holds the names (name_from_system) */
                str_copy(seg, sizeof(seg), stem);
                name_from_system(seg, sizeof(seg));
                snprintf(base, sizeof(base), "%s/%s", sdir, seg);
                room_add(stem, base);
                snprintf(line, sizeof(line), "mods: Showrooms/%s: a showroom: its Vview.scn in %s, read as %s", a->name, from[0] ? from : "its top",
                         base);
                log(line);
            }
        }
    }
}

int modfs_showroom(const char *name, char *base, size_t cap) {
    int r;
    if (cap) base[0] = 0;
    if (!name || !name[0]) return 0;
    idx_lock();
    r = room_of(name);
    if (r >= 0) str_copy(base, cap, g_room[r].base);
    idx_unlock();
    return r >= 0;
}

int modfs_showroom_count(void) {
    return g_room_n;
}
