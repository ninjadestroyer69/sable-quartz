/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netdl.h"

#include "common.h"
#include "fsutil.h"
#include "modarc.h"
#include "modfs.h"
#include "netarc.h"
#include "nethash.h"
#include "netwire.h"
#include "plat.h"
#include "replay.h"
#include "srvcopy.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#include "netflow.h"
#include "netrel.h"
#include "port.h"
#include "porttext.h"

/* Half the reliable window is kept for the session's own messages. */
#define NET_REL_HALF (NET_REL_WINDOW / 2)

static int (*g_known)(int kind, const char *name);
static int g_test_bad;
static double g_test_free = -1;

void netdl_test(int bad, double free_mib) {
    g_test_bad = bad;
    g_test_free = free_mib;
}

void netdl_set_known(int (*fn)(int kind, const char *name)) {
    g_known = fn;
}

/* The mods downloaded when joining (netdl.h; docs/MULTIPLAYER.md step 3). Everything here runs on the main thread, in
   net_frame and the pages. */

/* ---- the path and type rules (both sides) ---- */

/* The allow-list (docs/MULTIPLAYER.md, "The port's choices"): the game's own list (spec_multijoueur 14: VCR, DDS, TBC,
   PM, TGA, VEH, HDV, GEN, SFX, MAS, INI, JPG, BMP, SCN, AIW, GDB, CAM) less nothing, plus the files a mod carries that the
   port reads (GMT, WAV, MP3, RFM, HLSL, FX, TDF, SVM, RCD) and its authors' text (TXT). Never an executable, a library, a
   script or a plugin: what is not listed is refused. Each type's largest file: the format's own limit, or the port's
   reader's (fsutil.c read_file reads a whole file of 80 MiB at most: a larger one is not read anyway). */
typedef struct DlType {
    const char *ext;
    uint64_t max;
    const char *why;
} DlType;
#define MIB (1024ull * 1024ull)
#define GIB_4 4294967295ull
static const DlType k_types[] = {
    {"mas", GIB_4, "the MAS directory's 32-bit offsets and sizes (mas.c)"},
    {"gmt", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"dds", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"tga", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"bmp", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"jpg", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"wav", GIB_4, "RIFF's 32-bit size"},
    {"mp3", GIB_4, "the port's stream reader's 32-bit sizes (audio.c)"},
    {"veh", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"hdv", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"tbc", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"ini", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"gdb", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"sfx", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"cam", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"scn", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"aiw", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"pm", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"gen", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"rfm", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"hlsl", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"fx", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"tdf", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"svm", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"rcd", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"txt", 80 * MIB, "fsutil.c read_file's 80 MiB"},
    {"vcr", GIB_4, "the replay file's 32-bit offsets (replay.c)"},
};

static const char *ext_of(const char *path) {
    const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
    if (!dot || (slash && dot < slash)) return "";
    return dot + 1;
}

uint64_t netdl_type_limit(const char *path, const char **source) {
    const char *e = ext_of(path ? path : "");
    size_t k;
    if (source) *source = "";
    for (k = 0; k < sizeof(k_types) / sizeof(k_types[0]); k++) {
        if (strcasecmp(e, k_types[k].ext) == 0) {
            if (source) *source = k_types[k].why;
            return k_types[k].max;
        }
    }
    return 0;
}

static int reserved_name(const char *seg, size_t n) {
    static const char *const k3[] = {"CON", "PRN", "AUX", "NUL"};
    char stem[8];
    size_t i, k = 0;
    /* The name before its first dot: Windows reserves it with any extension. */
    for (i = 0; i < n && seg[i] != '.' && k < sizeof(stem) - 1; i++) stem[k++] = (char)name_fs_upper((unsigned char)seg[i]);
    if (i < n && seg[i] != '.') return 0;
    stem[k] = 0;
    for (i = 0; i < 4; i++)
        if (strcmp(stem, k3[i]) == 0) return 1;
    if (k == 4 && (strncmp(stem, "COM", 3) == 0 || strncmp(stem, "LPT", 3) == 0) && stem[3] >= '1' && stem[3] <= '9') return 1;
    return 0;
}

static int say_why(char *why, size_t wcap, const char *text) {
    if (why && wcap) str_copy(why, wcap, text);
    return 0;
}

static int path_check(const char *in, char *out, size_t cap, char *why, size_t wcap, int wide);

int netdl_path_check(const char *in, char *out, size_t cap, char *why, size_t wcap) {
    return path_check(in, out, cap, why, wcap, 0);
}

/* wide (protocol 22): a member of a server's archive not sent whole, kept in a zip apart (Mods/Servers) and read only
   in that server's sessions: anywhere under GameData or rFm (an archive's files are not only its cars' and tracks'). */
static int path_check(const char *in, char *out, size_t cap, char *why, size_t wcap, int wide) {
    char p[NET_DL_PATH + 2];
    size_t n = 0, i, seg = 0;
    if (why && wcap) why[0] = 0;
    if (cap) out[0] = 0;
    if (!in || !in[0]) return say_why(why, wcap, "an empty path");
    for (i = 0; in[i]; i++) {
        unsigned char c = (unsigned char)in[i];
        if (n > NET_DL_PATH) return say_why(why, wcap, "longer than the protocol's path");
        if (c < 32 || c > 126) return say_why(why, wcap, "a character outside printable ASCII");
        if (c == ':') return say_why(why, wcap, "a drive or an alternate stream (':')");
        if (strchr("<>\"|?*", c)) return say_why(why, wcap, "a character Windows refuses");
        p[n++] = c == '\\' ? '/' : (char)c;
    }
    if (n > NET_DL_PATH) return say_why(why, wcap, "longer than the protocol's path");
    p[n] = 0;
    if (p[0] == '/') return say_why(why, wcap, "an absolute path");
    /* Each segment: not empty, not '.' or '..', no trailing dot or space, not a reserved name. */
    for (i = 0; i <= n; i++) {
        if (i < n && p[i] != '/') continue;
        {
            size_t len = i - seg;
            const char *s = p + seg;
            if (len == 0) return say_why(why, wcap, "an empty segment");
            if ((len == 1 && s[0] == '.') || (len == 2 && s[0] == '.' && s[1] == '.')) return say_why(why, wcap, "a '.' or '..' segment");
            if (s[len - 1] == '.' || s[len - 1] == ' ') return say_why(why, wcap, "a segment ending with a dot or a space");
            if (reserved_name(s, len)) return say_why(why, wcap, "a reserved name of Windows");
        }
        seg = i + 1;
    }
    /* The folders a download may write (spec_multijoueur 14: the vehicles' and the locations' folders; the series' rFm
       folder and the replays' are the port's additions). */
    if (wide ? !(strncasecmp(p, "GameData/", 9) == 0 || strncasecmp(p, "rFm/", 4) == 0)
             : !(strncasecmp(p, "GameData/Vehicles/", 18) == 0 || strncasecmp(p, "GameData/Locations/", 19) == 0 ||
                 (strncasecmp(p, "rFm/", 4) == 0 && !strchr(p + 4, '/')) || (strncasecmp(p, "ReplayFridge/", 13) == 0 && !strchr(p + 13, '/'))))
        return say_why(why, wcap, wide ? "outside GameData and rFm" : "outside the vehicles', the locations', the rFm and the replays' folders");
    if (!netdl_type_limit(p, 0)) return say_why(why, wcap, "a type off the allow-list");
    if (strncasecmp(p, "ReplayFridge/", 13) == 0 && strcasecmp(ext_of(p), "vcr") != 0) return say_why(why, wcap, "not a replay");
    if (strlen(p) + 1 > cap) return say_why(why, wcap, "longer than the buffer");
    str_copy(out, cap, p);
    return 1;
}

/* ---- the log ---- */

static NetDlLog g_log;

static void say(const char *fmt, ...) {
    char line[600];
    va_list ap;
    if (!g_log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_log(line);
}

static void base_of(const char *path, char *out, size_t cap) {
    const char *b = path, *c;
    for (c = path; c && *c; c++)
        if (*c == '/' || *c == '\\') b = c + 1;
    str_copy(out, cap, b ? b : "");
}

/* ---- protocol 22: a server's archive read from its directory alone (docs/MULTIPLAYER.md, "Same name, other content") ----
   An archive the server cannot send whole (a program in it, its layout) is still known by its central directory: each
   member's place, sizes, CRC-32, method and name, and from the name the path the session reads it at (the archive's
   mounts, modarc.h arc_mounts and arc_map, as modfs.c mounts it). The server makes this table from its own file, the
   client from the bytes the server sent (their SHA-256 the fingerprint's); both the same function on the same bytes, so
   that a member is named by its place in the directory. */

typedef struct DMem {
    uint64_t lh, csize, usize;
    uint32_t crc;
    uint16_t method;
    uint32_t path;     /* its path under the game's folder as mounted (in the table's pool), 0 none: a folder, outside
                          the mounts, set aside by its name, or a member another of the same path follows */
    uint8_t game;      /* its path under GameData or rFm: what a session reads of the server's (modfs.h's views) */
    uint8_t send;      /* DM_*: whether it may travel */
} DMem;
enum { DM_OFF = 0, DM_OK = 1, DM_HELD = 2 };
typedef struct DirTab {
    DMem *m;           /* in the directory's order */
    int n;
    char *pool;        /* the paths, each ended by a zero (offset 0: "") */
    size_t pool_n, pool_cap;
    uint64_t size, cd_off;
    char program[96];  /* its first member that is a program, "" none */
} DirTab;

static void dirtab_free(DirTab *t) {
    free(t->m);
    free(t->pool);
    memset(t, 0, sizeof(*t));
}

typedef struct DirIo {
    const uint8_t *blob;
    uint64_t at;
    size_t len;
} DirIo;

static int dirio_pread(void *ctx, void *buf, size_t n, uint64_t at) {
    const DirIo *d = ctx;
    uint8_t *p = buf;
    if (at > d->at + d->len || n > d->at + d->len - at) return 0;
    if (at < d->at) {
        size_t z = d->at - at < n ? (size_t)(d->at - at) : n;
        memset(p, 0, z);
        p += z, at += z, n -= z;
    }
    if (n) memcpy(p, d->blob + (at - d->at), n);
    return 1;
}

typedef struct LhIdx {
    uint64_t lh;
    int i;
} LhIdx;
static int lh_cmp(const void *x, const void *y) {
    const LhIdx *a = x, *b = y;
    return a->lh < b->lh ? -1 : a->lh > b->lh;
}

/* (the members of one path: the last in the directory's order is the one the session reads, modfs.c mount_entries) */
typedef struct PathIdx {
    const char *p;
    int i;
} PathIdx;
static int path_order(const void *x, const void *y) {
    const PathIdx *a = x, *b = y;
    int c = name_fs_cmp(a->p, b->p);
    return c ? c : (a->i < b->i ? -1 : a->i > b->i);
}

/* Whether a member of that path, sizes and method may travel (DM_OK), is of a type the port reads that cannot (DM_HELD:
   its name off the rules, its size over its type's limit, a method the port does not read), or is off the allow-list
   (DM_OFF: a program, a type the port does not read). */
static int dir_sendable(const char *path, const DMem *m) {
    char norm[NET_DL_PATH + 1], why[96];
    if (!netdl_type_limit(path, 0)) return DM_OFF;
    if (!path_check(path, norm, sizeof(norm), why, sizeof(why), 1) || strcmp(norm, path) != 0) return DM_HELD;
    if (m->usize > netdl_type_limit(path, 0) || m->usize > NET_DL_MAX_BYTES || m->csize > NET_DL_MAX_BYTES) return DM_HELD;
    if ((m->method != NET_WIRE_STORED && m->method != NET_WIRE_DEFLATE) || !net_dl_sizes_ok(m->method, m->usize, m->csize)) return DM_HELD;
    return DM_OK;
}

/* The table of an archive (its file name `name`, its size) from its directory's bytes (blob: its len last bytes):
   netzip_dir's checks, then each member's path as modfs.c mounts it. 1 made; 0 refused (why). */
static int dir_table(const uint8_t *blob, size_t len, uint64_t size, const char *name, DirTab *t, char *why, size_t wcap) {
    NetZip z;
    ArcList l;
    ArcMount mounts[ARC_MOUNTS_MAX];
    DirIo d;
    ArcIo io;
    LhIdx *by = 0;
    PathIdx *ord = 0;
    int r, i, nm, n;
    char stem[NET_DL_NAME + 1], err[160], *dot;
    memset(t, 0, sizeof(*t));
    r = netzip_dir(blob, len, size, &z, why, wcap);
    if (r == NETZIP_REFUSED) return 0;
    d.blob = blob;
    d.at = size - len;
    d.len = len;
    io.ctx = &d;
    io.pread = dirio_pread;
    io.size = size;
    if (!arc_list_zip(&l, &io, err, sizeof(err))) {
        netzip_free(&z);
        if (why && wcap) snprintf(why, wcap, "its directory's names cannot be read (%s)", err);
        return 0;
    }
    t->m = xmalloc(sizeof(DMem) * (size_t)(z.n ? z.n : 1));
    memset(t->m, 0, sizeof(DMem) * (size_t)(z.n ? z.n : 1));
    t->n = z.n;
    t->size = size;
    t->cd_off = z.cd_off;
    str_copy(t->program, sizeof(t->program), z.program);
    t->pool_cap = 4096;
    t->pool = xmalloc(t->pool_cap);
    t->pool[0] = 0;
    t->pool_n = 1;
    by = xmalloc(sizeof(LhIdx) * (size_t)(z.n ? z.n : 1));
    for (i = 0; i < z.n; i++) {
        t->m[i].lh = z.m[i].lh;
        t->m[i].csize = z.m[i].csize;
        t->m[i].usize = z.m[i].usize;
        t->m[i].crc = z.m[i].crc;
        t->m[i].method = z.m[i].method;
        by[i].lh = z.m[i].lh;
        by[i].i = i;
    }
    qsort(by, (size_t)z.n, sizeof(LhIdx), lh_cmp);
    str_copy(stem, sizeof(stem), name);
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    nm = arc_mounts(&l, stem, mounts, ARC_MOUNTS_MAX);
    for (i = 0; i < l.n; i++) {
        const ArcEntry *e = &l.e[i];
        LhIdx key, *hit;
        char rel[PATH_CAP];
        size_t rl;
        if (e->is_dir || (l.nover && arc_over(&l, i))) continue;
        key.lh = e->at;
        hit = bsearch(&key, by, (size_t)z.n, sizeof(LhIdx), lh_cmp);
        /* (both readings of the same bytes: one member each, the same sizes and CRC-32) */
        if (!hit || t->m[hit->i].usize != e->size || t->m[hit->i].crc != e->crc || t->m[hit->i].path) {
            if (why && wcap) str_copy(why, wcap, "its directory's two readings differ");
            arc_list_free(&l);
            netzip_free(&z);
            free(by);
            dirtab_free(t);
            return 0;
        }
        if (!nm || !arc_map(mounts, nm, e->name, rel, sizeof(rel))) continue;
        rl = strlen(rel);
        if (t->pool_n + rl + 1 > t->pool_cap) {
            while (t->pool_n + rl + 1 > t->pool_cap) t->pool_cap *= 2;
            t->pool = xrealloc(t->pool, t->pool_cap);
        }
        memcpy(t->pool + t->pool_n, rel, rl + 1);
        t->m[hit->i].path = (uint32_t)t->pool_n;
        t->pool_n += rl + 1;
        t->m[hit->i].game = strncasecmp(rel, "GameData/", 9) == 0 || strncasecmp(rel, "rFm/", 4) == 0;
    }
    arc_list_free(&l);
    netzip_free(&z);
    free(by);
    /* one member a path: the last in the directory's order (the others are not read) */
    ord = xmalloc(sizeof(PathIdx) * (size_t)(t->n ? t->n : 1));
    for (i = n = 0; i < t->n; i++)
        if (t->m[i].path) ord[n].p = t->pool + t->m[i].path, ord[n++].i = i;
    qsort(ord, (size_t)n, sizeof(PathIdx), path_order);
    for (i = 0; i + 1 < n; i++)
        if (name_fs_cmp(ord[i].p, ord[i + 1].p) == 0) t->m[ord[i].i].path = 0, t->m[ord[i].i].game = 0;
    free(ord);
    for (i = 0; i < t->n; i++)
        if (t->m[i].path) t->m[i].send = (uint8_t)dir_sendable(t->pool + t->m[i].path, &t->m[i]);
    return 1;
}

/* The key of a table's member for a view (modfs.h modfs_keep_key). */
static uint64_t dm_key(const DirTab *t, int i) {
    return modfs_keep_key(t->pool + t->m[i].path, t->m[i].usize, t->m[i].crc);
}

/* ---- the downloaded item's zip (the port's archive, ~Mod Archives: read by modfs.c) ----
   Its members as they came: a file sent as its own bytes stored (read in place), a zip member of the server's sent
   deflated kept deflated (unpacked once into the cache when read, as any mod's zip), never compressed again. Each
   member's local header is written before its bytes (the manifest gives its sizes and CRC-32), its bytes as they come,
   through a buffer of 256 KiB. */

#define ZIP_BUF (256 * 1024)
typedef struct ZipW {
    int fd;
    uint64_t at;     /* the bytes of the archive so far (written or in the buffer) */
    int n, cap;
    struct {
        char name[NET_DL_PATH + 1];
        uint32_t crc, csize, usize, off;
        uint16_t method;
    } *e;
    uint8_t *buf;
    size_t bn;
} ZipW;

static void le16(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8);
}
static void le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static int zip_flush(ZipW *z) {
    int ok = !z->bn || plat_write(z->fd, z->buf, z->bn) == (int)z->bn;
    z->bn = 0;
    return ok;
}

static int zip_write(ZipW *z, const void *d, size_t n) {
    if (!z->buf) z->buf = xmalloc(ZIP_BUF);
    if (z->bn + n > ZIP_BUF && !zip_flush(z)) return 0;
    if (n >= ZIP_BUF) {
        if (plat_write(z->fd, d, n) != (int)n) return 0;
    } else {
        memcpy(z->buf + z->bn, d, n);
        z->bn += n;
    }
    z->at += n;
    return 1;
}

/* A member's local header (the date 1980-01-01, no extra field): stored or deflated, its CRC-32 and sizes the
   manifest's; its bytes follow as they come. 0: the archive would pass the zip's 32-bit offsets or 65535 members. */
static int zip_member(ZipW *z, const char *name, int method, uint32_t crc, uint64_t csize, uint64_t usize) {
    uint8_t h[30];
    size_t nl = strlen(name);
    if (z->at + 30 + nl + csize >= GIB_4 || usize >= GIB_4 || z->n >= 65535) return 0;
    if (z->n == z->cap) {
        z->cap = z->cap ? z->cap * 2 : 64;
        z->e = xrealloc(z->e, sizeof(*z->e) * (size_t)z->cap);
    }
    str_copy(z->e[z->n].name, sizeof(z->e[0].name), name);
    z->e[z->n].crc = crc;
    z->e[z->n].csize = (uint32_t)csize;
    z->e[z->n].usize = (uint32_t)usize;
    z->e[z->n].off = (uint32_t)z->at;
    z->e[z->n].method = (uint16_t)method;
    le32(h, 0x04034b50u);
    le16(h + 4, 20);
    le16(h + 6, 0);
    le16(h + 8, (unsigned)method);
    le16(h + 10, 0);
    le16(h + 12, 0x21);
    le32(h + 14, crc);
    le32(h + 18, (uint32_t)csize);
    le32(h + 22, (uint32_t)usize);
    le16(h + 26, (unsigned)nl);
    le16(h + 28, 0);
    if (!zip_write(z, h, 30) || !zip_write(z, name, nl)) return 0;
    z->n++;
    return 1;
}

static int zip_end(ZipW *z) {
    uint8_t c[46], e[22];
    uint64_t cd = z->at;
    int k;
    for (k = 0; k < z->n; k++) {
        size_t nl = strlen(z->e[k].name);
        le32(c, 0x02014b50u);
        le16(c + 4, 20);
        le16(c + 6, 20);
        le16(c + 8, 0);
        le16(c + 10, z->e[k].method);
        le16(c + 12, 0);
        le16(c + 14, 0x21);
        le32(c + 16, z->e[k].crc);
        le32(c + 20, z->e[k].csize);
        le32(c + 24, z->e[k].usize);
        le16(c + 28, (unsigned)nl);
        le16(c + 30, 0);
        le16(c + 32, 0);
        le16(c + 34, 0);
        le16(c + 36, 0);
        le32(c + 38, 0);
        le32(c + 42, z->e[k].off);
        if (!zip_write(z, c, 46) || !zip_write(z, z->e[k].name, nl)) return 0;
    }
    if (z->at >= GIB_4) return 0;
    le32(e, 0x06054b50u);
    le16(e + 4, 0);
    le16(e + 6, 0);
    le16(e + 8, (unsigned)z->n);
    le16(e + 10, (unsigned)z->n);
    le32(e + 12, (uint32_t)(z->at - cd));
    le32(e + 16, (uint32_t)cd);
    le16(e + 20, 0);
    return zip_write(z, e, 22) && zip_flush(z);
}

/* ---- the server ---- */

typedef struct Item {
    int kind;
    char key[PATH_CAP];       /* the key file's full path */
    char name[NET_DL_NAME + 1];
    int walked, hashed;
    NetDlEntry *e;
    int8_t *src;              /* per entry: its zip's index in H.arc when it travels deflated (NET_WIRE_DEFLATE), -1 */
    uint64_t *src_at;         /* its compressed bytes' first byte in that zip */
    /* the hashing under way (item_hash: a slice of bytes a frame): the entry, its handle, what it read, its sums; a zip's
       deflated member is read as its compressed bytes and inflated here (netwire.h), never unpacked into the cache */
    int hashing, hash_k, hash_fd, hash_deflated;
    uint64_t hash_got;
    double hash_t0, hash_us;
    NetSha256 hash_sha;
    uLong hash_crc;
    NetWire hash_w;
    ModfsRaw hash_raw;
    int n, cap;
    uint64_t bytes;
    char authors[NET_DL_TEXT + 1], source[NET_DL_TEXT + 1];
    /* protocol 21: its files of a type the port reads (on the allow-list) that cannot be sent (a name off the rules, a
       size over its type's limit): their count and the first one, said in its credit (a client that needs the item
       refuses the join: docs/MULTIPLAYER.md, "Same name, other content") */
    int held;
    char held_text[NET_DL_TEXT + 1];
    /* protocol 22: a part of an archive's members a client asked (MEMBERS), its own (HostPeer.chunk): its entries the
       members' paths, sizes, CRC-32 and methods from the archive's directory, each read where it is (src: its zip in
       H.arc, raw_lh: its local header there) and travelling as the zip holds it; never walked */
    int chunk, arc;
    uint64_t *raw_lh;
} Item;

typedef struct HostPeer {
    int on;
    int offer_next;              /* the next item of the offer to send, -1 sent */
    int queue[NET_DL_IDS], qn;   /* the items whose manifests are to send, in order (protocol 22: its parts' too) */
    /* protocol 22: the parts of the archives' members it asked (MEMBERS: NET_DL_CHUNK0 + c), the one being received */
    Item *chunk[NET_DL_CHUNKS];
    NetDlRange *m_ranges;
    int m_rn, m_item, m_arc, m_parts, m_got;
    int man_file;                /* the next file of the first one's manifest (-1: its credit first) */
    /* The stream (netflow.h): the files of one item the client asked (GET), read in the list's order. */
    int s_on;                    /* 1 the list whole and the stream running */
    int s_mode;                  /* NET_GET_FILES an item's files, NET_GET_PIECES an archive's pieces, NET_GET_MAP its map */
    NetDlRange *s_ranges;        /* PIECES: the runs of pieces asked */
    int s_rn, s_r;               /* their count, the run being read */
    uint32_t s_piece;            /* the piece being read */
    int s_live;                  /* an element is being read */
    uint32_t arc_sent;           /* the archives announced to it (bit a) */
    int s_item, s_parts, s_got;  /* the list's item, its parts, the parts received */
    uint16_t s_stream;
    uint16_t *s_list;            /* NET_DL_FILES indices of the item's manifest */
    int s_n;
    int s_k;                     /* the list's file being read */
    uint64_t s_off, s_first;     /* its next byte on the way; the first file's first byte */
    uint64_t s_base;             /* where its bytes on the way start in the file opened (a zip's member, a piece: in the zip) */
    uint32_t s_rate;             /* the client's ceiling, B/s (0 none) */
    int fd;                      /* the file being read, -1 none */
    uint8_t *rbuf;               /* its bytes read ahead */
    uint64_t rbuf_at;
    int rbuf_n;
    int racing;                  /* the client's last acknowledgement: it drives */
    int quiet;                   /* the stream discreet (a race on either machine): the sender's per-tick cap */
    int s_error;                 /* the sender thread could not read a file (3): the main thread refuses and ends */
    NetFlowTx tx;
    NetFlowTx prev;              /* the flow's state the stream before left (its window, round trip, base delay) */
    double prev_t;
    double s_t0, s_log_t, s_ack_t;
    uint64_t s_sent, s_total;
} HostPeer;

#define HOST_ARCS 32
static struct {
    int open, enabled;
    /* the sender thread (netflow.h, paced): the streams' segments between the frames, under the lock that every
       netdl_host_* takes */
    ThreadMutex lock;
    Thread sender, hasher;
    volatile int run, threaded, hashing;
    char root[PATH_CAP];
    NetDlSend send;
    NetDlRoom room;
    NetDlRaw raw;
    char arc[HOST_ARCS][PATH_CAP]; /* the zips the entries' deflated bytes are read from (modfs_member_deflated) */
    int arc_n;
    double hash_t;                 /* the frame of the hashing's slice, its bytes left */
    uint64_t hash_budget;
    /* the archives of the Mods folder that hold the session's items, sent whole (netarc.h): their maps */
    struct HostArc {
        NetArcMap map;
        char name[NET_DL_NAME + 1];
        char path[PATH_CAP];     /* its file (a session's copy is under Mods/Servers: modfs_archive_file) */
        int fp_done, fp_ok;      /* protocol 21: an archive not sent whole known by its size and its directory's SHA-256 too */
        uint64_t fsize;
        uint8_t fcd[32];
        uint64_t items;          /* the items it holds (bit i) */
        int on;
        volatile int busy;       /* the hasher thread is making its map */
        int told;                /* its outcome logged */
        /* protocol 22: not sent whole, its directory's bytes (offered to a client that has another of its name) and its
           table; view: this machine serves a session's archive it joined with as a client and read as that server's
           (a migrated host: the old server's fingerprint and directory, each member from where it is here: msrc, mlh,
           and as that file holds it: mmeth, mcsz, which may be another compression than the old server's) */
        uint8_t *dir;
        size_t dir_n;
        DirTab tab;
        int tab_ok, view;
        int16_t *msrc;
        uint64_t *mlh, *mcsz;
        uint16_t *mmeth;
        char (*vfile)[PATH_CAP];
        int vfile_n;
        char tab_why[160];
    } arcs[NET_DL_ARCS];
    int arcs_n;
    Item item[NET_DL_ITEMS];
    int items;
    HostPeer *peer;
    char replay[PATH_CAP];
} H;
#define HOST_PEERS 104
#define REPLAY_ITEM (NET_DL_ITEMS - 1)
#define READ_AHEAD (64 * 1024)

static void item_free(Item *it) {
    if (it->hashing && it->hash_fd >= 0) plat_close(it->hash_fd);
    netwire_free(&it->hash_w);
    free(it->e);
    free(it->src);
    free(it->src_at);
    free(it->raw_lh);
    memset(it, 0, sizeof(*it));
}

static void host_arc_free(struct HostArc *h) {
    netarc_map_free(&h->map);
    free(h->dir);
    dirtab_free(&h->tab);
    free(h->msrc);
    free(h->mlh);
    free(h->mcsz);
    free(h->mmeth);
    free(h->vfile);
    h->dir = 0, h->dir_n = 0, h->msrc = 0, h->mlh = 0, h->mcsz = 0, h->mmeth = 0, h->tab_ok = 0, h->vfile = 0, h->vfile_n = 0;
}

/* Protocol 22, a migrated host (the client's side keeps them: below): the view of an archive this machine joined its
   session with, whose own archive or part a file is (its index), -1 none; its name and own file; its fingerprint and
   directory; its parts' files. */
static int view_of_file(const char *file, int own_only);
static void view_names(int v, char *name, size_t ncap, char *file, size_t fcap);
static int view_dir(int v, uint64_t *size, uint8_t cdsha[32], const uint8_t **dir, size_t *dir_n);
static int view_parts(int v, char (*files)[PATH_CAP], int cap);

/* An item of a peer's: the session's (H.item), or (protocol 22) a part of an archive's members it asked; 0 none. */
static Item *item_at(HostPeer *p, int id) {
    if (id >= 0 && id < NET_DL_ITEMS) return &H.item[id];
    if (p && id >= NET_DL_CHUNK0 && id < NET_DL_IDS) return p->chunk[id - NET_DL_CHUNK0];
    return 0;
}

static void sender_main(void *arg);
static void hasher_main(void *arg);

void netdl_host_open(const char *root, int enabled, NetDlSend send, NetDlRoom room, NetDlRaw raw, NetDlLog log) {
    int k;
    netdl_host_close();
    g_log = log;
    H.open = 1;
    H.enabled = enabled;
    str_copy(H.root, sizeof(H.root), root ? root : "");
    H.send = send;
    H.room = room;
    H.raw = raw;
    H.peer = xmalloc(sizeof(HostPeer) * HOST_PEERS);
    memset(H.peer, 0, sizeof(HostPeer) * HOST_PEERS);
    for (k = 0; k < HOST_PEERS; k++) H.peer[k].fd = -1;
    if (thread_mutex_create(&H.lock, "netdl") == 0) {
        H.run = 1;
        H.threaded = thread_create(&H.sender, "netdl sender", sender_main, 0, THREAD_CORE_ANY, 256 * 1024) == 0;
        H.hashing = H.threaded && thread_create(&H.hasher, "netdl hasher", hasher_main, 0, THREAD_CORE_ANY, 256 * 1024) == 0;
        if (!H.threaded) H.run = 0;
    }
}

static void host_drop(int peer);

void netdl_host_close(void) {
    int k;
    if (H.threaded) {
        H.run = 0;
        thread_join(&H.sender);
        if (H.hashing) thread_join(&H.hasher);
        H.threaded = H.hashing = 0;
    }
    if (H.open) thread_mutex_free(&H.lock);
    if (H.peer)
        for (k = 0; k < HOST_PEERS; k++) host_drop(k);
    for (k = 0; k < NET_DL_ARCS; k++) host_arc_free(&H.arcs[k]);
    free(H.peer);
    for (k = 0; k < NET_DL_ITEMS; k++) item_free(&H.item[k]);
    memset(&H, 0, sizeof(H));
}

/* A path of the server's own files relative to its game folder ('/' between the parts), 0 when it is not under it. */
static int rel_of(const char *full, char *out, size_t cap) {
    size_t rl = strlen(H.root), i, n = 0;
    if (strncasecmp(full, H.root, rl) != 0 || (full[rl] != '/' && full[rl] != '\\')) return 0;
    for (i = rl + 1; full[i] && n + 1 < cap; i++) out[n++] = full[i] == '\\' ? '/' : full[i];
    out[n] = 0;
    return full[i] == 0;
}

/* A manifest entry's file on the server: the game's folder and its path; the server's replay (REPLAYFILE) is the file the
   server names, wherever its replays are (its own folder: run/ on the PC, not the game's), under "ReplayFridge/<name>". */
static void entry_full(const Item *it, int k, char *out, size_t cap) {
    if (it->kind == NET_DL_REPLAY) str_copy(out, cap, it->key);
    else snprintf(out, cap, "%s/%s", H.root, it->e[k].path);
}

static int item_has(const Item *it, const char *rel) {
    int k;
    for (k = 0; k < it->n; k++)
        if (strcasecmp(it->e[k].path, rel) == 0) return 1;
    return 0;
}

/* A file of the item the port reads that cannot be sent (protocol 21): counted, the first one kept in printable ASCII. */
static void item_held(Item *it, const char *rel, const char *why) {
    if (!it->held++) {
        char *q;
        snprintf(it->held_text, sizeof(it->held_text), "%s (%s)", rel, why);
        for (q = it->held_text; *q; q++)
            if ((unsigned char)*q < 32 || (unsigned char)*q > 126) *q = '?';
    }
}

/* A file of the item: on the allow-list, under the folders a download may write, within its type's limit; else left out
   (logged once for the types a mod should not carry). */
static void item_add(Item *it, const char *full, uint64_t size) {
    char rel[PATH_CAP], norm[NET_DL_PATH + 1], why[96];
    const char *src;
    if (it->n >= NET_DL_FILES || !rel_of(full, rel, sizeof(rel))) return;
    if (!netdl_path_check(rel, norm, sizeof(norm), why, sizeof(why))) {
        say("netdl: %s: not offered (%s)", rel, why);
        /* (a type on the allow-list is one the port reads: the item holds a file it cannot send) */
        if (netdl_type_limit(rel, 0)) item_held(it, rel, why);
        return;
    }
    if (size > netdl_type_limit(norm, &src)) {
        say("netdl: %s: not offered (%llu bytes, more than %s)", rel, (unsigned long long)size, src);
        item_held(it, rel, "over its type's limit");
        return;
    }
    if (item_has(it, norm)) return;
    if (it->n == it->cap) {
        it->cap = it->cap ? it->cap * 2 : 64;
        it->e = xrealloc(it->e, sizeof(NetDlEntry) * (size_t)it->cap);
    }
    memset(&it->e[it->n], 0, sizeof(NetDlEntry));
    str_copy(it->e[it->n].path, sizeof(it->e[0].path), norm);
    it->e[it->n].size = size;
    it->bytes += size;
    it->n++;
}

static void dir_add(Item *it, const char *dir, int recurse, int depth) {
    PlatDirEntry ent;
    int d = plat_dir_open(dir);
    if (d < 0) return;
    while (plat_dir_read(d, &ent) > 0) {
        char path[PATH_CAP];
        if (strcmp(ent.name, ".") == 0 || strcmp(ent.name, "..") == 0) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent.name);
        if (ent.st.is_dir) {
            if (recurse && depth < 8) dir_add(it, path, 1, depth + 1);
        } else {
            item_add(it, path, ent.st.size);
        }
    }
    plat_dir_close(d);
}

/* The MAS files a car's GEN or a track's SCN names (MASFile=), found from its SearchPath folders (<VEHDIR> the vehicles'
   folder) or the kind's own folder, added when the item's folders do not hold them. */
static void masfiles_add(Item *it, const char *base) {
    int k, n0 = it->n;
    for (k = 0; k < n0; k++) {
        const char *e = ext_of(it->e[k].path);
        char full[PATH_CAP], *text, *line, sp[8][128];
        int nsp = 0, i;
        if (strcasecmp(e, "gen") != 0 && strcasecmp(e, "scn") != 0) continue;
        entry_full(it, k, full, sizeof(full));
        {
            uint8_t *data;
            size_t size;
            if (!read_file(full, &data, &size)) continue;
            text = xmalloc(size + 1);
            memcpy(text, data, size);
            text[size] = 0;
            free(data);
        }
        for (line = text; line && *line;) {
            char *end = strchr(line, '\n'), *v, *c;
            if (end) *end = 0;
            while (*line == ' ' || *line == '\t') line++;
            c = strstr(line, "//");
            if (c) *c = 0;
            v = strchr(line, '=');
            if (v) {
                char val[128];
                size_t n = 0;
                for (v++; *v == ' ' || *v == '\t'; v++) {
                }
                while (*v && *v != '\r' && n + 1 < sizeof(val)) val[n++] = *v++;
                while (n > 0 && (val[n - 1] == ' ' || val[n - 1] == '\t')) n--;
                val[n] = 0;
                if (strncasecmp(line, "SearchPath", 10) == 0 && nsp < 8) {
                    const char *p = val;
                    if (strncasecmp(p, "<VEHDIR>", 8) == 0) p += 8;
                    str_copy(sp[nsp++], sizeof(sp[0]), p);
                } else if (strncasecmp(line, "MASFile", 7) == 0 && val[0]) {
                    PlatStat st;
                    char cand[PATH_CAP];
                    int found = 0;
                    snprintf(cand, sizeof(cand), "%s/%s/%s", H.root, base, val);
                    if (plat_stat(cand, &st) == 0 && !st.is_dir) found = 1;
                    for (i = 0; i < nsp && !found; i++) {
                        snprintf(cand, sizeof(cand), "%s/%s/%s%s%s", H.root, base, sp[i], sp[i][0] ? "/" : "", val);
                        if (plat_stat(cand, &st) == 0 && !st.is_dir) found = 1;
                    }
                    if (found) {
                        char *q;
                        for (q = cand; *q; q++)
                            if (*q == '\\') *q = '/';
                        item_add(it, cand, st.size);
                    }
                }
            }
            line = end ? end + 1 : 0;
        }
        free(text);
    }
}

/* The item's files (netdl.h): the key file's folder and everything below it; the files of each folder above it up to the
   game's vehicles' or locations' folder (a mod's shared files), not their other subfolders; the MAS its GEN or SCN files
   name; an rFm: its file alone. */
static void item_walk(Item *it) {
    char dir[PATH_CAP], rel[PATH_CAP], *slash;
    const char *base;
    if (it->walked) return;
    it->walked = 1;
    if (it->kind == NET_DL_REPLAY) {
        /* REPLAYFILE's symbolic request turned into the server's replay (sub_51F720): one entry, its name under ReplayFridge */
        PlatStat st;
        char rel[PATH_CAP], norm[NET_DL_PATH + 1], why[96], name[PATH_CAP];
        const char *src;
        base_of(it->key, name, sizeof(name));
        snprintf(rel, sizeof(rel), "ReplayFridge/%s", name);
        if (plat_stat(it->key, &st) != 0 || st.is_dir) return;
        if (!netdl_path_check(rel, norm, sizeof(norm), why, sizeof(why)) || (uint64_t)st.size > netdl_type_limit(norm, &src)) {
            say("netdl: the server's replay %s: not offered (%s)", rel, why[0] ? why : "over its type's limit");
            return;
        }
        it->e = xrealloc(it->e, sizeof(NetDlEntry));
        it->cap = 1;
        memset(&it->e[0], 0, sizeof(NetDlEntry));
        str_copy(it->e[0].path, sizeof(it->e[0].path), norm);
        it->e[0].size = (uint64_t)st.size;
        it->bytes = (uint64_t)st.size;
        it->n = 1;
        return;
    }
    if (it->kind == NET_DL_RFM) {
        PlatStat st;
        if (plat_stat(it->key, &st) == 0) item_add(it, it->key, st.size);
        return;
    }
    str_copy(dir, sizeof(dir), it->key);
    slash = strrchr(dir, '/');
    if (!slash) slash = strrchr(dir, '\\');
    if (!slash) return;
    *slash = 0;
    dir_add(it, dir, 1, 0);
    base = it->kind == NET_DL_VEHICLE ? "GameData/Vehicles" : "GameData/Locations";
    while (rel_of(dir, rel, sizeof(rel)) && strncasecmp(rel, base, strlen(base)) == 0 && strlen(rel) > strlen(base)) {
        slash = strrchr(dir, '/');
        if (!slash) slash = strrchr(dir, '\\');
        if (!slash) break;
        *slash = 0;
        if (!rel_of(dir, rel, sizeof(rel)) || strlen(rel) <= strlen(base)) break;
        dir_add(it, dir, 0, 0);
    }
    masfiles_add(it, base);
}

/* A mod's credit from its own files (the author's answer of 1 December 2026: "its own files are enough, no text of the
   server's"): the rFm's Mod Name, Mod Version and Mod Url; a text file of the item named for it (readme, credits,
   authors, licence, info), its lines that give a credit (author, credit, by, copyright, (c), made, created), the first
   address in it (http, www) as the source. Printable text only, cut to the protocol's field. */
/* A text in another without case (ASCII), 0 none. */
static char *ci_find(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    for (; *hay; hay++)
        if (strncasecmp(hay, needle, n) == 0) return (char *)hay;
    return 0;
}

static void clean_text(char *s) {
    char *o = s;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        *o++ = c < 32 || c == 127 ? ' ' : (char)c;
    }
    *o = 0;
}

static void append(char *out, size_t cap, const char *sep, const char *text) {
    size_t n = strlen(out);
    if (!text[0] || n + 1 >= cap) return;
    snprintf(out + n, cap - n, "%s%s", n ? sep : "", text);
}

static void item_credit(Item *it) {
    int k;
    it->authors[0] = it->source[0] = 0;
    for (k = 0; k < it->n; k++) {
        const char *e = ext_of(it->e[k].path);
        char full[PATH_CAP], name[128], *line, *text;
        uint8_t *data;
        size_t size;
        int rfm = strcasecmp(e, "rfm") == 0, lines = 0;
        if (!rfm && strcasecmp(e, "txt") != 0) continue;
        base_of(it->e[k].path, name, sizeof(name));
        if (!rfm && !(ci_find(name, "readme") || ci_find(name, "credit") || ci_find(name, "author") ||
                      ci_find(name, "licen") || ci_find(name, "info")))
            continue;
        entry_full(it, k, full, sizeof(full));
        if (!read_file(full, &data, &size)) continue;
        text = xmalloc(size + 1);
        memcpy(text, data, size);
        text[size] = 0;
        free(data);
        for (line = text; line && *line && lines < 4;) {
            char *end = strchr(line, '\n'), *v;
            if (end) *end = 0;
            clean_text(line);
            while (*line == ' ') line++;
            if (rfm) {
                v = strchr(line, '=');
                if (v && (strncasecmp(line, "Mod Name", 8) == 0 || strncasecmp(line, "Mod Version", 11) == 0)) {
                    for (v++; *v == ' '; v++) {
                    }
                    append(it->authors, sizeof(it->authors), " ", v);
                } else if (v && strncasecmp(line, "Mod Url", 7) == 0 && !it->source[0]) {
                    for (v++; *v == ' '; v++) {
                    }
                    str_copy(it->source, sizeof(it->source), v);
                }
            } else {
                char *url = ci_find(line, "http");
                if (!url) url = ci_find(line, "www.");
                if (url && !it->source[0]) {
                    char *q = url;
                    while (*q && *q != ' ') q++;
                    *q = 0;
                    str_copy(it->source, sizeof(it->source), url);
                } else if (ci_find(line, "author") || ci_find(line, "credit") || ci_find(line, " by ") ||
                           strncasecmp(line, "by ", 3) == 0 || ci_find(line, "copyright") || ci_find(line, "(c)") ||
                           ci_find(line, "made") || ci_find(line, "created")) {
                    append(it->authors, sizeof(it->authors), " / ", line);
                    lines++;
                }
            }
            line = end ? end + 1 : 0;
        }
        free(text);
        if (it->authors[0] && it->source[0]) break;
    }
}

/* An entry's hashing begun: a deflated member of a zip of the Mods folder (the very member plat_open reads at its path,
   modfs_member_deflated) read as its compressed bytes where they are, inflated on the way; any other file through
   plat_open. 0: it cannot be opened. */
static int hash_open(Item *it) {
    char full[PATH_CAP];
    int k = it->hash_k;
    it->hash_got = 0;
    it->hash_deflated = 0;
    if (it->chunk) {
        /* protocol 22: the member of the archive where it is (its local header read here: its data's place), its bytes
           as the zip holds them (stored or deflated), checked against the directory's sizes and CRC-32 at the end */
        uint8_t lh[30];
        const NetDlEntry *e = &it->e[k];
        if (it->src[k] < 0 || it->src[k] >= H.arc_n) return 0;
        it->hash_fd = plat_open(H.arc[it->src[k]], PLAT_O_READ);
        if (it->hash_fd < 0) return 0;
        if (plat_pread(it->hash_fd, lh, 30, it->raw_lh[k]) != 30 || lh[0] != 0x50 || lh[1] != 0x4b || lh[2] != 3 || lh[3] != 4 ||
            !netwire_begin(&it->hash_w, e->wire, e->size, e->wsize)) {
            plat_close(it->hash_fd);
            it->hash_fd = -1;
            return 0;
        }
        str_copy(it->hash_raw.archive, sizeof(it->hash_raw.archive), H.arc[it->src[k]]);
        it->hash_raw.at = it->raw_lh[k] + 30 + ((uint64_t)lh[26] | (uint64_t)lh[27] << 8) + ((uint64_t)lh[28] | (uint64_t)lh[29] << 8);
        it->hash_raw.packed = e->wsize;
        it->hash_raw.size = e->size;
        it->hash_raw.crc = e->crc;
        it->hash_deflated = 1;
        return 1;
    }
    entry_full(it, k, full, sizeof(full));
    if (it->kind != NET_DL_REPLAY && modfs_member_deflated(full, &it->hash_raw) &&
        net_dl_sizes_ok(NET_WIRE_DEFLATE, it->hash_raw.size, it->hash_raw.packed) &&
        netwire_begin(&it->hash_w, NET_WIRE_DEFLATE, it->hash_raw.size, it->hash_raw.packed)) {
        it->hash_fd = plat_open(it->hash_raw.archive, PLAT_O_READ);
        it->hash_deflated = it->hash_fd >= 0;
        if (it->hash_fd >= 0) return 1;
        netwire_free(&it->hash_w);
    }
    it->hash_fd = plat_open(full, PLAT_O_READ);
    net_sha256_init(&it->hash_sha);
    it->hash_crc = crc32(0L, Z_NULL, 0);
    return it->hash_fd >= 0;
}

/* An entry's hashing done: its size, SHA-256 and CRC-32, and how its bytes travel: a zip's deflated member as the
   archive holds them, never compressed again, when its inflated bytes are the archive's size and CRC-32 for it and its
   sizes a deflated file's (net_dl_sizes_ok); else its own bytes. 0: the member does not check (its zip is damaged). */
static int hash_close(Item *it) {
    NetDlEntry *e = &it->e[it->hash_k];
    int k = it->hash_k;
    plat_close(it->hash_fd);
    it->hash_fd = -1;
    if (it->chunk) {
        /* protocol 22: the member as the directory gives it (its sizes, method, CRC-32), read where it is */
        uint32_t crc = 0;
        if (!netwire_result(&it->hash_w, e->sha, &crc) || crc != e->crc) return 0;
        it->src_at[k] = it->hash_raw.at;
        return 1;
    }
    it->src[k] = -1;
    it->src_at[k] = 0;
    if (it->hash_deflated) {
        uint32_t crc = 0;
        int a;
        if (!netwire_result(&it->hash_w, e->sha, &crc) || crc != it->hash_raw.crc) return 0;
        e->size = it->hash_raw.size;
        e->crc = crc;
        e->wire = NET_WIRE_STORED;
        e->wsize = e->size;
        for (a = 0; a < H.arc_n && strcmp(H.arc[a], it->hash_raw.archive) != 0; a++) {
        }
        if (a == H.arc_n && H.arc_n < HOST_ARCS) str_copy(H.arc[H.arc_n++], sizeof(H.arc[0]), it->hash_raw.archive);
        if (a < H.arc_n) {
            e->wire = NET_WIRE_DEFLATE;
            e->wsize = it->hash_raw.packed;
            it->src[k] = (int8_t)a;
            it->src_at[k] = it->hash_raw.at;
        } else {
            /* (more zips than the table: its own bytes, read through plat_open, the same content) */
            e->wire = NET_WIRE_STORED;
        }
        return 1;
    }
    net_sha256_end(&it->hash_sha, e->sha);
    e->size = it->hash_got;
    e->crc = (uint32_t)it->hash_crc;
    e->wire = NET_WIRE_STORED;
    e->wsize = e->size;
    return 1;
}

/* An item's manifest made (the SHA-256 of each file, its CRC-32, how its bytes travel), a slice of `budget` bytes of
   content at most a call: the frames of a race stay short while a client asks the files (the hashing of a whole mod
   in one frame stopped the server's frames for 0.4 s, seen on 2 December 2026). 1 done, 0 not yet, -1 a file that
   cannot be read. */
static int item_hash(Item *it, uint64_t *budget) {
    int k;
    if (it->hashed) return 1;
    if (!it->hashing) {
        item_walk(it);
        it->src = xrealloc(it->src, sizeof(int8_t) * (size_t)(it->n ? it->n : 1));
        it->src_at = xrealloc(it->src_at, sizeof(uint64_t) * (size_t)(it->n ? it->n : 1));
        it->hashing = 1;
        it->hash_k = 0;
        it->hash_fd = -1;
        it->hash_us = 0;
    }
    {
        uint64_t t0 = thread_now_us();
        while (it->hash_k < it->n) {
            uint8_t buf[65536];
            int r;
            if (*budget == 0) {
                it->hash_us += (double)(thread_now_us() - t0);
                return 0;
            }
            if (it->hash_fd < 0 && !hash_open(it)) return -1;
            if (it->hash_deflated) {
                uint64_t left = it->hash_raw.packed - it->hash_got, out0 = it->hash_w.out, made;
                size_t n = left < sizeof(buf) ? (size_t)left : sizeof(buf);
                r = n ? plat_pread(it->hash_fd, buf, n, it->hash_raw.at + it->hash_got) : 0;
                if (n && (r != (int)n || !netwire_add(&it->hash_w, buf, n))) {
                    say("netdl: %s: its zip's member does not inflate (%s)", it->e[it->hash_k].path, it->hash_w.why);
                    return -1;
                }
                it->hash_got += n;
                made = it->hash_w.out - out0;
                *budget -= made < *budget ? made : *budget;
                if (it->hash_got < it->hash_raw.packed) continue;
            } else {
                r = plat_read(it->hash_fd, buf, sizeof(buf));
                if (r < 0) return -1;
                if (r > 0) {
                    net_sha256_add(&it->hash_sha, buf, (size_t)r);
                    it->hash_crc = crc32(it->hash_crc, buf, (uInt)r);
                    it->hash_got += (uint64_t)r;
                    *budget -= (uint64_t)r < *budget ? (uint64_t)r : *budget;
                    continue;
                }
            }
            if (!hash_close(it)) {
                say("netdl: %s: its zip's member does not check (its size or CRC-32)", it->e[it->hash_k].path);
                return -1;
            }
            it->hash_k++;
        }
        it->hash_us += (double)(thread_now_us() - t0);
    }
    it->hashing = 0;
    if (!it->chunk) item_credit(it);
    if (g_test_bad == 2 && it->kind != NET_DL_REPLAY && !it->chunk) {
        /* The test's trapped member (netdl_test 2): the item's deflated file that packs the most announced with a third of
           its compressed bytes' content (sizes a deflated file may have: the manifest takes it), so that its stream
           inflates past what the manifest says, as a trapped archive's. */
        int best = -1;
        for (k = 0; k < it->n; k++)
            if (it->e[k].wire == NET_WIRE_DEFLATE && it->e[k].size > 4 * it->e[k].wsize &&
                (best < 0 || it->e[k].size / it->e[k].wsize > it->e[best].size / it->e[best].wsize))
                best = k;
        if (best >= 0) {
            say("netdl: test: %s's manifest announces %s as %llu bytes (it inflates to %llu): a trapped member", it->name, it->e[best].path,
                (unsigned long long)(it->e[best].wsize * 3), (unsigned long long)it->e[best].size);
            it->e[best].size = it->e[best].wsize * 3;
        }
    } else if (g_test_bad && it->kind != NET_DL_REPLAY && it->n > 0 && !it->chunk) {
        /* The test's forged entry (netdl_test): the items in turn, a path out of the folder, a library, an oversized
           texture, a reserved name. */
        static int turn;
        static const char *const bad[] = {"GameData/Locations/../../../evil.dds", "GameData/Vehicles/evil.dll",
                                          "GameData/Vehicles/rF3/huge.dds", "GameData/Vehicles/CON.veh"};
        int b = turn < 3 ? turn : 3;
        turn++;
        if (it->n == it->cap) {
            it->cap = it->cap ? it->cap * 2 : 64;
            it->e = xrealloc(it->e, sizeof(NetDlEntry) * (size_t)it->cap);
        }
        memset(&it->e[it->n], 0, sizeof(NetDlEntry));
        str_copy(it->e[it->n].path, sizeof(it->e[0].path), bad[b]);
        it->e[it->n].size = it->e[it->n].wsize = b == 2 ? 200ull * 1024 * 1024 : 1000;
        it->src = xrealloc(it->src, sizeof(int8_t) * (size_t)(it->n + 1));
        it->src_at = xrealloc(it->src_at, sizeof(uint64_t) * (size_t)(it->n + 1));
        it->src[it->n] = -1;
        it->src_at[it->n] = 0;
        it->n++;
        say("netdl: test: %s's manifest gets a forged entry: %s (%llu bytes)", it->name, bad[b], (unsigned long long)it->e[it->n - 1].size);
    }
    it->hashed = 1;
    {
        uint64_t wire = 0;
        int deflated = 0;
        for (k = 0; k < it->n; k++) {
            wire += it->e[k].wsize;
            deflated += it->e[k].wire == NET_WIRE_DEFLATE;
        }
        say("netdl: the manifest of %s (%s): %d files, %.1f MiB, hashed in %.0f ms of frames; %.1f MiB on the way, %d file(s) as their "
            "zip's deflated bytes; credit \"%s\", source \"%s\"",
            it->name, it->chunk ? "the members of an archive a client asked" : it->kind == NET_DL_RFM ? "series" : it->kind == NET_DL_TRACK ? "track"
                      : it->kind == NET_DL_VEHICLE ? "vehicle" : "replay",
            it->n, (double)it->bytes / 1048576.0, it->hash_us / 1000.0, (double)wire / 1048576.0, deflated, it->authors, it->source);
    }
    return 1;
}

static void host_items(const char *rfm_path, const char *gdb_path, const char *const *veh_paths, int n);
static void host_dir_make(struct HostArc *h);

void netdl_host_items(const char *rfm_path, const char *gdb_path, const char *const *veh_paths, int n) {
    if (!H.open) return;
    thread_mutex_lock(&H.lock);
    host_items(rfm_path, gdb_path, veh_paths, n);
    thread_mutex_unlock(&H.lock);
}

static void host_items(const char *rfm_path, const char *gdb_path, const char *const *veh_paths, int n) {
    int k, i;
    for (k = 0; k < REPLAY_ITEM; k++) item_free(&H.item[k]);
    H.items = 0;
    if (rfm_path && rfm_path[0]) {
        Item *it = &H.item[H.items++];
        it->kind = NET_DL_RFM;
        str_copy(it->key, sizeof(it->key), rfm_path);
    }
    if (gdb_path && gdb_path[0]) {
        Item *it = &H.item[H.items++];
        it->kind = NET_DL_TRACK;
        str_copy(it->key, sizeof(it->key), gdb_path);
    }
    for (k = 0; k < n && H.items < REPLAY_ITEM; k++) {
        int dup = 0;
        if (!veh_paths[k] || !veh_paths[k][0]) continue;
        for (i = 0; i < H.items && !dup; i++) dup = strcasecmp(H.item[i].key, veh_paths[k]) == 0;
        if (dup) continue;
        H.item[H.items].kind = NET_DL_VEHICLE;
        str_copy(H.item[H.items].key, sizeof(H.item[0].key), veh_paths[k]);
        H.items++;
    }
    for (k = 0; k < H.items; k++) base_of(H.item[k].key, H.item[k].name, sizeof(H.item[k].name));
    /* The archives that hold them (the archive the port reads each file of an item from, modfs_archive_file: a zip of
       the Mods folder; protocol 21: every file's, not only its key file's): each sent whole, the same as the server's
       (the author's decision of 2 December 2026); the client reads them first for the session (docs/MULTIPLAYER.md,
       "Same name, other content"). A map already made is kept. */
    for (i = 0; i < H.arcs_n; i++) H.arcs[i].items = 0, H.arcs[i].on = 0;
    for (k = 0; k < H.items; k++) {
        Item *it = &H.item[k];
        int f;
        item_walk(it);
        for (f = -1; f < it->n; f++) {
            char an[256], file[PATH_CAP], full[PATH_CAP];
            size_t len;
            int a;
            if (f < 0) str_copy(full, sizeof(full), it->key);
            else entry_full(it, f, full, sizeof(full));
            if (!modfs_archive_file(full, an, sizeof(an), file, sizeof(file))) continue;
            {
                /* protocol 22, a migrated host: a view's part is its archive's (the old server's, offered as it did) */
                int v = view_of_file(file, 0);
                if (v >= 0) view_names(v, an, sizeof(an), file, sizeof(file));
            }
            if ((len = strlen(an)) < 5 || strcasecmp(an + len - 4, ".zip") != 0) continue;
            for (a = 0; a < H.arcs_n && strcasecmp(H.arcs[a].path, file) != 0; a++) {
            }
            if (a == H.arcs_n) {
                if (H.arcs_n >= NET_DL_ARCS || len > NET_DL_NAME) continue;
                memset(&H.arcs[a], 0, sizeof(H.arcs[a]));
                H.arcs[a].map.fd = -1;
                H.arcs[a].view = view_of_file(file, 1);
                if (H.arcs[a].view >= 0) {
                    /* (never sent whole: this machine's file is not the old server's; its members one by one) */
                    H.arcs[a].map.state = 3;
                    str_copy(H.arcs[a].map.why, sizeof(H.arcs[a].map.why), "read here as the archive of the server this machine joined");
                }
                str_copy(H.arcs[a].name, sizeof(H.arcs[a].name), an);
                str_copy(H.arcs[a].path, sizeof(H.arcs[a].path), file);
                H.arcs_n++;
                /* (a view's directory and members' places made now, on this thread: they come from the client's state) */
                if (H.arcs[a].view >= 0) host_dir_make(&H.arcs[a]);
            }
            H.arcs[a].items |= 1ull << k;
            H.arcs[a].on = 1;
        }
    }
}

/* The maps of the session's archives, a slice a frame (the frame's hashing budget): the layout read and checked
   (netzip.h), each piece's SHA-256 and the whole file's (netarc.h). A test's server (mpdlbad=3) checks the layout
   alone: an archive the client must refuse. */
/* Protocol 22: an archive not sent whole known by its fingerprint and, when its directory is within NET_DL_DIR_MAX, by
   its directory's bytes and table (offered to a client that has another archive of its name); a migrated host's view:
   the old server's, and where each member is here (its parts first, then its own archive: the same path, size and
   CRC-32). On the hasher thread (busy), or in the frame without one. */
typedef struct Src {
    uint64_t key, lh, csize;
    int f, method;
} Src;
static int src_cmp(const void *x, const void *y) {
    const Src *a = x, *b = y;
    if (a->key != b->key) return a->key < b->key ? -1 : 1;
    return a->f < b->f ? -1 : a->f > b->f;
}

static void host_dir_make(struct HostArc *h) {
    h->fp_done = 1;
    if (h->view >= 0) {
        const uint8_t *d;
        size_t dn;
        h->fp_ok = view_dir(h->view, &h->fsize, h->fcd, &d, &dn);
        if (h->fp_ok) {
            h->dir = xmalloc(dn);
            memcpy(h->dir, d, dn);
            h->dir_n = dn;
        }
    } else {
        h->fp_ok = netarc_cd_load(h->path, &h->fsize, h->fcd, &h->dir, &h->dir_n, NET_DL_DIR_MAX);
        if (!h->fp_ok) {
            h->fp_ok = netarc_cd_sha(h->path, &h->fsize, h->fcd);
            str_copy(h->tab_why, sizeof(h->tab_why), "its directory is larger than the protocol's");
        }
    }
    if (h->fp_ok && h->fsize > NET_DL_ARC_MAX) h->fp_ok = 0;
    if (!h->fp_ok || !h->dir) return;
    h->tab_ok = dir_table(h->dir, h->dir_n, h->fsize, h->name, &h->tab, h->tab_why, sizeof(h->tab_why));
    if (h->tab_ok && h->view >= 0) {
        /* each member's source here: the parts (the members that differed or were missing), then the own archive */
        Src *s = 0;
        int ns = 0, cs = 0, f, i;
        h->vfile = xmalloc(sizeof(*h->vfile) * (NET_DL_CHUNKS + 1));
        h->vfile_n = view_parts(h->view, h->vfile, NET_DL_CHUNKS);
        str_copy(h->vfile[h->vfile_n++], sizeof(h->vfile[0]), h->path);
        for (f = 0; f < h->vfile_n; f++) {
            ArcList l;
            ArcIo io;
            ArcMount m[ARC_MOUNTS_MAX];
            PlatStat st;
            char err[160], stem[256], *dot, rel[PATH_CAP];
            const char *base = strrchr(h->vfile[f], '/');
            int fd = plat_open(h->vfile[f], PLAT_O_READ), nm, e;
            if (fd < 0) continue;
            if (plat_stat(h->vfile[f], &st) != 0) {
                plat_close(fd);
                continue;
            }
            io.ctx = &fd;
            io.pread = netarc_fd_pread;
            io.size = (uint64_t)st.size;
            if (!arc_list(&l, &io, err, sizeof(err))) {
                plat_close(fd);
                continue;
            }
            plat_close(fd);
            str_copy(stem, sizeof(stem), base ? base + 1 : h->vfile[f]);
            dot = strrchr(stem, '.');
            if (dot) *dot = 0;
            nm = arc_mounts(&l, stem, m, ARC_MOUNTS_MAX);
            for (e = 0; e < l.n; e++) {
                if (l.e[e].is_dir || !nm || !arc_map(m, nm, l.e[e].name, rel, sizeof(rel))) continue;
                if (ns == cs) {
                    cs = cs ? cs * 2 : 4096;
                    s = xrealloc(s, sizeof(Src) * (size_t)cs);
                }
                s[ns].key = modfs_keep_key(rel, l.e[e].size, l.e[e].crc);
                s[ns].lh = l.e[e].at;
                s[ns].csize = l.e[e].packed;
                s[ns].method = l.e[e].method;
                s[ns].f = f;
                ns++;
            }
            arc_list_free(&l);
        }
        qsort(s, (size_t)ns, sizeof(Src), src_cmp);
        h->msrc = xmalloc(sizeof(int16_t) * (size_t)(h->tab.n ? h->tab.n : 1));
        h->mlh = xmalloc(sizeof(uint64_t) * (size_t)(h->tab.n ? h->tab.n : 1));
        h->mcsz = xmalloc(sizeof(uint64_t) * (size_t)(h->tab.n ? h->tab.n : 1));
        h->mmeth = xmalloc(sizeof(uint16_t) * (size_t)(h->tab.n ? h->tab.n : 1));
        for (i = 0; i < h->tab.n; i++) {
            uint64_t key;
            int lo = 0, hi = ns;
            h->msrc[i] = -1;
            h->mlh[i] = 0;
            h->mcsz[i] = 0;
            h->mmeth[i] = 0;
            if (!h->tab.m[i].path || !h->tab.m[i].game) continue;
            key = dm_key(&h->tab, i);
            /* (the first file that has it: a part before the own archive) */
            while (lo < hi) {
                int mid = (lo + hi) / 2;
                if (s[mid].key < key) lo = mid + 1;
                else hi = mid;
            }
            if (lo < ns && s[lo].key == key) {
                h->msrc[i] = (int16_t)s[lo].f;
                h->mlh[i] = s[lo].lh;
                h->mcsz[i] = s[lo].csize;
                h->mmeth[i] = (uint16_t)s[lo].method;
            }
        }
        free(s);
    }
}

static void host_arcs_frame(void) {
    int a;
    if (H.hashing) {
        /* (the hasher thread makes them: their outcome logged here once) */
        for (a = 0; a < H.arcs_n; a++) {
            struct HostArc *h = &H.arcs[a];
            if (!h->on || h->busy || h->told || h->map.state < 2 || (h->map.state >= 3 && !h->fp_done)) continue;
            h->told = 1;
            if (h->map.state == 2)
                say("netdl: the archive %s sent whole: %.1f MiB, %llu members, %u pieces, its map %s", h->name, (double)h->map.size / 1048576.0,
                    (unsigned long long)h->map.members, h->map.n, h->map.cached ? "read from the cache of the maps" : "made by the hasher thread");
            else
                say("netdl: the archive %s is not sent whole: %s; its items' files go one by one", h->name, h->map.why);
            if (h->map.state >= 3) {
                if (h->tab_ok)
                    say("netdl: the archive %s: its directory (%.1f KiB, %d members) offered to a client that has another archive of its "
                        "name: the members it lacks or has otherwise go one by one (protocol 22)%s", h->name, (double)h->dir_n / 1024.0,
                        h->tab.n, h->view >= 0 ? "; read here as the archive of the server this machine joined: its fingerprint and directory, each member from here" : "");
                else
                    say("netdl: the archive %s: its directory not offered (%s)", h->name, h->fp_ok ? h->tab_why : "its fingerprint cannot be read");
            }
        }
        return;
    }
    for (a = 0; a < H.arcs_n; a++) {
        struct HostArc *h = &H.arcs[a];
        if (!h->on) continue;
        if (h->map.state == 0) {
            netarc_map_begin(&h->map, h->path, g_test_bad != 3);
            if (h->map.state != 1)
                say("netdl: the archive %s is not sent whole: %s; its items' files go one by one", h->name, h->map.why);
        }
        if (h->map.state >= 3 && !h->fp_done) {
            host_dir_make(h);
            if (h->tab_ok) say("netdl: the archive %s: its directory (%d members) offered (protocol 22)", h->name, h->tab.n);
        }
        if (h->map.state == 1 && netarc_map_step(&h->map, &H.hash_budget)) {
            if (h->map.state == 2)
                say("netdl: the archive %s sent whole: %.1f MiB, %llu members, %u pieces, its map made in %.0f ms of frames", h->name,
                    (double)h->map.size / 1048576.0, (unsigned long long)h->map.members, h->map.n, h->map.us / 1000.0);
            else
                say("netdl: the archive %s is not sent whole: %s", h->name, h->map.why);
        }
    }
}

void netdl_host_replay(const char *path) {
    if (!H.open || strcmp(H.replay, path ? path : "") == 0) return;
    thread_mutex_lock(&H.lock);
    str_copy(H.replay, sizeof(H.replay), path ? path : "");
    thread_mutex_unlock(&H.lock);
}

static int host_send(int peer, const NetFiles *f) {
    uint8_t pl[NET_PAYLOAD];
    int n = net_write_files(pl, NET_PAYLOAD, f);
    return n > 0 && H.send(peer, pl, n);
}

/* The stream's end (every byte acknowledged, a new list, a STOP, the client gone): its file closed, its rings freed. */
static void stream_end(HostPeer *p) {
    if (p->fd >= 0) plat_close(p->fd);
    p->fd = -1;
    p->s_live = 0;
    if (p->tx.seg) {
        /* (the flow's state kept for the client's next stream: its window, round trip and base delay) */
        memset(&p->prev, 0, sizeof(p->prev));
        netflow_tx_carry(&p->prev, &p->tx);
        p->prev_t = (double)thread_now_us() * 1.0e-6;
        netflow_tx_close(&p->tx);
    }
    free(p->rbuf);
    p->rbuf = 0;
    p->rbuf_n = 0;
    p->s_on = 0;
}

void netdl_host_offer(int peer) {
    if (!H.open || peer < 0 || peer >= HOST_PEERS) return;
    thread_mutex_lock(&H.lock);
    host_drop(peer);
    H.peer[peer].on = 1;
    H.peer[peer].offer_next = 0;
    H.peer[peer].fd = -1;
    thread_mutex_unlock(&H.lock);
}

void netdl_host_drop(int peer) {
    if (!H.open) return;
    thread_mutex_lock(&H.lock);
    host_drop(peer);
    thread_mutex_unlock(&H.lock);
}

static void host_drop(int peer) {
    HostPeer *p;
    int k;
    if (!H.peer || peer < 0 || peer >= HOST_PEERS) return;
    p = &H.peer[peer];
    stream_end(p);
    free(p->s_list);
    free(p->s_ranges);
    free(p->m_ranges);
    for (k = 0; k < NET_DL_CHUNKS; k++)
        if (p->chunk[k]) {
            item_free(p->chunk[k]);
            free(p->chunk[k]);
        }
    memset(p, 0, sizeof(*p));
    p->fd = -1;
}

static void host_refuse(int peer, int item, int file, int why) {
    NetFiles f;
    memset(&f, 0, sizeof(f));
    f.kind = NET_FL_NO;
    f.item = (uint8_t)item;
    f.file = (uint16_t)file;
    f.why = (uint8_t)why;
    host_send(peer, &f);
}

/* The stream's current element (an item's file, an archive's piece, an archive's map): its index and its bytes on the
   way; 0 the list is over. */
static int elem_cur(const HostPeer *p, uint32_t *id, uint64_t *size) {
    if (p->s_mode == NET_GET_FILES) {
        if (p->s_k >= p->s_n) return 0;
        *id = p->s_list[p->s_k];
        *size = item_at((HostPeer *)p, p->s_item)->e[*id].wsize;
        return 1;
    }
    if (p->s_mode == NET_GET_MAP || p->s_mode == NET_GET_DIR) {
        if (p->s_k >= 1) return 0;
        *id = 0;
        *size = p->s_mode == NET_GET_MAP ? H.arcs[p->s_item].map.blob_n : H.arcs[p->s_item].dir_n;
        return 1;
    }
    if (p->s_r >= p->s_rn) return 0;
    *id = p->s_piece;
    *size = H.arcs[p->s_item].map.rec[p->s_piece].len;
    return 1;
}

static void elem_next(HostPeer *p) {
    p->s_off = 0;
    if (p->s_mode != NET_GET_PIECES) {
        p->s_k++;
        return;
    }
    if (++p->s_piece >= p->s_ranges[p->s_r].first + p->s_ranges[p->s_r].count && ++p->s_r < p->s_rn) p->s_piece = p->s_ranges[p->s_r].first;
}

/* The list's next element with bytes to send ready at the stream's offset (one of nothing is skipped: the client keeps
   it without a byte): an item's file opened, an archive's opened once for its pieces, a map in memory. 1 ready, 0 the
   list read to its end, -1 a file that cannot be read (refused, the stream ended). */
static int stream_file(int peer, HostPeer *p) {
    Item *it = p->s_mode == NET_GET_FILES ? item_at(p, p->s_item) : 0;
    uint32_t id;
    uint64_t size;
    p->s_live = 0;
    if (p->s_mode == NET_GET_FILES) {
        if (p->fd >= 0) plat_close(p->fd);
        p->fd = -1;
        p->rbuf_n = 0;
    }
    while (elem_cur(p, &id, &size) && p->s_off >= size) elem_next(p);
    if (!elem_cur(p, &id, &size)) {
        if (p->fd >= 0) plat_close(p->fd);
        p->fd = -1;
        return 0;
    }
    if (p->s_mode == NET_GET_MAP || p->s_mode == NET_GET_DIR) {
        p->s_base = 0;
        p->s_live = 1;
        return 1;
    }
    if (p->s_mode == NET_GET_PIECES) {
        p->s_base = H.arcs[p->s_item].map.rec[id].off;
        if (p->fd < 0) {
            p->fd = plat_open(H.arcs[p->s_item].map.path, PLAT_O_READ);
            p->rbuf_n = 0;
        }
        if (p->fd < 0) {
            p->s_error = 3;
            return -1;
        }
        p->s_live = 1;
        return 1;
    }
    {
        int f = (int)id;
        char full[PATH_CAP];
        /* a deflated member: its zip's compressed bytes, read where they are (protocol 22: a part of an archive's members,
           each as its zip holds it); else the file plat_open gives */
        if (!it) {
            p->s_error = 3;
            return -1;
        }
        if ((it->e[f].wire == NET_WIRE_DEFLATE || it->chunk) && it->src && it->src[f] >= 0) {
            str_copy(full, sizeof(full), H.arc[it->src[f]]);
            p->s_base = it->src_at[f];
        } else {
            entry_full(it, f, full, sizeof(full));
            p->s_base = 0;
        }
        p->fd = plat_open(full, PLAT_O_READ);
    }
    if (p->fd < 0) {
        p->s_error = 3;
        return -1;
    }
    p->s_live = 1;
    return 1;
}

/* The index of a zip in the table of the zips members are read from (H.arc), added when missing; -1 the table is full. */
static int arc_slot(const char *path) {
    int a;
    for (a = 0; a < H.arc_n && strcmp(H.arc[a], path) != 0; a++) {
    }
    if (a == H.arc_n) {
        if (H.arc_n >= HOST_ARCS) return -1;
        str_copy(H.arc[H.arc_n++], sizeof(H.arc[0]), path);
    }
    return a;
}

/* Protocol 22 (docs/MULTIPLAYER.md, "Same name, other content"): the part `id` of an archive's members a client asked
   (MEMBERS, its runs gathered in p->m_ranges), made as an item of that peer's: each member checked against the
   archive's table (in it, of a path the session reads, allowed to travel, asked once), its entry the directory's path,
   sizes, CRC-32 and method, read where it is (a migrated host: in the part or the own archive that has it the same) and
   travelling as the zip holds it; its manifest then goes as an item's (hashed in the frames: each member's SHA-256).
   0 refused. */
static int host_chunk(int peer, HostPeer *p, int id, int a) {
    struct HostArc *h = &H.arcs[a];
    Item *it;
    uint8_t *seen;
    int k, n = 0, c = id - NET_DL_CHUNK0, own = -1;
    for (k = 0; k < p->m_rn; k++) {
        if ((uint64_t)p->m_ranges[k].first + p->m_ranges[k].count > (uint64_t)h->tab.n) return 0;
        n += (int)p->m_ranges[k].count;
        if (n > NET_DL_FILES) return 0;
    }
    if (n <= 0) return 0;
    if (h->view < 0 && (own = arc_slot(h->path)) < 0) return 0;
    /* (the part asked again: the one before ends, its stream and its manifest's place) */
    if (p->s_on && p->s_mode == NET_GET_FILES && p->s_item == id) stream_end(p);
    for (k = 0; k < p->qn; k++)
        if (p->queue[k] == id) {
            if (k == 0) p->man_file = -1;
            memmove(p->queue + k, p->queue + k + 1, sizeof(int) * (size_t)(p->qn - k - 1));
            p->qn--;
            k--;
        }
    if (p->chunk[c]) {
        item_free(p->chunk[c]);
        free(p->chunk[c]);
        p->chunk[c] = 0;
    }
    it = xmalloc(sizeof(Item));
    memset(it, 0, sizeof(Item));
    it->hash_fd = -1;
    it->chunk = 1;
    it->arc = a;
    it->walked = 1;
    it->kind = NET_DL_VEHICLE;
    str_copy(it->name, sizeof(it->name), h->name);
    str_copy(it->key, sizeof(it->key), h->path);
    it->e = xmalloc(sizeof(NetDlEntry) * (size_t)n);
    memset(it->e, 0, sizeof(NetDlEntry) * (size_t)n);
    it->cap = n;
    it->src = xmalloc(sizeof(int8_t) * (size_t)n);
    it->src_at = xmalloc(sizeof(uint64_t) * (size_t)n);
    it->raw_lh = xmalloc(sizeof(uint64_t) * (size_t)n);
    seen = xmalloc((size_t)h->tab.n / 8 + 1);
    memset(seen, 0, (size_t)h->tab.n / 8 + 1);
    for (k = 0; k < p->m_rn; k++) {
        uint32_t j;
        for (j = 0; j < p->m_ranges[k].count; j++) {
            int i = (int)(p->m_ranges[k].first + j), s;
            const DMem *m = &h->tab.m[i];
            NetDlEntry *e = &it->e[it->n];
            if ((seen[i >> 3] >> (i & 7)) & 1 || !m->path || !m->game || m->send != DM_OK) goto refused;
            seen[i >> 3] |= (uint8_t)(1u << (i & 7));
            str_copy(e->path, sizeof(e->path), h->tab.pool + m->path);
            e->size = m->usize;
            e->crc = m->crc;
            if (h->view >= 0) {
                /* (where it is here, as that file holds it: a part's or the own archive's compression, not always the
                   old server's; the client checks its content, not its compression) */
                if (!h->msrc || h->msrc[i] < 0 || (s = arc_slot(h->vfile[h->msrc[i]])) < 0) goto refused;
                if ((h->mmeth[i] != NET_WIRE_STORED && h->mmeth[i] != NET_WIRE_DEFLATE) || !net_dl_sizes_ok(h->mmeth[i], m->usize, h->mcsz[i]))
                    goto refused;
                it->raw_lh[it->n] = h->mlh[i];
                e->wire = (uint8_t)h->mmeth[i];
                e->wsize = h->mcsz[i];
            } else {
                s = own;
                it->raw_lh[it->n] = m->lh;
                e->wire = (uint8_t)m->method;
                e->wsize = m->csize;
            }
            it->src[it->n] = (int8_t)s;
            it->src_at[it->n] = 0;
            it->bytes += e->size;
            it->n++;
        }
    }
    free(seen);
    p->chunk[c] = it;
    if (p->qn < NET_DL_IDS) {
        if (p->qn == 0) p->man_file = -1;
        p->queue[p->qn++] = id;
    }
    say("netdl: a client asks %d member(s) of the archive %s (%.1f MiB) as the part %d: their manifest made from its directory",
        it->n, h->name, (double)it->bytes / 1048576.0, c);
    (void)peer;
    return 1;
refused:
    free(seen);
    item_free(it);
    free(it);
    return 0;
}

static void host_in(int peer, const NetFiles *f);

void netdl_host_in(int peer, const NetFiles *f) {
    if (!H.open) return;
    thread_mutex_lock(&H.lock);
    host_in(peer, f);
    thread_mutex_unlock(&H.lock);
}

static void host_in(int peer, const NetFiles *f) {
    HostPeer *p;
    int k;
    if (!H.open || peer < 0 || peer >= HOST_PEERS || !H.peer[peer].on) return;
    p = &H.peer[peer];
    if (f->kind == NET_FL_WANT) {
        /* The items whose manifests the client asks: queued (one answer per item), the replay's made now. */
        for (k = 0; k < f->count; k++) {
            int it = f->want[k], j, dup = 0;
            if (it == REPLAY_ITEM) {
                Item *r = &H.item[REPLAY_ITEM];
                if (!H.enabled || !H.replay[0]) {
                    host_refuse(peer, it, 0, 1);
                    continue;
                }
                if (strcasecmp(r->key, H.replay) != 0) {
                    item_free(r);
                    r->kind = NET_DL_REPLAY;
                    str_copy(r->key, sizeof(r->key), H.replay);
                    base_of(r->key, r->name, sizeof(r->name));
                }
            } else if (!H.enabled || it >= H.items) {
                host_refuse(peer, it, 0, 1);
                continue;
            }
            for (j = 0; j < p->qn; j++) dup |= p->queue[j] == it;
            if (!dup && p->qn < NET_DL_ITEMS) p->queue[p->qn++] = it;
        }
        if (p->qn) p->man_file = -1;
    } else if (f->kind == NET_FL_GET) {
        /* The files of an item the client asks, as one stream (the game asks one file at a time, FileTransfer.cpp; the
           port's list keeps that order and names only its manifest's files, by their index: the client never names a
           path the server would open). The parts come in order on the reliable layer; a new list ends the one before. */
        Item *it = item_at(p, f->item);
        if (f->mode != NET_GET_FILES) {
            /* An archive's map, or runs of its pieces (by their index in its map: the client names no place in the
               file), sent whole. */
            struct HostArc *h = &H.arcs[f->item];
            uint64_t total = 0;
            if (f->part == 0) {
                stream_end(p);
                if (!p->s_ranges) p->s_ranges = xmalloc(sizeof(NetDlRange) * NET_DL_LIST_PARTS * NET_DL_RANGES);
                p->s_mode = f->mode;
                p->s_item = f->item;
                p->s_stream = f->stream;
                p->s_parts = f->parts;
                p->s_got = 0;
                p->s_rn = 0;
                p->s_first = f->offset;
                p->s_rate = f->rate;
            } else if (f->part != p->s_got || f->item != p->s_item || f->stream != p->s_stream || f->parts != p->s_parts || f->mode != p->s_mode) {
                return;
            }
            /* (protocol 22, the directory of an archive not sent whole: offered by its ARCHIVE's length) */
            if (!H.enabled || f->item >= H.arcs_n || h->busy || p->s_rn + f->range_n > NET_DL_LIST_PARTS * NET_DL_RANGES ||
                (f->mode == NET_GET_DIR ? h->map.state < 3 || !h->fp_done || !h->tab_ok || !h->dir || !h->dir_n : h->map.state != 2)) {
                host_refuse(peer, NET_DL_ITEMS - 1, 0, 2);
                p->s_parts = 0;
                return;
            }
            for (k = 0; k < f->range_n; k++) {
                if (f->mode == NET_GET_PIECES && (uint64_t)f->ranges[k].first + f->ranges[k].count > h->map.n) {
                    host_refuse(peer, NET_DL_ITEMS - 1, 0, 2);
                    p->s_parts = 0;
                    return;
                }
                p->s_ranges[p->s_rn++] = f->ranges[k];
            }
            if (++p->s_got < p->s_parts) return;
            if (!netflow_tx_open(&p->tx, (double)thread_now_us() * 1.0e-6)) {
                host_refuse(peer, NET_DL_ITEMS - 1, 0, 3);
                return;
            }
            if (p->prev.m.srtt > 0 && (double)thread_now_us() * 1.0e-6 - p->prev_t < 10.0) netflow_tx_carry(&p->tx, &p->prev);
            p->rbuf = xmalloc(READ_AHEAD);
            p->s_on = 1;
            p->s_k = 0;
            p->s_r = 0;
            p->s_piece = p->s_ranges[0].first;
            p->s_off = p->s_first;
            p->s_t0 = p->s_log_t = p->s_ack_t = (double)thread_now_us() * 1.0e-6;
            p->s_sent = 0;
            if (f->mode == NET_GET_MAP) total = h->map.blob_n;
            else if (f->mode == NET_GET_DIR) total = h->dir_n;
            else
                for (k = 0; k < p->s_rn; k++) {
                    uint32_t j;
                    for (j = 0; j < p->s_ranges[k].count; j++) total += h->map.rec[p->s_ranges[k].first + j].len;
                }
            p->s_total = total > p->s_first ? total - p->s_first : 0;
            p->racing = 0;
            say("netdl: sending %s of the archive %s to a client: %.1f MiB",
                f->mode == NET_GET_MAP ? "the map" : f->mode == NET_GET_DIR ? "the directory (protocol 22)" : "pieces", h->name,
                (double)p->s_total / 1048576.0);
            stream_file(peer, p);
            return;
        }
        if (f->part == 0) {
            stream_end(p);
            p->s_mode = NET_GET_FILES;
            if (!p->s_list) p->s_list = xmalloc(sizeof(uint16_t) * NET_DL_FILES);
            p->s_item = f->item;
            p->s_stream = f->stream;
            p->s_parts = f->parts;
            p->s_got = 0;
            p->s_n = 0;
            p->s_first = f->offset;
            p->s_rate = f->rate;
        } else if (!p->s_list || f->part != p->s_got || f->item != p->s_item || f->stream != p->s_stream || f->parts != p->s_parts) {
            return;
        }
        if (!H.enabled || !it || !it->hashed || p->s_n + f->list_n > NET_DL_FILES) {
            host_refuse(peer, f->item, 0, 2);
            p->s_parts = 0;
            return;
        }
        for (k = 0; k < f->list_n; k++) {
            if (f->list[k] >= it->n) {
                host_refuse(peer, f->item, f->list[k], 2);
                p->s_parts = 0;
                return;
            }
            p->s_list[p->s_n++] = f->list[k];
        }
        if (++p->s_got < p->s_parts) return;
        if (p->s_first > it->e[p->s_list[0]].wsize) {
            host_refuse(peer, f->item, p->s_list[0], 2);
            return;
        }
        if (!netflow_tx_open(&p->tx, (double)thread_now_us() * 1.0e-6)) {
            host_refuse(peer, f->item, p->s_list[0], 3);
            return;
        }
        if (p->prev.m.srtt > 0 && (double)thread_now_us() * 1.0e-6 - p->prev_t < 10.0) netflow_tx_carry(&p->tx, &p->prev);
        p->rbuf = xmalloc(READ_AHEAD);
        p->s_on = 1;
        p->s_k = 0;
        p->s_off = p->s_first;
        p->s_t0 = p->s_log_t = p->s_ack_t = (double)thread_now_us() * 1.0e-6;
        p->s_sent = 0;
        p->s_total = 0;
        for (k = 0; k < p->s_n; k++) p->s_total += it->e[p->s_list[k]].wsize;
        p->s_total -= p->s_first;
        p->racing = 0;
        say("netdl: sending %d file(s) of %s to a client: %.1f MiB (from byte %llu of the first)", p->s_n, it->name,
            (double)p->s_total / 1048576.0, (unsigned long long)p->s_first);
        stream_file(peer, p);
    } else if (f->kind == NET_FL_MEMBERS) {
        /* Protocol 22: the members of an archive not sent whole a client asks (by their places in the directory the
           server offered: the client names no path), a part's runs over one or more messages in order. */
        struct HostArc *h = &H.arcs[f->arc];
        if (f->part == 0) {
            if (!p->m_ranges) p->m_ranges = xmalloc(sizeof(NetDlRange) * NET_DL_FILES);
            p->m_item = f->item;
            p->m_arc = f->arc;
            p->m_parts = f->parts;
            p->m_got = 0;
            p->m_rn = 0;
        } else if (!p->m_ranges || f->part != p->m_got || f->item != p->m_item || f->arc != p->m_arc || f->parts != p->m_parts) {
            return;
        }
        if (!H.enabled || f->arc >= H.arcs_n || h->busy || h->map.state < 3 || !h->fp_done || !h->tab_ok || p->m_rn + f->range_n > NET_DL_FILES) {
            host_refuse(peer, f->item, 0, 2);
            p->m_parts = 0;
            return;
        }
        for (k = 0; k < f->range_n; k++) p->m_ranges[p->m_rn++] = f->ranges[k];
        if (++p->m_got < p->m_parts) return;
        p->m_parts = 0;
        if (!host_chunk(peer, p, f->item, f->arc)) {
            say("netdl: a client asks members of the archive %s that cannot be sent: refused", h->name);
            host_refuse(peer, f->item, 0, 2);
        }
    } else if (f->kind == NET_FL_STOP) {
        if (p->s_on && f->stream == p->s_stream) {
            double now = (double)thread_now_us() * 1.0e-6, dt = now - p->s_t0;
            const char *name = p->s_mode == NET_GET_FILES ? item_at(p, p->s_item)->name : H.arcs[p->s_item].name;
            /* "FILE_TRANSFER: Finished sending %s to client" (every byte read: the client stops a stream it has whole). */
            if (!p->s_live)
                say("netdl: Finished sending %s of %s to client: %.1f MiB in %.1f s (%.2f MiB/s), %u segments sent again, %u losses, %u "
                    "timeouts",
                    p->s_mode == NET_GET_FILES ? "the files" : p->s_mode == NET_GET_MAP ? "the map" : p->s_mode == NET_GET_DIR ? "the directory" : "the pieces", name,
                    (double)p->s_total / 1048576.0, dt, dt > 0 ? (double)p->s_total / 1048576.0 / dt : 0.0, p->tx.resent_n, p->tx.losses,
                    p->tx.timeouts);
            else
                say("netdl: the client stopped the stream of %s", name);
            stream_end(p);
        }
    }
}

void netdl_host_ack(int peer, const NetFack *a) {
    HostPeer *p;
    if (!H.open || peer < 0 || peer >= HOST_PEERS) return;
    thread_mutex_lock(&H.lock);
    p = &H.peer[peer];
    if (p->on && p->s_on && a->stream == p->s_stream) {
        p->racing = (a->flags & NET_FACK_RACING) != 0;
        p->s_ack_t = (double)thread_now_us() * 1.0e-6;
        netflow_tx_ack(&p->tx, a, p->s_ack_t);
    }
    thread_mutex_unlock(&H.lock);
}

/* A segment of the stream (new or sent again) as a bare datagram; 1 the socket took it. */
static int send_seg(int peer, HostPeer *p, const NetFlowSeg *g, double now) {
    NetFdata d;
    uint8_t pl[NET_PAYLOAD];
    int n;
    d.stream = p->s_stream;
    d.seq = g->seq;
    d.stamp = netflow_tx_stamp(&p->tx, now);
    d.item = g->item;
    d.file = g->file;
    d.offset = g->offset;
    d.len = g->len;
    memcpy(d.data, netflow_tx_bytes(&p->tx, g), g->len);
    n = net_write_fdata(pl, NET_PAYLOAD, &d);
    return n > 0 && H.raw(peer, NET_FDATA, pl, n);
}

/* The stream file's next bytes into a new segment, from its bytes read ahead (64 KiB at a time). The count, 0 at the
   file's end, -1 the file cannot be read. */
static int stream_read(HostPeer *p, uint8_t *out) {
    uint32_t id;
    uint64_t size, left, at;
    int len;
    if (!elem_cur(p, &id, &size)) return 0;
    left = size - p->s_off;
    len = left < NET_FD_CHUNK ? (int)left : NET_FD_CHUNK;
    if (len <= 0) return 0;
    if (p->s_mode == NET_GET_MAP || p->s_mode == NET_GET_DIR) {
        memcpy(out, (p->s_mode == NET_GET_MAP ? H.arcs[p->s_item].map.blob : H.arcs[p->s_item].dir) + p->s_off, (size_t)len);
        return len;
    }
    /* (read ahead by the file's place: an archive's pieces follow each other in it) */
    at = p->s_base + p->s_off;
    if (at < p->rbuf_at || at + (uint64_t)len > p->rbuf_at + (uint64_t)p->rbuf_n) {
        uint64_t want = p->s_mode == NET_GET_PIECES ? READ_AHEAD : size - p->s_off < READ_AHEAD ? size - p->s_off : READ_AHEAD;
        int r = plat_pread(p->fd, p->rbuf, (size_t)want, at);
        if (r < len) return -1;
        p->rbuf_at = at;
        p->rbuf_n = r;
    }
    memcpy(out, p->rbuf + (at - p->rbuf_at), (size_t)len);
    return len;
}

/* The streams under way (the ceiling is shared between them). */
static int streams_on(void) {
    int k, n = 0;
    for (k = 0; k < HOST_PEERS; k++) n += H.peer[k].on && H.peer[k].s_on;
    return n;
}

/* The stream's segments sent now: the lost ones first, then new ones, while the flow's window, its pace, the receiver's
   ring and the ceiling take them, max_seg at most. A file that cannot be read: s_error (the main thread refuses). */
static double stream_pump(int peer, HostPeer *p, double now, int max_seg) {
    double sent = 0;
    int k;
    netflow_tx_timers(&p->tx, now);
    for (k = 0; k < max_seg && !p->s_error; k++) {
        NetFlowSeg *g = netflow_tx_lost(&p->tx);
        uint8_t *buf;
        int len;
        if (g) {
            if (!netflow_tx_may(&p->tx, now, g->len + NET_HEADER + 21) || !send_seg(peer, p, g, now)) break;
            netflow_tx_sent(&p->tx, g, now);
            sent += g->len;
            continue;
        }
        if (!p->s_live) break;
        g = netflow_tx_reserve(&p->tx, &buf);
        if (!g || !netflow_tx_may(&p->tx, now, NET_FD_CHUNK + NET_HEADER + 21)) break;
        len = stream_read(p, buf);
        if (len <= 0) {
            p->s_error = 3;
            return sent;
        }
        {
            uint32_t id = 0;
            uint64_t size = 0;
            if (!elem_cur(p, &id, &size)) {
                /* (stream_read gave bytes of the current element: it is there) */
                p->s_error = 3;
                return sent;
            }
            g->item = (uint8_t)(p->s_mode == NET_GET_FILES ? p->s_item : NET_DL_ITEMS + p->s_item);
            g->file = id;
            g->offset = (uint32_t)p->s_off;
            g->len = (uint16_t)len;
            if (!send_seg(peer, p, g, now)) break;
            netflow_tx_sent(&p->tx, g, now);
            sent += len;
            p->s_sent += (uint64_t)len;
            p->s_off += (uint64_t)len;
            if (p->s_off >= size && stream_file(peer, p) < 0) return sent;
        }
    }
    return sent;
}

/* The hasher thread: the session's archives' maps (netarc.h), out of the frames and out of the lock while it reads:
   one taken under the lock (busy), made 32 MiB at a time, saved into the cache of the maps, given back. */
static void hasher_main(void *arg) {
    (void)arg;
    while (H.run) {
        struct HostArc *h = 0;
        int a, strict = g_test_bad != 3;
        thread_mutex_lock(&H.lock);
        for (a = 0; a < H.arcs_n && !h; a++)
            if (H.arcs[a].on && (H.arcs[a].map.state < 2 || (H.arcs[a].map.state >= 3 && !H.arcs[a].fp_done))) h = &H.arcs[a];
        if (h) h->busy = 1;
        thread_mutex_unlock(&H.lock);
        if (!h) {
            thread_sleep_us(20000);
            continue;
        }
        if (h->map.state == 0) netarc_map_begin(&h->map, h->path, strict);
        while (H.run && h->map.state == 1) {
            uint64_t budget = 32u << 20;
            netarc_map_step(&h->map, &budget);
        }
        if (h->map.state == 2 && !h->map.cached) netarc_map_save(&h->map, strict);
        if (h->map.state >= 3 && !h->fp_done) host_dir_make(h);
        thread_mutex_lock(&H.lock);
        h->busy = 0;
        thread_mutex_unlock(&H.lock);
    }
}

/* The sender thread: every quarter of a millisecond, each stream's segments at its pace (512 segments a stream at most,
   16 while somebody races: the frame of the race is not this thread's, and the queue stays the quiet target's). */
static void sender_main(void *arg) {
    (void)arg;
    while (H.run) {
        double now = (double)thread_now_us() * 1.0e-6;
        int k, any = 0;
        thread_mutex_lock(&H.lock);
        for (k = 0; k < HOST_PEERS && H.peer; k++) {
            HostPeer *p = &H.peer[k];
            if (!p->on || !p->s_on || p->s_error || !p->tx.seg) continue;
            any = 1;
            stream_pump(k, p, now, p->quiet ? 16 : 512);
        }
        thread_mutex_unlock(&H.lock);
        thread_sleep_us(any ? 250 : 4000);
    }
}

/* A frame of the stream on the main thread: its mode (the ceiling, quiet while somebody races), a file the thread could
   not read refused, its log every 5 s, its end; its segments too when there is no thread (a frame's burst, 512 at most,
   32 while somebody races). */
static double stream_frame(int peer, HostPeer *p, double now, int quiet) {
    const char *name = p->s_mode == NET_GET_FILES ? item_at(p, p->s_item)->name : H.arcs[p->s_item].name;
    double sent = 0, rate = 0, cap = (double)port_value(PORT_DOWNLOAD_RATE_LIMIT) * 1024.0;
    quiet = quiet || p->racing;
    p->quiet = quiet;
    if (cap > 0) rate = cap / (double)(streams_on() > 0 ? streams_on() : 1);
    if (p->s_rate > 0 && (rate <= 0 || p->s_rate < rate)) rate = p->s_rate;
    netflow_tx_mode(&p->tx, rate, quiet);
    netflow_tx_paced(&p->tx, H.threaded);
    if (!H.threaded) sent = stream_pump(peer, p, now, quiet ? 32 : 512);
    if (p->s_error) {
        host_refuse(peer, p->s_mode == NET_GET_FILES ? p->s_item : NET_DL_ITEMS - 1, p->s_mode == NET_GET_FILES && p->s_k < p->s_n ? p->s_list[p->s_k] : 0,
                    p->s_error);
        say("netdl: the stream of %s ended: a file could not be read", name);
        p->s_error = 0;
        stream_end(p);
        return sent;
    }
    if (now - p->s_log_t >= 5.0) {
        NetFlowTx *t = &p->tx;
        say("netdl: stream of %s: %.2f MiB/s acknowledged, %.1f of %.1f MiB read; window %.0f segments, %d in flight, rtt %.0f ms "
            "(queue %.0f ms, target %.0f), %u losses, %u segments sent again, %u timeouts%s",
            name, (double)t->acked_bytes / 1048576.0 / (now - p->s_t0), (double)p->s_sent / 1048576.0, (double)p->s_total / 1048576.0,
            t->cwnd, t->out_n, (double)t->m.srtt * 1000.0, (double)t->m.qdelay * 1000.0, (double)t->target * 1000.0, t->losses, t->resent_n,
            t->timeouts, t->quiet ? ", quiet (a race runs)" : "");
        p->s_log_t = now;
    }
    if (now - p->s_ack_t > 60.0) {
        /* (a client that acknowledges nothing for a minute: its stream ended, as the client's own wait does) */
        say("netdl: the stream of %s ended: no acknowledgement from the client in 60 s", name);
        stream_end(p);
    }
    return sent;
}

void netdl_host_tick(double now, int quiet) {
    if (!H.open || now == H.hash_t) return;
    /* The frame's slice of hashing, for all the peers: while somebody races 1 MiB of content (a few ms), else 64 MiB; the
       archives' maps made from the server's start, before a client asks. */
    thread_mutex_lock(&H.lock);
    H.hash_t = now;
    H.hash_budget = quiet ? (1u << 20) : (64u << 20);
    host_arcs_frame();
    thread_mutex_unlock(&H.lock);
}

static double host_frame(int peer, double now, int quiet);

double netdl_host_frame(int peer, double now, int quiet) {
    double r;
    if (!H.open) return 0;
    thread_mutex_lock(&H.lock);
    r = host_frame(peer, now, quiet);
    thread_mutex_unlock(&H.lock);
    return r;
}

static double host_frame(int peer, double now, int quiet) {
    HostPeer *p;
    if (!H.open || peer < 0 || peer >= HOST_PEERS || !H.peer[peer].on) return 0;
    p = &H.peer[peer];
    /* The offer first (a few messages), then the manifests asked, on the session's reliable layer while the peer's
       window keeps half its room for the session's own messages; then the stream's segments, outside it. */
    while (p->offer_next >= 0 && H.room(peer) > NET_REL_HALF) {
        NetFiles f;
        int k;
        memset(&f, 0, sizeof(f));
        f.kind = NET_FL_OFFER;
        f.first = (uint8_t)p->offer_next;
        f.total = (uint8_t)(H.enabled ? H.items : 0);
        for (k = 0; k < NET_DL_OFFER_PART && f.first + k < f.total; k++) {
            Item *it = &H.item[f.first + k];
            item_walk(it);
            f.items[k].kind = (uint8_t)it->kind;
            str_copy(f.items[k].name, sizeof(f.items[k].name), it->name);
            f.items[k].files = (uint16_t)it->n;
            f.items[k].bytes = it->bytes;
        }
        f.count = (uint8_t)k;
        f.arcs = (uint8_t)(H.enabled ? H.arcs_n : 0);
        if (!host_send(peer, &f)) return 0;
        p->offer_next += k;
        if (p->offer_next >= f.total) p->offer_next = -1;
    }
    if (p->offer_next < 0 && H.enabled) {
        /* Each archive once its map is made (or it is known not sent whole): its name, size, SHA-256, map, items. */
        int a;
        for (a = 0; a < H.arcs_n && H.room(peer) > NET_REL_HALF; a++) {
            struct HostArc *h = &H.arcs[a];
            NetFiles f;
            if ((p->arc_sent & (1u << a)) || h->map.state < 2 || h->busy || (h->map.state >= 3 && !h->fp_done && H.hashing)) continue;
            memset(&f, 0, sizeof(f));
            f.kind = NET_FL_ARCHIVE;
            f.item = (uint8_t)a;
            str_copy(f.name, sizeof(f.name), h->name);
            f.whole = h->map.state == 2;
            f.amask = h->items;
            if (f.whole) {
                f.asize = h->map.size;
                memcpy(f.asha, h->map.sha, 32);
                memcpy(f.cdsha, h->map.cdsha, 32);
                memcpy(f.mapsha, h->map.mapsha, 32);
                f.pieces = h->map.n;
                f.members = h->map.members;
            } else {
                str_copy(f.source, sizeof(f.source), h->map.why);
                /* protocol 21: its size and its directory's SHA-256 all the same (a client may have it the same); protocol 22:
                   its directory's length when a client that has another of its name may ask it */
                if (!h->fp_done) host_dir_make(h);
                if (h->fp_ok && h->fsize <= NET_DL_ARC_MAX) {
                    f.asize = h->fsize;
                    memcpy(f.cdsha, h->fcd, 32);
                    if (h->tab_ok && h->dir_n <= NET_DL_DIR_MAX && h->dir_n <= h->fsize) f.dirlen = (uint32_t)h->dir_n;
                }
            }
            if (!host_send(peer, &f)) return 0;
            p->arc_sent |= 1u << a;
        }
    }
    while (p->qn > 0 && H.room(peer) > NET_REL_HALF) {
        Item *it = item_at(p, p->queue[0]);
        NetFiles f;
        int hr;
        if (!it) {
            memmove(p->queue, p->queue + 1, sizeof(int) * (size_t)--p->qn);
            p->man_file = -1;
            continue;
        }
        memset(&f, 0, sizeof(f));
        f.item = (uint8_t)p->queue[0];
        hr = item_hash(it, &H.hash_budget);
        if (hr == 0) break;
        if (hr < 0) {
            if (it->hash_fd >= 0) plat_close(it->hash_fd);
            it->hash_fd = -1;
            it->hashing = 0;
            netwire_free(&it->hash_w);
            host_refuse(peer, p->queue[0], 0, 3);
            memmove(p->queue, p->queue + 1, sizeof(int) * (size_t)--p->qn);
            p->man_file = -1;
            continue;
        }
        if (p->man_file < 0) {
            f.kind = NET_FL_CREDIT;
            f.total_files = (uint16_t)it->n;
            str_copy(f.authors, sizeof(f.authors), it->authors);
            str_copy(f.source, sizeof(f.source), it->source);
            f.held = (uint16_t)(it->held < NET_DL_FILES ? it->held : NET_DL_FILES);
            str_copy(f.held_text, sizeof(f.held_text), it->held_text);
            str_copy(f.name, sizeof(f.name), it->name);
            f.item_kind = (uint8_t)it->kind;
            if (!host_send(peer, &f)) return 0;
            p->man_file = 0;
            continue;
        }
        {
            int k;
            f.kind = NET_FL_MANIFEST;
            f.file_first = (uint16_t)p->man_file;
            for (k = 0; k < NET_DL_ENTRIES && p->man_file + k < it->n; k++) f.e[k] = it->e[p->man_file + k];
            f.count = (uint8_t)k;
            if (k > 0 && !host_send(peer, &f)) return 0;
            p->man_file += k;
            if (p->man_file >= it->n) {
                memmove(p->queue, p->queue + 1, sizeof(int) * (size_t)--p->qn);
                p->man_file = -1;
            }
        }
    }
    return p->s_on ? stream_frame(peer, p, now, quiet) : 0;
}

/* ---- the client ---- */

typedef struct CItem {
    NetDlItem off;
    int wanted, refused, credit, done;
    char key[17];    /* its download's key: the digest of its missing files (a download that stopped goes on under it) */
    uint64_t kept;   /* the bytes a download that stopped left of it in Mods/Downloading (its files checked, its last one begun) */
    NetDlEntry *e;
    uint8_t *have;   /* per file: 1 its manifest entry came */
    int got;         /* manifest entries received */
    int *miss, nmiss;/* the files this machine lacks */
    char authors[NET_DL_TEXT + 1], source[NET_DL_TEXT + 1];
    int total;
    /* protocol 21 (docs/MULTIPLAYER.md, "Same name, other content"): its files here that differ from the server's (the
       others of its download are missing here), the files of it the server cannot send (its credit), its archive under
       Mods once kept or found again (the session reads it first) */
    int differs, held;
    char held_text[NET_DL_TEXT + 1];
    char zrel[MODFS_SESSION_PATH];
    /* protocol 22: a part of the members of an archive of the server's that differs from this machine's of its name (its
       id NET_DL_CHUNK0 + n): the archive (C.arc), its members' places in the server's directory; its key is the
       digest of those members as the directory gives them (diff_key), its copy Mods/Servers/<key>/ */
    int chunk, carc, mn;
    int *midx;
    NetDlRange *ask_r;          /* its MEMBERS' runs, sent as the reliable layer takes them (diff_pump) */
    int ask_rn, ask_part, ask_parts;
} CItem;

/* An archive the offer names (the client's side of netarc.h). */
typedef struct CArc {
    int announced, is_whole, wanted, kind, state;
    /* protocol 21: this machine has it the same (its name and its fingerprint: its size and its directory's SHA-256) at
       rel under Mods (its own, or a copy a download made), or will (wanted: rel is where it goes); clash: another of
       that name here and the server cannot send it whole (1 its fingerprint differs: the join refused; 2 the server
       has no fingerprint of it: its items' files compared one by one decide) */
    int same, clash;
    char rel[MODFS_SESSION_PATH];
    char name[NET_DL_NAME + 1], why[NET_DL_TEXT + 1];
    uint64_t size, amask, members;
    uint8_t sha[32], cdsha[32], mapsha[32];
    uint32_t n;                 /* its pieces */
    uint8_t *blob;              /* its map as it comes */
    size_t blob_n, blob_got;
    NetArcRec *rec;
    uint64_t cd_off;
    int16_t *src;               /* per piece: the index's archive it comes from (src_off in it), -1 from the server */
    uint64_t *src_off;
    uint64_t need, kept;        /* the bytes to receive; those from this machine */
    uint32_t done0;             /* pieces a download that stopped wrote and checked */
    int fd, rfd;                /* its part (written in order); the older archive */
    uint32_t i;                 /* the piece being written */
    uint64_t off_in;
    NetSha256 whole, piece;
    uint32_t jdone;             /* the journal's: the pieces written whole, the whole file's state then */
    NetSha256 jwhole;
    double jt, t0;
    uint8_t *cd_mem;            /* the directory's bytes, received first (its rules checked on them) */
    uint64_t cd_len, cd_got;
    int cd_checked;
    uint8_t *fifo;              /* the stream's other bytes, waiting for their turn in the file's order */
    uint64_t fifo_r, fifo_w;
    uint32_t *want;             /* the pieces the stream brings, in its order */
    uint32_t want_n, want_k;
    uint64_t want_off;
    /* the writer thread's (arc_work): busy with it, done (the whole file's SHA-256 then), what went wrong */
    volatile int wbusy, wdone;
    uint8_t wsha[32];
    char werr[160];
    /* protocol 22 (docs/MULTIPLAYER.md, "Same name, other content"): not sent whole and another of its name here: its
       directory (dirlen bytes: asked, or read again from the cache), its table, the keys of this machine's members the
       session keeps (modfs.h's view), the copies of the server's members it lacks or has otherwise (the parts) */
    int diff;
    uint32_t dirlen;
    uint8_t *dir;
    size_t dir_got;
    DirTab tab;
    uint64_t *keep;
    int nkeep;
    uint64_t keep_sum;
    char (*part)[MODFS_SESSION_PATH];
    int nparts;
} CArc;
#define ARC_FIFO (32u << 20)
enum { CA_NONE = 0, CA_MAP = 1, CA_DIGEST = 2, CA_PLANNED = 3, CA_GET = 4, CA_DONE = 5, CA_REFUSED = 6 };
static void arc_free(CArc *a);
static void arc_journal_write(CArc *a);
static void writer_main(void *arg);
static void indexer_main(void *arg);
#define IDX_MAX 256
static int arc_name_ok(const char *n);

static struct {
    int state;
    char root[PATH_CAP], own[PATH_CAP], server[96];
    int served, asked;
    NetDlSend send;
    double t0;
    int total, offers;
    CItem it[NET_DL_IDS];        /* the items, then (protocol 22) the parts of archives' members from NET_DL_CHUNK0 */
    int chunks;
    int box_ready;
    NetDlBox box;
    /* the download: the current item and file (the file's bytes on the way so far, their check), the replay's own
       file */
    int cur, cur_k, fd, file_on;
    uint64_t off;
    NetWire wire;
    char tmp[PATH_CAP];
    ZipW zip;
    char zip_tmp[PATH_CAP], zip_final[PATH_CAP];
    uint64_t done_bytes, all_bytes;
    double last_t, get_t0;
    int replay_asked, replay_got, box_mods;
    /* protocol 21: why this machine cannot join (netdl_client_refusal: the first reason, in the player's language),
       client_want's pass made, the verdict made once the files are settled */
    char refusal[160];
    int want_done, verdict;
    /* the item's journal (Mods/Downloading/<item>.<key>.done: the count of its files checked and kept in its .part) */
    char done_path[PATH_CAP];
    /* a download that stopped going on: its file begun, the bytes already in the .part checked again before the stream
       asks for the rest (refeed_left), once a member at most begun again from its start (retried) */
    int refeed_fd, resumed_k, retried;
    uint64_t refeed_at, refeed_left, member_at;
    /* the stream of the item being downloaded (netflow.h) */
    NetDlRaw raw;
    NetFlowRx rx;
    uint16_t stream, streams;
    int racing;
    /* the archives the offer names (sent whole), the stream's kind (NET_GET_FILES an item's, NET_GET_MAP or NET_GET_PIECES
       the archive sarc's) */
    CArc arc[NET_DL_ARCS];
    int arcs_total, arcs_got, offers_done, acur, smode, sarc;
    /* the writer thread: an archive written in its file's order between the frames (its pieces hashed, written, its
       whole file's SHA-256), under wlock for the FIFO's ends and its flags */
    ThreadMutex wlock;
    Thread writer;
    volatile int wrun, wthreaded, wcur;
    /* the index of this machine's archives (the author's request of 2 December 2026: never send what the client has):
       every zip of its Mods folder mapped as an archive sent whole is (netarc.h, the cache of the maps), by the indexer
       thread from the join on; a piece of any of them with the same count and SHA-256 is taken from it */
    Thread indexer;
    volatile int irun, ithreaded, idone;
    int idx_n, idx_cached, idx_said;
    double idx_t0;
    struct CIdx {
        NetArcMap map;
        int fd;                 /* the writer's handle on it, -1 none */
    } *idx;
    /* the speed for the box: the bytes the stream brought, measured every half second, smoothed */
    uint64_t flow_bytes, rate_mark;
    double rate_t, rate;
} C = {.fd = -1, .zip = {.fd = -1}, .refeed_fd = -1, .resumed_k = -1};
/* An archive kept since the lists were last read (also by a download that stopped before its end): mounted by the
   caller (netdl_client_added). */
static int g_added;
/* (The two files' handles start at -1: a program's first net_close, at its first join, stops the client with
   netdl_client_stop, which closed handle 0 while it was another reader's: the music's stream on the sound thread, which
   later closed it again while it was a download's archive: "it could not be added to its archive", 1 December 2026.) */

void netdl_client_start(const char *root, const char *own_root, const char *server, const char *address, int served, int asked,
                        NetDlSend send, NetDlRaw raw, NetDlLog log) {
    netdl_client_stop();
    g_log = log;
    str_copy(C.root, sizeof(C.root), root ? root : "");
    str_copy(C.own, sizeof(C.own), own_root ? own_root : "");
    snprintf(C.server, sizeof(C.server), "%s (%s)", server ? server : "", address ? address : "");
    C.served = served;
    C.asked = asked;
    C.send = send;
    C.raw = raw;
    C.fd = -1;
    C.zip.fd = -1;
    C.refeed_fd = -1;
    C.resumed_k = -1;
    C.wcur = -1;
    if (thread_mutex_create(&C.wlock, "netdl writer") == 0) {
        C.wrun = 1;
        C.wthreaded = thread_create(&C.writer, "netdl writer", writer_main, 0, THREAD_CORE_ANY, 256 * 1024) == 0;
        if (!C.wthreaded) C.wrun = 0;
    }
    C.t0 = (double)thread_now_us() * 1.0e-6;
    C.state = served && asked ? NETDL_WAIT : NETDL_DONE;
    if (C.state == NETDL_WAIT && C.wthreaded) {
        /* this machine's archives indexed from the join on (their maps mostly in the cache of the maps) */
        C.idx = xmalloc(sizeof(*C.idx) * IDX_MAX);
        memset(C.idx, 0, sizeof(*C.idx) * IDX_MAX);
        C.irun = 1;
        C.idx_t0 = C.t0;
        C.ithreaded = thread_create(&C.indexer, "netdl indexer", indexer_main, 0, THREAD_CORE_ANY, 256 * 1024) == 0;
        if (!C.ithreaded) C.irun = 0, C.idone = 1;
    } else {
        C.idone = 1;
    }
    if (served && !asked) say("netdl: the server serves its files; Request Autodownloads is 0 and ~Mod Downloads off here: nothing asked");
}

static void citem_free(CItem *c) {
    free(c->midx);
    free(c->ask_r);
    free(c->e);
    free(c->have);
    free(c->miss);
    memset(c, 0, sizeof(*c));
}

static void zip_close(void) {
    if (C.zip.fd >= 0) plat_close(C.zip.fd);
    free(C.zip.e);
    free(C.zip.buf);
    memset(&C.zip, 0, sizeof(C.zip));
    C.zip.fd = -1;
    if (C.refeed_fd >= 0) plat_close(C.refeed_fd);
    C.refeed_fd = -1;
    C.refeed_left = 0;
}

/* The item's archive given up (refused): its .part and its journal removed. */
static void zip_abort(void) {
    zip_close();
    if (C.zip_tmp[0]) plat_remove(C.zip_tmp);
    if (C.done_path[0]) plat_remove(C.done_path);
    C.zip_tmp[0] = C.done_path[0] = 0;
}

/* The download stopped before its end (the connection lost, the join left): the item's .part and journal kept as they
   are (its bytes written out), to go on at the next join that asks the same files. */
static void zip_keep(void) {
    if (C.zip.fd >= 0 && C.zip.bn) plat_write(C.zip.fd, C.zip.buf, C.zip.bn);
    zip_close();
    C.zip_tmp[0] = C.done_path[0] = 0;
}

void netdl_client_stop(void) {
    int k;
    if (C.ithreaded) {
        C.irun = 0;
        thread_join(&C.indexer);
        C.ithreaded = 0;
    }
    if (C.idx) {
        for (k = 0; k < C.idx_n; k++) {
            if (C.idx[k].fd >= 0) plat_close(C.idx[k].fd);
            netarc_map_free(&C.idx[k].map);
        }
        free(C.idx);
        C.idx = 0;
        C.idx_n = 0;
    }
    if (C.wthreaded) {
        C.wrun = 0;
        thread_join(&C.writer);
        C.wthreaded = 0;
        thread_mutex_free(&C.wlock);
    }
    if (C.state == NETDL_GET && C.zip.fd >= 0 && C.cur >= 0 && C.cur < NET_DL_IDS) {
        CItem *c = &C.it[C.cur];
        say("netdl: the download stopped: %s's %d checked file(s) of %d kept in Mods/Downloading; it goes on where it stopped at "
            "the next join that offers it",
            c->off.name, C.cur_k < c->nmiss ? C.cur_k : c->nmiss, c->nmiss);
        zip_keep();
    }
    if (C.fd >= 0) {
        plat_close(C.fd);
        /* "A file was not done downloading so it will deleted from disk" (FileTransfer.cpp). */
        plat_remove(C.tmp);
    }
    C.fd = -1;
    netwire_free(&C.wire);
    zip_abort();
    netflow_rx_close(&C.rx);
    for (k = 0; k < NET_DL_ARCS; k++) {
        if (C.arc[k].state == CA_GET) {
            /* a download that stopped: its journal written (the pieces written whole), its part kept */
            arc_journal_write(&C.arc[k]);
            say("netdl: the download of the archive %s stopped: %u of its %u pieces kept in Mods/Downloading; it goes on where it "
                "stopped at the next join that offers it", C.arc[k].name, C.arc[k].jdone, C.arc[k].n);
        }
        arc_free(&C.arc[k]);
    }
    for (k = 0; k < NET_DL_IDS; k++) citem_free(&C.it[k]);
    memset(&C, 0, sizeof(C));
    /* (every handle back to -1: a 0 left here would close another reader's handle 0 at the next stop, the fault of 1
       December 2026 again: seen on 2 December 2026 as "the file could not be written") */
    C.fd = -1;
    C.zip.fd = -1;
    C.refeed_fd = -1;
    C.resumed_k = -1;
}

int netdl_client_state(void) {
    return C.state;
}

static int client_send(const NetFiles *f) {
    uint8_t pl[NET_PAYLOAD];
    int n = net_write_files(pl, NET_PAYLOAD, f);
    return n > 0 && C.send && C.send(-1, pl, n);
}

/* Whether this machine has an item's key file (the series by its rFm name, the track by its GDB, a car by its VEH). */
static int key_known(const NetDlItem *o) {
    char path[PATH_CAP];
    PlatStat st;
    if (o->kind == NET_DL_RFM) {
        snprintf(path, sizeof(path), "%s/rFm/%s", C.root, o->name);
        return plat_stat(path, &st) == 0;
    }
    return g_known ? g_known(o->kind, o->name) : 0;
}

static int arc_maps_next(void);
static void client_check_ready(void);
static int diff_cache_read(CArc *x);
static void diff_plan(CArc *x, int a, int cached);

/* Mods/Servers/<the first 8 bytes of its directory's SHA-256 in hex>/<its name>: the server's archive kept apart when
   this machine has another of that name (the player's file is never written over). */
static void arc_copy_rel(const CArc *x, char *out, size_t cap) {
    char hex[17];
    int k;
    for (k = 0; k < 8; k++) snprintf(hex + 2 * k, 3, "%02x", x->cdsha[k]);
    snprintf(out, cap, "%s/%s/%s", MODFS_SERVERS, hex, x->name);
}

/* Whether the archive at Mods/<rel> is the server's: the same size and directory's SHA-256 (its fingerprint). */
static int arc_same_at(const CArc *x, const char *rel) {
    char p[PATH_CAP];
    uint64_t size;
    uint8_t cd[32];
    if (!x->size) return 0;
    snprintf(p, sizeof(p), "%s/Mods/%s", C.root, rel);
    return netarc_cd_sha(p, &size, cd) && size == x->size && memcmp(cd, x->cdsha, 32) == 0;
}

/* The first reason this machine cannot join (protocol 21): kept in the player's language for the join's failure page,
   logged in English. */
static void client_refuse(const char *english, ...) __attribute__((format(printf, 1, 2)));
static void client_refuse(const char *english, ...) {
    char line[200];
    va_list ap, ap2;
    if (C.refusal[0]) return;
    va_start(ap, english);
    va_copy(ap2, ap);
    vsnprintf(line, sizeof(line), english, ap);
    vsnprintf(C.refusal, sizeof(C.refusal), port_tr(english), ap2);
    va_end(ap2);
    va_end(ap);
    say("netdl: this machine cannot join: %s", line);
}

/* The name the player knows an item by in a refusal: its archive's (the first of the server's that holds it), else its
   own. */
static const char *item_where(int k) {
    int a;
    for (a = 0; a < C.arcs_total; a++)
        if (C.arc[a].announced && ((C.arc[a].amask >> k) & 1)) return C.arc[a].name;
    return C.it[k].off.name;
}

static void client_want(void) {
    NetFiles f;
    int k, a, arcs = 0;
    uint64_t in = 0, out = 0;
    /* Protocol 21 (the author's rule of 5 December 2026; docs/MULTIPLAYER.md, "Same name, other content"): the session's
       track and cars are the server's archives, each known by its name and its fingerprint (its size and its directory's
       SHA-256), never by a name alone. Each one: this machine's own of that name when it is the same, else the copy a
       download made before (Mods/Servers/<fingerprint>/<name>) when it is the same, else, sent whole, downloaded (to
       Mods/<name> when the name is free, else kept apart under Mods/Servers: the player's file is never written over),
       even when another archive here holds a track or a car of that name: the session reads it first (modfs_session).
       Not sent whole (a program in it, its layout): another of that name here refuses the join (without the server's
       fingerprint, its items' files decide); none here, its items' files are compared one by one. An item every archive
       of which is the session's is covered; any other item's files are compared with this machine's by their content
       (client_box). */
    for (a = 0; a < C.arcs_total; a++) {
        CArc *x = &C.arc[a];
        char local[PATH_CAP], copy[MODFS_SESSION_PATH];
        PlatStat st;
        int own = 0, safe;
        if (!x->announced) continue;
        safe = arc_name_ok(x->name);
        if (x->is_whole && !safe) {
            x->is_whole = 0;
            str_copy(x->why, sizeof(x->why), "its name is not one the port takes");
        }
        if (safe) {
            snprintf(local, sizeof(local), "%s/Mods/%s", C.root, x->name);
            own = plat_stat(local, &st) == 0 && !st.is_dir;
            arc_copy_rel(x, copy, sizeof(copy));
            if (own && arc_same_at(x, x->name)) x->same = 1, str_copy(x->rel, sizeof(x->rel), x->name);
            else if (arc_same_at(x, copy)) x->same = 1, str_copy(x->rel, sizeof(x->rel), copy);
        }
        if (x->same) {
            in |= x->amask;
            say("netdl: the server's archive %s is here the same (%.1f MiB, its directory's SHA-256)%s%s: read first for the session", x->name,
                (double)x->size / 1048576.0, strchr(x->rel, '/') ? " as Mods/" : "", strchr(x->rel, '/') ? x->rel : "");
            continue;
        }
        if (!x->is_whole) {
            if (own && x->size && x->dirlen) {
                /* protocol 22: its directory asked, then only the members that differ or are missing here (diff_plan) */
                x->diff = 1;
                in |= x->amask;
                arcs++;
                say("netdl: the server's archive %s differs from the one of that name here (%.1f MiB here, %.1f MiB on the server, "
                    "their directories' SHA-256) and is not sent whole (%s): only its members that differ or are missing here are "
                    "asked, kept apart (protocol 22)", x->name, (double)st.size / 1048576.0, (double)x->size / 1048576.0, x->why);
            } else if (own && x->size) {
                x->clash = 1;
                say("netdl: the server's archive %s differs from the one of that name here (%.1f MiB here, %.1f MiB on the server, "
                    "their directories' SHA-256) and is not sent whole (%s)", x->name, (double)st.size / 1048576.0, (double)x->size / 1048576.0, x->why);
                client_refuse("%.32s differs from the server's, which cannot send it whole.", x->name);
            } else if (own) {
                x->clash = 2;
                say("netdl: the server's archive %s is not sent whole (%s) and has no fingerprint; this machine has one of that name: "
                    "its items' files are compared one by one (one that differs refuses the join)", x->name, x->why);
            } else {
                say("netdl: the server's archive %s is not sent whole (%s): its items' files are compared one by one", x->name, x->why);
            }
            continue;
        }
        x->kind = own ? NET_DL_UPDATE : NET_DL_ARCHIVE;
        str_copy(x->rel, sizeof(x->rel), own ? copy : x->name);
        x->wanted = 1;
        in |= x->amask;
        arcs++;
        if (own)
            say("netdl: the server's archive %s (%.1f MiB, %llu members) differs from the one of that name here: the server's is kept "
                "apart as Mods/%s for its sessions (the one here is not touched)", x->name, (double)x->size / 1048576.0,
                (unsigned long long)x->members, x->rel);
        else
            say("netdl: the server's archive %s (%.1f MiB, %llu members) is not here: it is sent whole", x->name, (double)x->size / 1048576.0,
                (unsigned long long)x->members);
    }
    /* (an item one of whose archives is not the session's: its files compared; protocol 22: an archive read as the
       server's is the session's) */
    for (a = 0; a < C.arcs_total; a++)
        if (C.arc[a].announced && !C.arc[a].same && !C.arc[a].wanted && !C.arc[a].diff) out |= C.arc[a].amask;
    C.want_done = 1;
    if (C.refusal[0]) {
        C.state = NETDL_DONE;
        return;
    }
    memset(&f, 0, sizeof(f));
    f.kind = NET_FL_WANT;
    for (k = 0; k < C.total; k++) {
        CItem *c = &C.it[k];
        if (((in >> k) & 1) && !((out >> k) & 1)) continue;
        c->wanted = 1;
        f.want[f.count++] = (uint8_t)k;
        say("netdl: the server's %s %s %s: its files compared with this machine's by their content (%d files, %.1f MiB)",
            c->off.kind == NET_DL_RFM ? "series" : c->off.kind == NET_DL_TRACK ? "track" : "vehicle", c->off.name,
            key_known(&c->off) ? "is here by its name" : "is not on this machine", c->off.files, (double)c->off.bytes / 1048576.0);
    }
    if (!f.count && !arcs) {
        say("netdl: the server's %d item(s) are here the same (their archives' fingerprints): nothing to download", C.total);
        C.state = NETDL_DONE;
        return;
    }
    if (f.count) client_send(&f);
    if (arcs && !arc_maps_next()) client_check_ready();
}

static void client_box(void);
static void client_drop(CItem *c, const char *why, const char *what);
static void client_advance(double now);
static void client_stop_stream(void);
static void client_ack(double now);
static void client_take(double now);

/* ---- an archive of the server's, sent whole and the same (netarc.h; the author's decision of 2 December 2026) ----
   The client keeps, for each archive the offer names, whether it has it the same (its file in Mods: the same size and
   the same directory's SHA-256), an older one of that name (an update: the pieces it has are kept), or none (sent
   whole, when it lacks one of the archive's items). An archive's map comes first (its SHA-256 checked, its records
   checked: netarc_blob_read); then the plan: each piece from a copy this machine has (the same count and SHA-256: the
   older archive's pieces, the part a download that stopped kept, by its journal), else from the server. The archive is
   then written in its file's order into Mods/Downloading/<name>.<sha>.part, each piece checked against its SHA-256 as
   its last byte comes, the whole file against its own at the end, the directory's rules checked twice (on its bytes as
   they come first, then on the whole file with each member's local header: netzip.h), and only then does it take its
   name: Mods/<name> when this machine has none of that name, else Mods/Servers/<its fingerprint>/<name> (protocol 21:
   the player's archive of that name is never written over; the session reads the server's first, modfs_session). */


static int arc_name_ok(const char *n) {
    size_t len = strlen(n), i;
    char p[NET_DL_NAME + 8], why[96], out[NET_DL_NAME + 8];
    if (len < 5 || len > NET_DL_NAME || strcasecmp(n + len - 4, ".zip") != 0 || n[0] == ' ' || n[0] == '.') return 0;
    for (i = 0; i < len; i++)
        if (n[i] == '/' || n[i] == '\\') return 0;
    /* (the rules of a downloaded path, on a vehicle's folder name: printable ASCII, no ':', no reserved name) */
    snprintf(p, sizeof(p), "GameData/Vehicles/%.*s", (int)(len - 4), n);
    snprintf(out, sizeof(out), "%s.tbc", p);
    return netdl_path_check(out, p, sizeof(p), why, sizeof(why));
}

static void arc_paths(const CArc *a, char *part, char *done) {
    char stem[NET_DL_NAME + 1];
    char *q;
    int k;
    str_copy(stem, sizeof(stem), a->name);
    for (q = stem; *q; q++)
        if (!((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_' || *q == '-' || *q == '.')) *q = '_';
    snprintf(part, PATH_CAP, "%s/Mods/Downloading/%s.", C.root, stem);
    for (k = 0; k < 8; k++) snprintf(part + strlen(part), 3, "%02x", a->sha[k]);
    snprintf(done, PATH_CAP, "%s.done", part);
    strcat(part, ".part");
}

static void arc_free(CArc *a) {
    free(a->blob);
    free(a->rec);
    free(a->src);
    free(a->src_off);
    free(a->want);
    free(a->cd_mem);
    free(a->fifo);
    free(a->dir);
    dirtab_free(&a->tab);
    free(a->keep);
    free(a->part);
    /* (only an archive the offer named has handles: the others' are 0s of the zeroed state, another reader's handle 0,
       closed under it at every stop before, seen on 2 December 2026: "it could not be read whole") */
    if (a->announced && a->fd >= 0) plat_close(a->fd);
    if (a->announced && a->rfd >= 0) plat_close(a->rfd);
    memset(a, 0, sizeof(*a));
    a->fd = a->rfd = -1;
}

static void writer_release(void);

static void arc_refuse(CArc *a, const char *why) {
    char part[PATH_CAP], done[PATH_CAP];
    if (C.wcur >= 0 && C.wcur < NET_DL_ARCS && &C.arc[C.wcur] == a) writer_release();
    if (a->state != CA_REFUSED) say("netdl: the archive %s refused: %s", a->name, why);
    if (a->fd >= 0) {
        /* (its part and journal removed: nothing of a refused archive is kept) */
        plat_close(a->fd);
        arc_paths(a, part, done);
        plat_remove(part);
        plat_remove(done);
    }
    a->state = CA_REFUSED;
    a->fd = -1;
    if (a->rfd >= 0) plat_close(a->rfd);
    a->rfd = -1;
    /* (protocol 22: its differences cannot be had: the join refused as protocol 21 did) */
    if (a->diff) client_refuse("%.32s differs from the server's, which cannot send it whole.", a->name);
}

/* The journal of a download that stopped: the pieces written and checked (in order), the whole file's SHA-256 state
   then. 1 read (its archive's SHA-256, the count within the map). */
typedef struct ArcJournal {
    char magic[8];
    uint8_t sha[32];
    uint32_t done, size_of_state;
    NetSha256 whole;
} ArcJournal;

static int arc_journal_read(const CArc *a, ArcJournal *j) {
    char part[PATH_CAP], done[PATH_CAP];
    PlatStat st;
    int fd;
    arc_paths(a, part, done);
    fd = plat_open(done, PLAT_O_READ);
    if (fd < 0) return 0;
    if (plat_read(fd, j, sizeof(*j)) != (int)sizeof(*j)) {
        plat_close(fd);
        return 0;
    }
    plat_close(fd);
    if (memcmp(j->magic, "ORFARCJ", 8) != 0 || memcmp(j->sha, a->sha, 32) != 0 || j->size_of_state != sizeof(NetSha256) || j->done > a->n ||
        j->done == 0 || plat_stat(part, &st) != 0 || (uint64_t)st.size < a->rec[j->done - 1].off + a->rec[j->done - 1].len)
        return 0;
    return 1;
}

static void arc_journal_write(CArc *a) {
    char part[PATH_CAP], done[PATH_CAP];
    ArcJournal j;
    int fd;
    if (a->jdone == 0) return;
    arc_paths(a, part, done);
    memset(&j, 0, sizeof(j));
    memcpy(j.magic, "ORFARCJ", 8);
    memcpy(j.sha, a->sha, 32);
    j.done = a->jdone;
    j.size_of_state = sizeof(NetSha256);
    j.whole = a->jwhole;
    fd = plat_open(done, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (fd < 0) return;
    plat_write(fd, &j, sizeof(j));
    plat_close(fd);
}

/* The plan once the map is here and this machine's archives indexed: each piece's source (the part a download that
   stopped kept, by its journal; else the same piece, its count and SHA-256, of any archive of the index: the older one
   of that name, another version, another name; else the server); the bytes to receive. */
typedef struct IdxHit {
    uint8_t sha[32];
    uint32_t len;
    int16_t src;
    uint64_t off;
} IdxHit;
static int hit_cmp(const void *x, const void *y) {
    const IdxHit *a = x, *b = y;
    int c = memcmp(a->sha, b->sha, 32);
    return c ? c : (a->len < b->len ? -1 : a->len > b->len);
}

static void arc_plan(CArc *a) {
    ArcJournal j;
    IdxHit *all = 0;
    size_t all_n = 0;
    int from_index = 0;
    uint32_t k;
    int x;
    a->src = xrealloc(a->src, sizeof(int16_t) * a->n);
    a->src_off = xrealloc(a->src_off, sizeof(uint64_t) * a->n);
    a->done0 = 0;
    if (arc_journal_read(a, &j)) a->done0 = j.done;
    for (x = 0; C.idx && x < C.idx_n; x++) all_n += C.idx[x].map.state == 2 ? C.idx[x].map.n : 0;
    if (all_n) {
        size_t at = 0;
        all = xmalloc(sizeof(IdxHit) * all_n);
        for (x = 0; x < C.idx_n; x++) {
            const NetArcMap *m = &C.idx[x].map;
            uint32_t i;
            if (m->state != 2) continue;
            for (i = 0; i < m->n; i++, at++) {
                memcpy(all[at].sha, m->rec[i].sha, 32);
                all[at].len = m->rec[i].len;
                all[at].src = (int16_t)x;
                all[at].off = m->rec[i].off;
            }
        }
        qsort(all, all_n, sizeof(IdxHit), hit_cmp);
    }
    a->need = a->kept = 0;
    for (k = 0; k < a->n; k++) {
        a->src[k] = -1;
        a->src_off[k] = 0;
        if (k < a->done0) {
            a->kept += a->rec[k].len;
            continue;
        }
        /* (the directory comes from the server: its rules are checked on its bytes before the rest) */
        if (all && a->rec[k].off < a->cd_off) {
            IdxHit key, *hit;
            memcpy(key.sha, a->rec[k].sha, 32);
            key.len = a->rec[k].len;
            hit = bsearch(&key, all, all_n, sizeof(IdxHit), hit_cmp);
            if (hit) {
                a->src[k] = hit->src;
                a->src_off[k] = hit->off;
                a->kept += a->rec[k].len;
                from_index = 1;
                continue;
            }
        }
        a->need += a->rec[k].len;
    }
    free(all);
    a->state = CA_PLANNED;
    say("netdl: the archive %s (%s): %.1f MiB, %u pieces; %.1f MiB to receive, %.1f MiB from this machine%s%s", a->name,
        a->kind == NET_DL_UPDATE ? "kept apart from the one of that name here" : "not here", (double)a->size / 1048576.0, a->n,
        (double)a->need / 1048576.0, (double)a->kept / 1048576.0, from_index ? " (pieces of this machine's archives)" : "",
        a->done0 ? " (the part a download that stopped kept)" : "");
}

static void arc_stream_new(int mode, int a, const NetDlRange *r, int rn) {
    int parts = (rn + NET_DL_RANGES - 1) / NET_DL_RANGES, k, i;
    netflow_rx_reset(&C.rx);
    C.stream = (uint16_t)++C.streams;
    if (!C.stream) C.stream = (uint16_t)++C.streams;
    C.smode = mode;
    C.sarc = a;
    if (parts < 1) parts = 1;
    for (k = 0; k < parts; k++) {
        NetFiles f;
        memset(&f, 0, sizeof(f));
        f.kind = NET_FL_GET;
        f.mode = (uint8_t)mode;
        f.item = (uint8_t)a;
        f.stream = C.stream;
        f.parts = (uint8_t)parts;
        f.part = (uint8_t)k;
        f.rate = (uint32_t)(port_value(PORT_DOWNLOAD_RATE_LIMIT) * 1024.0f);
        for (i = 0; i < NET_DL_RANGES && k * NET_DL_RANGES + i < rn; i++) f.ranges[i] = r[k * NET_DL_RANGES + i];
        f.range_n = (uint16_t)i;
        client_send(&f);
    }
}

/* The next archive whose map is to ask (one stream at a time, before the box). 0 none left. */
static int arc_maps_next(void) {
    int a;
    for (a = 0; a < C.arcs_total; a++) {
        CArc *x = &C.arc[a];
        if (x->diff && x->state == CA_NONE) {
            /* protocol 22: its directory, from the cache when a join before had it, else asked */
            NetDlRange r = {0, 1};
            if (diff_cache_read(x)) {
                diff_plan(x, a, 1);
                continue;
            }
            if (!C.rx.slot && !netflow_rx_open(&C.rx)) {
                arc_refuse(x, "no memory for its stream");
                continue;
            }
            x->dir = xmalloc(x->dirlen);
            x->dir_got = 0;
            x->state = CA_MAP;
            say("netdl: the server's archive %s: its directory asked (%.1f KiB)", x->name, (double)x->dirlen / 1024.0);
            arc_stream_new(NET_GET_DIR, a, &r, 1);
            return 1;
        }
        if (x->wanted && x->state == CA_NONE) {
            NetDlRange r = {0, 1};
            if (!C.rx.slot && !netflow_rx_open(&C.rx)) {
                arc_refuse(x, "no memory for its stream");
                continue;
            }
            x->blob_n = NET_ARC_HEAD + (size_t)x->n * NET_ARC_REC;
            x->blob = xmalloc(x->blob_n);
            x->blob_got = 0;
            x->state = CA_MAP;
            arc_stream_new(NET_GET_MAP, a, &r, 1);
            return 1;
        }
    }
    return 0;
}

/* The map whole: its SHA-256, its records; the older archive's map begun (an update). */
static void arc_map_done(CArc *a) {
    uint8_t sha[32];
    uint64_t cd_off;
    client_ack((double)thread_now_us() * 1.0e-6);
    client_stop_stream();
    C.smode = 0;
    net_sha256(a->blob, a->blob_n, sha);
    cd_off = a->blob_n >= 28 ? (uint64_t)a->blob[20] | (uint64_t)a->blob[21] << 8 | (uint64_t)a->blob[22] << 16 | (uint64_t)a->blob[23] << 24 |
                                   (uint64_t)a->blob[24] << 32 | (uint64_t)a->blob[25] << 40 | (uint64_t)a->blob[26] << 48 | (uint64_t)a->blob[27] << 56
                             : 0;
    if (memcmp(sha, a->mapsha, 32) != 0 || !netarc_blob_read(a->blob, a->blob_n, a->size, a->n, &a->rec, &a->n) || cd_off == 0 ||
        cd_off >= a->size) {
        arc_refuse(a, "its map is not the one announced, or not sound");
        return;
    }
    a->cd_off = cd_off;
    free(a->blob);
    a->blob = 0;
    /* (the plan once this machine's archives are indexed: netdl_client_frame) */
    a->state = CA_DIGEST;
}

/* ---- protocol 22: an archive of the server's not sent whole that differs from this machine's of its name ----
   (docs/MULTIPLAYER.md, "Same name, other content") Its directory comes (or is read again from the cache of the
   downloads, <cache>/netdl/<its fingerprint>.dir, checked against the fingerprint before use), its table is made as the
   server made it (netzip_dir's bounds, each path as modfs.c mounts it, each member's right to travel), then compared
   with this machine's archive of that name member by member (the path as mounted, the size, the CRC-32): the same ones
   are kept for the session (the view's keys, modfs.h), this one's other members under GameData and rFm are hidden
   while it lasts, and the server's that differ or are missing here are asked member by member (MEMBERS: parts of
   NET_DL_FILES members and NET_DL_CHUNK_BYTES at most), each part kept as a copy Mods/Servers/<its key>/ that a later
   join finds again (its members checked). The player's archive is never written. A member the port reads that cannot
   travel refuses the join; one it does not read (a program, a type off the allow-list) stays out and is logged. */

static void item_copy_rel(const CItem *c, char *out, size_t cap);

static void diff_cache_path(const CArc *x, char *out, size_t cap) {
    char hex[33];
    int k;
    for (k = 0; k < 16; k++) snprintf(hex + 2 * k, 3, "%02x", x->cdsha[k]);
    snprintf(out, cap, "%s/netdl/%s-%llu.dir", plat_cache_dir(), hex, (unsigned long long)x->size);
}

/* The directory from the cache: 1 read whole and its SHA-256 the fingerprint's. */
static int diff_cache_read(CArc *x) {
    char path[PATH_CAP];
    PlatStat st;
    uint8_t sha[32];
    int fd;
    diff_cache_path(x, path, sizeof(path));
    if (plat_stat(path, &st) != 0 || st.is_dir || (uint64_t)st.size != x->dirlen) return 0;
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return 0;
    x->dir = xmalloc(x->dirlen);
    if (plat_pread(fd, x->dir, x->dirlen, 0) != (int)x->dirlen) {
        plat_close(fd);
        free(x->dir);
        x->dir = 0;
        return 0;
    }
    plat_close(fd);
    net_sha256(x->dir, x->dirlen, sha);
    if (memcmp(sha, x->cdsha, 32) != 0) {
        free(x->dir);
        x->dir = 0;
        return 0;
    }
    x->dir_got = x->dirlen;
    return 1;
}

static void diff_cache_write(const CArc *x) {
    char path[PATH_CAP], dir[PATH_CAP], tmp[PATH_CAP];
    int fd, ok;
    snprintf(dir, sizeof(dir), "%s/netdl", plat_cache_dir());
    make_dirs(dir);
    diff_cache_path(x, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.part", path);
    fd = plat_open(tmp, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (fd < 0) return;
    ok = plat_write(fd, x->dir, x->dirlen) == (int)x->dirlen;
    plat_close(fd);
    plat_remove(path);
    if (!ok || plat_rename(tmp, path) != 0) plat_remove(tmp);
}

/* A zip's members as modfs.c mounts it (its name's stem): each file's key (modfs_keep_key: its path as mounted, its
   size, its CRC-32), its path's own key, whether it is under GameData or rFm. The count; -1 it cannot be read. */
typedef struct ZKey {
    uint64_t key, pkey;
    int game;
} ZKey;

static int zip_keys(const char *full, const char *stem, ZKey **out) {
    ArcList l;
    ArcIo io;
    ArcMount m[ARC_MOUNTS_MAX];
    PlatStat st;
    char err[160], rel[PATH_CAP];
    int fd, nm, e, n = 0;
    *out = 0;
    if (plat_stat(full, &st) != 0 || st.is_dir) return -1;
    fd = plat_open(full, PLAT_O_READ);
    if (fd < 0) return -1;
    io.ctx = &fd;
    io.pread = netarc_fd_pread;
    io.size = (uint64_t)st.size;
    if (!arc_list(&l, &io, err, sizeof(err))) {
        plat_close(fd);
        return -1;
    }
    plat_close(fd);
    nm = arc_mounts(&l, stem, m, ARC_MOUNTS_MAX);
    *out = xmalloc(sizeof(ZKey) * (size_t)(l.n ? l.n : 1));
    for (e = 0; e < l.n; e++) {
        if (l.e[e].is_dir || (l.nover && arc_over(&l, e)) || !nm || !arc_map(m, nm, l.e[e].name, rel, sizeof(rel))) continue;
        (*out)[n].key = modfs_keep_key(rel, l.e[e].size, l.e[e].crc);
        (*out)[n].pkey = modfs_keep_key(rel, 0, 0);
        (*out)[n].game = strncasecmp(rel, "GameData/", 9) == 0 || strncasecmp(rel, "rFm/", 4) == 0;
        n++;
    }
    arc_list_free(&l);
    return n;
}

static int u64_cmp(const void *x, const void *y) {
    uint64_t a = *(const uint64_t *)x, b = *(const uint64_t *)y;
    return a < b ? -1 : a > b;
}

static int u64_has(const uint64_t *s, int n, uint64_t k) {
    return n > 0 && bsearch(&k, s, (size_t)n, sizeof(uint64_t), u64_cmp) != 0;
}

/* A part's key: the digest of the server's fingerprint and of its members as the directory gives them (path, sizes,
   method, CRC-32): the same part of the same archive is the same key at every join (its copy found again, a download
   that stopped going on). */
static void diff_key(const CArc *x, const CItem *c, char out[17]) {
    NetSha256 h;
    uint8_t d[32], b[22];
    int i, k;
    net_sha256_init(&h);
    net_sha256_add(&h, "Open-rFactor members|", 21);
    net_sha256_add(&h, x->cdsha, 32);
    for (i = 0; i < c->mn; i++) {
        const DMem *m = &x->tab.m[c->midx[i]];
        const char *p = x->tab.pool + m->path;
        net_sha256_add(&h, p, strlen(p) + 1);
        le32(b, (uint32_t)m->usize), le32(b + 4, (uint32_t)(m->usize >> 32));
        le32(b + 8, (uint32_t)m->csize), le32(b + 12, (uint32_t)(m->csize >> 32));
        le32(b + 16, m->crc), le16(b + 20, m->method);
        net_sha256_add(&h, b, sizeof(b));
    }
    net_sha256_end(&h, d);
    for (k = 0; k < 8; k++) snprintf(out + 2 * k, 3, "%02x", d[k]);
}

/* Whether a part's copy at Mods/<rel> holds exactly its members (each path as mounted, size and CRC-32). */
static int diff_copy_same(const CArc *x, const CItem *c, const char *rel) {
    char full[PATH_CAP], stem[PATH_CAP], *dot;
    const char *base = strrchr(rel, '/');
    ZKey *z = 0;
    uint64_t *a, *b;
    int n, i, same;
    snprintf(full, sizeof(full), "%s/Mods/%s", C.root, rel);
    str_copy(stem, sizeof(stem), base ? base + 1 : rel);
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    n = zip_keys(full, stem, &z);
    if (n != c->mn) {
        free(z);
        return 0;
    }
    a = xmalloc(sizeof(uint64_t) * (size_t)(n ? n : 1));
    b = xmalloc(sizeof(uint64_t) * (size_t)(n ? n : 1));
    for (i = 0; i < n; i++) {
        const DMem *m = &x->tab.m[c->midx[i]];
        a[i] = z[i].key;
        b[i] = modfs_keep_key(x->tab.pool + m->path, m->usize, m->crc);
    }
    qsort(a, (size_t)n, sizeof(uint64_t), u64_cmp);
    qsort(b, (size_t)n, sizeof(uint64_t), u64_cmp);
    same = memcmp(a, b, sizeof(uint64_t) * (size_t)n) == 0;
    free(a);
    free(b);
    free(z);
    return same;
}

/* The parts' MEMBERS (runs of the members' places), sent in order as the reliable layer takes them (its window): a
   part's messages all before the next part's. */
static void diff_pump(void) {
    int id, sent = 0;
    for (id = NET_DL_CHUNK0; id < NET_DL_CHUNK0 + C.chunks && sent < 16; id++) {
        CItem *c = &C.it[id];
        while (c->wanted && c->ask_r && c->ask_part < c->ask_parts && sent < 16) {
            NetFiles f;
            int j;
            memset(&f, 0, sizeof(f));
            f.kind = NET_FL_MEMBERS;
            f.item = (uint8_t)id;
            f.arc = (uint8_t)c->carc;
            f.parts = (uint8_t)c->ask_parts;
            f.part = (uint8_t)c->ask_part;
            for (j = 0; j < NET_DL_RANGES && c->ask_part * NET_DL_RANGES + j < c->ask_rn; j++) f.ranges[j] = c->ask_r[c->ask_part * NET_DL_RANGES + j];
            f.range_n = (uint16_t)j;
            if (!client_send(&f)) return;
            c->ask_part++;
            sent++;
        }
        if (c->ask_r && c->ask_part >= c->ask_parts) {
            free(c->ask_r);
            c->ask_r = 0;
        }
        if (c->wanted && c->ask_r) return;
    }
}

/* The directory here (received or from the cache): checked, its table made, compared with this machine's archive, the
   parts found again or asked. */
static void diff_plan(CArc *x, int a, int cached) {
    uint8_t sha[32];
    char why[160], full[PATH_CAP], stem[NET_DL_NAME + 1], *dot;
    ZKey *own = 0;
    uint64_t *okey = 0, *opath = 0, bytes_asked = 0;
    int no, i, same = 0, differ = 0, missing = 0, held = 0, off = 0, owngame = 0, found = 0, asked = 0, parts_asked = 0, held_i = -1, off_i = -1;
    int *want = 0, nw = 0;
    C.t0 = (double)thread_now_us() * 1.0e-6;
    net_sha256(x->dir, x->dir_got, sha);
    if (x->dir_got != x->dirlen || memcmp(sha, x->cdsha, 32) != 0) {
        arc_refuse(x, "its directory is not the one its fingerprint gives");
        return;
    }
    if (!cached) diff_cache_write(x);
    if (!dir_table(x->dir, x->dirlen, x->size, x->name, &x->tab, why, sizeof(why))) {
        arc_refuse(x, why);
        return;
    }
    snprintf(full, sizeof(full), "%s/Mods/%s", C.root, x->name);
    str_copy(stem, sizeof(stem), x->name);
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    no = zip_keys(full, stem, &own);
    if (no < 0) {
        arc_refuse(x, "this machine's archive of that name cannot be read");
        return;
    }
    okey = xmalloc(sizeof(uint64_t) * (size_t)(no + 1));
    opath = xmalloc(sizeof(uint64_t) * (size_t)(no + 1));
    for (i = 0; i < no; i++) {
        okey[i] = own[i].key;
        opath[i] = own[i].pkey;
        owngame += own[i].game;
    }
    qsort(okey, (size_t)no, sizeof(uint64_t), u64_cmp);
    qsort(opath, (size_t)no, sizeof(uint64_t), u64_cmp);
    x->keep = xmalloc(sizeof(uint64_t) * (size_t)(x->tab.n + 1));
    x->nkeep = 0;
    want = xmalloc(sizeof(int) * (size_t)(x->tab.n + 1));
    for (i = 0; i < x->tab.n; i++) {
        const DMem *m = &x->tab.m[i];
        const char *p;
        uint64_t key;
        if (!m->path || !m->game) continue;
        p = x->tab.pool + m->path;
        key = modfs_keep_key(p, m->usize, m->crc);
        if (u64_has(okey, no, key)) {
            x->keep[x->nkeep++] = key;
            same++;
            continue;
        }
        if (m->send == DM_OK) {
            want[nw++] = i;
            if (u64_has(opath, no, modfs_keep_key(p, 0, 0))) differ++;
            else missing++;
        } else if (m->send == DM_HELD) {
            if (held++ == 0) held_i = i;
        } else if (off++ == 0) {
            off_i = i;
        }
    }
    x->keep_sum = 1469598103934665603ull;
    for (i = 0; i < x->nkeep; i++) x->keep_sum = (x->keep_sum ^ x->keep[i]) * 1099511628211ull;
    if (off)
        say("netdl: the server's archive %s: %d of its members the port does not read (a program, a type off the allow-list) differ "
            "or are missing here, the first %s: never sent, the join goes on without them", x->name, off, x->tab.pool + x->tab.m[off_i].path);
    if (held) {
        char base[NET_DL_TEXT + 1];
        base_of(x->tab.pool + x->tab.m[held_i].path, base, sizeof(base));
        say("netdl: the server's archive %s: %d of its members the port reads cannot be sent (a name off the rules, a size over "
            "its type's limit, a method the port does not read), the first %s", x->name, held, x->tab.pool + x->tab.m[held_i].path);
        client_refuse("%.32s of %.32s cannot be sent by the server.", base, x->name);
        arc_refuse(x, "a member the port reads cannot be sent");
        goto done;
    }
    str_copy(x->rel, sizeof(x->rel), x->name);
    x->part = xmalloc(sizeof(*x->part) * NET_DL_CHUNKS);
    x->nparts = 0;
    for (i = 0; i < nw;) {
        int j = i, id, r;
        uint64_t sz = 0;
        char rel[MODFS_SESSION_PATH];
        CItem *c;
        while (j < nw && j - i < NET_DL_FILES && (j == i || sz + x->tab.m[want[j]].usize <= NET_DL_CHUNK_BYTES)) sz += x->tab.m[want[j++]].usize;
        if (C.chunks >= NET_DL_CHUNKS) {
            say("netdl: the server's archive %s: its differences need more than %d parts of %d members and %.0f MiB", x->name, NET_DL_CHUNKS,
                NET_DL_FILES, (double)NET_DL_CHUNK_BYTES / 1048576.0);
            client_refuse("%.32s differs from the server's, which cannot send it whole.", x->name);
            arc_refuse(x, "too many differences");
            goto done;
        }
        id = NET_DL_CHUNK0 + C.chunks++;
        c = &C.it[id];
        citem_free(c);
        c->chunk = 1;
        c->carc = a;
        c->off.kind = NET_DL_DIFF;
        str_copy(c->off.name, sizeof(c->off.name), x->name);
        c->mn = j - i;
        c->midx = xmalloc(sizeof(int) * (size_t)c->mn);
        memcpy(c->midx, want + i, sizeof(int) * (size_t)c->mn);
        c->off.files = (uint16_t)c->mn;
        c->off.bytes = sz;
        diff_key(x, c, c->key);
        item_copy_rel(c, rel, sizeof(rel));
        if (diff_copy_same(x, c, rel)) {
            str_copy(c->zrel, sizeof(c->zrel), rel);
            str_copy(x->part[x->nparts++], sizeof(x->part[0]), rel);
            found += c->mn;
            say("netdl: the server's archive %s: %d of its members kept by a join before (Mods/%s): nothing asked for them", x->name,
                c->mn, rel);
        } else {
            c->wanted = 1;
            c->ask_r = xmalloc(sizeof(NetDlRange) * (size_t)c->mn);
            c->ask_rn = 0;
            for (r = 0; r < c->mn; r++) {
                NetDlRange *q = c->ask_rn ? &c->ask_r[c->ask_rn - 1] : 0;
                if (q && q->first + q->count == (uint32_t)c->midx[r]) {
                    q->count++;
                } else {
                    c->ask_r[c->ask_rn].first = (uint32_t)c->midx[r];
                    c->ask_r[c->ask_rn].count = 1;
                    c->ask_rn++;
                }
            }
            c->ask_parts = (c->ask_rn + NET_DL_RANGES - 1) / NET_DL_RANGES;
            c->ask_part = 0;
            asked += c->mn;
            parts_asked++;
            bytes_asked += sz;
        }
        i = j;
    }
    x->state = CA_PLANNED;
    say("netdl: the server's archive %s differs from the one of that name here: its directory (%.1f KiB, %d members%s) compared "
        "with this one's (%d members): %d the same, kept; %d that differ and %d missing here: %d asked member by member in %d "
        "part(s) (%.1f MiB of content), %d kept by a join before; %d of this one's under GameData and rFm hidden for the session "
        "(this machine's archive is not touched)",
        x->name, (double)x->dirlen / 1024.0, x->tab.n, cached ? ", read from the cache" : "", no, same, differ, missing, asked,
        parts_asked, (double)bytes_asked / 1048576.0, found, owngame - same);
    diff_pump();
done:
    free(own);
    free(okey);
    free(opath);
    free(want);
}

static int arcs_pending(void) {
    int a;
    for (a = 0; a < C.arcs_total; a++)
        if ((C.arc[a].wanted || C.arc[a].diff) && C.arc[a].state < CA_PLANNED) return 1;
    return 0;
}

/* A memory reader of the directory's bytes (the early check of its rules, netzip_read without local headers). */
static int cd_pread(void *ctx, void *buf, size_t n, uint64_t at) {
    const CArc *a = ctx;
    uint8_t *p = buf;
    if (at > a->size || n > a->size - at) return 0;
    /* (the bytes before the directory are not here: zeros, which hold no end record; the end's search reads up to
       64 KiB before the end) */
    if (at < a->cd_off) {
        size_t z = a->cd_off - at < n ? (size_t)(a->cd_off - at) : n;
        memset(p, 0, z);
        p += z, at += z, n -= z;
    }
    if (n) memcpy(p, a->cd_mem + (at - a->cd_off), n);
    return 1;
}

/* The archive's download begun: its part (a download that stopped goes on), the stream of its pieces to receive (the
   directory's first). 0 refused. */
static int arc_begin(CArc *a, int index) {
    char part[PATH_CAP], done[PATH_CAP], dir[PATH_CAP];
    ArcJournal j;
    NetDlRange *r;
    uint32_t k, wn = 0;
    int rn = 0;
    snprintf(dir, sizeof(dir), "%s/Mods/Downloading", C.root);
    make_dirs(dir);
    arc_paths(a, part, done);
    a->fd = -1;
    a->rfd = -1;
    if (a->done0 && arc_journal_read(a, &j)) {
        a->fd = plat_open(part, PLAT_O_WRITE | PLAT_O_CREATE);
        a->i = j.done;
        a->whole = j.whole;
        a->jdone = j.done;
        a->jwhole = j.whole;
        if (a->fd >= 0) plat_seek(a->fd, (int64_t)a->rec[a->i].off, PLAT_SEEK_SET);
        __atomic_add_fetch(&C.done_bytes, a->rec[a->i].off, __ATOMIC_RELAXED);
    } else {
        plat_remove(done);
        a->fd = plat_open(part, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
        a->i = 0;
        a->jdone = 0;
        net_sha256_init(&a->whole);
    }
    if (a->fd < 0) {
        arc_refuse(a, "its part could not be written in Mods/Downloading");
        return 0;
    }
    a->off_in = 0;
    net_sha256_init(&a->piece);
    a->cd_len = a->size - a->cd_off;
    a->cd_mem = a->cd_len <= (64u << 20) ? xmalloc((size_t)a->cd_len) : 0;
    a->cd_got = 0;
    a->cd_checked = !a->cd_mem;
    a->fifo = xmalloc(ARC_FIFO);
    a->fifo_r = a->fifo_w = 0;
    /* the stream's order: the directory's pieces, then the others to receive from i on, in the file's order */
    a->want = xmalloc(sizeof(uint32_t) * a->n);
    for (k = a->i; k < a->n; k++)
        if (a->rec[k].off >= a->cd_off) a->want[wn++] = k;
    for (k = a->i; k < a->n; k++)
        if (a->rec[k].off < a->cd_off && a->src[k] < 0) a->want[wn++] = k;
    a->want_n = wn;
    a->want_k = 0;
    a->want_off = 0;
    r = xmalloc(sizeof(NetDlRange) * (wn ? wn : 1));
    for (k = 0; k < wn; k++) {
        if (rn && r[rn - 1].first + r[rn - 1].count == a->want[k]) r[rn - 1].count++;
        else r[rn].first = a->want[k], r[rn].count = 1, rn++;
    }
    a->wbusy = a->wdone = 0;
    a->werr[0] = 0;
    thread_mutex_lock(&C.wlock);
    a->state = CA_GET;
    C.wcur = index;
    thread_mutex_unlock(&C.wlock);
    a->t0 = (double)thread_now_us() * 1.0e-6;
    say("netdl: FILE_TRANSFER: Requesting %u of the %u pieces of the archive %s from server (%.1f MiB; %.1f MiB from this machine%s)", wn,
        a->n, a->name, (double)a->need / 1048576.0, (double)a->kept / 1048576.0, a->i ? ", going on where its download stopped" : "");
    if (rn > NET_DL_LIST_PARTS * NET_DL_RANGES) {
        free(r);
        arc_refuse(a, "too many runs of pieces to ask");
        return 0;
    }
    if (wn) arc_stream_new(NET_GET_PIECES, index, r, rn);
    free(r);
    return 1;
}


/* The archive written in its file's order, a slice of *budget bytes at most: each piece from its source (this
   machine's copy, the directory's bytes received first, the stream's other bytes in the FIFO), hashed, written; a
   piece checked against its SHA-256 at its last byte, the whole file at the end, then its rules on the whole file, then
   its name in Mods. 1 the archive is over (done or refused), 0 more to come. */
/* The archive's pieces written in its file's order, a slice of *budget bytes at most (the writer thread, or the frame
   without it): each from its source (this machine's copy, the directory's bytes received first, the stream's other bytes
   in the FIFO up to fifo_w), hashed, written, checked against its SHA-256 at its last byte; the journal every second. No
   log here: what goes wrong is werr, the end is wdone (the whole file's SHA-256 in wsha). */
static void arc_work(CArc *a, uint64_t *budget, uint64_t fifo_w, uint64_t *fifo_r) {
    static uint8_t wbuf[1u << 20];
    uint64_t written = 0;
    while (a->i < a->n && *budget > 0 && !a->werr[0]) {
        const NetArcRec *r = &a->rec[a->i];
        uint64_t left = r->len - a->off_in;
        size_t n = left < sizeof(wbuf) ? (size_t)left : sizeof(wbuf);
        const uint8_t *p = wbuf;
        if (r->off >= a->cd_off && a->cd_mem) {
            if (!a->cd_checked) break;
            p = a->cd_mem + (r->off - a->cd_off) + a->off_in;
        } else if (a->src[a->i] >= 0) {
            struct CIdx *x = &C.idx[a->src[a->i]];
            if (x->fd < 0) x->fd = plat_open(x->map.path, PLAT_O_READ);
            if (x->fd < 0 || plat_pread(x->fd, wbuf, n, a->src_off[a->i] + a->off_in) != (int)n) {
                str_copy(a->werr, sizeof(a->werr), "a piece of this machine's archives could not be read again");
                break;
            }
        } else {
            size_t have = (size_t)(fifo_w - *fifo_r), at;
            if (have == 0) break;
            if (n > have) n = have;
            at = (size_t)(*fifo_r % ARC_FIFO);
            if (n > ARC_FIFO - at) n = ARC_FIFO - at;
            p = a->fifo + at;
        }
        if (n > *budget) n = (size_t)*budget;
        if (plat_write(a->fd, p, n) != (int)n) {
            str_copy(a->werr, sizeof(a->werr), "its part could not be written");
            break;
        }
        net_sha256_add(&a->whole, p, n);
        net_sha256_add(&a->piece, p, n);
        if (a->src[a->i] < 0 && !(r->off >= a->cd_off && a->cd_mem)) *fifo_r += n;
        a->off_in += n;
        *budget -= n;
        written += n;
        if (a->off_in == r->len) {
            uint8_t sha[32];
            net_sha256_end(&a->piece, sha);
            net_sha256_init(&a->piece);
            if (memcmp(sha, r->sha, 32) != 0) {
                snprintf(a->werr, sizeof(a->werr), "its piece %u (byte %llu) differs from its map's SHA-256", a->i, (unsigned long long)r->off);
                break;
            }
            a->i++;
            a->off_in = 0;
            a->jdone = a->i;
            a->jwhole = a->whole;
            if ((double)thread_now_us() * 1.0e-6 - a->jt > 1.0) {
                a->jt = (double)thread_now_us() * 1.0e-6;
                arc_journal_write(a);
            }
        }
    }
    __atomic_add_fetch(&C.done_bytes, written, __ATOMIC_RELAXED);
    if (a->i == a->n && !a->wdone && !a->werr[0]) {
        net_sha256_end(&a->whole, a->wsha);
        a->wdone = 1;
    }
}

/* The indexer thread: every zip of the Mods folder mapped (its pieces' SHA-256, the layout alone: netarc_map_begin with
   strict 0), each read from the cache of the maps when it was made before, else made 32 MiB at a time and saved there.
   idone once all are. */
static void indexer_main(void *arg) {
    char dir[PATH_CAP];
    PlatDirEntry e;
    int d, n = 0, k, cached = 0;
    (void)arg;
    snprintf(dir, sizeof(dir), "%s/Mods", C.root);
    d = plat_dir_open(dir);
    if (d >= 0) {
        while (n < IDX_MAX && plat_dir_read(d, &e) > 0) {
            size_t len = strlen(e.name);
            if (e.st.is_dir || len < 5 || strcasecmp(e.name + len - 4, ".zip") != 0) continue;
            C.idx[n].fd = -1;
            snprintf(C.idx[n].map.path, sizeof(C.idx[n].map.path), "%s/%s", dir, e.name);
            n++;
        }
        plat_dir_close(d);
    }
    for (k = 0; k < n && C.irun; k++) {
        NetArcMap *m = &C.idx[k].map;
        char path[PATH_CAP];
        str_copy(path, sizeof(path), m->path);
        netarc_map_begin(m, path, 0);
        while (C.irun && m->state == 1) {
            uint64_t budget = 32u << 20;
            netarc_map_step(m, &budget);
        }
        if (m->state == 2 && !m->cached) netarc_map_save(m, 0);
        cached += m->cached;
        C.idx[k].fd = -1;
    }
    thread_mutex_lock(&C.wlock);
    C.idx_n = n;
    C.idx_cached = cached;
    C.idone = 1;
    thread_mutex_unlock(&C.wlock);
}

/* The writer thread: the current archive's pieces, 16 MiB at a time, the FIFO's ends taken and given back under wlock. */
static void writer_main(void *arg) {
    (void)arg;
    while (C.wrun) {
        CArc *a = 0;
        uint64_t fifo_w = 0, fifo_r = 0, budget = 16u << 20, before;
        thread_mutex_lock(&C.wlock);
        if (C.wcur >= 0 && C.wcur < NET_DL_ARCS) {
            a = &C.arc[C.wcur];
            if (a->state != CA_GET || a->wdone || a->werr[0] || a->fd < 0) a = 0;
        }
        if (a) {
            a->wbusy = 1;
            fifo_w = a->fifo_w;
            fifo_r = a->fifo_r;
        }
        thread_mutex_unlock(&C.wlock);
        if (!a) {
            thread_sleep_us(2000);
            continue;
        }
        before = budget;
        arc_work(a, &budget, fifo_w, &fifo_r);
        thread_mutex_lock(&C.wlock);
        a->fifo_r = fifo_r;
        a->wbusy = 0;
        thread_mutex_unlock(&C.wlock);
        if (budget == before) thread_sleep_us(500);
    }
}

/* The writer let go of an archive (its refusal, its end, the client's stop): it waits until the thread is out of it. */
static void writer_release(void) {
    int busy = 1;
    if (!C.wthreaded) return;
    while (busy) {
        thread_mutex_lock(&C.wlock);
        busy = C.wcur >= 0 && C.wcur < NET_DL_ARCS && C.arc[C.wcur].wbusy;
        if (!busy) C.wcur = -1;
        thread_mutex_unlock(&C.wlock);
        if (busy) thread_sleep_us(200);
    }
}

/* The archive's end on the main thread: what the writer found wrong refused; else, once it is done, the whole file's
   SHA-256, then its rules on the whole file, then its name in Mods. 1 the archive is over (done or refused). */
static int arc_step(CArc *a, uint64_t *budget) {
    int over;
    if (!C.wthreaded) {
        uint64_t fifo_r = a->fifo_r;
        arc_work(a, budget, a->fifo_w, &fifo_r);
        a->fifo_r = fifo_r;
    }
    thread_mutex_lock(&C.wlock);
    over = a->wdone || a->werr[0];
    thread_mutex_unlock(&C.wlock);
    if (!over) return 0;
    writer_release();
    if (a->werr[0]) {
        arc_refuse(a, a->werr);
        return 1;
    }
    if (a->i < a->n) return 0;
    {
        /* the whole file: its SHA-256, then its rules with each member's local header, then its name in Mods */
        char part[PATH_CAP], done[PATH_CAP], final[PATH_CAP], why[160];
        uint8_t sha[32];
        NetZip z;
        NetZipIo io;
        int r, rfd;
        arc_paths(a, part, done);
        memcpy(sha, a->wsha, 32);
        {
            int x;
            for (x = 0; C.idx && x < C.idx_n; x++)
                if (C.idx[x].fd >= 0) plat_close(C.idx[x].fd), C.idx[x].fd = -1;
        }
        plat_close(a->fd);
        a->fd = -1;
        if (a->rfd >= 0) plat_close(a->rfd);
        a->rfd = -1;
        if (memcmp(sha, a->sha, 32) != 0) {
            arc_refuse(a, "the whole file's SHA-256 differs from the one announced");
            plat_remove(part);
            plat_remove(done);
            return 1;
        }
        rfd = plat_open(part, PLAT_O_READ);
        io.ctx = &rfd;
        io.pread = netarc_fd_pread;
        io.size = a->size;
        r = rfd >= 0 ? netzip_read(&io, 1, 1, &z, why, sizeof(why)) : NETZIP_REFUSED;
        if (rfd >= 0) plat_close(rfd);
        netzip_free(&z);
        if (r != NETZIP_OK) {
            char w[200];
            snprintf(w, sizeof(w), "%s %s", r == NETZIP_PROGRAM ? "it holds a program:" : "its layout:", rfd < 0 ? "it cannot be read" : why);
            arc_refuse(a, w);
            plat_remove(part);
            plat_remove(done);
            return 1;
        }
        snprintf(final, sizeof(final), "%s/Mods/%s", C.root, a->rel);
        plat_remove(done);
        if (strchr(a->rel, '/')) {
            /* (a server's copy under Mods/Servers: the port's own folder; one left there that is not the same goes) */
            char dir[PATH_CAP], *slash;
            str_copy(dir, sizeof(dir), final);
            slash = strrchr(dir, '/');
            if (slash) *slash = 0;
            make_dirs(dir);
            plat_remove(final);
        }
        if (plat_rename(part, final) != 0) {
            arc_refuse(a, "it could not take its name in Mods");
            return 1;
        }
        {
            double dt = (double)thread_now_us() * 1.0e-6 - a->t0;
            say("netdl: the archive %s kept as %s, the same as the server's (SHA-256 %02x%02x%02x%02x... checked, its %u pieces checked, its "
                "layout and its members' rules checked): %.1f MiB received, %.1f MiB from this machine, in %.1f s (%.2f MiB/s received)",
                a->name, final, a->sha[0], a->sha[1], a->sha[2], a->sha[3], a->n, (double)a->need / 1048576.0, (double)a->kept / 1048576.0, dt,
                dt > 0 ? (double)a->need / 1048576.0 / dt : 0.0);
        }
        /* (a copy kept apart under Mods/Servers: its note, which archive, which server, read now: srvcopy.h) */
        if (strchr(a->rel, '/')) srvcopy_made(C.root, a->rel, C.server, g_log);
        a->state = CA_DONE;
        g_added = 1;
        return 1;
    }
}

/* A segment of an archive's stream (its map, or its pieces), in order. 0 refused (the caller drops the stream). */
static int arc_data(CArc *a, const NetFlowSlot *s, const uint8_t *b) {
    if (C.smode == NET_GET_DIR) {
        /* protocol 22: an archive's directory (its bytes to the file's end), in order */
        if (s->item != NET_DL_ITEMS + C.sarc || s->file != 0 || s->offset != a->dir_got || a->dir_got + s->len > a->dirlen || !a->dir) return 0;
        memcpy(a->dir + a->dir_got, b, s->len);
        a->dir_got += s->len;
        C.flow_bytes += s->len;
        C.t0 = (double)thread_now_us() * 1.0e-6;
        if (a->dir_got == a->dirlen) {
            client_ack(C.t0);
            client_stop_stream();
            C.smode = NET_GET_FILES;
            diff_plan(a, C.sarc, 0);
        }
        return 1;
    }
    if (C.smode == NET_GET_MAP) {
        if (s->item != NET_DL_ITEMS + C.sarc || s->file != 0 || s->offset != a->blob_got || a->blob_got + s->len > a->blob_n) return 0;
        memcpy(a->blob + a->blob_got, b, s->len);
        a->blob_got += s->len;
        C.flow_bytes += s->len;
        if (a->blob_got == a->blob_n) arc_map_done(a);
        return 1;
    }
    if (a->want_k >= a->want_n) return 0;
    {
        uint32_t k = a->want[a->want_k];
        const NetArcRec *r = &a->rec[k];
        if (s->item != NET_DL_ITEMS + C.sarc || s->file != k || s->offset != a->want_off || a->want_off + s->len > r->len) return 0;
        if (r->off >= a->cd_off && a->cd_mem) {
            memcpy(a->cd_mem + (r->off - a->cd_off) + a->want_off, b, s->len);
            a->cd_got += s->len;
            if (a->cd_got == a->cd_len && !a->cd_checked) {
                /* the directory's rules on its bytes, before the rest comes: names, sizes, ratio, programs */
                NetZip z;
                NetZipIo io;
                char why[160];
                int rr;
                io.ctx = a;
                io.pread = cd_pread;
                io.size = a->size;
                rr = netzip_read(&io, 0, 1, &z, why, sizeof(why));
                netzip_free(&z);
                if (rr != NETZIP_OK) {
                    char w[200];
                    snprintf(w, sizeof(w), "%s %s (seen in its directory, before the rest came)", rr == NETZIP_PROGRAM ? "it holds a program:" : "",
                             why);
                    arc_refuse(a, w);
                    return 0;
                }
                a->cd_checked = 1;
                say("netdl: the archive %s: its directory's rules checked on its bytes (%.1f KiB), before the rest", a->name,
                    (double)a->cd_len / 1024.0);
            }
        } else {
            size_t at = a->fifo_w % ARC_FIFO, first = ARC_FIFO - at < s->len ? ARC_FIFO - at : s->len;
            memcpy(a->fifo + at, b, first);
            if (first < s->len) memcpy(a->fifo, b + first, s->len - first);
            thread_mutex_lock(&C.wlock);
            a->fifo_w += s->len;
            thread_mutex_unlock(&C.wlock);
        }
        a->want_off += s->len;
        C.flow_bytes += s->len;
        if (a->want_off == r->len) {
            a->want_k++;
            a->want_off = 0;
        }
    }
    return 1;
}

/* The archives' downloads, before the items' files: the current one stepped; the next begun. 1 while one runs. */
static int arc_advance(double now, uint64_t budget) {
    for (;;) {
        CArc *a = C.acur >= 0 && C.acur < C.arcs_total ? &C.arc[C.acur] : 0;
        if (a && a->state == CA_GET) {
            if (!arc_step(a, &budget)) return 1;
            if (C.stream) client_ack(now);
            client_stop_stream();
            C.smode = 0;
            free(a->fifo);
            a->fifo = 0;
            free(a->cd_mem);
            a->cd_mem = 0;
            C.last_t = now;
        }
        do {
            C.acur++;
        } while (C.acur < C.arcs_total && !(C.arc[C.acur].wanted && C.arc[C.acur].state == CA_PLANNED));
        if (C.acur >= C.arcs_total) return 0;
        if (!arc_begin(&C.arc[C.acur], C.acur)) continue;
        C.last_t = now;
    }
}


/* ---- a download that stopped goes on (docs/MULTIPLAYER.md, "The downloads' speed") ----
   An item's archive is written as Mods/Downloading/<item>.<key>.zip.part, its journal <item>.<key>.done beside it (the
   count of its members checked and written out); the key is the digest of the item's missing files as the manifest
   gives them (path, sizes, form, CRC-32, SHA-256), so that only the same files go on. Its members' places follow from
   the manifest (each one's local header and its bytes on the way): the next join that asks the same files keeps the
   members the journal counts, checks again the bytes of the member begun (netwire.h, a few MiB a frame) and asks the
   server for the rest from there. Once the item is whole the archive takes its name in Mods and the journal goes. */

static void item_key(const CItem *c, char out[17]) {
    NetSha256 h;
    uint8_t d[32], b[24];
    char head[96];
    int i, k;
    net_sha256_init(&h);
    snprintf(head, sizeof(head), "Open-rFactor download|%d|%d|", c->off.kind, c->nmiss);
    net_sha256_add(&h, head, strlen(head));
    net_sha256_add(&h, c->off.name, strlen(c->off.name) + 1);
    for (i = 0; i < c->nmiss; i++) {
        const NetDlEntry *e = &c->e[c->miss[i]];
        net_sha256_add(&h, e->path, strlen(e->path) + 1);
        le32(b, (uint32_t)e->size), le32(b + 4, (uint32_t)(e->size >> 32));
        le32(b + 8, (uint32_t)e->wsize), le32(b + 12, (uint32_t)(e->wsize >> 32));
        le32(b + 16, e->crc), le32(b + 20, e->wire);
        net_sha256_add(&h, b, sizeof(b));
        net_sha256_add(&h, e->sha, 32);
    }
    net_sha256_end(&h, d);
    for (k = 0; k < 8; k++) snprintf(out + 2 * k, 3, "%02x", d[k]);
}

static void part_paths(const CItem *c, char *part, char *done) {
    char stem[NET_DL_NAME + 1], *dot, *q;
    str_copy(stem, sizeof(stem), c->off.name);
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    for (q = stem; *q; q++)
        if (!((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_' || *q == '-')) *q = '_';
    snprintf(part, PATH_CAP, "%s/Mods/Downloading/%s.%s.zip.part", C.root, stem, c->key);
    snprintf(done, PATH_CAP, "%s/Mods/Downloading/%s.%s.done", C.root, stem, c->key);
}

/* The journal's count of members (0..max), -1 none or not one of the port's (read bounded: 256 bytes). */
static int journal_read(const char *path, int max) {
    char t[257], *m;
    int fd = plat_open(path, PLAT_O_READ), n;
    long v;
    if (fd < 0) return -1;
    n = plat_read(fd, t, 256);
    plat_close(fd);
    if (n <= 0) return -1;
    t[n] = 0;
    if (strncmp(t, "Open-rFactor download", 21) != 0 || !(m = strstr(t, "\nmembers "))) return -1;
    v = strtol(m + 9, 0, 10);
    return v >= 0 && v <= max ? (int)v : -1;
}

static void journal_write(const CItem *c, int members) {
    char t[200];
    int fd = plat_open(C.done_path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC), n;
    if (fd < 0) return;
    n = snprintf(t, sizeof(t), "Open-rFactor download\nitem %s\nmembers %d\n", c->off.name, members);
    plat_write(fd, t, (size_t)n);
    plat_close(fd);
}

/* Where member k of the item's archive starts (its local header), the members before it written whole. */
static uint64_t member_offset(const CItem *c, int k) {
    uint64_t at = 0;
    int i;
    for (i = 0; i < k && i < c->nmiss; i++) at += 30 + strlen(c->e[c->miss[i]].path) + c->e[c->miss[i]].wsize;
    return at;
}

/* What a download that stopped left of the item (its .part, its journal): the bytes kept, the members checked; 0 none. */
static uint64_t item_kept(CItem *c, int *members, uint64_t *part_size) {
    char part[PATH_CAP], done[PATH_CAP];
    PlatStat st;
    int n;
    uint64_t at, data, kept = 0;
    *members = 0;
    *part_size = 0;
    if (c->off.kind == NET_DL_REPLAY || !c->nmiss) return 0;
    /* (a part of an archive's members keeps the key its directory gave: diff_key) */
    if (!c->chunk) item_key(c, c->key);
    part_paths(c, part, done);
    n = journal_read(done, c->nmiss);
    if (n < 0 || plat_stat(part, &st) != 0 || st.is_dir || (uint64_t)st.size < (at = member_offset(c, n))) return 0;
    for (*members = 0; *members < n; (*members)++) kept += c->e[c->miss[*members]].wsize;
    if (n < c->nmiss) {
        data = at + 30 + strlen(c->e[c->miss[n]].path);
        if ((uint64_t)st.size > data) kept += (uint64_t)st.size - data < c->e[c->miss[n]].wsize ? (uint64_t)st.size - data : c->e[c->miss[n]].wsize;
    }
    *part_size = (uint64_t)st.size;
    return kept;
}

/* Whether the file this machine reads at the entry's path is the server's (protocol 21): 1 the same (its size and
   CRC-32: a zip's member by its directory's record, any other file read through), 0 none here, -1 another content. */
static int local_same(const NetDlEntry *e, uint64_t *read_bytes) {
    static uint8_t buf[1u << 18];
    char path[PATH_CAP];
    PlatStat st;
    uint64_t size;
    uint32_t crc;
    uLong h;
    int fd, r;
    snprintf(path, sizeof(path), "%s/%s", C.root, e->path);
    if (plat_stat(path, &st) != 0 || st.is_dir) return 0;
    if ((uint64_t)st.size != e->size) return -1;
    if (modfs_member_crc(path, &size, &crc)) return size == e->size && crc == e->crc ? 1 : -1;
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return 0;
    h = crc32(0L, Z_NULL, 0);
    while ((r = plat_read(fd, buf, sizeof(buf))) > 0) {
        h = crc32(h, buf, (uInt)r);
        *read_bytes += (uint64_t)r;
    }
    plat_close(fd);
    return r == 0 && (uint32_t)h == e->crc ? 1 : -1;
}

/* An item's archive kept apart (its files here differ from the server's): Mods/Servers/<its download's key>/<its
   name> (downloaded).zip. */
static void item_copy_rel(const CItem *c, char *out, size_t cap) {
    char stem[NET_DL_NAME + 1], *dot, *q;
    str_copy(stem, sizeof(stem), c->off.name);
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    for (q = stem; *q; q++)
        if (!((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_' || *q == '-')) *q = '_';
    snprintf(out, cap, "%s/%s/%s (downloaded).zip", MODFS_SERVERS, c->key, stem);
}

/* The box once every manifest asked is here: the files this machine lacks or has otherwise (protocol 21: compared by
   their content), their total, the free space. */
static void client_box(void) {
    int k, i, same_n = 0, miss_n = 0, diff_n = 0;
    uint64_t largest = 0, space = 0, total_bytes = 0, read_bytes = 0;
    double t_cmp = (double)thread_now_us() * 1.0e-6;
    memset(&C.box, 0, sizeof(C.box));
    str_copy(C.box.server, sizeof(C.box.server), C.server);
    for (k = 0; k < C.arcs_total; k++) {
        CArc *a = &C.arc[k];
        if (a->announced && !a->is_whole && !a->same && !a->diff && C.box.notes < NET_DL_ARCS) {
            snprintf(C.box.note[C.box.notes++], sizeof(C.box.note[0]), "%s: %s", a->name, a->why);
            continue;
        }
        if (!a->wanted || a->state != CA_PLANNED || C.box.items >= NET_DL_BOX) continue;
        {
            int b = C.box.items++;
            str_copy(C.box.name[b], sizeof(C.box.name[0]), a->name);
            C.box.kind[b] = a->kind;
            C.box.bytes[b] = a->need;
            C.box.whole[b] = a->size;
            C.box.files[b] = (int)a->members;
            total_bytes += a->need;
            C.box.kept += a->kept;
            C.all_bytes += a->size;
            if (a->rec)
                for (i = 0; i < (int)a->n; i++) largest = a->rec[i].len > largest ? a->rec[i].len : largest;
        }
    }
    for (k = 0; k < NET_DL_IDS; k++) {
        CItem *c = &C.it[k];
        uint64_t item_bytes = 0, item_largest = 0;
        const char *first_diff = 0;
        if (!c->wanted || c->refused) continue;
        if (c->chunk) {
            /* protocol 22: a part of an archive's members that differ or are missing here: all of them, kept apart
               (Mods/Servers/<its key>/); one line per archive in the box */
            int b, members;
            uint64_t part;
            c->miss = xmalloc(sizeof(int) * (size_t)(c->total ? c->total : 1));
            c->nmiss = 0;
            c->differs = 1;
            for (i = 0; i < c->total; i++) {
                c->miss[c->nmiss++] = i;
                item_bytes += c->e[i].wsize;
                if (c->e[i].wsize > item_largest) item_largest = c->e[i].wsize;
            }
            C.all_bytes += item_bytes;
            if (item_largest > largest) largest = item_largest;
            c->kept = item_kept(c, &members, &part);
            C.box.kept += c->kept;
            for (b = 0; b < C.box.items && !(C.box.kind[b] == NET_DL_DIFF && strcmp(C.box.name[b], c->off.name) == 0); b++) {
            }
            if (b == C.box.items) {
                if (C.box.items >= NET_DL_BOX) continue;
                C.box.items++;
                str_copy(C.box.name[b], sizeof(C.box.name[0]), c->off.name);
                C.box.kind[b] = NET_DL_DIFF;
                C.box.whole[b] = C.arc[c->carc].size;
            }
            C.box.bytes[b] += item_bytes;
            C.box.files[b] += c->nmiss;
            total_bytes += item_bytes;
            continue;
        }
        if (c->held && c->off.kind != NET_DL_REPLAY) {
            /* A file of it the port reads that the server cannot send (protocol 21): this machine cannot know it is the
               server's; the join is refused, the file and the archive named. */
            char file[NET_DL_TEXT + 1], *cut;
            str_copy(file, sizeof(file), c->held_text);
            cut = strstr(file, " (");
            if (cut) *cut = 0;
            {
                char base[NET_DL_TEXT + 1];
                base_of(file, base, sizeof(base));
                say("netdl: %s holds %d file(s) the server cannot send, the first %s", c->off.name, c->held, c->held_text);
                client_refuse("%.32s of %.32s cannot be sent by the server.", base, item_where(k));
            }
            continue;
        }
        c->miss = xmalloc(sizeof(int) * (size_t)(c->total ? c->total : 1));
        c->nmiss = 0;
        c->differs = 0;
        for (i = 0; i < c->total; i++) {
            /* (the server's replay is always fetched: kept in the replays' folder under a name of its own) */
            int r = c->off.kind == NET_DL_REPLAY ? 0 : local_same(&c->e[i], &read_bytes);
            if (r > 0) {
                same_n++;
                continue;
            }
            /* A file an item before this one brings already (a car's shared files, its other teams' items). */
            {
                int j, m, dup = 0;
                for (j = 0; j < k && !dup; j++)
                    for (m = 0; m < C.it[j].nmiss && !dup; m++) dup = strcasecmp(C.it[j].e[C.it[j].miss[m]].path, c->e[i].path) == 0;
                if (dup) continue;
            }
            if (r < 0) {
                diff_n++;
                if (!c->differs++) first_diff = c->e[i].path;
            } else if (c->off.kind != NET_DL_REPLAY) {
                miss_n++;
            }
            c->miss[c->nmiss++] = i;
            item_bytes += c->e[i].wsize;
            if (c->e[i].wsize > item_largest) item_largest = c->e[i].wsize;
        }
        if (!c->nmiss) continue;
        if (c->differs) {
            int a;
            say("netdl: %s: %d of its files here differ from the server's (the first %s): the server's are read first for the session",
                c->off.name, c->differs, first_diff ? first_diff : "");
            for (a = 0; a < C.arcs_total; a++)
                if (C.arc[a].clash == 2 && ((C.arc[a].amask >> k) & 1))
                    client_refuse("%.32s differs from the server's, which cannot send it whole.", C.arc[a].name);
        }
        if (c->off.kind != NET_DL_REPLAY) {
            /* the files that differ kept apart (Mods/Servers/<its download's key>): one made by a join before is taken again */
            char rel[MODFS_SESSION_PATH], full[PATH_CAP];
            PlatStat st;
            item_key(c, c->key);
            item_copy_rel(c, rel, sizeof(rel));
            snprintf(full, sizeof(full), "%s/Mods/%s", C.root, rel);
            if (c->differs && plat_stat(full, &st) == 0 && !st.is_dir) {
                str_copy(c->zrel, sizeof(c->zrel), rel);
                say("netdl: %s: the server's files kept by a join before (Mods/%s): read first for the session", c->off.name, rel);
                c->nmiss = 0;
                continue;
            }
        }
        C.all_bytes += item_bytes;
        if (item_largest > largest) largest = item_largest;
        {
            int members;
            uint64_t part;
            c->kept = item_kept(c, &members, &part);
            C.box.kept += c->kept;
        }
        if (C.box.items < NET_DL_BOX) {
            int b = C.box.items++;
            uint64_t bytes = 0;
            for (i = 0; i < c->nmiss; i++) bytes += c->e[c->miss[i]].wsize;
            str_copy(C.box.name[b], sizeof(C.box.name[0]), c->off.name);
            C.box.kind[b] = c->off.kind;
            C.box.bytes[b] = bytes;
            C.box.files[b] = c->nmiss;
            str_copy(C.box.authors[b], sizeof(C.box.authors[0]), c->authors);
            str_copy(C.box.source[b], sizeof(C.box.source[0]), c->source);
            total_bytes += bytes;
        }
    }
    if (same_n + miss_n + diff_n)
        say("netdl: the items' files compared with this machine's by their content: %d the same, %d missing, %d different (%.1f MiB read, "
            "the others by their zip's record) in %.0f ms", same_n, miss_n, diff_n, (double)read_bytes / 1048576.0,
            ((double)thread_now_us() * 1.0e-6 - t_cmp) * 1000.0);
    if (C.refusal[0]) {
        C.state = NETDL_DONE;
        return;
    }
    C.box.total = total_bytes + C.box.kept;
    /* (the bytes a download that stopped kept, the pieces this machine has, are not asked again: the space: the rest, and
       the whole archive written beside them) */
    {
        int a;
        for (a = 0; a < C.arcs_total; a++)
            if (C.arc[a].wanted && C.arc[a].state == CA_PLANNED) total_bytes += C.arc[a].kept;
    }
    if (!C.box.items) {
        say("netdl: every file of the items asked is here already: nothing to download");
        C.state = NETDL_DONE;
        return;
    }
    /* Only into the port's own folder (an Open-rFactor copy, the Vita's folder): never the player's installation. The
       server's replay goes to the replays' folder, which is always the port's own (replay_dir: under plat_own_root). */
    {
        int k2, mods = 0;
        for (k2 = 0; k2 < C.box.items; k2++) mods |= C.box.kind[k2] != NET_DL_REPLAY;
        mods |= C.box.notes > 0;
        C.box_mods = mods;
        C.box.not_own = mods && strcasecmp(C.root, C.own) != 0;
    }
    {
        uint64_t total = 0;
        char mods[PATH_CAP];
        snprintf(mods, sizeof(mods), "%s/Mods", C.root);
        if (g_test_free >= 0) {
            space = (uint64_t)(g_test_free * 1048576.0);
            C.box.free_space = space;
            C.box.no_room = space < total_bytes + largest + 64ull * 1024 * 1024;
        } else if (plat_space(C.box.not_own || !C.own[0] ? C.root : C.own, &space, &total)) {
            C.box.free_space = space;
            /* The archive, the largest file's temporary copy and 64 MiB to spare. */
            C.box.no_room = space < total_bytes + largest + 64ull * 1024 * 1024;
        }
    }
    C.state = NETDL_ASK;
    C.box_ready = 1;
    say("netdl: the box: %d item(s), %.1f MiB from %s (%.1f MiB of them already on this machine); free space %.1f MiB%s%s",
        C.box.items, (double)C.box.total / 1048576.0, C.server, (double)C.box.kept / 1048576.0,
        (double)space / 1048576.0, C.box.no_room ? " (not enough: the download is not offered)" : "",
        C.box.not_own ? " (the game's folder is the player's own installation: downloads are not written there)" : "");
}

static void item_refuse(CItem *c, const char *why, const char *what) {
    if (!c->refused) say("netdl: %s refused: %s%s%s", c->off.name, what ? what : "", what ? ": " : "", why);
    c->refused = 1;
}

static void client_check_ready(void) {
    int k, pending = arcs_pending();
    for (k = 0; k < NET_DL_IDS; k++) {
        CItem *c = &C.it[k];
        if (c->wanted && !c->refused && (!c->credit || c->got < c->total)) pending = 1;
    }
    if (!pending && C.state == NETDL_WAIT) client_box();
}

void netdl_client_in(const NetFiles *f) {
    int k;
    /* (the server answers: the wait for its files goes on, protocol 22's parts hashed there one after the other) */
    if (C.state == NETDL_WAIT) C.t0 = (double)thread_now_us() * 1.0e-6;
    if (f->kind == NET_FL_OFFER) {
        if (C.state != NETDL_WAIT) return;
        if (f->total > REPLAY_ITEM || f->first + f->count > f->total) return;
        C.total = f->total;
        if (f->first == 0) C.arcs_total = f->arcs;
        for (k = 0; k < f->count; k++) C.it[f->first + k].off = f->items[k];
        C.offers += f->count;
        C.t0 = (double)thread_now_us() * 1.0e-6;
        if (C.offers >= C.total && !C.offers_done) {
            C.offers_done = 1;
            say("netdl: the server offers %d item(s) and %d archive(s) that hold them", C.total, C.arcs_total);
            if (C.arcs_got >= C.arcs_total) client_want();
        }
    } else if (f->kind == NET_FL_ARCHIVE) {
        CArc *a = f->item < NET_DL_ARCS ? &C.arc[f->item] : 0;
        if (!a || a->announced || C.state != NETDL_WAIT || f->item >= C.arcs_total) return;
        a->announced = 1;
        a->is_whole = f->whole;
        a->fd = a->rfd = -1;
        str_copy(a->name, sizeof(a->name), f->name);
        str_copy(a->why, sizeof(a->why), f->source);
        a->size = f->asize;
        a->amask = f->amask;
        a->members = f->members;
        a->n = f->pieces;
        memcpy(a->sha, f->asha, 32);
        memcpy(a->cdsha, f->cdsha, 32);
        memcpy(a->mapsha, f->mapsha, 32);
        a->dirlen = f->dirlen;
        C.arcs_got++;
        C.t0 = (double)thread_now_us() * 1.0e-6;
        if (C.offers_done && C.arcs_got >= C.arcs_total) client_want();
    } else if (f->kind == NET_FL_CREDIT) {
        CItem *c = f->item < NET_DL_IDS ? &C.it[f->item] : 0;
        if (!c || !c->wanted || c->credit) return;
        if (f->total_files == 0 || f->total_files > NET_DL_FILES || (c->chunk && f->total_files != c->mn)) {
            item_refuse(c, "an empty or oversized manifest", 0);
        } else {
            c->credit = 1;
            c->total = f->total_files;
            c->e = xmalloc(sizeof(NetDlEntry) * (size_t)c->total);
            memset(c->e, 0, sizeof(NetDlEntry) * (size_t)c->total);
            c->have = xmalloc((size_t)c->total);
            memset(c->have, 0, (size_t)c->total);
            str_copy(c->authors, sizeof(c->authors), f->authors);
            str_copy(c->source, sizeof(c->source), f->source);
            c->held = c->chunk ? 0 : f->held;
            str_copy(c->held_text, sizeof(c->held_text), c->chunk ? "" : f->held_text);
            if (f->item == REPLAY_ITEM) {
                c->off.kind = NET_DL_REPLAY;
                str_copy(c->off.name, sizeof(c->off.name), f->name);
            }
        }
        client_check_ready();
    } else if (f->kind == NET_FL_MANIFEST) {
        CItem *c = f->item < NET_DL_IDS ? &C.it[f->item] : 0;
        if (!c || !c->wanted || !c->credit || c->refused) return;
        for (k = 0; k < f->count; k++) {
            int i = f->file_first + k;
            char norm[NET_DL_PATH + 1], why[96];
            const char *src;
            if (i >= c->total || c->have[i]) {
                item_refuse(c, "a manifest entry out of its range", 0);
                break;
            }
            if (c->chunk) {
                /* protocol 22: the member asked, as the server's directory gives it (its path as mounted, its size,
                   its CRC-32): the paths a session reads (under GameData or rFm, the download's rules); its compression
                   within the rules (a migrated host sends it as its own file holds it) */
                const CArc *x = &C.arc[c->carc];
                const DMem *m = &x->tab.m[c->midx[i]];
                if (!path_check(f->e[k].path, norm, sizeof(norm), why, sizeof(why), 1) || strcmp(norm, x->tab.pool + m->path) != 0 ||
                    f->e[k].size != m->usize || f->e[k].crc != m->crc ||
                    (f->e[k].wire != NET_WIRE_STORED && f->e[k].wire != NET_WIRE_DEFLATE) || !net_dl_sizes_ok(f->e[k].wire, f->e[k].size, f->e[k].wsize) ||
                    f->e[k].size > netdl_type_limit(norm, &src)) {
                    item_refuse(c, "a member that is not the one the server's directory gives", f->e[k].path);
                    break;
                }
                c->e[i] = f->e[k];
                str_copy(c->e[i].path, sizeof(c->e[i].path), norm);
                c->have[i] = 1;
                c->got++;
                continue;
            }
            /* The rules a downloaded file must follow (netdl_path_check): any entry off them refuses the whole item. */
            if (!netdl_path_check(f->e[k].path, norm, sizeof(norm), why, sizeof(why))) {
                item_refuse(c, why, f->e[k].path);
                break;
            }
            if (f->e[k].size > netdl_type_limit(norm, &src)) {
                char t[200];
                snprintf(t, sizeof(t), "%llu bytes, more than %s", (unsigned long long)f->e[k].size, src);
                item_refuse(c, t, norm);
                break;
            }
            if ((c->off.kind == NET_DL_REPLAY) != (strncasecmp(norm, "ReplayFridge/", 13) == 0)) {
                item_refuse(c, "a replay's path for another item, or the reverse", norm);
                break;
            }
            c->e[i] = f->e[k];
            str_copy(c->e[i].path, sizeof(c->e[i].path), norm);
            c->have[i] = 1;
            c->got++;
        }
        client_check_ready();
    } else if (f->kind == NET_FL_NO) {
        CItem *c = f->item < NET_DL_IDS ? &C.it[f->item] : 0;
        if (!c) return;
        if (f->item == NET_DL_ITEMS - 1 && C.smode != NET_GET_FILES && C.sarc >= 0 && C.sarc < NET_DL_ARCS) {
            /* the archive's stream refused by the server */
            arc_refuse(&C.arc[C.sarc], f->why == 2 ? "not in the server's map" : "the server cannot read it");
            client_stop_stream();
            C.smode = NET_GET_FILES;
            if (C.state == NETDL_WAIT) {
                if (!arc_maps_next()) client_check_ready();
            } else {
                client_advance((double)thread_now_us() * 1.0e-6);
            }
            return;
        }
        if (C.state == NETDL_GET && C.cur == f->item) {
            client_drop(c, f->why == 1 ? "the server does not serve it" : f->why == 2 ? "not in the server's manifest" : "the server cannot read it", 0);
            client_advance((double)thread_now_us() * 1.0e-6);
            return;
        }
        item_refuse(c, f->why == 1 ? "the server does not serve it" : f->why == 2 ? "not in the server's manifest" : "the server cannot read it",
                    0);
        client_check_ready();
    }
}

int netdl_client_box(NetDlBox *out) {
    if (C.state != NETDL_ASK || !C.box_ready) return 0;
    if (out) *out = C.box;
    return 1;
}

/* The name the item's archive takes in Mods once whole: "<item> (downloaded).zip", " (downloaded 2)"... when taken. */
static void client_zip_names(CItem *c) {
    char stem[NET_DL_NAME + 1], *dot, *q;
    int k;
    if (c->differs) {
        /* (protocol 21: its files here differ from the server's: kept apart, Mods/Servers/<its key>/, the port's own) */
        char rel[MODFS_SESSION_PATH], dir[PATH_CAP], *slash;
        item_copy_rel(c, rel, sizeof(rel));
        snprintf(C.zip_final, sizeof(C.zip_final), "%s/Mods/%s", C.root, rel);
        str_copy(dir, sizeof(dir), C.zip_final);
        slash = strrchr(dir, '/');
        if (slash) *slash = 0;
        make_dirs(dir);
        plat_remove(C.zip_final);
        return;
    }
    str_copy(stem, sizeof(stem), c->off.name);
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    for (q = stem; *q; q++)
        if (!((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_' || *q == '-')) *q = '_';
    for (k = 1; k < 100; k++) {
        PlatStat st;
        if (k == 1) snprintf(C.zip_final, sizeof(C.zip_final), "%s/Mods/%s (downloaded).zip", C.root, stem);
        else snprintf(C.zip_final, sizeof(C.zip_final), "%s/Mods/%s (downloaded %d).zip", C.root, stem, k);
        if (plat_stat(C.zip_final, &st) != 0) break;
    }
}

/* The stream's FILES messages and its bare acknowledgement. */
static void client_stop_stream(void) {
    NetFiles f;
    if (!C.stream) return;
    memset(&f, 0, sizeof(f));
    f.kind = NET_FL_STOP;
    f.item = (uint8_t)(C.cur >= 0 && C.cur < NET_DL_IDS ? C.cur : 0);
    f.stream = C.stream;
    client_send(&f);
    C.stream = 0;
}

static void client_ack(double now) {
    NetFack a;
    uint8_t pl[NET_PAYLOAD];
    int n;
    netflow_rx_ack(&C.rx, &a, now, C.racing);
    a.stream = C.stream;
    n = net_write_fack(pl, NET_PAYLOAD, &a);
    if (n > 0 && C.raw) C.raw(-1, NET_FACK, pl, n);
}

/* The current item given up (refused): its file and its archive removed, the server's stream stopped. */
static void client_drop(CItem *c, const char *why, const char *what) {
    item_refuse(c, why, what);
    if (C.fd >= 0) plat_close(C.fd), plat_remove(C.tmp);
    C.fd = -1;
    C.file_on = 0;
    netwire_free(&C.wire);
    zip_abort();
    client_stop_stream();
    C.cur_k = 1 << 30;
}

/* An item's missing files asked as one stream (GET, in parts of NET_DL_LIST), the stream's ring emptied, its archive
   opened (the replay is a file of its own). 0: refused (the caller moves on). */
static void client_get(CItem *c, uint64_t first);

static int client_item_begin(CItem *c) {
    C.resumed_k = -1;
    C.retried = 0;
    if (c->off.kind != NET_DL_REPLAY && C.zip.fd < 0) {
        char dir[PATH_CAP];
        int members = 0, k;
        uint64_t part = 0, kept;
        snprintf(dir, sizeof(dir), "%s/Mods/Downloading", C.root);
        make_dirs(dir);
        kept = item_kept(c, &members, &part);
        part_paths(c, C.zip_tmp, C.done_path);
        if (kept > 0 || members > 0) {
            /* A download that stopped goes on: the members its journal counts kept as they are (their headers' places
               follow from the manifest), the next one's bytes already written checked again before the rest is asked. */
            C.zip.fd = plat_open(C.zip_tmp, PLAT_O_WRITE | PLAT_O_CREATE);
            if (C.zip.fd < 0) {
                item_refuse(c, "its archive could not be opened in Mods/Downloading", 0);
                return 0;
            }
            for (k = 0; k < members; k++) {
                const NetDlEntry *e = &c->e[c->miss[k]];
                if (C.zip.n == C.zip.cap) {
                    C.zip.cap = C.zip.cap ? C.zip.cap * 2 : 64;
                    C.zip.e = xrealloc(C.zip.e, sizeof(*C.zip.e) * (size_t)C.zip.cap);
                }
                str_copy(C.zip.e[C.zip.n].name, sizeof(C.zip.e[0].name), e->path);
                C.zip.e[C.zip.n].crc = e->crc;
                C.zip.e[C.zip.n].csize = (uint32_t)e->wsize;
                C.zip.e[C.zip.n].usize = (uint32_t)e->size;
                C.zip.e[C.zip.n].off = (uint32_t)member_offset(c, k);
                C.zip.e[C.zip.n].method = e->wire;
                C.zip.n++;
            }
            C.cur_k = members;
            C.zip.at = member_offset(c, members);
            plat_seek(C.zip.fd, (int64_t)C.zip.at, PLAT_SEEK_SET);
            C.done_bytes += kept;
            say("netdl: %s goes on where its download stopped: %d of its %d files kept (checked before), %.1f MiB of them in all",
                c->off.name, members, c->nmiss, (double)kept / 1048576.0);
            if (members < c->nmiss && kept > 0) {
                const NetDlEntry *e = &c->e[c->miss[members]];
                uint64_t data = C.zip.at + 30 + strlen(e->path), have = 0;
                for (k = 0; k < members; k++) have += c->e[c->miss[k]].wsize;
                have = kept - have;
                if (have > 0) {
                    /* the member begun: its header is in the .part, its bytes checked again (client_refeed) */
                    if (!zip_member(&C.zip, e->path, e->wire, e->crc, e->wsize, e->size) || !netwire_begin(&C.wire, e->wire, e->size, e->wsize)) {
                        client_drop(c, C.wire.why[0] ? C.wire.why : "its archive could not take it", e->path);
                        return 0;
                    }
                    C.zip.bn = 0;
                    C.member_at = C.zip.at - 30 - strlen(e->path);
                    C.zip.at = data;
                    C.refeed_fd = plat_open(C.zip_tmp, PLAT_O_READ);
                    C.refeed_at = data;
                    C.refeed_left = have;
                    C.resumed_k = members;
                    C.file_on = 1;
                    C.off = 0;
                    C.done_bytes -= have;
                    if (C.refeed_fd < 0) {
                        client_drop(c, "its archive could not be read again", e->path);
                        return 0;
                    }
                    return 1;
                }
            }
        } else {
            plat_remove(C.done_path);
            C.zip.fd = plat_open(C.zip_tmp, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
            if (C.zip.fd < 0) {
                item_refuse(c, "its archive could not be made in Mods/Downloading", 0);
                return 0;
            }
            C.zip.at = 0;
        }
    }
    client_get(c, 0);
    return 1;
}

/* The item's missing files from the current one on asked as one stream (GET in parts of NET_DL_LIST), the first one
   from its byte first; the stream's ring emptied. */
static void client_get(CItem *c, uint64_t first) {
    int parts, k, i, at = C.cur_k;
    uint64_t bytes = 0;
    netflow_rx_reset(&C.rx);
    C.stream = (uint16_t)++C.streams;
    if (!C.stream) C.stream = (uint16_t)++C.streams;
    parts = (c->nmiss - at + NET_DL_LIST - 1) / NET_DL_LIST;
    for (k = 0; k < parts; k++) {
        NetFiles f;
        memset(&f, 0, sizeof(f));
        f.kind = NET_FL_GET;
        f.item = (uint8_t)C.cur;
        f.stream = C.stream;
        f.parts = (uint8_t)parts;
        f.part = (uint8_t)k;
        f.offset = first;
        f.rate = (uint32_t)(port_value(PORT_DOWNLOAD_RATE_LIMIT) * 1024.0f);
        for (i = 0; i < NET_DL_LIST && at + k * NET_DL_LIST + i < c->nmiss; i++) f.list[i] = (uint16_t)c->miss[at + k * NET_DL_LIST + i];
        f.list_n = (uint16_t)i;
        client_send(&f);
    }
    for (i = at; i < c->nmiss; i++) bytes += c->e[c->miss[i]].wsize;
    say("netdl: FILE_TRANSFER: Requesting %d file(s) of %s from server as one stream (%.1f MiB, from byte %llu of the first)",
        c->nmiss - at, c->off.name, (double)(bytes - first) / 1048576.0, (unsigned long long)first);
}

/* A member begun again from its start (its bytes kept by a download that stopped did not check): the stream stopped,
   the archive back to its header's place, the member and the rest asked again. Once an item. */
static void client_member_again(CItem *c, double now) {
    const NetDlEntry *e = &c->e[c->miss[C.cur_k]];
    say("netdl: %s: its bytes kept by the download that stopped do not check (%s): it is asked again from its start", e->path,
        C.wire.why);
    C.retried = 1;
    C.resumed_k = -1;
    netwire_free(&C.wire);
    if (C.refeed_fd >= 0) plat_close(C.refeed_fd);
    C.refeed_fd = -1;
    C.refeed_left = 0;
    client_stop_stream();
    if (C.zip.n > 0) C.zip.n--;
    C.zip.bn = 0;
    C.zip.at = C.member_at;
    plat_seek(C.zip.fd, (int64_t)C.zip.at, PLAT_SEEK_SET);
    C.done_bytes -= C.off < C.done_bytes ? C.off : C.done_bytes;
    C.off = 0;
    C.file_on = 0;
    C.last_t = now;
    client_get(c, 0);
}

/* The member begun by a download that stopped: its bytes already in the .part checked again (8 MiB a frame at most),
   then the rest asked from there. */
static void client_refeed(double now) {
    CItem *c = &C.it[C.cur];
    uint8_t buf[65536];
    uint64_t budget = 8u << 20;
    while (C.refeed_left > 0 && budget > 0) {
        size_t n = C.refeed_left < sizeof(buf) ? (size_t)C.refeed_left : sizeof(buf);
        if (plat_pread(C.refeed_fd, buf, n, C.refeed_at) != (int)n || !netwire_add(&C.wire, buf, n)) {
            client_member_again(c, now);
            return;
        }
        C.refeed_at += n;
        C.refeed_left -= n;
        C.off += n;
        C.done_bytes += n;
        budget -= n < budget ? n : budget;
    }
    C.last_t = now;
    if (C.refeed_left > 0) return;
    plat_close(C.refeed_fd);
    C.refeed_fd = -1;
    C.zip.at = C.refeed_at;
    plat_seek(C.zip.fd, (int64_t)C.zip.at, PLAT_SEEK_SET);
    say("netdl: %s: its %.1f MiB kept by the download that stopped checked again", c->e[c->miss[C.cur_k]].path, (double)C.off / 1048576.0);
    if (C.off >= c->e[c->miss[C.cur_k]].wsize) {
        /* (the member was whole: its end checked now, the rest asked after it) */
        client_advance(now);
        if (C.state == NETDL_GET && C.cur < NET_DL_IDS && &C.it[C.cur] == c && !c->refused && C.cur_k < c->nmiss && !C.stream) client_get(c, 0);
        return;
    }
    client_get(c, C.off);
}

/* The current file begun: a mod's file is a member of the item's zip, its local header written (stored, or deflated
   as the server's zip had it: the manifest's sizes and CRC-32), its bytes to follow as they come; the server's replay
   is a temporary file in the replays' folder. Its check begun (netwire.h). 0 refused. */
static int client_file_open(CItem *c) {
    const NetDlEntry *e = &c->e[c->miss[C.cur_k]];
    if (c->off.kind == NET_DL_REPLAY) {
        /* the replays' folder of the port's own (replay.c's ReplayDir), its temporary file there */
        char dir[PATH_CAP];
        replay_dir(C.root, dir, sizeof(dir));
        make_dirs(dir);
        snprintf(C.tmp, sizeof(C.tmp), "%sreceived_%d.part", dir, c->miss[C.cur_k]);
        C.fd = plat_open(C.tmp, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
        if (C.fd < 0) {
            client_drop(c, "the replay could not be written in the replays' folder", 0);
            return 0;
        }
    } else if ((C.member_at = C.zip.at, !zip_member(&C.zip, e->path, e->wire, e->crc, e->wsize, e->size))) {
        client_drop(c, "its archive could not take it (the zip's 4 GiB or its 65535 files)", e->path);
        return 0;
    }
    if (!netwire_begin(&C.wire, e->wire, e->size, e->wsize)) {
        client_drop(c, C.wire.why, e->path);
        return 0;
    }
    C.off = 0;
    C.file_on = 1;
    return 1;
}

/* The current file whole: checked against its SHA-256 (docs/MULTIPLAYER.md, "Security") before it is kept, into the
   item's archive (the replay: into the replays' folder). 0 refused. */
static int client_file_done(CItem *c) {
    const NetDlEntry *e = &c->e[c->miss[C.cur_k]];
    C.file_on = 0;
    if (C.fd >= 0) plat_close(C.fd);
    C.fd = -1;
    if (!netwire_end(&C.wire, e->sha, e->crc)) {
        if (c->off.kind == NET_DL_REPLAY) plat_remove(C.tmp);
        if (C.cur_k == C.resumed_k && !C.retried) {
            client_member_again(c, (double)thread_now_us() * 1.0e-6);
            return 0;
        }
        client_drop(c, C.wire.why, e->path);
        return 0;
    }
    if (c->off.kind != NET_DL_REPLAY) {
        /* the member written out, then counted in the journal (a download that stops keeps it) */
        if (!zip_flush(&C.zip)) {
            client_drop(c, "its archive could not be written", e->path);
            return 0;
        }
        journal_write(c, C.cur_k + 1);
    }
    say("netdl: FILE_TRANSFER: Finished recieving %s (%s, SHA-256 checked)", e->path,
        e->wire == NET_WIRE_DEFLATE ? "deflated as the server's zip had it, inflated on the way" : "its own bytes");
    if (c->off.kind == NET_DL_REPLAY) {
        /* In the replays' folder (the page of the replays lists it), under the server's name of it, or that name and
           " (2)", " (3)"... when a replay of this machine has it already (the same track's own replays). */
        char dst[PATH_CAP], dir[PATH_CAP], stem[PATH_CAP], *dot;
        PlatStat st;
        int n;
        replay_dir(C.root, dir, sizeof(dir));
        base_of(e->path, stem, sizeof(stem));
        dot = strrchr(stem, '.');
        if (dot) *dot = 0;
        for (n = 1; n < 100; n++) {
            if (n == 1) snprintf(dst, sizeof(dst), "%s%s.Vcr", dir, stem);
            else snprintf(dst, sizeof(dst), "%s%s (%d).Vcr", dir, stem, n);
            if (plat_stat(dst, &st) != 0) break;
        }
        if (n < 100 && plat_rename(C.tmp, dst) == 0) {
            say("netdl: the server's replay kept as %s (SHA-256 checked): in the page of the replays", dst);
            C.replay_got = 1;
        } else {
            say("netdl: the server's replay could not be named in %s", dir);
            plat_remove(C.tmp);
        }
    }
    C.cur_k++;
    return 1;
}

/* The download moves on: the current file kept once all its bytes came (a file of nothing at once), then the item's
   next file, then its archive closed and named, then the next item (a new stream), then the end. */
static void client_advance(double now) {
    /* the archives first (arc_advance), then the items' files */
    if (C.acur < C.arcs_total && arc_advance(now, 0)) return;
    for (;;) {
        CItem *c = C.cur >= 0 && C.cur < NET_DL_IDS ? &C.it[C.cur] : 0;
        if (c && c->wanted && !c->refused && C.cur_k < c->nmiss) {
            if (!C.file_on && !client_file_open(c)) continue;
            if (C.off < c->e[c->miss[C.cur_k]].wsize) return;
            client_file_done(c);
            C.last_t = now;
            continue;
        }
        if (c && c->wanted && !c->refused && C.cur_k >= c->nmiss && c->nmiss > 0 && !c->done) {
            /* The item's last file kept: the stream acknowledged whole and stopped (the server ends it), the archive
               closed and named (the replay is a file of its own). */
            c->done = 1;
            if (C.stream) client_ack(now);
            client_stop_stream();
            if (c->off.kind != NET_DL_REPLAY) {
                if (!zip_end(&C.zip)) {
                    item_refuse(c, "its archive could not be finished", 0);
                    zip_abort();
                } else {
                    int deflated = 0, j;
                    for (j = 0; j < C.zip.n; j++) deflated += C.zip.e[j].method == NET_WIRE_DEFLATE;
                    plat_close(C.zip.fd);
                    C.zip.fd = -1;
                    free(C.zip.e);
                    free(C.zip.buf);
                    memset(&C.zip, 0, sizeof(C.zip));
                    C.zip.fd = -1;
                    client_zip_names(c);
                    plat_remove(C.done_path);
                    C.done_path[0] = 0;
                    if (plat_rename(C.zip_tmp, C.zip_final) == 0) {
                        size_t rl = strlen(C.root);
                        say("netdl: %s kept as %s (%d files, %d of them deflated as the server's zip had them)", c->off.name,
                            C.zip_final, c->nmiss, deflated);
                        g_added = 1;
                        /* (the session reads it first: its path under Mods) */
                        if (strncmp(C.zip_final, C.root, rl) == 0 && strncmp(C.zip_final + rl, "/Mods/", 6) == 0)
                            str_copy(c->zrel, sizeof(c->zrel), C.zip_final + rl + 6);
                        /* (its files that differ kept apart under Mods/Servers: the copy's note, srvcopy.h) */
                        if (c->differs && strchr(c->zrel, '/')) srvcopy_made(C.root, c->zrel, C.server, g_log);
                        /* (protocol 22: a part read above its archive's view for the session) */
                        if (c->chunk && c->zrel[0] && C.arc[c->carc].part && C.arc[c->carc].nparts < NET_DL_CHUNKS)
                            str_copy(C.arc[c->carc].part[C.arc[c->carc].nparts++], sizeof(C.arc[0].part[0]), c->zrel);
                    } else {
                        item_refuse(c, "its archive could not be named", 0);
                        plat_remove(C.zip_tmp);
                    }
                    C.zip_tmp[0] = 0;
                }
            }
        }
        if (c && c->refused) zip_abort();
        /* The next item. */
        do {
            C.cur++;
        } while (C.cur < NET_DL_IDS && !(C.it[C.cur].wanted && !C.it[C.cur].refused && C.it[C.cur].nmiss > 0));
        C.cur_k = 0;
        if (C.cur >= NET_DL_IDS) {
            char dir[PATH_CAP];
            snprintf(dir, sizeof(dir), "%s/Mods/Downloading", C.root);
            if (C.box_mods) plat_rmdir(dir);
            say("netdl: the downloads are over (%.1f MiB written, %.1f MiB of them received, in %.1f s)%s", (double)C.done_bytes / 1048576.0,
                (double)C.flow_bytes / 1048576.0, now - C.get_t0, g_added ? ": the archives mounted and the lists read again" : "");
            netflow_rx_close(&C.rx);
            C.stream = 0;
            C.state = NETDL_DONE;
            return;
        }
        C.last_t = now;
        client_item_begin(&C.it[C.cur]);
    }
}

void netdl_client_answer(int accept) {
    double now = (double)thread_now_us() * 1.0e-6;
    if (C.state != NETDL_ASK) return;
    if (!accept || C.box.no_room || C.box.not_own) {
        say("netdl: the download %s", !accept ? "refused by the player" : C.box.no_room ? "not made: not enough free space" : "not made: not the port's own folder");
        /* (protocol 21: the join needs the server's files; a replay's box alone refuses nothing) */
        if (C.box_mods) {
            int b;
            for (b = 0; b < C.box.items && C.box.kind[b] == NET_DL_REPLAY; b++) {
            }
            client_refuse("Joining needs the server's %.40s.", b < C.box.items ? C.box.name[b] : C.box.notes ? C.box.note[0] : "");
        }
        C.state = NETDL_DONE;
        return;
    }
    if (!C.rx.slot && !netflow_rx_open(&C.rx)) {
        say("netdl: the download not made: no memory for its stream");
        C.state = NETDL_DONE;
        return;
    }
    say("netdl: the download accepted by the player: %.1f MiB", (double)C.box.total / 1048576.0);
    C.state = NETDL_GET;
    C.cur = -1;
    C.cur_k = 0;
    C.acur = -1;
    C.zip.fd = -1;
    C.last_t = C.get_t0 = now;
    client_advance(now);
}

/* A segment of the stream: kept in the ring, then every segment in order written to the current file and hashed; a
   segment that is not the stream's next bytes of the list (another item, another file, another offset) refuses the
   item. */
void netdl_client_data(const NetFdata *d) {
    double now = (double)thread_now_us() * 1.0e-6;
    if ((C.state != NETDL_GET && C.state != NETDL_WAIT) || !C.stream || d->stream != C.stream || !C.rx.slot) return;
    netflow_rx_put(&C.rx, d, now);
    client_take(now);
}

/* The stream's segments in order: an archive's (its map, its pieces: arc_data; its FIFO's room checked first, else they
   wait in the ring), or an item's file's. */
static void client_take(double now) {
    NetFlowSlot s;
    const uint8_t *b;
    uint16_t stream = C.stream;
    while (C.stream && C.stream == stream && C.smode != NET_GET_FILES) {
        CArc *a = &C.arc[C.sarc];
        if (C.smode == NET_GET_PIECES) {
            uint64_t used;
            thread_mutex_lock(&C.wlock);
            used = a->fifo_w - a->fifo_r;
            thread_mutex_unlock(&C.wlock);
            if (!a->fifo || ARC_FIFO - used < NET_FD_CHUNK) return;
        }
        if (!netflow_rx_take(&C.rx, &s, &b)) return;
        if (!arc_data(a, &s, b)) {
            arc_refuse(a, a->state == CA_REFUSED ? a->why : "a segment out of the stream's order");
            client_stop_stream();
            C.smode = NET_GET_FILES;
            if (C.state == NETDL_WAIT) {
                if (!arc_maps_next()) client_check_ready();
            } else {
                client_advance(now);
            }
            return;
        }
        C.last_t = now;
        if (C.smode == NET_GET_FILES && C.state == NETDL_WAIT) {
            /* (the map done: the next archive's map, or the box once every plan is made) */
            if (!arc_maps_next()) client_check_ready();
            return;
        }
    }
    if (C.state != NETDL_GET) return;
    while (C.state == NETDL_GET && C.stream == stream && netflow_rx_take(&C.rx, &s, &b)) {
        CItem *c = C.cur >= 0 && C.cur < NET_DL_IDS ? &C.it[C.cur] : 0;
        const NetDlEntry *e;
        if (!c || c->refused || C.cur_k >= c->nmiss || !C.file_on) return;
        e = &c->e[c->miss[C.cur_k]];
        if (s.item != C.cur || s.file != c->miss[C.cur_k] || s.offset != C.off || C.off + s.len > e->wsize) {
            client_drop(c, "a segment out of the stream's order (another file, another offset, or past its size)", e->path);
            client_advance(now);
            return;
        }
        if (!(C.fd >= 0 ? plat_write(C.fd, b, s.len) == (int)s.len : zip_write(&C.zip, b, s.len))) {
            client_drop(c, "the file could not be written", e->path);
            client_advance(now);
            return;
        }
        /* checked as it comes (netwire.h): a deflated file inflated on the way, never past its announced size */
        if (!netwire_add(&C.wire, b, s.len)) {
            client_drop(c, C.wire.why, e->path);
            client_advance(now);
            return;
        }
        C.off += s.len;
        C.done_bytes += s.len;
        C.flow_bytes += s.len;
        C.last_t = now;
        if (C.off >= e->wsize) client_advance(now);
    }
}

void netdl_client_frame(double now, int racing) {
    int a;
    if (C.state == NETDL_WAIT) {
        uint64_t budget = racing ? (4u << 20) : (64u << 20);
        int idone;
        (void)budget;
        thread_mutex_lock(&C.wlock);
        idone = C.idone;
        thread_mutex_unlock(&C.wlock);
        /* the plans once this machine's archives are indexed (the indexer thread) */
        for (a = 0; a < C.arcs_total; a++) {
            CArc *x = &C.arc[a];
            if (x->state != CA_DIGEST) continue;
            C.t0 = now;
            if (!idone) break;
            if (!C.idx_said) {
                C.idx_said = 1;
                say("netdl: this machine's archives indexed: %d (%d read from the cache of the maps) in %.1f s", C.idx_n, C.idx_cached,
                    now - C.idx_t0);
            }
            arc_plan(x);
            client_check_ready();
        }
        if (C.stream && C.smode != NET_GET_FILES && (C.rx.fresh > 0 || now - C.rx.ack_t > 0.2)) client_ack(now);
        diff_pump();
    }
    if (C.state == NETDL_WAIT && now - C.t0 > 30.0 && !C.box_ready) {
        say("netdl: no answer from the server's files in 30 s: the join goes on without them");
        C.state = NETDL_DONE;
    }
    if (C.state != NETDL_GET) return;
    C.racing = racing;
    if (C.acur >= 0 && C.acur < C.arcs_total) {
        /* the archive written in its file's order: 64 MiB a frame (4 while this machine races) */
        uint64_t budget = racing ? (4u << 20) : (64u << 20);
        if (!arc_advance(now, budget)) client_advance(now);
        client_take(now);
    }
    if (C.rate_t <= 0) {
        C.rate_t = now;
        C.rate_mark = C.flow_bytes;
    } else if (now - C.rate_t >= 0.5) {
        /* the box's speed: the last half second's bytes, smoothed over about two seconds */
        double inst = (double)(C.flow_bytes - C.rate_mark) / (now - C.rate_t);
        C.rate = C.rate > 0 ? 0.75 * C.rate + 0.25 * inst : inst;
        C.rate_t = now;
        C.rate_mark = C.flow_bytes;
    }
    if (C.refeed_left > 0 && C.refeed_fd >= 0) client_refeed(now);
    /* The acknowledgement: once a frame while segments come, every 0.2 s else (the sender's window waits for it). */
    if (C.stream && (C.rx.fresh > 0 || now - C.rx.ack_t > 0.2)) client_ack(now);
    if (now - C.last_t > 60.0 && C.acur >= 0 && C.acur < C.arcs_total) {
        arc_refuse(&C.arc[C.acur], "no data for 60 s");
        client_stop_stream();
        C.last_t = now;
        client_advance(now);
    }
    if (now - C.last_t > 60.0) {
        CItem *c = C.cur >= 0 && C.cur < NET_DL_IDS ? &C.it[C.cur] : 0;
        if (c && C.cur_k < c->nmiss) client_drop(c, "no data for 60 s", c->e[c->miss[C.cur_k]].path);
        C.last_t = now;
        client_advance(now);
    }
}

int netdl_client_progress(char *file, size_t cap, float *share) {
    CItem *c;
    if (C.state == NETDL_GET && C.acur >= 0 && C.acur < C.arcs_total) {
        if (file && cap) str_copy(file, cap, C.arc[C.acur].name);
        if (share) *share = C.all_bytes ? (float)((double)__atomic_load_n(&C.done_bytes, __ATOMIC_RELAXED) / (double)C.all_bytes) : 0;
        return 1;
    }
    if (C.state != NETDL_GET || C.cur < 0 || C.cur >= NET_DL_IDS) return 0;
    c = &C.it[C.cur];
    if (file && cap) {
        file[0] = 0;
        if (C.cur_k < c->nmiss) base_of(c->e[c->miss[C.cur_k]].path, file, cap);
    }
    if (share) *share = C.all_bytes ? (float)((double)C.done_bytes / (double)C.all_bytes) : 0;
    return 1;
}

int netdl_client_speed(double *bytes_per_s, double *seconds_left) {
    uint64_t left;
    if (C.state != NETDL_GET || C.rate <= 0 || C.flow_bytes < 65536) return 0;
    {
        uint64_t done = __atomic_load_n(&C.done_bytes, __ATOMIC_RELAXED);
        left = C.all_bytes > done ? C.all_bytes - done : 0;
    }
    if (bytes_per_s) *bytes_per_s = C.rate;
    if (seconds_left) *seconds_left = (double)left / (C.rate > 1.0 ? C.rate : 1.0);
    return 1;
}

/* The verdict once the files are settled (protocol 21): a wanted archive not kept, a wanted item not whole here. */
static void client_verdict(void) {
    int a, k;
    if (C.verdict || C.state != NETDL_DONE) return;
    C.verdict = 1;
    if (C.refusal[0] || !C.total) return;
    if (!C.want_done) {
        client_refuse("The server's %.40s could not be downloaded.", C.it[0].off.name);
        return;
    }
    for (a = 0; a < C.arcs_total; a++)
        if (C.arc[a].announced && C.arc[a].wanted && C.arc[a].state != CA_DONE) {
            client_refuse("The server's %.40s could not be downloaded.", C.arc[a].name);
            return;
        }
    for (k = 0; k < C.total; k++) {
        const CItem *c = &C.it[k];
        if (!c->wanted || c->off.kind == NET_DL_REPLAY) continue;
        if (c->refused || !c->credit || (c->nmiss > 0 && !c->done)) {
            client_refuse("The server's %.40s could not be downloaded.", item_where(k));
            return;
        }
    }
    /* protocol 22: an archive read as the server's needs its directory compared and every part of its differences */
    for (a = 0; a < C.arcs_total; a++)
        if (C.arc[a].announced && C.arc[a].diff && C.arc[a].state != CA_PLANNED) {
            client_refuse("%.32s differs from the server's, which cannot send it whole.", C.arc[a].name);
            return;
        }
    for (k = NET_DL_CHUNK0; k < NET_DL_CHUNK0 + C.chunks; k++) {
        const CItem *c = &C.it[k];
        if (!c->chunk || !c->wanted) continue;
        if (c->refused || !c->credit || (c->nmiss > 0 && !c->done)) {
            client_refuse("The server's %.40s could not be downloaded.", c->off.name);
            return;
        }
    }
}

int netdl_client_refusal(char *why, size_t cap) {
    client_verdict();
    if (why && cap) str_copy(why, cap, C.refusal);
    return C.refusal[0] != 0;
}

int netdl_client_session(char *paths, size_t each, int cap, ModfsView *views, int vcap, int *nviews) {
    int order[NET_DL_ARCS], m = 0, n = 0, a, k, i, rfm = -1;
    if (nviews) *nviews = 0;
    if (C.state != NETDL_DONE || netdl_client_refusal(0, 0)) return 0;
    for (k = 0; k < C.total; k++)
        if (C.it[k].off.kind == NET_DL_RFM) rfm = k;
    for (a = 0; a < C.arcs_total; a++) {
        const CArc *x = &C.arc[a];
        if (x->announced && x->rel[0] && (x->same || (x->wanted && x->state == CA_DONE) || (x->diff && x->state == CA_PLANNED))) order[m++] = a;
    }
    /* the server's order: the series' archive last (read where two have a file, as the server reads it first), the
       others by their names (the last in alphabetical order read, as the server's own rule) */
    for (i = 1; i < m; i++) {
        int v = order[i], j = i;
        int rv = rfm >= 0 && ((C.arc[v].amask >> rfm) & 1);
        while (j > 0) {
            int u = order[j - 1], ru = rfm >= 0 && ((C.arc[u].amask >> rfm) & 1);
            if (ru < rv || (ru == rv && name_fs_cmp(C.arc[u].name, C.arc[v].name) <= 0)) break;
            order[j] = u;
            j--;
        }
        order[j] = v;
    }
    for (i = 0; i < m && n < cap; i++) {
        const CArc *x = &C.arc[order[i]];
        str_copy(paths + (size_t)n++ * each, each, x->rel);
        /* protocol 22: this machine's archive of that name read as the server's (modfs.h's view: its members the same as
           the server's kept, its others under GameData and rFm hidden), its parts right after it (the server's members
           that differed or were missing here), one group in the session's order */
        if (x->diff && views && nviews && *nviews < vcap) {
            ModfsView *v = &views[(*nviews)++];
            int p;
            memset(v, 0, sizeof(*v));
            str_copy(v->rel, sizeof(v->rel), x->rel);
            v->parts_first = n;
            for (p = 0; p < x->nparts && n < cap; p++) str_copy(paths + (size_t)n++ * each, each, x->part[p]);
            v->parts_n = n - v->parts_first;
            v->keep = x->keep;
            v->nkeep = x->nkeep;
            v->sum = x->keep_sum;
        }
    }
    /* then the items' archives (the files that differed here or were missing: the server's, read above all) */
    for (k = 0; k < C.total && n < cap; k++) {
        int dup = 0;
        if (!C.it[k].zrel[0] || C.it[k].chunk) continue;
        for (i = 0; i < n && !dup; i++) dup = strcmp(paths + (size_t)i * each, C.it[k].zrel) == 0;
        if (!dup) str_copy(paths + (size_t)n++ * each, each, C.it[k].zrel);
    }
    return n;
}

/* ---- protocol 22, a migrated host (docs/MULTIPLAYER.md, "Same name, other content") ----
   This machine joined a session whose server's archive differed from its own of that name: the session reads its own
   archive as the server's (the view) with the parts kept apart. Hosting that session after a migration (net.c: the
   client's state stays), it serves the same: the old server's fingerprint and directory, each member from the part or
   from its own archive that has it the same (host_dir_make). */
static const CArc *view_arc(int v) {
    const CArc *x = v >= 0 && v < NET_DL_ARCS ? &C.arc[v] : 0;
    return x && x->diff && x->state == CA_PLANNED && x->dir ? x : 0;
}

static int view_of_file(const char *file, int own_only) {
    char full[PATH_CAP];
    int a, p;
    for (a = 0; a < NET_DL_ARCS; a++) {
        const CArc *x = view_arc(a);
        if (!x) continue;
        snprintf(full, sizeof(full), "%s/Mods/%s", C.root, x->name);
        if (strcasecmp(full, file) == 0) return a;
        for (p = 0; p < x->nparts && !own_only; p++) {
            snprintf(full, sizeof(full), "%s/Mods/%s", C.root, x->part[p]);
            if (strcasecmp(full, file) == 0) return a;
        }
    }
    return -1;
}

static void view_names(int v, char *name, size_t ncap, char *file, size_t fcap) {
    const CArc *x = view_arc(v);
    if (!x) return;
    str_copy(name, ncap, x->name);
    snprintf(file, fcap, "%s/Mods/%s", C.root, x->name);
}

static int view_dir(int v, uint64_t *size, uint8_t cdsha[32], const uint8_t **dir, size_t *dir_n) {
    const CArc *x = view_arc(v);
    if (!x) return 0;
    *size = x->size;
    memcpy(cdsha, x->cdsha, 32);
    *dir = x->dir;
    *dir_n = x->dirlen;
    return 1;
}

static int view_parts(int v, char (*files)[PATH_CAP], int cap) {
    const CArc *x = view_arc(v);
    int p, n = 0;
    for (p = 0; x && p < x->nparts && n < cap; p++) snprintf(files[n++], PATH_CAP, "%s/Mods/%s", C.root, x->part[p]);
    return n;
}

int netdl_client_added(void) {
    int a = g_added && C.state != NETDL_WAIT && C.state != NETDL_ASK && C.state != NETDL_GET;
    if (a) g_added = 0;
    return a;
}

int netdl_client_ask_replay(void) {
    NetFiles f;
    int k;
    if (C.state != NETDL_DONE && C.state != NETDL_IDLE) return 0;
    if (!C.send) {
        say("netdl: the server's replay not asked: no session with a server");
        return 0;
    }
    /* the join's items are over: only the replay is asked now (its box lists it alone); an archive read as the server's
       (protocol 22) keeps its directory and parts: a migrated host serves the session's view of it (view_dir) */
    for (k = 0; k < NET_DL_IDS; k++) citem_free(&C.it[k]);
    C.chunks = 0;
    for (k = 0; k < NET_DL_ARCS; k++)
        if (!(C.arc[k].diff && C.arc[k].state == CA_PLANNED)) arc_free(&C.arc[k]);
    C.arcs_total = C.arcs_got = 0;
    C.offers_done = 1;
    C.acur = 0;
    C.smode = NET_GET_FILES;
    C.it[REPLAY_ITEM].wanted = 1;
    C.it[REPLAY_ITEM].off.kind = NET_DL_REPLAY;
    C.replay_got = 0;
    C.all_bytes = C.done_bytes = 0;
    C.state = NETDL_WAIT;
    C.t0 = (double)thread_now_us() * 1.0e-6;
    C.box_ready = 0;
    memset(&f, 0, sizeof(f));
    f.kind = NET_FL_WANT;
    f.want[0] = REPLAY_ITEM;
    f.count = 1;
    client_send(&f);
    say("netdl: the server's replay asked (Request Replay)");
    return 1;
}

int netdl_client_replay_got(void) {
    int g = C.replay_got && C.state == NETDL_DONE;
    if (g) C.replay_got = 0;
    return g;
}
