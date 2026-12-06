/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "texcache.h"

#include "image.h"
#include "mas.h"
#include "plat.h"

#include <strings.h>
#include <zlib.h>

/* See texcache.h. Files of ux0:data/rfvita/cache/textures/:
   - index.bin: every file looked into (path, size and dates as its folder's listing gave them) and, for each large
     texture found in it, where it is in the file, its sides before and after the cap and the state of its entry;
   - XX/<16 hex>.tex: an entry; the name is a hash of the entry's key, the key itself is in the entry's header and
     is compared whole when the entry is read;
   - wanted.txt: textures a load met that the index does not know, one a line, looked into at the next start.
   Nothing here is trusted: an entry that does not hold together (header, sizes, CRC of the texels) is ignored, the
   load reads the game's file as before and the entry is made again at the next start. */

/* A file smaller than this is not worth an entry: the load reads it whole and caps it in memory. */
#define TC_MIN_BYTES (128u << 10)
#define TC_WORKERS 3
#define TC_SLICE (256u << 10)
/* The index is written again every so often while converting: what a power cut loses. */
#define TC_SAVE_US 10000000ull
/* Room left on the card beside the estimate before a conversion starts, and under which it stops. */
#define TC_SPACE_MARGIN (64ull << 20)
#define TC_SPACE_STOP (16ull << 20)

enum { TJ_PENDING, TJ_DONE, TJ_FAILED };
enum { TT_DDS = 1, TT_PIC = 2 };
#define TC_MAS 1u
#define TC_OUTSIDE 2u /* not under GameData\Vehicles: a load asked for it (wanted.txt) */

typedef struct TcCont {
    uint32_t path; /* offset in the strings */
    uint32_t flags;
    FsStamp st;
} TcCont;

typedef struct TcJob {
    uint32_t cont, member; /* member: offset in the strings, "" for a loose file */
    uint32_t offset, stored, unpacked; /* the member in its archive (a loose file: 0, its size, its size) */
    uint32_t cut_off;    /* DDS: the first byte kept */
    uint32_t raw_bytes;  /* the entry's texels or DDS bytes */
    uint32_t file_bytes; /* the entry's file once written */
    uint32_t key;        /* the colour key the texels were made with (pictures) */
    uint16_t w, h, ow, oh;
    uint8_t type, raw, state, mips;
} TcJob;

typedef struct Idx {
    TcCont *cont;
    TcJob *job;
    char *str;
    int ncont, ccap, njob, jcap;
    uint32_t strn, strcap;
} Idx;

/* The index is whole only while the game starts (and for the test that checks the entries). What a load needs of it
   stays: one record a texture, found by the hash of its path, member and colour key, without the paths themselves
   (5 000 textures: 270 KiB instead of 1 MiB). The entry read is then checked against the path the load asked for,
   which its header holds. */
typedef struct LdJob {
    uint64_t hash;
    uint64_t src_size, src_mtime;
    uint32_t offset, unpacked, raw_bytes, file_bytes, key;
    uint16_t ow, oh;
    uint8_t type, state;
} LdJob;

static Idx g_ix;
static LdJob *g_lj;
static int g_lj_n;
static char g_root[PATH_CAP], g_dir[PATH_CAP], g_vehicles[PATH_CAP];
static int g_cap, g_use, g_ready;
static int *g_slot, g_slot_cap; /* job index + 1 by the hash of (path, member, key), while the index is whole */

/* ---- the files the catalogue's scan saw ---- */
typedef struct ScanFile {
    uint32_t path;
    uint32_t mas;
    FsStamp st;
} ScanFile;
static ScanFile *g_scan;
static int g_scan_n, g_scan_cap, g_scan_closed;
static char *g_scan_str;
static uint32_t g_scan_strn, g_scan_strcap;

/* ---- the loads' counts ---- */
static struct {
    unsigned hits, wholes, capped, models, bad;
    uint64_t hit_file, hit_raw, hit_us, whole_bytes, whole_us, model_us, last_us;
} g_ld;
static uint64_t g_noted[64];
static int g_noted_n;

static int ends_ci(const char *s, const char *ext) {
    size_t n = strlen(s), m = strlen(ext);
    return n >= m && strcasecmp(s + n - m, ext) == 0;
}

static int tex_ext(const char *name) {
    return ends_ci(name, ".dds") || ends_ci(name, ".tga") || ends_ci(name, ".bmp");
}

static const char *base_of(const char *path) {
    const char *b = path, *p;
    for (p = path; *p; p++) {
        if (*p == '/' || *p == '\\') b = p + 1;
    }
    return b;
}

/* Paths are compared without case and with either separator: the scan and a car's window do not write them alike. */
static int norm_ch(int c) {
    if (c == '\\') return '/';
    return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}

static uint64_t hash_norm(uint64_t h, const char *s) {
    while (*s) {
        h ^= (uint64_t)(unsigned char)norm_ch((unsigned char)*s++);
        h *= 1099511628211ull;
    }
    h ^= 0x1FFu;
    h *= 1099511628211ull;
    return h;
}

static uint64_t hash_u64(uint64_t h, uint64_t v) {
    int i;
    for (i = 0; i < 8; i++) {
        h ^= (v >> (i * 8)) & 0xFFu;
        h *= 1099511628211ull;
    }
    return h;
}

static int norm_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (norm_ch((unsigned char)*a) != norm_ch((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static uint32_t pool_add(char **buf, uint32_t *n, uint32_t *cap, const char *s) {
    uint32_t len = (uint32_t)strlen(s) + 1, at = *n;
    if (*n + len > *cap) {
        uint32_t grow = *cap ? *cap * 2 : 4096;
        while (grow < *n + len) grow *= 2;
        *buf = xrealloc(*buf, grow);
        *cap = grow;
    }
    memcpy(*buf + *n, s, len);
    *n += len;
    return at;
}

static int cont_add(Idx *ix, const char *path, const FsStamp *st, unsigned flags) {
    TcCont *c;
    if (ix->ncont >= ix->ccap) {
        ix->ccap = ix->ccap ? ix->ccap * 2 : 256;
        ix->cont = xrealloc(ix->cont, (size_t)ix->ccap * sizeof(TcCont));
    }
    c = &ix->cont[ix->ncont];
    memset(c, 0, sizeof(*c));
    c->path = pool_add(&ix->str, &ix->strn, &ix->strcap, path);
    c->flags = flags;
    c->st = *st;
    return ix->ncont++;
}

static TcJob *job_add(Idx *ix) {
    if (ix->njob >= ix->jcap) {
        ix->jcap = ix->jcap ? ix->jcap * 2 : 512;
        ix->job = xrealloc(ix->job, (size_t)ix->jcap * sizeof(TcJob));
    }
    memset(&ix->job[ix->njob], 0, sizeof(TcJob));
    return &ix->job[ix->njob++];
}

static void idx_free(Idx *ix) {
    free(ix->cont);
    free(ix->job);
    free(ix->str);
    memset(ix, 0, sizeof(*ix));
}

static uint64_t job_hash(const char *path, const char *member, uint32_t key) {
    uint64_t h = 14695981039346656037ull;
    h = hash_norm(h, path);
    h = hash_norm(h, member);
    return hash_u64(h, key);
}

static void slot_put(int j) {
    const TcJob *job = &g_ix.job[j];
    uint64_t h = job_hash(g_ix.str + g_ix.cont[job->cont].path, g_ix.str + job->member, job->key);
    unsigned at = (unsigned)h & (unsigned)(g_slot_cap - 1);
    while (g_slot[at]) at = (at + 1) & (unsigned)(g_slot_cap - 1);
    g_slot[at] = j + 1;
}

static void slots_build(void) {
    int j, cap = 256;
    while (cap < g_ix.njob * 2 + 16) cap *= 2;
    free(g_slot);
    g_slot = xmalloc((size_t)cap * sizeof(int));
    memset(g_slot, 0, (size_t)cap * sizeof(int));
    g_slot_cap = cap;
    for (j = 0; j < g_ix.njob; j++) slot_put(j);
}

static int job_find(const char *path, const char *member, uint32_t key) {
    unsigned at;
    if (!g_slot) return -1;
    at = (unsigned)job_hash(path, member, key) & (unsigned)(g_slot_cap - 1);
    while (g_slot[at]) {
        const TcJob *job = &g_ix.job[g_slot[at] - 1];
        if (job->key == key && norm_eq(g_ix.str + job->member, member) && norm_eq(g_ix.str + g_ix.cont[job->cont].path, path))
            return g_slot[at] - 1;
        at = (at + 1) & (unsigned)(g_slot_cap - 1);
    }
    return -1;
}

/* A job joins the index (the table grows with it). */
static void job_added(void) {
    if (!g_slot || g_ix.njob * 2 + 16 > g_slot_cap) slots_build();
    else slot_put(g_ix.njob - 1);
}

/* ---- an entry's key, name and header ---- */

#define TC_HEAD 76u

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The header of an entry (TC_HEAD bytes, then the path and the member's name): everything the key is made of, then
   the sizes and the CRC of the texels. The payload's fields (56..71) are left to the caller. */
static size_t head_make(const LdJob *lj, const char *path, const char *member, uint8_t *out, size_t cap) {
    size_t pn = strlen(path), mn = strlen(member), i;
    if (TC_HEAD + pn + mn > cap) return 0;
    memset(out, 0, TC_HEAD);
    memcpy(out, "RFVTEX1", 8);
    put32(out + 8, TEXCACHE_VERSION);
    put32(out + 12, lj->type);
    put32(out + 16, (uint32_t)g_cap);
    put32(out + 20, lj->ow);
    put32(out + 24, lj->oh);
    put32(out + 28, lj->key);
    put64(out + 32, lj->src_size);
    put64(out + 40, lj->src_mtime);
    put32(out + 48, lj->offset);
    put32(out + 52, lj->unpacked);
    out[72] = (uint8_t)pn;
    out[73] = (uint8_t)(pn >> 8);
    out[74] = (uint8_t)mn;
    out[75] = (uint8_t)(mn >> 8);
    for (i = 0; i < pn; i++) out[TC_HEAD + i] = (uint8_t)norm_ch((unsigned char)path[i]);
    for (i = 0; i < mn; i++) out[TC_HEAD + pn + i] = (uint8_t)norm_ch((unsigned char)member[i]);
    return TC_HEAD + pn + mn;
}

/* The entry's file: named by a hash of its header's key. */
static void head_path(const uint8_t *head, size_t n, char *out, size_t cap) {
    uint64_t h = 14695981039346656037ull;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= head[i];
        h *= 1099511628211ull;
    }
    snprintf(out, cap, "%s/%02x/%08x%08x.tex", g_dir, (unsigned)(h >> 56), (unsigned)(h >> 32), (unsigned)h);
}

static void lj_of(const Idx *ix, const TcJob *job, LdJob *lj) {
    const TcCont *c = &ix->cont[job->cont];
    memset(lj, 0, sizeof(*lj));
    lj->hash = job_hash(ix->str + c->path, ix->str + job->member, job->key);
    lj->src_size = c->st.size;
    lj->src_mtime = c->st.mtime;
    lj->offset = job->offset;
    lj->unpacked = job->unpacked;
    lj->raw_bytes = job->raw_bytes;
    lj->file_bytes = job->file_bytes;
    lj->key = job->key;
    lj->ow = job->ow;
    lj->oh = job->oh;
    lj->type = job->type;
    lj->state = job->state;
}

static size_t entry_head(const Idx *ix, const TcJob *job, uint8_t *out, size_t cap) {
    LdJob lj;
    lj_of(ix, job, &lj);
    return head_make(&lj, ix->str + ix->cont[job->cont].path, ix->str + job->member, out, cap);
}

static void entry_path(const Idx *ix, const TcJob *job, char *out, size_t cap) {
    uint8_t head[TC_HEAD + 600];
    head_path(head, entry_head(ix, job, head, sizeof(head)), out, cap);
}

static int lj_cmp(const void *a, const void *b) {
    uint64_t x = ((const LdJob *)a)->hash, y = ((const LdJob *)b)->hash;
    return x < y ? -1 : x > y;
}

/* The loads' table from the whole index, which is then let go. */
static void lj_build(void) {
    int j;
    free(g_lj);
    g_lj = xmalloc((size_t)(g_ix.njob + 1) * sizeof(LdJob));
    g_lj_n = g_ix.njob;
    for (j = 0; j < g_ix.njob; j++) lj_of(&g_ix, &g_ix.job[j], &g_lj[j]);
    qsort(g_lj, (size_t)g_lj_n, sizeof(LdJob), lj_cmp);
    idx_free(&g_ix);
    free(g_slot);
    g_slot = 0;
    g_slot_cap = 0;
}

static LdJob *lj_find(const char *path, const char *member, uint32_t key) {
    uint64_t h = job_hash(path, member, key);
    int lo = 0, hi = g_lj_n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g_lj[mid].hash == h) return g_lj[mid].key == key ? &g_lj[mid] : 0;
        if (g_lj[mid].hash < h) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

/* ---- the index file ---- */

static void index_path(char *out, size_t cap) {
    snprintf(out, cap, "%s/index.bin", g_dir);
}

static int index_parse(const uint8_t *data, size_t size, Idx *ix) {
    uint32_t nc, nj, sn;
    size_t need;
    memset(ix, 0, sizeof(*ix));
    if (size < 44 || memcmp(data, "RFVTIDX1", 8) != 0) return 0;
    if (get32(data + 8) != TEXCACHE_VERSION || get32(data + 12) != (uint32_t)g_cap) return 0;
    nc = get32(data + 16);
    nj = get32(data + 20);
    sn = get32(data + 24);
    if (get32(data + 28) != sizeof(TcCont) || get32(data + 32) != sizeof(TcJob)) return 0;
    need = 40 + (size_t)nc * sizeof(TcCont) + (size_t)nj * sizeof(TcJob) + sn + 4;
    if (need != size || nc > 1000000u || nj > 1000000u) return 0;
    if (get32(data + size - 4) != (uint32_t)crc32(crc32(0L, Z_NULL, 0), data, (uInt)(size - 4))) return 0;
    ix->cont = xmalloc((size_t)(nc ? nc : 1) * sizeof(TcCont));
    ix->job = xmalloc((size_t)(nj ? nj : 1) * sizeof(TcJob));
    ix->str = xmalloc(sn ? sn : 1);
    memcpy(ix->cont, data + 40, (size_t)nc * sizeof(TcCont));
    memcpy(ix->job, data + 40 + (size_t)nc * sizeof(TcCont), (size_t)nj * sizeof(TcJob));
    memcpy(ix->str, data + 40 + (size_t)nc * sizeof(TcCont) + (size_t)nj * sizeof(TcJob), sn);
    ix->ncont = ix->ccap = (int)nc;
    ix->njob = ix->jcap = (int)nj;
    ix->strn = ix->strcap = sn;
    {
        /* Offsets and indices that point outside would be followed blindly. */
        uint32_t i;
        int ok = sn > 0 && ix->str[sn - 1] == 0;
        for (i = 0; ok && i < nc; i++) ok = ix->cont[i].path < sn;
        for (i = 0; ok && i < nj; i++) ok = ix->job[i].cont < nc && ix->job[i].member < sn;
        if (!ok && (nc || nj)) {
            idx_free(ix);
            return 0;
        }
    }
    return 1;
}

/* 1 when an index of this version and cap was read. A write cut short between the old file's removal and the new
   one's renaming leaves index.bin.tmp alone: it is then the index. */
static int index_load(Idx *ix) {
    char path[240], tmp[248];
    uint8_t *data = 0;
    size_t size = 0;
    int ok;
    index_path(path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    ok = read_file(path, &data, &size) && index_parse(data, size, ix);
    free(data);
    if (!ok) {
        data = 0;
        ok = read_file(tmp, &data, &size) && index_parse(data, size, ix);
        free(data);
    }
    return ok;
}

static int index_save(void) {
    char path[240];
    size_t size = 40 + (size_t)g_ix.ncont * sizeof(TcCont) + (size_t)g_ix.njob * sizeof(TcJob) + g_ix.strn + 4;
    uint8_t *out = malloc(size), *p;
    int ok;
    if (!out) return 0;
    memset(out, 0, 40);
    memcpy(out, "RFVTIDX1", 8);
    put32(out + 8, TEXCACHE_VERSION);
    put32(out + 12, (uint32_t)g_cap);
    put32(out + 16, (uint32_t)g_ix.ncont);
    put32(out + 20, (uint32_t)g_ix.njob);
    put32(out + 24, g_ix.strn);
    put32(out + 28, (uint32_t)sizeof(TcCont));
    put32(out + 32, (uint32_t)sizeof(TcJob));
    p = out + 40;
    memcpy(p, g_ix.cont, (size_t)g_ix.ncont * sizeof(TcCont));
    p += (size_t)g_ix.ncont * sizeof(TcCont);
    memcpy(p, g_ix.job, (size_t)g_ix.njob * sizeof(TcJob));
    p += (size_t)g_ix.njob * sizeof(TcJob);
    memcpy(p, g_ix.str, g_ix.strn);
    p += g_ix.strn;
    put32(p, (uint32_t)crc32(crc32(0L, Z_NULL, 0), out, (uInt)(size - 4)));
    index_path(path, sizeof(path));
    ok = write_file(path, out, size);
    free(out);
    return ok;
}

/* Every entry file is removed (no index to tell which ones are still good). Returns how many. */
static int wipe_entries(void) {
    int b, removed = 0;
    for (b = 0; b < 256; b++) {
        char dir[PATH_CAP], *names = 0;
        const char *p;
        int n, i;
        snprintf(dir, sizeof(dir), "%s/%02x", g_dir, b);
        n = dir_list(dir, &names);
        for (i = 0, p = names; i < n; i++, p += strlen(p) + 1) {
            char file[PATH_CAP];
            if (p[0] == '.') continue;
            snprintf(file, sizeof(file), "%s/%s", dir, p);
            removed += fs_remove(file);
        }
        free(names);
    }
    return removed;
}

/* ---- set-up and the scan's files ---- */

void texcache_setup(const char *root, int cap, int use_cache) {
    str_copy(g_root, sizeof(g_root), root ? root : "");
    /* In the port's own folder for that game folder (plat_own_root: the game folder itself on the Vita). */
    snprintf(g_dir, sizeof(g_dir), "%s/cache/textures", plat_own_root(g_root));
    snprintf(g_vehicles, sizeof(g_vehicles), "%s/GameData/Vehicles/", g_root);
    g_cap = cap > 0 ? cap : 0;
    g_use = use_cache && g_cap > 0;
}

int texcache_cap(void) {
    return g_cap;
}

static uint64_t g_test_free;

void texcache_test_free(uint64_t bytes) {
    g_test_free = bytes;
}

void texcache_scan_begin(void) {
    if (g_scan_closed) return;
    g_scan_n = 0;
    g_scan_strn = 0;
}

void texcache_scan_file(const char *path, const char *name, const FsStamp *st) {
    int mas;
    if (g_scan_closed || !path || !name || !st) return;
    mas = ends_ci(name, ".mas");
    if (!mas && !(tex_ext(name) && st->size >= TC_MIN_BYTES)) return;
    if (g_scan_n >= g_scan_cap) {
        g_scan_cap = g_scan_cap ? g_scan_cap * 2 : 1024;
        g_scan = xrealloc(g_scan, (size_t)g_scan_cap * sizeof(ScanFile));
    }
    g_scan[g_scan_n].path = pool_add(&g_scan_str, &g_scan_strn, &g_scan_strcap, path);
    g_scan[g_scan_n].mas = (uint32_t)mas;
    g_scan[g_scan_n].st = *st;
    g_scan_n++;
}

static void scan_free(void) {
    free(g_scan);
    free(g_scan_str);
    g_scan = 0;
    g_scan_str = 0;
    g_scan_n = g_scan_cap = 0;
    g_scan_strn = g_scan_strcap = 0;
    g_scan_closed = 1;
}

/* ---- looking into a file: its large textures ---- */

/* What the cap makes of a texture, from its first bytes and whole size: 1 and the job's fields when the load would
   cut it (the same tests as the load's: image_dds_cut, image_decode_level). */
static int classify(const char *name, const uint8_t *head, size_t got, size_t full, TcJob *job) {
    int w = 0, h = 0, mips = 0, k;
    size_t off = 0;
    if (got >= 128 && image_dds_format(head, full) != DDS_NONE) {
        if (get32(head + 112) & 0x200u) return 0; /* a cube map: read by its own loader, never capped */
        if (!image_dds_size(head, full, &w, &h) || w > 65535 || h > 65535) return 0;
        job->w = (uint16_t)w;
        job->h = (uint16_t)h;
        if (!image_dds_cut_plan(head, full, 0, g_cap, &off, &w, &h, &mips)) return 0;
        job->type = TT_DDS;
        job->ow = (uint16_t)w;
        job->oh = (uint16_t)h;
        job->mips = (uint8_t)(mips > 255 ? 255 : mips);
        job->cut_off = (uint32_t)off;
        job->raw_bytes = (uint32_t)(128 + full - off);
        return 1;
    }
    if (got < 54 || (got >= 4 && memcmp(head, "DDS ", 4) == 0)) return 0;
    k = image_cap_levels(name, head, full, g_cap, &w, &h);
    if (k <= 0) return 0;
    job->type = TT_PIC;
    job->w = (uint16_t)(w << k);
    job->h = (uint16_t)(h << k);
    job->ow = (uint16_t)w;
    job->oh = (uint16_t)h;
    job->raw_bytes = (uint32_t)w * (uint32_t)h * 4u;
    return 1;
}

static int probe(const char *path, const FsStamp *st, unsigned flags) {
    int c = cont_add(&g_ix, path, st, flags), found = 0;
    uint8_t head[128];
    if (flags & TC_MAS) {
        MasIndex ix;
        int i;
        if (!mas_index_open(&ix, path)) return 0;
        for (i = 0; i < ix.count; i++) {
            const MasEntry *e = &ix.entries[i];
            size_t got = 0, full = 0;
            TcJob job;
            if (e->unpacked < TC_MIN_BYTES || !tex_ext(e->name) || mas_index_entry(&ix, e->name) != e) continue;
            if (!mas_index_peek(&ix, e->name, head, sizeof(head), &got, &full)) continue;
            memset(&job, 0, sizeof(job));
            if (!classify(e->name, head, got, e->unpacked, &job)) continue;
            job.cont = (uint32_t)c;
            job.member = pool_add(&g_ix.str, &g_ix.strn, &g_ix.strcap, e->name);
            job.offset = e->offset;
            job.stored = e->size;
            job.unpacked = e->unpacked;
            job.raw = e->raw;
            *job_add(&g_ix) = job;
            job_added();
            found++;
        }
        mas_index_free(&ix);
    } else {
        int fh = fs_open(path);
        TcJob job;
        memset(&job, 0, sizeof(job));
        if (fh && st->size >= 128 && st->size < 0xFFFFFFFFull && fs_pread(fh, head, sizeof(head), 0) &&
            classify(base_of(path), head, sizeof(head), (size_t)st->size, &job)) {
            job.cont = (uint32_t)c;
            job.member = pool_add(&g_ix.str, &g_ix.strn, &g_ix.strcap, "");
            job.stored = job.unpacked = (uint32_t)st->size;
            job.raw = 1;
            *job_add(&g_ix) = job;
            job_added();
            found = 1;
        }
        fs_close(fh);
    }
    return found;
}

/* ---- converting (worker threads) ---- */

typedef struct Conv {
    int *todo;
    int total;
    int next, done, failed, stop; /* atomics */
    uint64_t read_bytes, written_bytes, raw_bytes;
    ThreadSema pic_lock, dir_lock;
    uint8_t dir_made[256];
} Conv;
static Conv g_cv;

typedef struct Worker {
    Thread th;
    int fh;
    int cont; /* the container fh is open on */
    uint8_t *slice, *scratch;
} Worker;

static void add64(uint64_t *v, uint64_t n) {
    __atomic_add_fetch(v, n, __ATOMIC_RELAXED);
}

/* Of a zlib member's unpacked bytes: the first head_n into head, and those from `from` to the end (n of them, by
   the directory's size) into out. The bytes before `from` are inflated and dropped: they are never held. 1 only when
   the member unpacks to exactly from + n bytes. */
static int inflate_part(Worker *wk, const TcJob *job, uint8_t *head, size_t head_n, size_t from, uint8_t *out, size_t n) {
    z_stream z;
    size_t produced = 0;
    uint32_t fed = 0;
    int rc = Z_OK, ok = 0, guard = 0;
    memset(&z, 0, sizeof(z));
    if (inflateInit(&z) != Z_OK) return 0;
    for (;;) {
        uint8_t *target;
        size_t room, got;
        uint8_t over;
        if (z.avail_in == 0 && fed < job->stored) {
            uint32_t m = job->stored - fed < TC_SLICE ? job->stored - fed : TC_SLICE;
            if (!fs_pread(wk->fh, wk->slice, m, (uint64_t)job->offset + fed)) break;
            add64(&g_cv.read_bytes, m);
            fed += m;
            z.next_in = wk->slice;
            z.avail_in = m;
        }
        if (produced < from) {
            target = wk->scratch;
            room = from - produced < 65536u ? from - produced : 65536u;
        } else if (produced < from + n) {
            target = out + (produced - from);
            room = from + n - produced;
        } else {
            /* Everything expected is there: the member must end here. */
            target = &over;
            room = 1;
        }
        z.next_out = target;
        z.avail_out = (uInt)room;
        rc = inflate(&z, Z_NO_FLUSH);
        got = room - z.avail_out;
        if (target == &over && got) break;
        if (target == wk->scratch && produced < head_n) {
            size_t m = head_n - produced < got ? head_n - produced : got;
            memcpy(head + produced, wk->scratch, m);
        }
        produced += got;
        if (rc == Z_STREAM_END) {
            ok = produced == from + n;
            break;
        }
        if (rc == Z_BUF_ERROR) {
            if ((z.avail_in == 0 && fed >= job->stored) || ++guard > 4) break;
            continue;
        }
        if (rc != Z_OK) break;
        guard = 0;
    }
    inflateEnd(&z);
    return ok;
}

static int convert(Worker *wk, int j) {
    TcJob *job = &g_ix.job[j];
    const char *path = g_ix.str + g_ix.cont[job->cont].path, *member = g_ix.str + job->member;
    uint8_t *raw = 0, *out = 0, headbuf[TC_HEAD + 600];
    size_t raw_n = 0, head_n, stored_n;
    uLongf zn;
    char file[PATH_CAP];
    int flags = 0, ok = 0;
    if (wk->cont != (int)job->cont) {
        fs_close(wk->fh);
        wk->fh = fs_open(path);
        wk->cont = (int)job->cont;
    }
    if (!wk->fh) return 0;
    if (job->type == TT_DDS) {
        uint8_t head[128];
        size_t off = 0, tail = (size_t)job->raw_bytes - 128;
        int w = 0, h = 0, mips = 0;
        raw_n = job->raw_bytes;
        raw = malloc(raw_n);
        if (!raw) return 0;
        if (job->raw) {
            /* A loose file, or a member stored as is: the header and the levels kept are read, nothing else. */
            ok = fs_pread(wk->fh, head, 128, job->offset) && fs_pread(wk->fh, raw + 128, tail, (uint64_t)job->offset + job->cut_off);
            if (ok) add64(&g_cv.read_bytes, 128 + tail);
        } else {
            ok = inflate_part(wk, job, head, 128, job->cut_off, raw + 128, tail);
        }
        /* The file is still the one the index looked into: the same cut. */
        ok = ok && image_dds_cut_plan(head, job->unpacked, 0, g_cap, &off, &w, &h, &mips) && off == job->cut_off && w == job->ow && h == job->oh;
        if (ok) {
            memcpy(raw, head, 128);
            image_dds_cut_head(raw, w, h, mips);
        }
    } else {
        uint8_t *src = malloc((size_t)job->unpacked + 1);
        Image img;
        memset(&img, 0, sizeof(img));
        if (!src) return 0;
        if (job->raw) {
            ok = fs_pread(wk->fh, src, job->unpacked, job->offset);
            if (ok) add64(&g_cv.read_bytes, job->unpacked);
        } else {
            ok = inflate_part(wk, job, 0, 0, 0, src, job->unpacked);
        }
        if (ok) {
            /* image.c keeps the decoder's switches in globals: one picture at a time. */
            thread_sema_wait(&g_cv.pic_lock);
            ok = image_decode_level(member[0] ? member : base_of(path), src, job->unpacked, 1, job->key, 0, g_cap, &img);
            thread_sema_post(&g_cv.pic_lock);
            /* Whether the file has an alpha channel (a 32-bit BMP's is in its texels, which a load from the cache
               does not read): the entry's flag 2. */
            if (ok && image_file_alpha(member[0] ? member : base_of(path), src, job->unpacked)) flags |= 2;
        }
        free(src);
        if (ok && (img.width != job->ow || img.height != job->oh)) {
            image_free(&img);
            ok = 0;
        }
        raw = img.rgba;
        raw_n = (size_t)job->ow * (size_t)job->oh * 4u;
    }
    if (!ok) {
        free(raw);
        return 0;
    }
    head_n = entry_head(&g_ix, job, headbuf, sizeof(headbuf));
    zn = compressBound((uLong)raw_n);
    out = head_n ? malloc(head_n + (size_t)zn) : 0;
    if (!out) {
        free(raw);
        return 0;
    }
    /* Deflated at the fastest level when that takes an eighth off or more (less to write, less to read at a load);
       kept as it is otherwise. */
    if (compress2(out + head_n, &zn, raw, (uLong)raw_n, 1) == Z_OK && (size_t)zn <= raw_n - raw_n / 8) {
        stored_n = (size_t)zn;
        flags |= 1;
    } else {
        memcpy(out + head_n, raw, raw_n);
        stored_n = raw_n;
    }
    memcpy(out, headbuf, head_n);
    put32(out + 56, (uint32_t)raw_n);
    put32(out + 60, (uint32_t)stored_n);
    put32(out + 64, (uint32_t)flags);
    put32(out + 68, (uint32_t)crc32(crc32(0L, Z_NULL, 0), raw, (uInt)raw_n));
    free(raw);
    entry_path(&g_ix, job, file, sizeof(file));
    {
        /* The entry's folder, made once a run. */
        char dir[240];
        unsigned b;
        str_copy(dir, sizeof(dir), file);
        *strrchr(dir, '/') = 0;
        b = (unsigned)strtoul(strrchr(dir, '/') + 1, 0, 16) & 255u;
        thread_sema_wait(&g_cv.dir_lock);
        if (!g_cv.dir_made[b]) {
            make_dirs(dir);
            g_cv.dir_made[b] = 1;
        }
        thread_sema_post(&g_cv.dir_lock);
    }
    ok = write_file(file, out, head_n + stored_n);
    free(out);
    if (ok) {
        job->file_bytes = (uint32_t)(head_n + stored_n);
        add64(&g_cv.written_bytes, head_n + stored_n);
        add64(&g_cv.raw_bytes, raw_n);
    }
    return ok;
}

static void worker_main(void *arg) {
    Worker *wk = arg;
    wk->slice = malloc(TC_SLICE);
    wk->scratch = malloc(65536);
    wk->cont = -1;
    while (wk->slice && wk->scratch && !__atomic_load_n(&g_cv.stop, __ATOMIC_RELAXED)) {
        int i = __atomic_fetch_add(&g_cv.next, 1, __ATOMIC_RELAXED), j;
        if (i >= g_cv.total) break;
        j = g_cv.todo[i];
        if (convert(wk, j)) {
            g_ix.job[j].state = TJ_DONE;
        } else {
            g_ix.job[j].state = TJ_FAILED;
            __atomic_add_fetch(&g_cv.failed, 1, __ATOMIC_RELAXED);
        }
        __atomic_add_fetch(&g_cv.done, 1, __ATOMIC_RELAXED);
    }
    fs_close(wk->fh);
    free(wk->slice);
    free(wk->scratch);
}

/* What the entries still to make will take on the card: their bytes, less what deflate takes off them. Measured
   over every car texture installed on 14 November 2026 (RallyWorld 4.0 included): 4 917 entries, 5.6 GiB of texels
   and DDS levels kept in 1 513 MiB, 27 %. Counted at 40 %: the estimate is on the safe side. */
static uint64_t estimate_bytes(const int *todo, int n) {
    uint64_t sum = 0;
    int i;
    for (i = 0; i < n; i++) sum += (uint64_t)g_ix.job[todo[i]].raw_bytes * 2u / 5u + 256u;
    return sum;
}

/* The bytes a job reads from the card (the progress and the time left go by them). */
static uint64_t job_read_bytes(const TcJob *job) {
    if (!job->raw) return job->stored;
    return job->type == TT_DDS ? job->raw_bytes : job->unpacked;
}

/* ---- start-up ---- */

typedef struct VarReq {
    char path[PATH_CAP], member[120];
    uint32_t key;
} VarReq;

static int find_old(const Idx *old, const int *slots, int cap, const char *path) {
    unsigned at = (unsigned)hash_norm(14695981039346656037ull, path) & (unsigned)(cap - 1);
    while (slots[at]) {
        if (norm_eq(old->str + old->cont[slots[at] - 1].path, path)) return slots[at] - 1;
        at = (at + 1) & (unsigned)(cap - 1);
    }
    return -1;
}

static int stamp_eq(const FsStamp *a, const FsStamp *b) {
    return a->size == b->size && a->mtime == b->mtime && a->ctime == b->ctime && a->mtime != 0;
}

/* An old file's record and its textures go into the new index as they are. */
static void keep_old(const Idx *old, int oc, const int *first, const int *next) {
    int c = cont_add(&g_ix, old->str + old->cont[oc].path, &old->cont[oc].st, old->cont[oc].flags), j;
    for (j = first[oc]; j >= 0; j = next[j]) {
        TcJob job = old->job[j];
        job.cont = (uint32_t)c;
        job.member = pool_add(&g_ix.str, &g_ix.strn, &g_ix.strcap, old->str + old->job[j].member);
        *job_add(&g_ix) = job;
    }
}

/* A file that changed or went away: its entries are removed from the card. */
static int drop_old(const Idx *old, int oc, const int *first, const int *next) {
    int j, n = 0;
    for (j = first[oc]; j >= 0; j = next[j]) {
        if (old->job[j].state == TJ_DONE) {
            char file[PATH_CAP];
            entry_path(old, &old->job[j], file, sizeof(file));
            n += fs_remove(file);
        }
    }
    return n;
}

static int cont_known(const char *path) {
    int c;
    for (c = 0; c < g_ix.ncont; c++) {
        if (norm_eq(g_ix.str + g_ix.cont[c].path, path)) return 1;
    }
    return 0;
}

static int under_vehicles(const char *path) {
    const char *a = path, *b = g_vehicles;
    while (*b) {
        if (norm_ch((unsigned char)*a++) != norm_ch((unsigned char)*b++)) return 0;
    }
    return 1;
}

static void wanted_path(char *out, size_t cap) {
    snprintf(out, cap, "%s/wanted.txt", g_dir);
}

void texcache_startup(TexcacheFrame frame, void *ctx, void (*log)(const char *line), int test_stop, int test_kill, void (*kill)(void)) {
    uint64_t t0 = thread_now_us(), t_conv = 0, last_frame = 0, last_save;
    Idx old;
    int *first = 0, *next = 0, *oslot = 0, ocap = 16, *probe_at = 0, probe_n = 0, probe_cap = 0;
    unsigned char *oseen = 0;
    VarReq *vars = 0;
    int var_n = 0, var_cap = 0;
    int have_old, i, j, kept = 0, dropped = 0, removed = 0, changed = 0, skipped = 0, wiped = 0, found = 0, looked = 0;
    int *todo = 0, todo_n = 0, done_n = 0, failed_n = 0, no_room = 0, n_done_total = 0, probe_left = 0;
    uint64_t cache_bytes = 0, need = 0, free_b = 0, total_b = 0, read_total = 0;
    char line[400], wpath[240];
    TexcacheProgress pr;
    uint8_t *wdata = 0;
    size_t wsize = 0;
    memset(&pr, 0, sizeof(pr));
    memset(&old, 0, sizeof(old));
    if (!g_use) {
        scan_free();
        snprintf(line, sizeof(line), "texture cache: off (~Texture Max Size %d, ~Texture Cache %d)%s", g_cap, g_use,
                 g_cap > 0 ? ": the car textures are capped as they load" : ": the game's sizes");
        if (log) log(line);
        return;
    }
    make_dirs(g_dir);
    idx_free(&g_ix);
    have_old = index_load(&old);
    if (!have_old) {
        /* No index of this version and cap: whatever entries are there cannot be told apart. */
        wiped = wipe_entries();
        changed = 1;
    }
    /* The old index by path, and each file's textures as a chain. */
    while (ocap < old.ncont * 2 + 16) ocap *= 2;
    oslot = xmalloc((size_t)ocap * sizeof(int));
    memset(oslot, 0, (size_t)ocap * sizeof(int));
    first = xmalloc((size_t)(old.ncont + 1) * sizeof(int));
    next = xmalloc((size_t)(old.njob + 1) * sizeof(int));
    oseen = xmalloc((size_t)old.ncont + 1);
    memset(oseen, 0, (size_t)old.ncont + 1);
    for (i = 0; i < old.ncont; i++) {
        unsigned at = (unsigned)hash_norm(14695981039346656037ull, old.str + old.cont[i].path) & (unsigned)(ocap - 1);
        while (oslot[at]) at = (at + 1) & (unsigned)(ocap - 1);
        oslot[at] = i + 1;
        first[i] = -1;
    }
    for (j = old.njob - 1; j >= 0; j--) {
        next[j] = first[old.job[j].cont];
        first[old.job[j].cont] = j;
    }
    /* The files the catalogue's scan listed under GameData\Vehicles: kept when their stamp is the index's. */
    for (i = 0; i < g_scan_n; i++) {
        const char *path = g_scan_str + g_scan[i].path;
        int oc = find_old(&old, oslot, ocap, path);
        if (oc >= 0 && !oseen[oc] && stamp_eq(&old.cont[oc].st, &g_scan[i].st)) {
            keep_old(&old, oc, first, next);
            oseen[oc] = 1;
            kept++;
            continue;
        }
        if (oc >= 0 && !oseen[oc]) {
            removed += drop_old(&old, oc, first, next);
            oseen[oc] = 1;
            dropped++;
        }
        if (probe_n >= probe_cap) {
            probe_cap = probe_cap ? probe_cap * 2 : 256;
            probe_at = xrealloc(probe_at, (size_t)probe_cap * sizeof(int));
        }
        probe_at[probe_n++] = i;
    }
    /* Old files the scan did not list: gone when they were under GameData\Vehicles; one from elsewhere (a load asked
       for it) is kept while its stamp holds, and looked into again otherwise. */
    for (i = 0; i < old.ncont; i++) {
        const char *path = old.str + old.cont[i].path;
        FsStamp st;
        if (oseen[i]) continue;
        if ((old.cont[i].flags & TC_OUTSIDE) && fs_stamp(path, &st)) {
            if (stamp_eq(&st, &old.cont[i].st)) {
                keep_old(&old, i, first, next);
                kept++;
                continue;
            }
            removed += drop_old(&old, i, first, next);
            dropped++;
            cont_add(&g_ix, path, &st, old.cont[i].flags | 0x80000000u); /* marked: looked into below */
            continue;
        }
        removed += drop_old(&old, i, first, next);
        dropped++;
    }
    if (dropped) changed = 1;
    slots_build();
    /* What the loads asked for (wanted.txt): an entry that did not hold together is made again; a file from outside
       GameData\Vehicles is looked into; a picture asked with another colour key gets an entry for that key. */
    wanted_path(wpath, sizeof(wpath));
    if (read_file(wpath, &wdata, &wsize) && wdata) {
        char *p = (char *)wdata, *end = (char *)wdata + wsize;
        while (p < end) {
            char *nl = memchr(p, '\n', (size_t)(end - p)), *bar1, *bar2;
            if (nl) *nl = 0;
            bar1 = strchr(p, '|');
            bar2 = bar1 ? strchr(bar1 + 1, '|') : 0;
            if (bar1 && bar2 && bar1 > p && (size_t)(bar1 - p) < sizeof(vars[0].path) && (size_t)(bar2 - bar1) <= sizeof(vars[0].member)) {
                uint32_t key = (uint32_t)strtoul(bar2 + 1, 0, 16);
                int at;
                *bar1 = 0;
                *bar2 = 0;
                at = job_find(p, bar1 + 1, key);
                if (at >= 0) {
                    if (g_ix.job[at].state == TJ_DONE) {
                        char file[PATH_CAP];
                        entry_path(&g_ix, &g_ix.job[at], file, sizeof(file));
                        removed += fs_remove(file);
                    }
                    g_ix.job[at].state = TJ_PENDING;
                    g_ix.job[at].file_bytes = 0;
                    changed = 1;
                } else {
                    if (var_n >= var_cap) {
                        var_cap = var_cap ? var_cap * 2 : 16;
                        vars = xrealloc(vars, (size_t)var_cap * sizeof(VarReq));
                    }
                    str_copy(vars[var_n].path, sizeof(vars[0].path), p);
                    str_copy(vars[var_n].member, sizeof(vars[0].member), bar1 + 1);
                    vars[var_n++].key = key;
                    if (!under_vehicles(p) && !cont_known(p)) {
                        FsStamp st;
                        if (fs_stamp(p, &st)) cont_add(&g_ix, p, &st, TC_OUTSIDE | 0x80000000u | (ends_ci(p, ".mas") ? TC_MAS : 0u));
                    }
                }
            }
            if (!nl) break;
            p = nl + 1;
        }
    }
    free(wdata);
    /* Looking into what is new or changed (phase 0). The marked files from elsewhere first: they are few. */
    pr.phase = 0;
    pr.total = probe_n;
    {
        int nc = g_ix.ncont;
        for (i = 0; i < nc; i++) {
            if (g_ix.cont[i].flags & 0x80000000u) {
                char path[PATH_CAP];
                FsStamp st = g_ix.cont[i].st;
                unsigned flags = g_ix.cont[i].flags & ~0x80000000u;
                str_copy(path, sizeof(path), g_ix.str + g_ix.cont[i].path);
                /* The marked record becomes an empty file of no use; the real one is added by probe(). */
                g_ix.cont[i].flags = flags | 0x40000000u;
                found += probe(path, &st, flags);
                looked++;
                changed = 1;
            }
        }
    }
    for (i = 0; i < probe_n && !skipped; i++) {
        uint64_t now = thread_now_us();
        if (frame && now - last_frame > 150000u) {
            pr.done = i;
            pr.elapsed_s = (unsigned)((now - t0) / 1000000u);
            pr.left_s = -1;
            if (frame(ctx, &pr)) {
                skipped = 1;
                break;
            }
            last_frame = thread_now_us();
        }
        found += probe(g_scan_str + g_scan[probe_at[i]].path, &g_scan[probe_at[i]].st, g_scan[probe_at[i]].mas ? TC_MAS : 0u);
        looked++;
        changed = 1;
    }
    probe_left = probe_n - i;
    /* Colour-key variants asked by the loads, now that their files are known. */
    for (i = 0; i < var_n; i++) {
        int base;
        if (!vars[i].key || job_find(vars[i].path, vars[i].member, vars[i].key) >= 0) continue;
        base = job_find(vars[i].path, vars[i].member, 0);
        if (base >= 0 && g_ix.job[base].type == TT_PIC) {
            TcJob job = g_ix.job[base];
            job.key = vars[i].key;
            job.state = TJ_PENDING;
            job.file_bytes = 0;
            *job_add(&g_ix) = job;
            job_added();
            changed = 1;
        }
    }
    free(vars);
    {
        /* Records left empty above are taken out (their path stays in the strings: a few bytes). */
        int out = 0, *map = xmalloc((size_t)(g_ix.ncont + 1) * sizeof(int));
        for (i = 0; i < g_ix.ncont; i++) {
            map[i] = (g_ix.cont[i].flags & 0x40000000u) ? -1 : out;
            if (map[i] >= 0) g_ix.cont[out++] = g_ix.cont[i];
        }
        g_ix.ncont = out;
        for (j = 0; j < g_ix.njob; j++) g_ix.job[j].cont = (uint32_t)map[g_ix.job[j].cont];
        free(map);
    }
    if (changed) index_save();
    fs_remove(wpath);
    /* What is still to convert. */
    todo = xmalloc((size_t)(g_ix.njob + 1) * sizeof(int));
    for (j = 0; j < g_ix.njob; j++) {
        if (g_ix.job[j].state == TJ_PENDING) {
            todo[todo_n++] = j;
            read_total += job_read_bytes(&g_ix.job[j]);
        }
    }
    snprintf(line, sizeof(line),
             "texture cache: cap %d, %d files and archives listed, %d as in the index, %d new or changed looked into in %u ms (%d left "
             "for the next start), %d large textures found in them; index: %d files, %d textures, %d to convert%s",
             g_cap, g_scan_n, kept, looked, (unsigned)((thread_now_us() - t0) / 1000u), probe_left, found, g_ix.ncont, g_ix.njob, todo_n, have_old ? "" : wiped ? "; no usable index: old entries removed" : "; no index yet");
    if (log) log(line);
    if (dropped || removed) {
        snprintf(line, sizeof(line), "texture cache: %d files changed or gone since the index, %d entries removed", dropped, removed);
        if (log) log(line);
    }
    if (todo_n > 0 && !skipped) {
        need = estimate_bytes(todo, todo_n);
        if (g_test_free) {
            free_b = g_test_free;
            total_b = g_test_free;
        }
        if (g_test_free || fs_space(g_dir, &free_b, &total_b)) {
            snprintf(line, sizeof(line), "texture cache: %d textures to convert, about %u MiB to write; the card has %u MiB free of %u", todo_n,
                     (unsigned)(need >> 20), (unsigned)(free_b >> 20), (unsigned)(total_b >> 20));
            if (log) log(line);
            if (free_b < need + TC_SPACE_MARGIN) no_room = 1;
        } else {
            snprintf(line, sizeof(line), "texture cache: %d textures to convert, about %u MiB to write; the system does not tell the card's free room",
                     todo_n, (unsigned)(need >> 20));
            if (log) log(line);
            free_b = 0;
        }
    }
    if (no_room) {
        snprintf(line, sizeof(line),
                 "texture cache: NOT ENOUGH ROOM on the card: %u MiB needed (and %u MiB kept free), %u MiB free; nothing converted, the "
                 "textures are capped as they load",
                 (unsigned)(need >> 20), (unsigned)(TC_SPACE_MARGIN >> 20), (unsigned)(free_b >> 20));
        if (log) log(line);
        pr.phase = 2;
        pr.need_bytes = need + TC_SPACE_MARGIN;
        pr.free_bytes = free_b;
        pr.total = todo_n;
        while (frame && !frame(ctx, &pr)) thread_sleep_us(50000);
    } else if (todo_n > 0 && !skipped) {
        Worker wk[TC_WORKERS];
        int started = 0, full = 0;
        memset(&g_cv, 0, sizeof(g_cv));
        memset(wk, 0, sizeof(wk));
        g_cv.todo = todo;
        g_cv.total = todo_n;
        thread_sema_create(&g_cv.pic_lock, "rfv_tc_pic", 1);
        thread_sema_create(&g_cv.dir_lock, "rfv_tc_dir", 1);
        t_conv = thread_now_us();
        last_save = t_conv;
        for (i = 0; i < TC_WORKERS; i++) {
            if (thread_create(&wk[i].th, "rfv_texcache", worker_main, &wk[i], i, 256 * 1024) == 0) started++;
        }
        pr.phase = 1;
        pr.total = todo_n;
        while (started) {
            uint64_t now, rd;
            int d = __atomic_load_n(&g_cv.done, __ATOMIC_RELAXED);
            if (d >= todo_n) break;
            thread_sleep_us(100000);
            now = thread_now_us();
            rd = __atomic_load_n(&g_cv.read_bytes, __ATOMIC_RELAXED);
            pr.done = d;
            pr.failed = __atomic_load_n(&g_cv.failed, __ATOMIC_RELAXED);
            pr.read_bytes = rd;
            pr.written_bytes = __atomic_load_n(&g_cv.written_bytes, __ATOMIC_RELAXED);
            pr.elapsed_s = (unsigned)((now - t_conv) / 1000000u);
            /* The time left by the bytes still to read from the card, at the speed so far (after a few seconds). */
            pr.left_s = (now - t_conv > 3000000u && rd > 0 && read_total > rd)
                            ? (int)((double)(now - t_conv) / 1e6 * (double)(read_total - rd) / (double)rd) + 1
                            : (read_total <= rd ? 0 : -1);
            if (frame && frame(ctx, &pr)) {
                skipped = 1;
                break;
            }
            if (test_stop > 0 && d >= test_stop) {
                skipped = 1;
                break;
            }
            if (test_kill > 0 && d >= test_kill && kill) kill();
            if (now - last_save > TC_SAVE_US) {
                uint64_t fr = 0, tt = 0;
                index_save();
                last_save = thread_now_us();
                if (fs_space(g_dir, &fr, &tt) && fr < TC_SPACE_STOP) {
                    full = 1;
                    break;
                }
            }
        }
        __atomic_store_n(&g_cv.stop, 1, __ATOMIC_RELAXED);
        for (i = 0; i < TC_WORKERS; i++) thread_join(&wk[i].th);
        thread_sema_free(&g_cv.pic_lock);
        thread_sema_free(&g_cv.dir_lock);
        done_n = g_cv.done;
        failed_n = g_cv.failed;
        index_save();
        {
            unsigned ms = (unsigned)((thread_now_us() - t_conv) / 1000u);
            snprintf(line, sizeof(line),
                     "texture cache: converted %d of %d textures in %u.%u s on %d threads (%d failed: left to the load); read %u MiB from "
                     "the card (%u KiB/s), written %u MiB for %u MiB of texels (%u KiB/s)%s",
                     done_n - failed_n, todo_n, ms / 1000u, ms % 1000u / 100u, started, failed_n, (unsigned)(g_cv.read_bytes >> 20),
                     ms ? (unsigned)(g_cv.read_bytes * 1000u / 1024u / ms) : 0u, (unsigned)(g_cv.written_bytes >> 20),
                     (unsigned)(g_cv.raw_bytes >> 20), ms ? (unsigned)(g_cv.written_bytes * 1000u / 1024u / ms) : 0u,
                     full ? "; STOPPED: the card is full" : skipped ? "; stopped by the player: the rest at the next start" : "");
            if (log) log(line);
        }
    } else if (skipped) {
        if (log) log("texture cache: skipped by the player while looking for the textures: the rest at the next start");
    }
    for (j = 0; j < g_ix.njob; j++) {
        if (g_ix.job[j].state == TJ_DONE) {
            n_done_total++;
            cache_bytes += g_ix.job[j].file_bytes;
        }
    }
    {
        int pend = 0, fail = 0;
        for (j = 0; j < g_ix.njob; j++) {
            pend += g_ix.job[j].state == TJ_PENDING;
            fail += g_ix.job[j].state == TJ_FAILED;
        }
        snprintf(line, sizeof(line),
                 "texture cache: %d entries, %u MiB on the card (%s); %d still to convert, %d that cannot be (read by the load); "
                 "start-up took %u ms; index in memory %u KiB",
                 n_done_total, (unsigned)(cache_bytes >> 20), g_dir, pend, fail, (unsigned)((thread_now_us() - t0) / 1000u),
                 (unsigned)(((size_t)g_ix.njob * sizeof(LdJob)) / 1024u));
        if (log) log(line);
    }
    free(todo);
    free(first);
    free(next);
    free(oslot);
    free(oseen);
    free(probe_at);
    idx_free(&old);
    scan_free();
    lj_build();
    g_ready = 1;
}

/* ---- a car's load ---- */

static void note_wanted(const char *path, const char *member, uint32_t key) {
    uint64_t h = job_hash(path, member, key);
    char line[480], wpath[240];
    int i, n;
    for (i = 0; i < g_noted_n; i++) {
        if (g_noted[i] == h) return;
    }
    if (g_noted_n >= (int)(sizeof(g_noted) / sizeof(g_noted[0]))) return;
    g_noted[g_noted_n++] = h;
    n = snprintf(line, sizeof(line), "%s|%s|%08x\n", path, member, (unsigned)key);
    if (n <= 0 || n >= (int)sizeof(line)) return;
    wanted_path(wpath, sizeof(wpath));
    fs_append(wpath, line, (size_t)n);
}

int texcache_get(const char *path, const char *member, uint32_t key, uint8_t **data, size_t *size, int *w, int *h, int *falpha) {
    uint64_t t0;
    uint8_t *file = 0, *raw = 0, head[TC_HEAD + 600];
    size_t fsize = 0, head_n, raw_n, stored_n;
    char name[320];
    LdJob *job;
    int ok = 0, alpha = 0;
    if (!g_ready || !g_use || !path || !path[0]) return 0;
    if (!member) member = "";
    job = lj_find(path, member, key);
    if (!job && key) {
        /* A DDS entry is the file's own levels: the colour key plays no part in it. */
        job = lj_find(path, member, 0);
        if (job && job->type != TT_DDS) job = 0;
    }
    if (!job || job->state != TJ_DONE) return 0;
    t0 = thread_now_us();
    head_n = head_make(job, path, member, head, sizeof(head));
    head_path(head, head_n, name, sizeof(name));
    raw_n = job->raw_bytes;
    if (head_n && mem_room(raw_n + job->file_bytes) && read_file(name, &file, &fsize) && fsize > head_n &&
        memcmp(file, head, 56) == 0 && memcmp(file + 72, head + 72, head_n - 72) == 0 && get32(file + 56) == raw_n) {
        uint32_t crc = get32(file + 68);
        alpha = (get32(file + 64) & 2u) != 0;
        stored_n = get32(file + 60);
        if (fsize == head_n + stored_n) {
            if (get32(file + 64) & 1u) {
                uLongf zn = (uLongf)raw_n;
                raw = mem_try(raw_n, "a texture of the cache (read from the game's file instead)");
                ok = raw && uncompress(raw, &zn, file + head_n, (uLong)stored_n) == Z_OK && (size_t)zn == raw_n;
            } else if (stored_n == raw_n) {
                /* Stored as it is: the texels are moved to the start of the block read. */
                memmove(file, file + head_n, raw_n);
                raw = realloc(file, raw_n);
                if (!raw) raw = file;
                file = 0;
                ok = 1;
            }
            ok = ok && (uint32_t)crc32(crc32(0L, Z_NULL, 0), raw, (uInt)raw_n) == crc;
        }
    }
    free(file);
    if (!ok) {
        free(raw);
        raw = 0;
    }
    if (!raw) {
        /* Missing or not holding together: made again at the next start, read from the game's file now. */
        job->state = TJ_PENDING;
        g_ld.bad++;
        note_wanted(path, member, job->key);
        return 0;
    }
    *data = raw;
    *size = raw_n;
    *w = job->type == TT_PIC ? job->ow : 0;
    *h = job->type == TT_PIC ? job->oh : 0;
    if (falpha) *falpha = alpha;
    g_ld.hits++;
    g_ld.hit_file += job->file_bytes;
    g_ld.hit_raw += raw_n;
    g_ld.hit_us += thread_now_us() - t0;
    g_ld.last_us = thread_now_us();
    return 1;
}

void texcache_note_whole(const char *path, const char *member, uint32_t key, size_t file_bytes, uint64_t us, int capped) {
    g_ld.last_us = thread_now_us();
    if (file_bytes < TC_MIN_BYTES) return;
    g_ld.wholes++;
    g_ld.whole_bytes += file_bytes;
    g_ld.whole_us += us;
    if (!capped) return;
    g_ld.capped++;
    if (!g_ready || !g_use || !path || !path[0]) return;
    if (!member) member = "";
    /* Known to the index (to convert, or not convertible): nothing to note. A file under GameData\Vehicles the index
       has no texture for was not looked into yet (a start-up skipped): the next start does. */
    if (lj_find(path, member, key)) return;
    if (key == 0 && under_vehicles(path)) return;
    if (key != 0) {
        const LdJob *base = lj_find(path, member, 0);
        if (base && base->type == TT_DDS) return;
        if (!base && under_vehicles(path)) return;
    }
    note_wanted(path, member, key);
}

void texcache_note_model(uint64_t us, int models) {
    g_ld.models += (unsigned)models;
    g_ld.model_us += us;
    g_ld.last_us = thread_now_us();
}

int texcache_take_line(char *out, size_t cap) {
    if (!g_ld.hits && !g_ld.wholes && !g_ld.models) return 0;
    if (thread_now_us() - g_ld.last_us < 1500000u) return 0;
    snprintf(out, cap,
             "texture cache: %u car models loaded in %u ms; textures above the cap: %u from the cache (%u KiB read, %u KiB of texels) in "
             "%u ms; files of 128 KiB or more read from the game: %u (%u KiB; %u of them above the cap, capped to %d while loading) in "
             "%u ms%s",
             g_ld.models, (unsigned)(g_ld.model_us / 1000u), g_ld.hits, (unsigned)(g_ld.hit_file >> 10), (unsigned)(g_ld.hit_raw >> 10),
             (unsigned)(g_ld.hit_us / 1000u), g_ld.wholes, (unsigned)(g_ld.whole_bytes >> 10), g_ld.capped, g_cap,
             (unsigned)(g_ld.whole_us / 1000u), g_ld.bad ? "; ENTRIES THAT DID NOT HOLD TOGETHER were read from the game's files" : "");
    memset(&g_ld, 0, sizeof(g_ld));
    return 1;
}

/* ---- test: every entry against the whole file ---- */

void texcache_verify(int stride, TexcacheFrame frame, void *ctx, void (*log)(const char *line)) {
    MasIndex ix;
    Idx all;
    int open_cont = -1, j, compared = 0, differ = 0, missing = 0, unread = 0, dds = 0, pic = 0;
    uint64_t t0 = thread_now_us(), last = 0, bytes = 0;
    char line[300];
    TexcacheProgress pr;
    memset(&ix, 0, sizeof(ix));
    memset(&pr, 0, sizeof(pr));
    memset(&all, 0, sizeof(all));
    /* The whole index again, as the start-up left it on the card. */
    if (!g_ready || !index_load(&all)) {
        if (log) log("texture cache verify: no index to check");
        return;
    }
    pr.phase = 3;
    pr.total = all.njob;
    if (stride < 1) stride = 1;
    for (j = 0; j < all.njob; j += stride) {
        TcJob *job = &all.job[j];
        const char *path = all.str + all.cont[job->cont].path, *member = all.str + job->member;
        uint8_t *src = 0, *got = 0;
        size_t src_n = 0, got_n = 0;
        int w = 0, h = 0, same = 0;
        uint64_t now = thread_now_us();
        if (frame && now - last > 200000u) {
            pr.done = j;
            pr.elapsed_s = (unsigned)((now - t0) / 1000000u);
            pr.left_s = -1;
            pr.read_bytes = bytes;
            frame(ctx, &pr);
            last = thread_now_us();
        }
        if (job->state != TJ_DONE) continue;
        if (all.cont[job->cont].flags & TC_MAS) {
            if (open_cont != (int)job->cont) {
                mas_index_free(&ix);
                open_cont = mas_index_open(&ix, path) ? (int)job->cont : -1;
            }
            if (open_cont < 0 || !mas_index_extract(&ix, member, &src, &src_n)) src = 0;
        } else if (!read_file(path, &src, &src_n)) {
            src = 0;
        }
        if (!src) {
            unread++;
            continue;
        }
        bytes += src_n;
        if (!texcache_get(path, member, job->key, &got, &got_n, &w, &h, 0)) {
            missing++;
            free(src);
            snprintf(line, sizeof(line), "texture cache verify: NO ENTRY READ for %s %s", path, member);
            if (log) log(line);
            continue;
        }
        if (job->type == TT_DDS) {
            /* The load without the cache: the whole file, cut at the cap in its buffer. */
            dds++;
            same = image_dds_cut(&src, &src_n, 0, g_cap) && src_n == got_n && w == 0 && memcmp(src, got, got_n) == 0;
        } else {
            Image img;
            pic++;
            memset(&img, 0, sizeof(img));
            if (image_decode_level(member[0] ? member : base_of(path), src, src_n, 1, job->key, 0, g_cap, &img)) {
                same = img.width == w && img.height == h && got_n == (size_t)w * (size_t)h * 4u && memcmp(img.rgba, got, got_n) == 0;
                image_free(&img);
            }
        }
        compared++;
        if (!same) {
            differ++;
            snprintf(line, sizeof(line), "texture cache verify: DIFFERENT: %s %s (key %08x)", path, member, (unsigned)job->key);
            if (log) log(line);
        }
        free(src);
        free(got);
    }
    mas_index_free(&ix);
    idx_free(&all);
    memset(&g_ld, 0, sizeof(g_ld));
    snprintf(line, sizeof(line),
             "texture cache verify: %d entries compared byte for byte with the whole files capped by the load (%d DDS, %d pictures; "
             "%u MiB of files read): %d differ, %d entries not read, %d files not read; %u s",
             compared, dds, pic, (unsigned)(bytes >> 20), differ, missing, unread, (unsigned)((thread_now_us() - t0) / 1000000u));
    if (log) log(line);
}
