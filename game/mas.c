/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mas.h"

#include "fsutil.h"
#include "modfs.h"
#include "plat.h"
#include "port.h"

#include <strings.h>
#include <zlib.h>

/* Port measure: time reading archives (opens included) and inflating members, archives opened. */
static uint64_t g_io_us, g_zlib_us;
static unsigned g_opens;

void mas_stats(uint64_t *io_us, uint64_t *zlib_us, unsigned *opens) {
    *io_us = g_io_us;
    *zlib_us = g_zlib_us;
    *opens = g_opens;
}

static unsigned bucket_hash(const char *name) {
    unsigned hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        hash ^= *p;
        hash *= 16777619u;
    }
    return hash;
}

static unsigned bucket_for(const char *name) {
    return bucket_hash(name) % 1024;
}

static void store(MasLibrary *lib, const char *name, const uint8_t *packed, uint32_t packed_size) {
    unsigned bucket = bucket_for(name);
    for (MasFile *file = lib->buckets[bucket]; file; file = file->next) {
        if (str_eq(file->name, name)) {
            free(file->data);
            file->data = 0;
            file->size = 0;
            file->packed = packed;
            file->packed_size = packed_size;
            return;
        }
    }
    MasFile *file = xmalloc(sizeof(*file));
    file->name = xstrdup(name);
    file->data = 0;
    file->size = 0;
    file->packed = packed;
    file->packed_size = packed_size;
    file->next = lib->buckets[bucket];
    lib->buckets[bucket] = file;
    lib->count++;
}

/* mas.h. */
size_t mas_member_name(const uint8_t *field, char *out, size_t cap, int lower) {
    size_t n = 0;
    while (n < 0xEC && n + 1 < cap && field[n] != 0) {
        char c = (char)field[n];
        out[n] = lower && c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
        n++;
    }
    out[n] = 0;
    return n;
}

static int same_entry(const char *entry, const char *want) {
    char left[120];
    char right[160];
    const char *base;
    str_copy(left, sizeof(left), entry);
    str_tolower(left);
    str_copy(right, sizeof(right), want);
    str_tolower(right);
    base = strrchr(right, '/');
    if (!base) {
        base = strrchr(right, '\\');
    }
    base = base ? base + 1 : right;
    return str_eq(left, base);
}

/* unpacked: the size the archive's directory gives (0 unknown); the first buffer is that size and a byte, so a member
   inflates without growing its buffer. A wrong size only costs the growth below: the bytes are the same. */
static uint8_t *inflate_member(const uint8_t *src, uint32_t compressed, size_t unpacked, size_t *out_size) {
    size_t cap = 256 * 1024;
    size_t produced = 0;
    uint8_t *out;
    z_stream stream;
    int rc;
    const size_t limit = 24 * 1024 * 1024;
    if (compressed == 0 || compressed > limit) {
        return 0;
    }
    if (unpacked > 0 && unpacked < limit) {
        cap = unpacked + 1;
    } else if (cap < (size_t)compressed + 64) {
        cap = (size_t)compressed + 64;
    }
    out = malloc(cap);
    if (!out) {
        return 0;
    }
    memset(&stream, 0, sizeof(stream));
    stream.next_in = (Bytef *)src;
    stream.avail_in = compressed;
    stream.next_out = out;
    stream.avail_out = (uInt)cap;
    if (inflateInit(&stream) != Z_OK) {
        free(out);
        return 0;
    }
    while ((rc = inflate(&stream, Z_NO_FLUSH)) == Z_OK) {
        if (stream.total_out == produced) {
            break;
        }
        produced = stream.total_out;
        if (stream.avail_out != 0) {
            continue;
        }
        if (cap >= limit) {
            rc = Z_MEM_ERROR;
            break;
        }
        {
            size_t next = cap * 2;
            uint8_t *grown;
            if (next > limit) {
                next = limit;
            }
            grown = realloc(out, next);
            if (!grown) {
                mem_fail("a file of an archive (not loaded)", next);
                rc = Z_MEM_ERROR;
                break;
            }
            out = grown;
            stream.next_out = out + cap;
            stream.avail_out = (uInt)(next - cap);
            cap = next;
        }
    }
    inflateEnd(&stream);
    if (rc != Z_STREAM_END || stream.total_out == 0) {
        free(out);
        return 0;
    }
    if (stream.total_out < cap) {
        uint8_t *tight = realloc(out, stream.total_out);
        if (tight) {
            out = tight;
        }
    }
    *out_size = stream.total_out;
    return out;
}

int mas_extract(const uint8_t *archive, size_t archive_size, const char *name, uint8_t **out, size_t *out_size) {
    uint32_t count;
    size_t directory_end;
    size_t cursor;
    uint32_t index;
    if (!archive || !name || !name[0] || !out || archive_size < 0x120) {
        return 0;
    }
    count = (uint32_t)archive[20] | ((uint32_t)archive[21] << 8) | ((uint32_t)archive[22] << 16) | ((uint32_t)archive[23] << 24);
    directory_end = 0x20 + (size_t)count * 0x100;
    if (count == 0 || directory_end > archive_size) {
        return 0;
    }
    cursor = directory_end - 4;
    for (index = 0; index < count; index++) {
        const uint8_t *record = archive + 0x20 + index * 0x100;
        char entry[120];
        size_t n = mas_member_name(record, entry, sizeof(entry), 0);
        uint32_t compressed;
        compressed = (uint32_t)record[0xF4] | ((uint32_t)record[0xF5] << 8) | ((uint32_t)record[0xF6] << 16) | ((uint32_t)record[0xF7] << 24);
        if (n == 0 || cursor + compressed > archive_size) {
            return 0;
        }
        if (same_entry(entry, name)) {
            uint8_t *bytes = inflate_member(archive + cursor, compressed, 0, out_size);
            if (!bytes) {
                return 0;
            }
            *out = bytes;
            return 1;
        }
        cursor += compressed;
    }
    return 0;
}

static uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The base name of a wanted member, lower-cased: members are matched without their folder (spec_shared.md 2.3). */
static void member_key(const char *name, char *out, size_t cap) {
    const char *base = name;
    const char *p;
    for (p = name; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    str_copy(out, cap, base);
    str_tolower(out);
}

/* A file's identity as plat_stat gives it: its size and its dates (an archive's member: its own date and its archive's). */
static uint64_t stat_ident(const PlatStat *st) {
    const PlatTime *t[2] = {&st->mtime, &st->ctime};
    uint64_t h = 1469598103934665603ull ^ st->size;
    int k;
    for (k = 0; k < 2; k++) {
        uint64_t v = ((uint64_t)t[k]->year << 40) ^ ((uint64_t)t[k]->month << 36) ^ ((uint64_t)t[k]->day << 31) ^ ((uint64_t)t[k]->hour << 26) ^
                     ((uint64_t)t[k]->minute << 20) ^ ((uint64_t)t[k]->second << 14) ^ (uint64_t)t[k]->microsecond;
        h = (h ^ v) * 1099511628211ull;
    }
    return h;
}

int mas_index_open(MasIndex *index, const char *path) {
    uint8_t header[0x1C];
    uint8_t *dir = 0;
    uint32_t count, i;
    int64_t file_size, data_start;
    int fd;
    memset(index, 0, sizeof(*index));
    fd = plat_open(path, PLAT_O_READ);
    g_opens++;
    if (fd < 0) {
        return 0;
    }
    file_size = plat_seek(fd, 0, PLAT_SEEK_END);
    plat_seek(fd, 0, PLAT_SEEK_SET);
    if (plat_read(fd, header, sizeof(header)) != (int)sizeof(header)) {
        plat_close(fd);
        return 0;
    }
    count = rd32le(header + 20);
    data_start = 0x1C + (uint64_t)count * 0x100;
    if (count == 0 || count > 65536 || data_start > file_size) {
        plat_close(fd);
        return 0;
    }
    dir = malloc((size_t)count * 0x100);
    index->entries = malloc((size_t)count * sizeof(MasEntry));
    if (!dir || !index->entries || plat_read(fd, dir, count * 0x100) != (int)(count * 0x100)) {
        free(dir);
        free(index->entries);
        index->entries = 0;
        plat_close(fd);
        return 0;
    }
    /* Kept open for the extracts that follow (mas_index_close, mas_index_free). */
    index->fd1 = fd + 1;
    for (i = 0; i < count; i++) {
        const uint8_t *record = dir + i * 0x100;
        MasEntry *e = &index->entries[index->count];
        uint32_t flags = rd32le(record);
        uint32_t offset = rd32le(record + 0xF0);
        uint32_t unpacked = rd32le(record + 0xF4);
        uint32_t stored = rd32le(record + 0xF8);
        size_t n = mas_member_name(record + 4, e->name, sizeof(e->name), 1);
        e->raw = (flags & 0x10u) == 0;
        e->size = e->raw ? unpacked : stored;
        if (n == 0 || data_start + (uint64_t)offset + (uint64_t)e->size > file_size) {
            continue;
        }
        e->offset = (uint32_t)(data_start + offset);
        e->unpacked = unpacked;
        index->count++;
    }
    free(dir);
    str_copy(index->path, sizeof(index->path), path);
    {
        PlatStat st;
        index->gen = modfs_generation();
        index->ident = plat_stat(path, &st) == 0 ? stat_ident(&st) : 0;
    }
    /* Names by hash, inserted in directory order: of two entries of one name the first is met first, as by the
       directory walk it replaces (a few thousand names, looked up once per file a load asks for). */
    if (index->count > 0) {
        index->slot_cap = 64;
        while (index->slot_cap < (uint32_t)index->count * 2) index->slot_cap *= 2;
        index->slots = calloc(index->slot_cap, sizeof(uint32_t));
        for (i = 0; index->slots && i < (uint32_t)index->count; i++) {
            uint32_t h = bucket_hash(index->entries[i].name) & (index->slot_cap - 1);
            while (index->slots[h]) h = (h + 1) & (index->slot_cap - 1);
            index->slots[h] = i + 1;
        }
    }
    if (index->count <= 0) mas_index_close(index);
    return index->count > 0;
}

/* After a change of the series' archive (modfs_generation), the directory read again when the file at its path is
   another one (its size or its dates differ): the offsets are that file's. The index is the caller's own object (the
   const of the lookups covers its contents, not this state); the change happens in the menus, while nothing loads. */
static void index_fresh(MasIndex *ix) {
    char path[PATH_CAP];
    PlatStat st;
    if (ix->gen == modfs_generation() || !ix->path[0]) return;
    ix->gen = modfs_generation();
    if (plat_stat(ix->path, &st) == 0 && stat_ident(&st) == ix->ident) return;
    str_copy(path, sizeof(path), ix->path);
    mas_index_free(ix);
    mas_index_open(ix, path);
}

static const MasEntry *index_entry(const MasIndex *index, const char *name) {
    char key[sizeof(((MasEntry *)0)->name)];
    int i;
    index_fresh((MasIndex *)index);
    if (!index->entries || !name || !name[0]) {
        return 0;
    }
    member_key(name, key, sizeof(key));
    if (index->slots) {
        uint32_t h = bucket_hash(key) & (index->slot_cap - 1);
        while (index->slots[h]) {
            const MasEntry *e = &index->entries[index->slots[h] - 1];
            if (str_eq(e->name, key)) return e;
            h = (h + 1) & (index->slot_cap - 1);
        }
        return 0;
    }
    for (i = 0; i < index->count; i++) {
        if (str_eq(index->entries[i].name, key)) {
            return &index->entries[i];
        }
    }
    return 0;
}

/* size bytes at offset of the archive, through the descriptor kept open; a failed read opens the archive again once
   (a descriptor may not survive the console's sleep). */
static int index_read(MasIndex *index, uint32_t offset, uint8_t *buf, uint32_t size) {
    uint64_t t0 = thread_now_us();
    int attempt, ok = 0;
    for (attempt = 0; attempt < 2 && !ok; attempt++) {
        if (!index->fd1) {
            int fd = plat_open(index->path, PLAT_O_READ);
            g_opens++;
            if (fd < 0) break;
            index->fd1 = fd + 1;
        }
        ok = plat_pread(index->fd1 - 1, buf, size, offset) == (int)size;
        if (!ok) mas_index_close(index);
    }
    g_io_us += thread_now_us() - t0;
    return ok;
}

void mas_index_close(MasIndex *index) {
    if (index->fd1) {
        plat_close(index->fd1 - 1);
        index->fd1 = 0;
    }
}

int mas_index_has(const MasIndex *index, const char *name) {
    return index_entry(index, name) != 0;
}

/* A zlib member inflated straight into its destination: the stored bytes are read from the archive a slice at a time
   (MAS_SLICE), so the load never holds the whole compressed member beside the inflated one (port memory measure: the
   peak of a big texture was its stored size plus its unpacked size). The destination is the size the directory gives
   and a byte; the bytes, the 24 MiB limit and the growth when the directory's size is wrong are inflate_member's. */
#define MAS_SLICE (256u * 1024u)
/* The port's choice PORT_MAS_MEMBER_MAX (port.h): 64 MiB on the Vita; 0, no limit (a member's size has 32 bits). */
static size_t member_max(void) {
    float v = port_fixed(PORT_MAS_MEMBER_MAX);
    return v > 0.0f ? (size_t)v : (size_t)0xFFFFFFFFu;
}
#define MAS_MEMBER_MAX member_max()

static uint8_t *inflate_from_archive(MasIndex *index, const MasEntry *e, size_t *out_size) {
    /* A member may be as large as its directory says, up to MAS_MEMBER_MAX (the game has no limit; RallyWorld's safety
       car body, SAMUR.GMT, is 25 MiB: with the 24 MiB limit of before it was refused after a buffer grown to that
       limit, and the car had no body). The buffer grown by doubling, when the directory's size is wrong, stops there
       too. */
    const size_t limit = MAS_MEMBER_MAX;
    size_t cap = 256 * 1024, fed = 0;
    uint32_t slice_cap = e->size < MAS_SLICE ? e->size : MAS_SLICE;
    uint8_t *out, *slice;
    z_stream stream;
    int rc = Z_OK, guard = 0;
    if (e->size == 0 || e->size > limit) {
        return 0;
    }
    if (e->unpacked > 0 && e->unpacked <= limit) {
        cap = (size_t)e->unpacked + 1;
    } else if (cap < (size_t)e->size + 64) {
        cap = (size_t)e->size + 64;
    }
    slice = malloc(slice_cap);
    if (!slice) slice = mem_try(slice_cap, "a file of an archive (not loaded)");
    out = slice ? mem_try(cap, "a file of an archive (not loaded)") : 0;
    if (!out) {
        free(slice);
        return 0;
    }
    memset(&stream, 0, sizeof(stream));
    stream.next_out = out;
    stream.avail_out = (uInt)cap;
    if (inflateInit(&stream) != Z_OK) {
        free(slice);
        free(out);
        return 0;
    }
    for (;;) {
        uint64_t t0;
        if (stream.avail_in == 0 && fed < e->size) {
            uint32_t n = e->size - (uint32_t)fed < slice_cap ? e->size - (uint32_t)fed : slice_cap;
            if (!index_read(index, e->offset + (uint32_t)fed, slice, n)) {
                rc = Z_ERRNO;
                break;
            }
            fed += n;
            stream.next_in = slice;
            stream.avail_in = n;
        }
        if (stream.avail_out == 0) {
            size_t next = cap * 2;
            uint8_t *grown;
            if (cap >= limit) {
                rc = Z_MEM_ERROR;
                break;
            }
            if (next > limit) next = limit;
            grown = realloc(out, next);
            if (!grown) {
                mem_fail("a file of an archive (not loaded)", next);
                rc = Z_MEM_ERROR;
                break;
            }
            out = grown;
            stream.next_out = out + cap;
            stream.avail_out = (uInt)(next - cap);
            cap = next;
        }
        t0 = thread_now_us();
        rc = inflate(&stream, Z_NO_FLUSH);
        g_zlib_us += thread_now_us() - t0;
        if (rc == Z_STREAM_END) break;
        if (rc == Z_BUF_ERROR) {
            /* No progress: more input or more room is needed; with neither left the member is cut short. */
            if ((stream.avail_in == 0 && fed >= e->size) || ++guard > 4) break;
            continue;
        }
        if (rc != Z_OK) break;
        guard = 0;
    }
    inflateEnd(&stream);
    free(slice);
    if (rc != Z_STREAM_END || stream.total_out == 0) {
        free(out);
        return 0;
    }
    if (stream.total_out < cap) {
        uint8_t *tight = realloc(out, stream.total_out);
        if (tight) {
            out = tight;
        }
    }
    *out_size = stream.total_out;
    return out;
}

int mas_index_extract(const MasIndex *index, const char *name, uint8_t **out, size_t *out_size) {
    const MasEntry *e = index_entry(index, name);
    uint8_t *packed;
    uint8_t *bytes;
    if (!e) {
        return 0;
    }
    if (!e->raw) {
        /* The descriptor is the index's own state, not its contents: the const of the lookup does not cover it. */
        bytes = inflate_from_archive((MasIndex *)index, e, out_size);
        if (!bytes) {
            return 0;
        }
        *out = bytes;
        return 1;
    }
    packed = mem_try(e->size ? e->size + 1 : 1, "a file of an archive (not loaded)");
    if (!packed) {
        return 0;
    }
    if (!index_read((MasIndex *)index, e->offset, packed, e->size)) {
        free(packed);
        return 0;
    }
    /* Stored as is: the bytes are the file. A NUL after them, like read_file, for text members. */
    packed[e->size] = 0;
    *out = packed;
    *out_size = e->size;
    return 1;
}

/* The first `want` bytes of a member and its whole size, without reading the rest (port: the sizes of the textures a
   load is about to make, for the GPU memory budget). A zlib member is inflated from its first stored bytes only. */
int mas_index_peek(const MasIndex *index, const char *name, uint8_t *head, size_t want, size_t *got, size_t *full) {
    const MasEntry *e = index_entry(index, name);
    uint8_t in[1024];
    uint32_t n;
    z_stream stream;
    int rc;
    if (!e) return 0;
    *got = 0;
    if (e->raw) {
        n = e->size < want ? e->size : (uint32_t)want;
        if (n && !index_read((MasIndex *)index, e->offset, head, n)) return 0;
        *got = n;
        *full = e->size;
        return 1;
    }
    *full = e->unpacked;
    n = e->size < sizeof(in) ? e->size : (uint32_t)sizeof(in);
    if (!n || !want || !index_read((MasIndex *)index, e->offset, in, n)) return n == 0 || want == 0;
    memset(&stream, 0, sizeof(stream));
    if (inflateInit(&stream) != Z_OK) return 0;
    stream.next_in = in;
    stream.avail_in = n;
    stream.next_out = head;
    stream.avail_out = (uInt)want;
    rc = inflate(&stream, Z_SYNC_FLUSH);
    *got = (size_t)stream.total_out;
    inflateEnd(&stream);
    return rc == Z_OK || rc == Z_STREAM_END || rc == Z_BUF_ERROR;
}

void mas_index_free(MasIndex *index) {
    mas_index_close(index);
    free(index->entries);
    free(index->slots);
    memset(index, 0, sizeof(*index));
}

int mas_load(MasLibrary *lib, uint8_t *data, size_t size) {
    uint32_t count;
    size_t directory_end;
    size_t cursor;
    uint32_t index;
    if (size < 0x120 || lib->blob_count >= MAS_BLOBS) {
        return 0;
    }
    count = (uint32_t)data[20] | ((uint32_t)data[21] << 8) | ((uint32_t)data[22] << 16) | ((uint32_t)data[23] << 24);
    directory_end = 0x20 + (size_t)count * 0x100;
    if (count == 0 || directory_end > size) {
        return 0;
    }
    cursor = directory_end - 4;
    if (cursor + 2 > size || !(data[cursor] == 0x78 && (data[cursor + 1] == 0x9c || data[cursor + 1] == 0xda || data[cursor + 1] == 0x01))) {
        return 0;
    }
    lib->blobs[lib->blob_count++] = data;
    for (index = 0; index < count; index++) {
        const uint8_t *record = data + 0x20 + index * 0x100;
        char name[120];
        size_t n = mas_member_name(record, name, sizeof(name), 1);
        uint32_t compressed;
        compressed = (uint32_t)record[0xF4] | ((uint32_t)record[0xF5] << 8) | ((uint32_t)record[0xF6] << 16) | ((uint32_t)record[0xF7] << 24);
        if (n == 0 || cursor + compressed > size) {
            break;
        }
        store(lib, name, data + cursor, compressed);
        cursor += compressed;
    }
    lib->archives++;
    return 1;
}

static const MasFile *find_entry(const MasLibrary *lib, const char *name) {
    char key[160];
    const char *base;
    unsigned bucket;
    if (!name || !name[0]) {
        return 0;
    }
    str_copy(key, sizeof(key), name);
    str_tolower(key);
    base = strrchr(key, '/');
    if (!base) {
        base = strrchr(key, '\\');
    }
    base = base ? base + 1 : key;
    bucket = bucket_for(base);
    for (MasFile *file = lib->buckets[bucket]; file; file = file->next) {
        if (str_eq(file->name, base)) {
            return file;
        }
    }
    return 0;
}

/* Members stay compressed in the library; a lookup inflates one until mas_release(). */
const MasFile *mas_find(const MasLibrary *lib, const char *name) {
    MasFile *file = (MasFile *)find_entry(lib, name);
    if (file && !file->data) {
        file->data = inflate_member(file->packed, file->packed_size, 0, &file->size);
        if (!file->data) {
            file->size = 0;
            return 0;
        }
    }
    return file;
}

void mas_release(const MasFile *file) {
    MasFile *f = (MasFile *)file;
    if (f) {
        free(f->data);
        f->data = 0;
        f->size = 0;
    }
}

void mas_free(MasLibrary *lib) {
    int i;
    for (i = 0; i < 1024; i++) {
        MasFile *file = lib->buckets[i];
        while (file) {
            MasFile *next = file->next;
            free(file->name);
            free(file->data);
            free(file);
            file = next;
        }
        lib->buckets[i] = 0;
    }
    for (i = 0; i < lib->blob_count; i++) {
        free(lib->blobs[i]);
    }
    lib->blob_count = 0;
    lib->count = 0;
}

/* ---- scene file window (spec_shared.md 2) ---- */

void mas_search_init(MasSearch *s, const char *root, const char *base) {
    memset(s, 0, sizeof(*s));
    str_copy(s->dirs[0].path, sizeof(s->dirs[0].path), root ? root : "");
    s->dirs[0].count = -1;
    s->dir_count = 1;
    str_copy(s->base, sizeof(s->base), base ? base : "");
}

static int is_dir(const char *path) {
    PlatStat st;
    return path[0] && plat_stat(path, &st) >= 0 && st.is_dir;
}

/* "." and an empty value stand for the base folder. */
static int resolve_dir(const char *from, const char *rel, char *out, size_t cap) {
    const char *p = rel;
    while (*p == '.' && (p[1] == 0 || p[1] == '\\' || p[1] == '/')) {
        p += p[1] ? 2 : 1;
    }
    if (!from[0]) {
        return 0;
    }
    if (!*p) {
        str_copy(out, cap, from);
        return is_dir(out);
    }
    return resolve_from(from, p, out, cap) && is_dir(out);
}

int mas_search_path(MasSearch *s, const char *value) {
    char rel[256];
    char path[PATH_CAP];
    size_t n;
    int i, ok;
    str_copy(rel, sizeof(rel), value ? value : "");
    str_trim(rel);
    n = strlen(rel);
    while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) {
        rel[--n] = 0;
    }
    if (s->dir_count >= 1 + MAS_SEARCH_PATHS) {
        return 0;
    }
    /* "." is the base folder; anything else is tried against the game folder first. */
    if (!strcmp(rel, ".") || !rel[0]) {
        ok = resolve_dir(s->base, rel, path, sizeof(path));
    } else {
        ok = resolve_dir(s->dirs[0].path, rel, path, sizeof(path)) || resolve_dir(s->base, rel, path, sizeof(path));
    }
    if (!ok) {
        return 0;
    }
    for (i = 1; i < s->dir_count; i++) {
        if (strcasecmp(s->dirs[i].path, path) == 0) {
            return 0;
        }
    }
    str_copy(s->dirs[s->dir_count].path, sizeof(s->dirs[0].path), path);
    s->dirs[s->dir_count].names = 0;
    s->dirs[s->dir_count].count = -1;
    s->dir_count++;
    return 1;
}

/* A plain file: resolve_from accepts folders too. */
static int file_at(const char *from, const char *rel, char *out, size_t cap) {
    PlatStat st;
    if (!from[0] || !resolve_from(from, rel, out, cap)) {
        return 0;
    }
    return plat_stat(out, &st) >= 0 && !st.is_dir;
}

int mas_search_mas(MasSearch *s, const char *name) {
    char path[PATH_CAP];
    int i;
    if (!name || !name[0] || s->mas_count >= MAS_SEARCH_MAS) {
        return 0;
    }
    for (i = 0; i < s->dir_count; i++) {
        if (file_at(s->dirs[i].path, name, path, sizeof(path))) {
            if (mas_index_open(&s->mas[s->mas_count], path)) {
                s->mas_count++;
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

/* One folder of the window: a bare name is matched against the folder's listing, read once, without case as Windows'
   file systems compare names (name_fs_cmp: the game opens a loose file by its ANSI bytes, spec_shared 2.3); a name with
   a folder part is resolved on disk (resolve_from, the same comparison). */
static int dir_file(MasDir *d, const char *name, char *path, size_t cap) {
    const char *p;
    int i;
    if (!d->path[0]) {
        return 0;
    }
    if (strchr(name, '/') || strchr(name, '\\')) {
        return file_at(d->path, name, path, cap);
    }
    if (d->count < 0) {
        d->count = dir_list(d->path, &d->names);
        if (d->count < 0) {
            d->count = 0;
        }
    }
    for (i = 0, p = d->names; i < d->count; i++, p += strlen(p) + 1) {
        if (name_fs_cmp(p, name) == 0) {
            if (strlen(d->path) + strlen(p) + 2 > cap) {
                return 0;
            }
            PlatStat st;
            snprintf(path, cap, "%s/%s", d->path, p);
            return plat_stat(path, &st) >= 0 && !st.is_dir;
        }
    }
    return 0;
}

int mas_search_file(MasSearch *s, const char *name, char *path, size_t cap) {
    int i;
    if (!name || !name[0]) {
        return 0;
    }
    for (i = 0; i < s->dir_count; i++) {
        if (dir_file(&s->dirs[i], name, path, cap)) {
            return 1;
        }
    }
    return 0;
}

int mas_search_read(MasSearch *s, const char *name, uint8_t **out, size_t *out_size) {
    char path[PATH_CAP];
    int i;
    if (mas_search_file(s, name, path, sizeof(path)) && read_file(path, out, out_size)) {
        return 1;
    }
    for (i = 0; i < s->mas_count; i++) {
        if (mas_index_extract(&s->mas[i], name, out, out_size)) {
            return 1;
        }
    }
    return 0;
}

const MasEntry *mas_index_entry(const MasIndex *index, const char *name) {
    return index_entry(index, name);
}

int mas_search_where(MasSearch *s, const char *name, MasWhere *w) {
    int i;
    w->mas = -1;
    w->member[0] = 0;
    w->size = 0;
    if (mas_search_file(s, name, w->path, sizeof(w->path))) return 1;
    for (i = 0; i < s->mas_count; i++) {
        const MasEntry *e = index_entry(&s->mas[i], name);
        if (e) {
            w->mas = i;
            str_copy(w->path, sizeof(w->path), s->mas[i].path);
            str_copy(w->member, sizeof(w->member), e->name);
            w->size = e->unpacked;
            return 1;
        }
    }
    w->path[0] = 0;
    return 0;
}

int mas_search_read_where(MasSearch *s, const char *name, const MasWhere *w, uint8_t **out, size_t *out_size) {
    int i;
    if (w->mas < 0 && w->path[0] && read_file(w->path, out, out_size)) return 1;
    /* The archives in the window's order, as mas_search_read goes on to them. */
    for (i = 0; i < s->mas_count; i++) {
        if (mas_index_extract(&s->mas[i], name, out, out_size)) return 1;
    }
    return 0;
}

int mas_search_peek(MasSearch *s, const char *name, uint8_t *head, size_t want, size_t *got, size_t *full) {
    char path[PATH_CAP];
    int i;
    *got = 0;
    *full = 0;
    if (mas_search_file(s, name, path, sizeof(path))) {
        PlatStat st;
        int fd = plat_open(path, PLAT_O_READ);
        int n;
        if (fd >= 0) {
            n = plat_read(fd, head, (size_t)want);
            plat_close(fd);
            if (n >= 0 && plat_stat(path, &st) >= 0) {
                *got = (size_t)n;
                *full = (size_t)st.size;
                return 1;
            }
        }
    }
    for (i = 0; i < s->mas_count; i++) {
        if (mas_index_peek(&s->mas[i], name, head, want, got, full)) return 1;
    }
    return 0;
}

/* A zlib member inflated into a buffer of exactly its directory size + 1; 0 when the directory's size is wrong (the
   caller then reads it the usual way). */
static int inflate_into(MasIndex *index, const MasEntry *e, uint8_t *out, size_t cap, size_t *out_size) {
    uint32_t slice_cap = e->size < MAS_SLICE ? e->size : MAS_SLICE, fed = 0;
    uint8_t *slice = malloc(slice_cap ? slice_cap : 1);
    z_stream stream;
    int rc = Z_OK;
    if (!slice) return 0;
    memset(&stream, 0, sizeof(stream));
    stream.next_out = out;
    stream.avail_out = (uInt)cap;
    if (inflateInit(&stream) != Z_OK) {
        free(slice);
        return 0;
    }
    for (;;) {
        uint64_t t0;
        if (stream.avail_in == 0 && fed < e->size) {
            uint32_t n = e->size - fed < slice_cap ? e->size - fed : slice_cap;
            if (!index_read(index, e->offset + fed, slice, n)) {
                rc = Z_ERRNO;
                break;
            }
            fed += n;
            stream.next_in = slice;
            stream.avail_in = n;
        }
        t0 = thread_now_us();
        rc = inflate(&stream, Z_NO_FLUSH);
        g_zlib_us += thread_now_us() - t0;
        if (rc != Z_OK) break;
        if (stream.avail_out == 0 || (stream.avail_in == 0 && fed >= e->size)) {
            rc = Z_BUF_ERROR;
            break;
        }
    }
    inflateEnd(&stream);
    free(slice);
    if (rc != Z_STREAM_END || stream.total_out == 0) return 0;
    *out_size = stream.total_out;
    return 1;
}

uint8_t *mas_search_read_alloc(MasSearch *s, const char *name, size_t *out_size, void *(*alloc)(size_t), void (*release)(void *)) {
    char path[PATH_CAP];
    int i;
    if (!alloc || !release) return 0;
    if (mas_search_file(s, name, path, sizeof(path))) return 0; /* a loose file: the usual way */
    for (i = 0; i < s->mas_count; i++) {
        const MasEntry *e = index_entry(&s->mas[i], name);
        uint8_t *buf;
        size_t size = 0;
        int ok;
        if (!e) continue;
        if (e->raw) {
            buf = alloc((size_t)e->size + 1);
            if (!buf) return 0;
            ok = index_read(&s->mas[i], e->offset, buf, e->size);
            size = e->size;
        } else {
            if (!e->unpacked || e->unpacked > MAS_MEMBER_MAX) return 0;
            buf = alloc((size_t)e->unpacked + 1);
            if (!buf) return 0;
            ok = inflate_into(&s->mas[i], e, buf, (size_t)e->unpacked + 1, &size);
        }
        if (!ok) {
            release(buf);
            return 0;
        }
        buf[size] = 0;
        *out_size = size;
        return buf;
    }
    return 0;
}

void mas_search_free(MasSearch *s) {
    int i;
    for (i = 0; i < s->dir_count; i++) {
        free(s->dirs[i].names);
        s->dirs[i].names = 0;
    }
    for (i = 0; i < s->mas_count; i++) {
        mas_index_free(&s->mas[i]);
    }
    memset(s, 0, sizeof(*s));
}
