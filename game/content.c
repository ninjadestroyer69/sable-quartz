/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "content.h"

#include "plat.h"
#include "texcache.h"

#include "build_id.h"
#include "common.h"
#include "fsutil.h"
#include "modfs.h"
#include "vehrefs.h"

#include <strings.h>
#include <zlib.h>

static Catalog g_catalog;

/* HDVehicle, Cameras, HeadPhysics and Sounds are the references the scan checks (spec_shared 1.1.6), with Graphics;
   Driver1 replaces Driver as the AI driver of the draw (spec_carriere 4.5). */
static const char *const k_vehicle_keys[] = {
    "Number", "Driver", "Team", "Description", "Engine", "Manufacturer", "FullTeamName", "TeamFounded",
    "TeamHeadquarters", "TeamStarts", "TeamPoles", "TeamWins", "TeamWorldChampionships", "Category",
    "Classes", "DefaultLivery", "Upgrades", "BaseVehiclePrice", "UnlockExperience", "PitGroup", "AIUpgradeClass", "Graphics",
    "HDVehicle", "Cameras", "HeadPhysics", "Sounds", "Driver1",
};

/* SettingsFolder: the garage's Settings folders of the mod's tracks (garage.c, sub_5BBFF0). */
static const char *const k_track_keys[] = {
    "TrackName", "EventName", "VenueName", "Location", "Length", "TrackType", "Filter Properties", "Track Record",
    "SettingsFolder",
};

#define VEHICLE_KEYS ((int)(sizeof(k_vehicle_keys) / sizeof(k_vehicle_keys[0])))
#define TRACK_KEYS ((int)(sizeof(k_track_keys) / sizeof(k_track_keys[0])))
typedef char content_keys_fit[(VEHICLE_KEYS <= CONTENT_KEYS && TRACK_KEYS <= CONTENT_KEYS) ? 1 : -1];

/* ---- string pool: every catalog string once, in blocks that never move ---- */

#define POOL_BLOCK (64 * 1024)
typedef struct PoolBlock {
    struct PoolBlock *next;
    size_t used, cap;
} PoolBlock;
static PoolBlock *g_blocks;
static size_t g_pool_bytes;
static const char **g_intern;
static unsigned g_intern_cap, g_intern_count;

static char *pool_alloc(size_t n) {
    PoolBlock *b = g_blocks;
    char *p;
    if (!b || b->used + n > b->cap) {
        size_t cap = n > POOL_BLOCK ? n : POOL_BLOCK;
        b = xmalloc(sizeof(PoolBlock) + cap);
        b->used = 0;
        b->cap = cap;
        /* A string larger than a block gets its own, behind the block being filled. */
        if (g_blocks && n > POOL_BLOCK) {
            b->next = g_blocks->next;
            g_blocks->next = b;
        } else {
            b->next = g_blocks;
            g_blocks = b;
        }
        g_pool_bytes += sizeof(PoolBlock) + cap;
    }
    p = (char *)(b + 1) + b->used;
    b->used += n;
    return p;
}

static unsigned text_hash(const char *s, size_t n) {
    unsigned h = 2166136261u;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 16777619u;
    }
    return h;
}

static void intern_grow(void) {
    unsigned cap = g_intern_cap ? g_intern_cap * 2 : 8192, i;
    const char **table = xmalloc(cap * sizeof(*table));
    memset(table, 0, cap * sizeof(*table));
    for (i = 0; i < g_intern_cap; i++) {
        const char *s = g_intern[i];
        unsigned h;
        if (!s) continue;
        h = text_hash(s, strlen(s)) & (cap - 1);
        while (table[h]) h = (h + 1) & (cap - 1);
        table[h] = s;
    }
    free(g_intern);
    g_intern = table;
    g_intern_cap = cap;
}

/* The pool's copy of these n bytes (equal strings share one copy). */
static const char *intern_n(const char *s, size_t n) {
    unsigned h;
    char *p;
    if (n == 0) return "";
    if ((g_intern_count + 1) * 2 > g_intern_cap) intern_grow();
    h = text_hash(s, n) & (g_intern_cap - 1);
    while (g_intern[h]) {
        if (strncmp(g_intern[h], s, n) == 0 && g_intern[h][n] == 0) return g_intern[h];
        h = (h + 1) & (g_intern_cap - 1);
    }
    p = pool_alloc(n + 1);
    memcpy(p, s, n);
    p[n] = 0;
    g_intern[h] = p;
    g_intern_count++;
    return p;
}

static const char *intern(const char *s) {
    return intern_n(s, s ? strlen(s) : 0);
}

static void pool_free(void) {
    while (g_blocks) {
        PoolBlock *next = g_blocks->next;
        free(g_blocks);
        g_blocks = next;
    }
    free(g_intern);
    g_intern = 0;
    g_intern_cap = g_intern_count = 0;
    g_pool_bytes = 0;
}

/* ---- reading the files ---- */

typedef struct PriceCache {
    const char *path; /* pool string: compared by pointer */
    int price;
} PriceCache;

static PriceCache *g_prices;
static int g_price_count, g_price_cap;

static int ends_with(const char *name, const char *ext) {
    size_t n = strlen(name);
    size_t e = strlen(ext);
    return n >= e && strcasecmp(name + n - e, ext) == 0;
}

/* The keys of a file in one pass. A key is "Key[ ]=[ ]value" at a line start (blanks before it allowed); its first
   such line wins, even when empty. A quoted value keeps everything up to the closing quote (or the line end); a bare
   one stops at the line end or a // comment, trailing blanks off. */
static void read_keys(const char *text, const char *const *keys, int key_count, const char **vals) {
    unsigned char seen[CONTENT_KEYS];
    size_t key_len[CONTENT_KEYS];
    const char *p = text;
    int k;
    for (k = 0; k < key_count; k++) {
        vals[k] = "";
        seen[k] = 0;
        key_len[k] = strlen(keys[k]);
    }
    while (*p) {
        const char *line = p;
        while (*line == ' ' || *line == '\t') line++;
        for (k = 0; k < key_count; k++) {
            const char *v;
            size_t n = 0;
            if (seen[k] || tolower((unsigned char)*line) != tolower((unsigned char)keys[k][0]) || strncasecmp(line, keys[k], key_len[k]) != 0) {
                continue;
            }
            v = line + key_len[k];
            while (*v == ' ' || *v == '\t') v++;
            if (*v != '=') continue;
            v++;
            while (*v == ' ' || *v == '\t') v++;
            if (*v == '"') {
                v++;
                while (v[n] && v[n] != '"' && v[n] != '\n') n++;
            } else {
                while (v[n] && v[n] != '\n' && v[n] != '\r' && !(v[n] == '/' && v[n + 1] == '/')) n++;
                while (n > 0 && (v[n - 1] == ' ' || v[n - 1] == '\t')) n--;
            }
            vals[k] = intern_n(v, n);
            seen[k] = 1;
            break;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}

const char *content_field(const CatalogItem *item, const char *key) {
    const char *const *keys;
    int i, n;
    if (!item) {
        return "";
    }
    keys = item->is_track ? k_track_keys : k_vehicle_keys;
    n = item->is_track ? TRACK_KEYS : VEHICLE_KEYS;
    for (i = 0; i < n; i++) {
        if (strcasecmp(keys[i], key) == 0) {
            return item->vals[i];
        }
    }
    return "";
}

/* ---- the catalogue's cache on the card (port choice, ux0:data/rfvita/cache/catalog.bin) ----
   On the console, opening and reading the 458 VEH, GDB and Upgrades files of the scan took 2.1 of its 3.8 s
   (2026-11-13). The cache keeps, for each file the scan read, the key values read_keys took from it, with the file's
   exact path and its stamp from the folder listing (size, modification and creation dates to the microsecond). The
   scan itself is unchanged: every folder is listed as before, in the system's order, so a VEH or GDB added, removed or
   renamed is seen; only the reading of a file whose path and stamp are those of a record is replaced by the record's
   values. Everything else (Upgrades lookup, labels, prices, order) is computed again from them. A file whose stamp
   differs, or that the listing gives without dates, is read again. The file is tied to the catalogue's own sources
   and the install folder (RFV_CATALOG_ID and the root in its header) and checked by a CRC: a build that changes those
   sources, a truncated or damaged file, and the whole cache is ignored. It is rewritten (write_file: .tmp, then put in place) only when a file
   was read or a record went unused.
   The scan's reference test (spec_shared 1.1.6) keeps, the same way, the names each HDV and each GEN makes it look
   for (CK_HDV, CK_GEN: one value per name, in file order). Whether those files exist is asked again at every scan
   from the folder listings, which are always read: a file added, removed or renamed is seen without the cache. */

enum { CK_VEH = 1, CK_GDB = 2, CK_UPG = 3, CK_HDV = 4, CK_GEN = 5 };

/* The port's cache folder (plat_cache_dir: ux0:data/rfvita/cache on the Vita) and the catalogue's file in it. */
static const char *cat_path(void) {
    static char path[PATH_CAP];
    if (!path[0]) snprintf(path, sizeof(path), "%s/catalog.bin", plat_cache_dir());
    return path;
}
#define CAT_DIR plat_cache_dir()
#define CAT_PATH cat_path()
static const char k_cat_magic[8] = {'R', 'F', 'V', 'C', 'A', 'T', '0', '1'};

typedef struct CatBuf {
    uint8_t *p;
    size_t n, cap;
} CatBuf;

static uint8_t *g_cat_old;      /* the file as read at the start of the scan */
static size_t g_cat_old_size;
static uint32_t *g_cat_slots;   /* offset of a record + 1, by the hash of its path; 0 empty */
static unsigned g_cat_slot_cap;
static int g_cat_old_count;
static CatBuf g_cat_new;        /* the records of this scan */
static int g_cat_new_count, g_cat_hits, g_cat_fresh;
static const char *g_cat_note = "";
static size_t g_cat_bytes;

static void cb_put(CatBuf *b, const void *data, size_t n) {
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 64 * 1024;
        while (cap < b->n + n) cap *= 2;
        b->p = xrealloc(b->p, cap);
        b->cap = cap;
    }
    memcpy(b->p + b->n, data, n);
    b->n += n;
}

static void cb_u32(CatBuf *b, uint32_t v) {
    cb_put(b, &v, 4);
}

static uint32_t cat_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static uint64_t cat_u64(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, 8);
    return v;
}

static void cat_ident(const char *root, char *out, size_t cap) {
    /* The catalogue's own sources (content.c, vehrefs.c, fsutil.c and their headers: build_id.cmake), not the whole
       port's: another build that leaves them alone keeps the cache (before, every new build read the 4 244 files of
       the scan again, 57 s on the console with RallyWorld installed). */
    snprintf(out, cap, "catalog %s root %s", RFV_CATALOG_ID, root);
}

/* Record: u32 length of the record, u8 kind, u8 value count, u16 0, u64 size, u64 mtime, u64 ctime, u32 path length,
   the path, then each value as u32 length and bytes. */
#define CAT_REC_HEAD 36

static unsigned cat_hash(const char *s, size_t n) {
    return text_hash(s, n);
}

/* Checks the whole file (header, every record's bounds, CRC) and indexes its records; any fault drops all of it. */
static void cat_cache_open(const char *root) {
    char ident[400];
    uint8_t *data = 0;
    size_t size = 0, at, ident_len;
    uint32_t count, i;
    g_cat_note = "absent";
    if (!read_file(CAT_PATH, &data, &size)) return;
    cat_ident(root, ident, sizeof(ident));
    ident_len = strlen(ident);
    /* Another build or install: "other build"; a file of this one that does not hold together: "damaged". */
    g_cat_note = "other build";
    if (size < 8 + 4 + 4 + 4 || memcmp(data, k_cat_magic, 8) != 0 || cat_u32(data + 8) != ident_len || 12 + ident_len + 4 > size - 4 ||
        memcmp(data + 12, ident, ident_len) != 0) {
        free(data);
        return;
    }
    g_cat_note = "damaged";
    if (cat_u32(data + size - 4) != (uint32_t)crc32(crc32(0L, Z_NULL, 0), data, (uInt)(size - 4))) {
        free(data);
        return;
    }
    at = 12 + ident_len;
    count = cat_u32(data + at);
    at += 4;
    if (count > (uint32_t)(size / CAT_REC_HEAD)) {
        free(data);
        return;
    }
    g_cat_slot_cap = 1024;
    while (g_cat_slot_cap < count * 2 + 2) g_cat_slot_cap *= 2;
    g_cat_slots = xmalloc(g_cat_slot_cap * sizeof(uint32_t));
    memset(g_cat_slots, 0, g_cat_slot_cap * sizeof(uint32_t));
    for (i = 0; i < count; i++) {
        size_t len, end, p, path_len;
        unsigned h;
        int k, nvals;
        if (at + CAT_REC_HEAD > size - 4) break;
        len = cat_u32(data + at);
        end = at + len;
        if (len < CAT_REC_HEAD || end > size - 4) break;
        nvals = data[at + 5];
        path_len = cat_u32(data + at + 32);
        p = at + CAT_REC_HEAD + path_len;
        if (p > end) break;
        for (k = 0; k < nvals && p + 4 <= end; k++) p += 4 + (size_t)cat_u32(data + p);
        if (k < nvals || p != end) break;
        h = cat_hash((const char *)data + at + CAT_REC_HEAD, path_len) & (g_cat_slot_cap - 1);
        while (g_cat_slots[h]) h = (h + 1) & (g_cat_slot_cap - 1);
        g_cat_slots[h] = (uint32_t)at + 1;
        at = end;
    }
    if (i < count || at != size - 4) {
        free(g_cat_slots);
        g_cat_slots = 0;
        free(data);
        return;
    }
    g_cat_old = data;
    g_cat_old_size = size;
    g_cat_old_count = (int)count;
    g_cat_note = "used";
}

/* The record of this file with this stamp (nvals values, or any count when nvals < 0), else 0. */
static const uint8_t *cat_cache_find(int kind, const char *path, const FsStamp *st, int nvals) {
    size_t path_len = strlen(path);
    unsigned h;
    if (!g_cat_slots || !st || !st->mtime) return 0;
    h = cat_hash(path, path_len) & (g_cat_slot_cap - 1);
    while (g_cat_slots[h]) {
        const uint8_t *r = g_cat_old + g_cat_slots[h] - 1;
        if (r[4] == kind && (nvals < 0 || r[5] == nvals) && cat_u32(r + 32) == path_len && cat_u64(r + 8) == st->size &&
            cat_u64(r + 16) == st->mtime && cat_u64(r + 24) == st->ctime && memcmp(r + CAT_REC_HEAD, path, path_len) == 0) {
            cb_put(&g_cat_new, r, cat_u32(r));
            g_cat_new_count++;
            g_cat_hits++;
            return r;
        }
        h = (h + 1) & (g_cat_slot_cap - 1);
    }
    return 0;
}

/* The values read_keys took from this file when it had this stamp: interned into vals, and the record kept. */
static int cat_cache_get(int kind, const char *path, const FsStamp *st, const char **vals, int nvals) {
    const uint8_t *r = cat_cache_find(kind, path, st, nvals), *p;
    int k;
    if (!r) return 0;
    p = r + CAT_REC_HEAD + cat_u32(r + 32);
    for (k = 0; k < nvals; k++) {
        uint32_t n = cat_u32(p);
        vals[k] = intern_n((const char *)p + 4, n);
        p += 4 + n;
    }
    return 1;
}

/* The names an HDV or a GEN made the scan look for when it had this stamp, NUL-separated in out; -1 without a record
   (or when they do not fit). */
static int cat_cache_names(int kind, const char *path, const FsStamp *st, char *out, size_t cap) {
    const uint8_t *r = cat_cache_find(kind, path, st, -1), *p;
    size_t used = 0;
    int k, n;
    if (!r) return -1;
    n = r[5];
    p = r + CAT_REC_HEAD + cat_u32(r + 32);
    for (k = 0; k < n; k++) {
        uint32_t len = cat_u32(p);
        if (used + len + 1 > cap) return -1;
        memcpy(out + used, p + 4, len);
        out[used + len] = 0;
        used += len + 1;
        p += 4 + len;
    }
    return n;
}

/* A file just read: its values go to the next cache (not without dates in its stamp). */
static void cat_cache_put(int kind, const char *path, const FsStamp *st, const char *const *vals, int nvals) {
    size_t start = g_cat_new.n, path_len = strlen(path);
    uint8_t head[4] = {(uint8_t)kind, (uint8_t)nvals, 0, 0};
    int k;
    if (!st || !st->mtime) return;
    cb_u32(&g_cat_new, 0);
    cb_put(&g_cat_new, head, 4);
    cb_put(&g_cat_new, &st->size, 8);
    cb_put(&g_cat_new, &st->mtime, 8);
    cb_put(&g_cat_new, &st->ctime, 8);
    cb_u32(&g_cat_new, (uint32_t)path_len);
    cb_put(&g_cat_new, path, path_len);
    for (k = 0; k < nvals; k++) {
        size_t n = strlen(vals[k]);
        cb_u32(&g_cat_new, (uint32_t)n);
        cb_put(&g_cat_new, vals[k], n);
    }
    {
        uint32_t len = (uint32_t)(g_cat_new.n - start);
        memcpy(g_cat_new.p + start, &len, 4);
    }
    g_cat_new_count++;
    g_cat_fresh++;
}

/* After the scan: the new cache is written when it differs from the old one (a file read, a record unused). */
static void cat_cache_close(const char *root) {
    g_cat_bytes = g_cat_old_size;
    if (g_cat_fresh > 0 || g_cat_new_count != g_cat_old_count || !g_cat_old) {
        char ident[400];
        CatBuf out = {0};
        uint32_t crc;
        cat_ident(root, ident, sizeof(ident));
        cb_put(&out, k_cat_magic, 8);
        cb_u32(&out, (uint32_t)strlen(ident));
        cb_put(&out, ident, strlen(ident));
        cb_u32(&out, (uint32_t)g_cat_new_count);
        if (g_cat_new.n) cb_put(&out, g_cat_new.p, g_cat_new.n);
        crc = (uint32_t)crc32(crc32(0L, Z_NULL, 0), out.p, (uInt)out.n);
        cb_u32(&out, crc);
        make_dirs(CAT_DIR);
        if (!write_file(CAT_PATH, out.p, out.n)) g_cat_note = "not written";
        else if (g_cat_old) g_cat_note = "updated";
        else if (strcmp(g_cat_note, "damaged") == 0) g_cat_note = "repaired";
        else if (strcmp(g_cat_note, "other build") == 0) g_cat_note = "rebuilt";
        else g_cat_note = "written";
        g_cat_bytes = out.n;
        free(out.p);
    }
    free(g_cat_old);
    free(g_cat_slots);
    free(g_cat_new.p);
    g_cat_old = 0;
    g_cat_slots = 0;
    g_cat_slot_cap = 0;
    g_cat_old_size = 0;
    memset(&g_cat_new, 0, sizeof(g_cat_new));
}

static int timed_read(const char *path, uint8_t **data, size_t *size);

static int upgrades_price(const char *path) {
    uint8_t *data = 0;
    size_t size = 0;
    const char *vals[1];
    static const char *const key[1] = {"BaseVehiclePrice"};
    int i, price = 0;
    FsStamp st;
    int stamped;
    for (i = 0; i < g_price_count; i++) {
        if (g_prices[i].path == path) {
            return g_prices[i].price;
        }
    }
    stamped = fs_stamp(path, &st);
    if (stamped && cat_cache_get(CK_UPG, path, &st, vals, 1)) {
        price = atoi(vals[0]);
    } else if (timed_read(path, &data, &size)) {
        read_keys((char *)data, key, 1, vals);
        price = atoi(vals[0]);
        free(data);
        if (stamped) cat_cache_put(CK_UPG, path, &st, vals, 1);
    }
    if (g_price_count >= g_price_cap) {
        g_price_cap = g_price_cap ? g_price_cap * 2 : 64;
        g_prices = xrealloc(g_prices, (size_t)g_price_cap * sizeof(PriceCache));
    }
    g_prices[g_price_count].path = path;
    g_prices[g_price_count].price = price;
    g_price_count++;
    return price;
}

/* Time the scan spends opening and reading files (VEH, GDB, Upgrades), apart from listing folders. */
static uint64_t g_read_us;
static int g_read_files;

static int timed_read(const char *path, uint8_t **data, size_t *size) {
    uint64_t t0 = thread_now_us();
    int ok = read_file(path, data, size);
    g_read_us += thread_now_us() - t0;
    g_read_files++;
    return ok;
}

static char *read_text(const char *path) {
    uint8_t *data = 0;
    size_t size = 0;
    if (!timed_read(path, &data, &size) || size > 256 * 1024) {
        free(data);
        return 0;
    }
    return (char *)data;
}

static const char *file_stem(const char *filename) {
    const char *dot = strrchr(filename, '.');
    return intern_n(filename, dot ? (size_t)(dot - filename) : strlen(filename));
}

static int g_vehicle_cap, g_track_cap;

static CatalogItem *new_item(CatalogItem **items, int *count, int *cap) {
    CatalogItem *item;
    if (*count >= *cap) {
        *cap = *cap ? *cap * 2 : 256;
        *items = xrealloc(*items, (size_t)*cap * sizeof(CatalogItem));
    }
    item = &(*items)[(*count)++];
    memset(item, 0, sizeof(*item));
    return item;
}

/* The vehicles folder being scanned: a VEH's files are looked up from its folder up to this one (spec_shared.md 1). */
static char g_scan_vehicles[PATH_CAP];

/* Every *.tbc under the vehicles folder in the game's order (pool strings): each mod's TBC registry is made from them. */
static const char **g_tbcs;
static int g_tbc_count, g_tbc_cap;

/* The scan's reference test: its time, the files it read and the VEH it found a file missing for. */
static uint64_t g_ref_us;
static int g_ref_reads, g_ref_missing, g_ref_hdv, g_ref_gen;

/* The names an HDV or a GEN makes the scan look for: the cache's record of the file, else the file read now. */
static int scan_names(void *ctx, int kind, const char *path, char *out, size_t cap) {
    FsStamp st;
    int ck = kind == VREF_HDV ? CK_HDV : CK_GEN, stamped = fs_stamp(path, &st), n;
    uint8_t *data = 0;
    size_t size = 0;
    (void)ctx;
    if (stamped && (n = cat_cache_names(ck, path, &st, out, cap)) >= 0) return n;
    if (!timed_read(path, &data, &size)) return -1;
    g_ref_reads++;
    n = vref_parse_names(kind, (const char *)data, out, cap);
    free(data);
    if (stamped && n <= 255) {
        const char *vals[255], *q = out;
        int k;
        for (k = 0; k < n; k++, q += strlen(q) + 1) vals[k] = q;
        cat_cache_put(ck, path, &st, vals, n);
    }
    return n;
}

/* The VEH's references as the game's scan tests them (spec_shared 1.1.6), up to the scanned vehicles folder. */
static void check_references(CatalogItem *item, const char *dir) {
    uint64_t t0 = thread_now_us();
    VrefVeh v;
    char why[400];
    size_t need = 0;
    v.hdv = content_field(item, "HDVehicle");
    v.cameras = content_field(item, "Cameras");
    v.head = content_field(item, "HeadPhysics");
    v.sounds = content_field(item, "Sounds");
    v.graphics = content_field(item, "Graphics");
    if (vref_check_vehicle(dir, g_scan_vehicles, &v, scan_names, 0, why, sizeof(why), &need)) {
        item->ref_need = need > 0x7fffffff ? 0x7fffffff : (int)need;
        item->ref_why = "";
    } else {
        item->ref_need = -1;
        item->ref_why = intern(why);
        g_ref_missing++;
    }
    g_ref_us += thread_now_us() - t0;
}

static void add_vehicle(const char *path, const char *filename, const FsStamp *st) {
    CatalogItem *item;
    const char *vals[VEHICLE_KEYS];
    char dir[PATH_CAP];
    char buf[512];
    if (!cat_cache_get(CK_VEH, path, st, vals, VEHICLE_KEYS)) {
        char *text = read_text(path);
        if (!text) {
            return;
        }
        read_keys(text, k_vehicle_keys, VEHICLE_KEYS, vals);
        free(text);
        cat_cache_put(CK_VEH, path, st, vals, VEHICLE_KEYS);
    }
    item = new_item(&g_catalog.vehicles, &g_catalog.vehicle_count, &g_vehicle_cap);
    item->path = intern(path);
    item->stem = file_stem(filename);
    memcpy(item->vals, vals, sizeof(vals));
    item->classes = content_field(item, "Classes");
    item->category = content_field(item, "Category");
    item->team = content_field(item, "Team")[0] ? content_field(item, "Team") : item->stem;
    if (content_field(item, "Number")[0] && content_field(item, "Driver")[0]) {
        snprintf(buf, sizeof(buf), "#%s %s", content_field(item, "Number"), content_field(item, "Driver"));
        item->label = intern(buf);
    } else if (content_field(item, "Description")[0]) {
        item->label = content_field(item, "Description");
    } else {
        item->label = item->stem;
    }
    item->unlock_experience = atoi(content_field(item, "UnlockExperience"));
    item->upgrades = "";
    parent_of(path, dir, sizeof(dir));
    if (content_field(item, "Upgrades")[0] && veh_ref_find(dir, g_scan_vehicles, content_field(item, "Upgrades"), ".ini", buf, sizeof(buf))) {
        item->upgrades = intern(buf);
    }
    item->base_price = atoi(content_field(item, "BaseVehiclePrice"));
    if (!item->base_price && item->upgrades[0]) {
        item->base_price = upgrades_price(item->upgrades);
    }
    check_references(item, dir);
}

/* A track of the catalogue: a scene (scn_name, its file name) and the GDB of the same name beside it (gdb, its stamp
   st), or none (st null: gdb is the path the game opens, and the track has no GDB fields). */
static void add_track(const char *gdb, const char *scn_name, const FsStamp *st) {
    CatalogItem *item;
    const char *vals[TRACK_KEYS];
    int no_gdb = !st, k;
    if (!no_gdb && !cat_cache_get(CK_GDB, gdb, st, vals, TRACK_KEYS)) {
        char *text = read_text(gdb);
        if (!text) {
            no_gdb = 1;
        } else {
            read_keys(text, k_track_keys, TRACK_KEYS, vals);
            free(text);
            cat_cache_put(CK_GDB, gdb, st, vals, TRACK_KEYS);
        }
    }
    if (no_gdb) {
        for (k = 0; k < TRACK_KEYS; k++) vals[k] = "";
    }
    item = new_item(&g_catalog.tracks, &g_catalog.track_count, &g_track_cap);
    item->is_track = 1;
    item->path = intern(gdb);
    item->stem = file_stem(scn_name);
    item->scn_len = (int)strlen(scn_name);
    item->no_gdb = no_gdb;
    memcpy(item->vals, vals, sizeof(vals));
    item->classes = content_field(item, "Filter Properties");
    item->category = item->team = item->upgrades = "";
    item->label = content_field(item, "TrackName")[0] ? content_field(item, "TrackName") : item->stem;
}

/* The walk's scenes and GDB (pool strings), paired once the walk is over: the game lists the *.scn files and opens
   for each the GDB of the same path and name (sub_47CAF0, sub_47BA20); a GDB without its scene is no track. */
typedef struct ScanGdb {
    const char *path;
    FsStamp st;
} ScanGdb;
static ScanGdb *g_scan_gdb;
static const char **g_scan_scn;
static int g_scan_gdb_n, g_scan_gdb_cap, g_scan_scn_n, g_scan_scn_cap;

static void tracks_pair(void) {
    int i, k;
    for (i = 0; i < g_scan_scn_n; i++) {
        const char *scn = g_scan_scn[i], *dot = strrchr(scn, '.'), *slash = scn, *p;
        char want[PATH_CAP];
        const ScanGdb *found = 0;
        for (p = scn; *p; p++) {
            if (*p == '/' || *p == '\\') slash = p + 1;
        }
        if (!dot || dot < slash) dot = scn + strlen(scn);
        snprintf(want, sizeof(want), "%.*s.gdb", (int)(dot - scn), scn);
        for (k = 0; k < g_scan_gdb_n && !found; k++) {
            if (strcasecmp(g_scan_gdb[k].path, want) == 0) found = &g_scan_gdb[k];
        }
        add_track(found ? found->path : want, slash, found ? &found->st : 0);
    }
    free(g_scan_gdb);
    free(g_scan_scn);
    g_scan_gdb = 0;
    g_scan_scn = 0;
    g_scan_gdb_n = g_scan_gdb_cap = g_scan_scn_n = g_scan_scn_cap = 0;
}

/* The scan's files in the game's order (vref_walk: in each folder its sub-folders first, then its files, sorted as the
   PC lists them): the VEH, the TBC of the registries (spec_shared 1.1.3, 1.1.6) and the GDB. */
static void visit_vehicles(void *ctx, const char *path, const char *name, const FsStamp *st) {
    (void)ctx;
    /* Port, texture cache: the archives and the loose textures of the cars, with the stamps of this listing. */
    texcache_scan_file(path, name, st);
    if (ends_with(name, ".veh")) {
        add_vehicle(path, name, st);
    } else if (ends_with(name, ".tbc")) {
        if (g_tbc_count >= g_tbc_cap) {
            g_tbc_cap = g_tbc_cap ? g_tbc_cap * 2 : 256;
            g_tbcs = xrealloc(g_tbcs, (size_t)g_tbc_cap * sizeof(*g_tbcs));
        }
        g_tbcs[g_tbc_count++] = intern(path);
    }
}

static void visit_tracks(void *ctx, const char *path, const char *name, const FsStamp *st) {
    (void)ctx;
    if (ends_with(name, ".gdb")) {
        if (g_scan_gdb_n >= g_scan_gdb_cap) {
            g_scan_gdb_cap = g_scan_gdb_cap ? g_scan_gdb_cap * 2 : 128;
            g_scan_gdb = xrealloc(g_scan_gdb, (size_t)g_scan_gdb_cap * sizeof(*g_scan_gdb));
        }
        g_scan_gdb[g_scan_gdb_n].path = intern(path);
        g_scan_gdb[g_scan_gdb_n++].st = *st;
    } else if (ends_with(name, ".scn")) {
        if (g_scan_scn_n >= g_scan_scn_cap) {
            g_scan_scn_cap = g_scan_scn_cap ? g_scan_scn_cap * 2 : 128;
            g_scan_scn = xrealloc(g_scan_scn, (size_t)g_scan_scn_cap * sizeof(*g_scan_scn));
        }
        g_scan_scn[g_scan_scn_n++] = intern(path);
    }
}

static int cmp_vehicle(const void *a, const void *b) {
    const CatalogItem *left = &g_catalog.vehicles[*(const int *)a];
    const CatalogItem *right = &g_catalog.vehicles[*(const int *)b];
    int c = strcasecmp(left->category, right->category);
    if (c) return c;
    c = strcasecmp(left->team, right->team);
    if (c) return c;
    return strcasecmp(left->label, right->label);
}

static const char *track_event(const CatalogItem *track) {
    if (content_field(track, "EventName")[0]) {
        return content_field(track, "EventName");
    }
    return track->label;
}

/* The game orders tracks by VenueName and EventName run together, compared case-sensitively. */
static int cmp_track(const void *a, const void *b) {
    const CatalogItem *left = &g_catalog.tracks[*(const int *)a];
    const CatalogItem *right = &g_catalog.tracks[*(const int *)b];
    char lkey[320];
    char rkey[320];
    snprintf(lkey, sizeof(lkey), "%s%s", content_field(left, "VenueName"), track_event(left));
    snprintf(rkey, sizeof(rkey), "%s%s", content_field(right, "VenueName"), track_event(right));
    return strcmp(lkey, rkey);
}

static void skins_free(void);
static char g_install_root[PATH_CAP];
/* The track chosen when the catalogue is read again (a series' archive that changes its files): content_filter takes
   it back from the new lists. */
static char g_keep_track[PATH_CAP];
static unsigned g_scan_ms;
static size_t g_scan_listing_bytes;
static uint64_t g_digest;

static void digest_str(uint64_t *h, const char *s) {
    uint64_t v = *h;
    if (s) {
        while (*s) {
            v ^= (unsigned char)*s++;
            v *= 1099511628211ull;
        }
    }
    v ^= 0x100u; /* end of the string (a NULL counts as "") */
    v *= 1099511628211ull;
    *h = v;
}

static void digest_int(uint64_t *h, int value) {
    char text[16];
    snprintf(text, sizeof(text), "%d", value);
    digest_str(h, text);
}

/* Every field of every item, in catalogue order: two scans that give the same digest gave the same catalogue (the cache
   is checked against a full scan by comparing the digest of a scan without it). */
static uint64_t catalog_digest(void) {
    uint64_t h = 14695981039346656037ull;
    int i, k;
    for (i = 0; i < g_catalog.vehicle_count + g_catalog.track_count; i++) {
        const CatalogItem *it = i < g_catalog.vehicle_count ? &g_catalog.vehicles[i] : &g_catalog.tracks[i - g_catalog.vehicle_count];
        int n = it->is_track ? TRACK_KEYS : VEHICLE_KEYS;
        digest_str(&h, it->path);
        digest_str(&h, it->stem);
        digest_str(&h, it->classes);
        digest_str(&h, it->category);
        digest_str(&h, it->team);
        digest_str(&h, it->label);
        digest_str(&h, it->upgrades);
        for (k = 0; k < n; k++) digest_str(&h, it->vals[k]);
        digest_int(&h, it->base_price);
        digest_int(&h, it->unlock_experience);
        digest_int(&h, it->is_track);
        digest_int(&h, it->ref_need);
        digest_str(&h, it->ref_why);
    }
    return h;
}

Catalog *content_scan(const char *install_root) {
    char path[PATH_CAP];
    uint64_t t0 = thread_now_us();
    {
        const CatalogItem *t = content_selected_track(&g_catalog);
        str_copy(g_keep_track, sizeof(g_keep_track), t ? t->path : "");
    }
    skins_free();
    free(g_catalog.vehicles);
    free(g_catalog.tracks);
    free(g_catalog.visible);
    free(g_catalog.visible_tracks);
    free(g_catalog.rows);
    free(g_catalog.track_rows);
    memset(&g_catalog, 0, sizeof(g_catalog));
    g_vehicle_cap = g_track_cap = 0;
    free(g_prices);
    g_prices = 0;
    g_price_count = g_price_cap = 0;
    /* The registry points into the pool freed here: emptied until the next content_filter makes it again. */
    vref_mod_begin("");
    pool_free();
    g_read_us = 0;
    g_read_files = 0;
    g_ref_us = 0;
    g_ref_reads = g_ref_missing = 0;
    g_tbc_count = 0;
    g_cat_new_count = g_cat_hits = g_cat_fresh = 0;
    str_copy(g_install_root, sizeof(g_install_root), install_root);
    cat_cache_open(install_root);
    /* Each folder is listed once for the walk and every file lookup of the scan (Upgrades and the references of each
       VEH, the files each HDV and GEN names, tested once per file). */
    fs_cache_begin();
    vref_scan_begin();
    texcache_scan_begin();
    snprintf(path, sizeof(path), "%s/GameData/Vehicles", install_root);
    str_copy(g_scan_vehicles, sizeof(g_scan_vehicles), path);
    vref_walk(path, visit_vehicles, 0);
    snprintf(path, sizeof(path), "%s/GameData/Locations", install_root);
    vref_walk(path, visit_tracks, 0);
    tracks_pair();
    vref_scan_counts(&g_ref_hdv, &g_ref_gen);
    vref_scan_end();
    g_scan_listing_bytes = fs_cache_end();
    cat_cache_close(install_root);
    g_digest = catalog_digest();
    /* The arrays keep just what was found. */
    if (g_catalog.vehicle_count > 0 && g_catalog.vehicle_count < g_vehicle_cap) {
        g_vehicle_cap = g_catalog.vehicle_count;
        g_catalog.vehicles = xrealloc(g_catalog.vehicles, (size_t)g_vehicle_cap * sizeof(CatalogItem));
    }
    if (g_catalog.track_count > 0 && g_catalog.track_count < g_track_cap) {
        g_track_cap = g_catalog.track_count;
        g_catalog.tracks = xrealloc(g_catalog.tracks, (size_t)g_track_cap * sizeof(CatalogItem));
    }
    g_catalog.visible = xmalloc((size_t)(g_catalog.vehicle_count + 1) * sizeof(int));
    g_catalog.visible_tracks = xmalloc((size_t)(g_catalog.track_count + 1) * sizeof(int));
    g_scan_ms = (unsigned)((thread_now_us() - t0) / 1000u);
    return &g_catalog;
}

void content_scan_report(char *out, size_t cap) {
    size_t items = (size_t)g_vehicle_cap * sizeof(CatalogItem) + (size_t)g_track_cap * sizeof(CatalogItem);
    size_t other = (size_t)(g_catalog.vehicle_count + g_catalog.track_count + 2) * sizeof(int) +
                   (size_t)(g_catalog.row_cap + g_catalog.track_row_cap) * sizeof(TreeRow) + (size_t)g_price_cap * sizeof(PriceCache);
    size_t table = (size_t)g_intern_cap * sizeof(char *);
    /* main.c logs it from a 512-byte line: kept short. */
    snprintf(out, cap, "catalog: %d vehicles, %d tracks in %u ms (%d files read in %u ms; cache %s: %d kept, %d read, %u KiB); %u KiB "
             "(items %u, strings %u/%u, table %u, lists %u), upgrades %d, listings %u KiB; references %u ms (%d HDV, %d GEN, %d read, "
             "%d VEH missing a file), %d TBC; digest %016llx",
             g_catalog.vehicle_count, g_catalog.track_count, g_scan_ms, g_read_files, (unsigned)(g_read_us / 1000u), g_cat_note, g_cat_hits,
             g_cat_fresh, (unsigned)(g_cat_bytes / 1024), (unsigned)((items + other + table + g_pool_bytes) / 1024),
             (unsigned)(items / 1024), g_intern_count, (unsigned)(g_pool_bytes / 1024), (unsigned)(table / 1024), (unsigned)(other / 1024),
             g_price_count, (unsigned)(g_scan_listing_bytes / 1024), (unsigned)(g_ref_us / 1000u), g_ref_hdv, g_ref_gen, g_ref_reads,
             g_ref_missing, g_tbc_count, (unsigned long long)g_digest);
}

/* Category="Kodi,2005 ZR" is a tree path; teams are the leaves. */
static int category_level(const char *category, int level, char *out, size_t cap) {
    const char *p = category;
    int i;
    for (i = 0; i < level && p; i++) {
        p = strchr(p, ',');
        if (p) {
            p++;
        }
    }
    if (!p || !*p) {
        out[0] = 0;
        return 0;
    }
    {
        size_t n = 0;
        while (*p == ' ') {
            p++;
        }
        while (p[n] && p[n] != ',' && n + 1 < cap) {
            out[n] = p[n];
            n++;
        }
        while (n > 0 && out[n - 1] == ' ') {
            n--;
        }
        out[n] = 0;
    }
    return out[0] != 0;
}

static TreeRow *new_row(TreeRow **rows, int *count, int *cap) {
    if (*count >= *cap) {
        *cap = *cap ? *cap * 2 : 128;
        *rows = xrealloc(*rows, (size_t)*cap * sizeof(TreeRow));
    }
    return &(*rows)[(*count)++];
}

static void build_rows(Catalog *catalog) {
    char prev_levels[4][160];
    const char *prev_team = "";
    int i;
    memset(prev_levels, 0, sizeof(prev_levels));
    catalog->row_count = 0;
    for (i = 0; i < catalog->visible_count; i++) {
        const CatalogItem *car = &catalog->vehicles[catalog->visible[i]];
        int level;
        int changed = 0;
        for (level = 0; level < 4; level++) {
            char name[160];
            if (!category_level(car->category, level, name, sizeof(name))) {
                break;
            }
            if (changed || strcasecmp(name, prev_levels[level]) != 0) {
                TreeRow *row = new_row(&catalog->rows, &catalog->row_count, &catalog->row_cap);
                row->text = intern(name);
                row->depth = level;
                row->team_first = -1;
                str_copy(prev_levels[level], sizeof(prev_levels[level]), name);
                changed = 1;
            }
        }
        if (changed) {
            for (; level < 4; level++) {
                prev_levels[level][0] = 0;
            }
        }
        if (changed || strcasecmp(car->team, prev_team) != 0) {
            TreeRow *row = new_row(&catalog->rows, &catalog->row_count, &catalog->row_cap);
            int depth = 0;
            char tmp[160];
            while (depth < 4 && category_level(car->category, depth, tmp, sizeof(tmp))) {
                depth++;
            }
            row->text = content_field(car, "FullTeamName")[0] ? content_field(car, "FullTeamName") : car->team;
            row->depth = depth;
            row->team_first = i;
            prev_team = car->team;
        }
    }
}

/* Every venue gets a folder, even with a single layout; only levels differing from the previous track open new ones. */
static void build_track_rows(Catalog *catalog) {
    char prev_levels[4][160];
    int i;
    memset(prev_levels, 0, sizeof(prev_levels));
    catalog->track_row_count = 0;
    for (i = 0; i < catalog->visible_track_count; i++) {
        const CatalogItem *track = &catalog->tracks[catalog->visible_tracks[i]];
        const char *venue = content_field(track, "VenueName");
        TreeRow *row;
        int level;
        int changed = 0;
        for (level = 0; level < 4; level++) {
            char name[160];
            if (!category_level(venue, level, name, sizeof(name))) {
                break;
            }
            if (changed || strcmp(name, prev_levels[level]) != 0) {
                row = new_row(&catalog->track_rows, &catalog->track_row_count, &catalog->track_row_cap);
                row->text = intern(name);
                row->depth = level;
                row->team_first = -1;
                str_copy(prev_levels[level], sizeof(prev_levels[level]), name);
                changed = 1;
            }
        }
        {
            int k;
            for (k = level; k < 4; k++) {
                prev_levels[k][0] = 0;
            }
        }
        row = new_row(&catalog->track_rows, &catalog->track_row_count, &catalog->track_row_cap);
        row->text = track_event(track);
        row->depth = level;
        row->team_first = i;
    }
}

/* The folder the game scans for a kind of file (VehiclesDir, TracksDir): the current rFm's ConfigOverrides, else
   Config.ini (spec_reglages E.4), found under the game folder; empty when it cannot be found (no limit then). */
static void scan_root(const char *key, const char *fallback, char *out, size_t cap) {
    char rel[128];
    size_t n;
    out[0] = 0;
    rfm_config_value(g_install_root, key, fallback, rel, sizeof(rel));
    n = strlen(rel);
    while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
    if (!rel[0] || !resolve_from(g_install_root, rel, out, cap)) out[0] = 0;
}

static int under(const char *path, const char *dir) {
    size_t n = strlen(dir);
    return !dir[0] || (strncasecmp(path, dir, n) == 0 && (path[n] == '/' || path[n] == '\\'));
}

/* What the last filter's scan left out, by cause. */
static int g_acc_listed, g_acc_count, g_acc_long, g_acc_same, g_acc_class, g_acc_refs;
/* The same for the scenes, and the first scene without its GDB (the game's warning). */
static int g_scn_listed, g_scn_long, g_scn_filter, g_scn_same, g_scn_nogdb;
static char g_scn_nogdb_first[PATH_CAP];

int content_vehicle_accepted(const CatalogItem *vehicle) {
    return vehicle && vehicle->accepted;
}

static const char *file_name(const char *path) {
    const char *base = path, *p;
    for (p = path; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    return base;
}

static unsigned name_hash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) {
        h ^= (unsigned char)tolower((unsigned char)*s);
        h *= 16777619u;
    }
    return h;
}

/* The mod's VEH scan (spec_shared 1.1.6), on the catalogue made once under GameData\Vehicles: in scan order, a VEH under
   VehiclesDir is left out when its file name (with .veh) has more than 23 characters, when it is the name of a VEH
   accepted before it (without case; a VEH left out does not count), when its Classes do not pass the rFm's Vehicle
   Filter, or when one of its references is missing under this VehiclesDir (found nowhere, or only above it). */
static void accept_vehicles(Catalog *catalog, const char *vdir, const char *filter) {
    size_t vlen = strlen(vdir);
    unsigned cap = 64, i;
    const char **taken;
    while (vlen > 1 && (vdir[vlen - 1] == '/' || vdir[vlen - 1] == '\\')) vlen--;
    while (cap < (unsigned)catalog->vehicle_count * 2u + 2u) cap *= 2;
    taken = xmalloc(cap * sizeof(*taken));
    memset(taken, 0, cap * sizeof(*taken));
    g_acc_listed = g_acc_count = g_acc_long = g_acc_same = g_acc_class = g_acc_refs = 0;
    for (i = 0; i < (unsigned)catalog->vehicle_count; i++) {
        CatalogItem *car = &catalog->vehicles[i];
        const char *name = file_name(car->path);
        unsigned h = name_hash(name) & (cap - 1);
        car->accepted = 0;
        if (!under(car->path, vdir)) continue;
        g_acc_listed++;
        if (strlen(name) > 23) {
            g_acc_long++;
            continue;
        }
        while (taken[h] && strcasecmp(taken[h], name) != 0) h = (h + 1) & (cap - 1);
        if (taken[h]) {
            g_acc_same++;
            continue;
        }
        if (!rfm_filter_match(filter, car->classes)) {
            g_acc_class++;
            continue;
        }
        if (car->ref_need < 0 || (size_t)car->ref_need < vlen) {
            g_acc_refs++;
            continue;
        }
        car->accepted = 1;
        taken[h] = name;
        g_acc_count++;
    }
    free(taken);
}

void content_filter_report(char *out, size_t cap) {
    int n = snprintf(out, cap, "rFm scan: %d VEH under VehiclesDir, %d accepted; left out: %d name over 23, %d same name, %d class filter, "
                     "%d references; %d TBC in the registry; %d SCN under TracksDir, left out: %d name over 23, %d track filter, %d same name",
                     g_acc_listed, g_acc_count, g_acc_long, g_acc_same, g_acc_class, g_acc_refs, vref_tbc_count(), g_scn_listed, g_scn_long,
                     g_scn_filter, g_scn_same);
    /* The game's trace (setup.cpp): "WARNING: Unable to find track-specific gdb file for: %s.scn", here for the first. */
    if (g_scn_nogdb && n > 0 && (size_t)n < cap) {
        snprintf(out + n, cap - (size_t)n, "; %d without GDB (WARNING: Unable to find track-specific gdb file for: %s)", g_scn_nogdb,
                 g_scn_nogdb_first);
    }
}

void content_filter(Catalog *catalog, const Rfm *rfm, OwnedTest owned, void *ctx) {
    char filter[200], keep_track[PATH_CAP];
    const CatalogItem *current = content_selected_vehicle(catalog);
    const CatalogItem *track = content_selected_track(catalog);
    const char *keep_path = current ? current->path : 0;
    str_copy(keep_track, sizeof(keep_track), track ? track->path : g_keep_track);
    g_keep_track[0] = 0;
    const char *mod_filter = rfm && rfm->vehicle_filter[0] ? rfm->vehicle_filter : "*";
    char vdir[PATH_CAP], tdir[PATH_CAP];
    int i;
    scan_root("VehiclesDir", "GameData\\Vehicles\\", vdir, sizeof(vdir));
    scan_root("TracksDir", "GameData\\Locations\\", tdir, sizeof(tdir));
    /* The mod's VehiclesDir and its TBC registry: every *.tbc under it, in the game's order (spec_shared 1.1.3). */
    vref_mod_begin(vdir[0] ? vdir : g_scan_vehicles);
    for (i = 0; i < g_tbc_count; i++) {
        if (under(g_tbcs[i], vdir)) vref_tbc_add(g_tbcs[i]);
    }
    accept_vehicles(catalog, vdir, mod_filter);
    snprintf(filter, sizeof(filter), "%s !AI_ONLY", mod_filter);
    catalog->visible_count = 0;
    for (i = 0; i < catalog->vehicle_count; i++) {
        const CatalogItem *car = &catalog->vehicles[i];
        if (!car->accepted || !rfm_filter_match(filter, car->classes)) {
            continue;
        }
        if (catalog->only_owned && owned && !owned(ctx, car)) {
            continue;
        }
        catalog->visible[catalog->visible_count++] = i;
    }
    if (catalog->visible_count > 1) {
        qsort(catalog->visible, (size_t)catalog->visible_count, sizeof(int), cmp_vehicle);
    }
    /* The mod's scenes (setup.cpp, sub_47CAF0 and sub_47BA20; spec_petits_systemes 5), in the scan's order under
       TracksDir: a scene whose file name (with .scn) has more than 23 characters is left out; a scene whose GDB does not
       pass the rFm's Track Filter is left out; a scene of the same name (without case, without the extension) as one
       taken before is left out without a word; a scene without its GDB is taken whatever the filter (its GDB tree is
       empty), with the game's warning. (The game's test "matches an existing scene" compares a name with .scn to the
       names kept without it: it never fires.) */
    catalog->visible_track_count = 0;
    g_scn_listed = g_scn_long = g_scn_filter = g_scn_same = g_scn_nogdb = 0;
    g_scn_nogdb_first[0] = 0;
    for (i = 0; i < catalog->track_count; i++) {
        const CatalogItem *t = &catalog->tracks[i];
        int k, same = 0;
        if (!under(t->path, tdir)) continue;
        g_scn_listed++;
        if (t->scn_len > 23) {
            g_scn_long++;
            continue;
        }
        if (!t->no_gdb && rfm && rfm->track_filter[0] && !rfm_filter_match(rfm->track_filter, t->classes)) {
            g_scn_filter++;
            continue;
        }
        for (k = 0; k < catalog->visible_track_count && !same; k++) same = strcasecmp(catalog->tracks[catalog->visible_tracks[k]].stem, t->stem) == 0;
        if (same) {
            /* The port's, in a multiplayer session (modfs.h modfs_session; docs/MULTIPLAYER.md, "Same name, other
               content"): the scene of that name that the session's archives hold (the server's) takes the place of the
               one taken before. */
            if (!t->no_gdb && modfs_session_has(t->path) && !modfs_session_has(catalog->tracks[catalog->visible_tracks[k - 1]].path))
                catalog->visible_tracks[k - 1] = i;
            g_scn_same++;
            continue;
        }
        if (t->no_gdb) {
            g_scn_nogdb++;
            if (!g_scn_nogdb_first[0]) {
                size_t n = strlen(t->path);
                snprintf(g_scn_nogdb_first, sizeof(g_scn_nogdb_first), "%.*s.scn", (int)(n > 4 ? n - 4 : n), t->path);
            }
        }
        catalog->visible_tracks[catalog->visible_track_count++] = i;
    }
    if (catalog->visible_track_count > 1) {
        qsort(catalog->visible_tracks, (size_t)catalog->visible_track_count, sizeof(int), cmp_track);
    }
    /* The track chosen stays chosen when the new list has it, the game's rule at a change of series (its scene kept by
       name in the scenes read again, sub_4654D0 -> sub_47D2B0 -> sub_47C9A0): the place in the list is another track
       when the series lists others (PORTING "Change of series (port choice)"). */
    for (i = 0; keep_track[0] && i < catalog->visible_track_count; i++) {
        if (strcasecmp(catalog->tracks[catalog->visible_tracks[i]].path, keep_track) == 0) {
            catalog->track_pick = i;
            break;
        }
    }
    if (catalog->track_pick >= catalog->visible_track_count) {
        catalog->track_pick = 0;
    }
    build_track_rows(catalog);
    build_rows(catalog);
    catalog->row_pick = 0;
    catalog->vehicle_pick = 0;
    for (i = 0; i < catalog->row_count; i++) {
        if (catalog->rows[i].team_first >= 0) {
            catalog->row_pick = i;
            break;
        }
    }
    if (keep_path) {
        content_select_vehicle(catalog, keep_path);
    }
}

static int team_end(const Catalog *catalog, int first) {
    const CatalogItem *a = &catalog->vehicles[catalog->visible[first]];
    int i = first + 1;
    while (i < catalog->visible_count) {
        const CatalogItem *b = &catalog->vehicles[catalog->visible[i]];
        if (strcasecmp(a->team, b->team) != 0 || strcasecmp(a->category, b->category) != 0) {
            break;
        }
        i++;
    }
    return i;
}

int content_team_range(const Catalog *catalog, int row, int *first, int *end) {
    if (row < 0 || row >= catalog->row_count || catalog->rows[row].team_first < 0) {
        return 0;
    }
    *first = catalog->rows[row].team_first;
    *end = team_end(catalog, *first);
    return 1;
}

int content_row_car_count(const Catalog *catalog) {
    int first;
    if (catalog->row_pick < 0 || catalog->row_pick >= catalog->row_count) {
        return 0;
    }
    first = catalog->rows[catalog->row_pick].team_first;
    return first < 0 ? 0 : team_end(catalog, first) - first;
}

const CatalogItem *content_row_car(const Catalog *catalog, int index) {
    int first;
    if (index < 0 || index >= content_row_car_count(catalog)) {
        return 0;
    }
    first = catalog->rows[catalog->row_pick].team_first;
    return &catalog->vehicles[catalog->visible[first + index]];
}

const CatalogItem *content_selected_vehicle(const Catalog *catalog) {
    return content_row_car(catalog, catalog->vehicle_pick);
}

const CatalogItem *content_selected_track(const Catalog *catalog) {
    if (catalog->track_pick < 0 || catalog->track_pick >= catalog->visible_track_count) {
        return 0;
    }
    return &catalog->tracks[catalog->visible_tracks[catalog->track_pick]];
}

int content_select_vehicle(Catalog *catalog, const char *path) {
    int r;
    for (r = 0; r < catalog->row_count; r++) {
        int first = catalog->rows[r].team_first;
        int end, i;
        if (first < 0) {
            continue;
        }
        end = team_end(catalog, first);
        for (i = first; i < end; i++) {
            if (strcasecmp(catalog->vehicles[catalog->visible[i]].path, path) == 0) {
                catalog->row_pick = r;
                catalog->vehicle_pick = i - first;
                return 1;
            }
        }
    }
    return 0;
}

/* ---- skins of a vehicle (spec_modeles_voiture 6.4.1, sub_47ADE0 as a landmark) ---- */

typedef struct SkinList {
    SkinEntry *entries;
    int count;
    int built;
} SkinList;

/* One per catalog vehicle, made when first asked for. */
static SkinList *g_skins;
static int g_skin_lists;
static unsigned g_skin_us_total, g_skin_us_max;

typedef struct SkinScan {
    const char *stem;      /* the .veh file name without its extension */
    char stem_skins[160];  /* <stem>Skins */
    SkinEntry *entries;
    int count, cap;
} SkinScan;

static int name_order(const void *a, const void *b) {
    const char *l = *(const char *const *)a, *r = *(const char *const *)b;
    int c = strcasecmp(l, r);
    return c ? c : strcmp(l, r);
}

/* A line as the game's settings reader leaves it (sub_60AE60): cut at //, blanks off both ends, and outside quotes
   upper case with the blanks between parentheses taken out; quoted text as written. */
static size_t settings_line(const char *in, size_t n, char *out, size_t cap) {
    size_t i, len = 0, start = 0;
    int quoted = 0, parens = 0;
    for (i = 0; i + 1 < n; i++) {
        if (in[i] == '/' && in[i + 1] == '/') {
            n = i;
            break;
        }
    }
    while (start < n && isspace((unsigned char)in[start])) start++;
    while (n > start && isspace((unsigned char)in[n - 1])) n--;
    for (i = start; i < n && len + 1 < cap; i++) {
        char c = in[i];
        if (c == '"') {
            quoted = !quoted;
        } else if (!quoted) {
            if (c == '(') parens++;
            else if (c == ')' && parens > 0) parens--;
            else if (parens > 0 && (c == ' ' || c == '\t')) continue;
            c = (char)toupper((unsigned char)c);
        }
        out[len++] = c;
    }
    out[len] = 0;
    return len;
}

/* "KEY=value" of a normalized line (sub_60B1B0): the text after the first '=', its leading quotes skipped, up to the
   next quote. 0 when the key differs or the value is empty. */
static int skin_value(const char *line, const char *key, const char **value, size_t *n) {
    size_t k = strlen(key);
    const char *v;
    if (strncmp(line, key, k) != 0 || line[k] != '=') return 0;
    v = line + k + 1;
    while (*v == '"') v++;
    *n = strcspn(v, "\"");
    *value = v;
    return *n > 0;
}

/* The .txt of a skin image: description= (the label), painter=, and the other non-empty lines; the last
   description or painter read wins. */
static void skin_text(SkinEntry *e, const char *path) {
    uint8_t *data = 0;
    size_t size = 0, used = 0, cap = 0;
    char *lines = 0;
    const char *p;
    if (!read_file(path, &data, &size)) return;
    for (p = (const char *)data; *p;) {
        size_t n = strcspn(p, "\n");
        char line[512];
        const char *value;
        size_t vn, len = settings_line(p, n, line, sizeof(line));
        p += n;
        if (*p) p++;
        if (!len) continue;
        if (skin_value(line, "DESCRIPTION", &value, &vn)) {
            e->label = intern_n(value, vn);
        } else if (skin_value(line, "PAINTER", &value, &vn)) {
            e->painter = intern_n(value, vn);
        } else {
            if (used + len + 2 > cap) {
                cap = cap ? cap * 2 : 256;
                while (cap < used + len + 2) cap *= 2;
                lines = xrealloc(lines, cap);
            }
            memcpy(lines + used, line, len);
            used += len;
            lines[used++] = '\n';
        }
    }
    if (used) e->lines = intern_n(lines, used);
    free(lines);
    free(data);
}

static int skin_image(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && (strcasecmp(dot, ".dds") == 0 || strcasecmp(dot, ".tga") == 0 || strcasecmp(dot, ".bmp") == 0);
}

/* A folder: its sub-folders first, then its own files, each kind sorted by name without case (the game takes the
   system's order, alphabetical on NTFS; the Vita's is not). An image is a skin when its name less its last extension
   is the VEH's, or when the folder holding it is named <VEH>Skins or Skins. */
static void skin_walk(SkinScan *sc, const char *abs, const char *rel, const char *folder, int depth) {
    const char *names, *name;
    const unsigned char *is_dir;
    const char **subs, **files;
    int count = fs_listing(abs, &names, &is_dir), i, nd = 0, nf = 0, in_skins;
    if (count <= 0 || depth > 32) return;
    subs = xmalloc((size_t)count * sizeof(*subs));
    files = xmalloc((size_t)count * sizeof(*files));
    for (i = 0, name = names; i < count; i++, name += strlen(name) + 1) {
        if (!name[0] || str_eq(name, ".") || str_eq(name, "..")) continue;
        if (is_dir[i]) subs[nd++] = name;
        else files[nf++] = name;
    }
    qsort(subs, (size_t)nd, sizeof(*subs), name_order);
    qsort(files, (size_t)nf, sizeof(*files), name_order);
    for (i = 0; i < nd; i++) {
        char child[PATH_CAP], child_rel[320];
        snprintf(child, sizeof(child), "%s/%s", abs, subs[i]);
        snprintf(child_rel, sizeof(child_rel), "%s%s\\", rel, subs[i]);
        skin_walk(sc, child, child_rel, subs[i], depth + 1);
    }
    in_skins = strcasecmp(folder, sc->stem_skins) == 0 || strcasecmp(folder, "Skins") == 0;
    for (i = 0; i < nf; i++) {
        const char *dot;
        char text_name[300], path[PATH_CAP];
        size_t base_len;
        SkinEntry *e;
        int k;
        if (!skin_image(files[i])) continue;
        dot = strrchr(files[i], '.');
        base_len = (size_t)(dot - files[i]);
        if (!in_skins && !(strlen(sc->stem) == base_len && strncasecmp(files[i], sc->stem, base_len) == 0)) continue;
        if (sc->count >= sc->cap) {
            sc->cap = sc->cap ? sc->cap * 2 : 4;
            sc->entries = xrealloc(sc->entries, (size_t)sc->cap * sizeof(SkinEntry));
        }
        e = &sc->entries[sc->count++];
        snprintf(path, sizeof(path), "%s%s", rel, files[i]);
        e->path = intern(path);
        e->label = intern_n(files[i], base_len);
        e->painter = "";
        e->lines = "";
        /* Same path, extension replaced by .txt (found without case, as on Windows). */
        snprintf(text_name, sizeof(text_name), "%.*s.txt", (int)base_len, files[i]);
        for (k = 0; k < nf; k++) {
            if (strcasecmp(files[k], text_name) == 0) {
                snprintf(path, sizeof(path), "%s/%s", abs, files[k]);
                skin_text(e, path);
                break;
            }
        }
    }
    free(subs);
    free(files);
}

int content_skins(const CatalogItem *vehicle, const SkinEntry **entries) {
    SkinList *list;
    int index;
    *entries = 0;
    if (!vehicle || vehicle < g_catalog.vehicles || vehicle >= g_catalog.vehicles + g_catalog.vehicle_count) return 0;
    index = (int)(vehicle - g_catalog.vehicles);
    if (!g_skins) {
        g_skins = xmalloc((size_t)(g_catalog.vehicle_count + 1) * sizeof(SkinList));
        memset(g_skins, 0, (size_t)(g_catalog.vehicle_count + 1) * sizeof(SkinList));
    }
    list = &g_skins[index];
    if (!list->built) {
        uint64_t t0 = thread_now_us();
        SkinScan sc;
        char dir[PATH_CAP];
        const char *folder;
        unsigned us;
        memset(&sc, 0, sizeof(sc));
        sc.stem = vehicle->stem;
        snprintf(sc.stem_skins, sizeof(sc.stem_skins), "%sSkins", vehicle->stem);
        parent_of(vehicle->path, dir, sizeof(dir));
        folder = strrchr(dir, '/');
        /* Each folder of the walk is listed once, the .txt found in that listing; freed after. */
        fs_cache_begin();
        skin_walk(&sc, dir, "", folder ? folder + 1 : dir, 0);
        fs_cache_end();
        list->entries = sc.entries;
        list->count = sc.count;
        list->built = 1;
        us = (unsigned)(thread_now_us() - t0);
        g_skin_lists++;
        g_skin_us_total += us;
        if (us > g_skin_us_max) g_skin_us_max = us;
    }
    *entries = list->entries;
    return list->count;
}

static void skins_free(void) {
    int i;
    for (i = 0; g_skins && i < g_catalog.vehicle_count; i++) free(g_skins[i].entries);
    free(g_skins);
    g_skins = 0;
    g_skin_lists = 0;
    g_skin_us_total = g_skin_us_max = 0;
}

void content_skin_stats(int *lists, unsigned *total_us, unsigned *max_us) {
    *lists = g_skin_lists;
    *total_us = g_skin_us_total;
    *max_us = g_skin_us_max;
}
