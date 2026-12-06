/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netarc.h"

#include "common.h"
#include "plat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A mod archive's map (netarc.h). */

int netarc_fd_pread(void *ctx, void *buf, size_t n, uint64_t at) {
    int fd = *(int *)ctx;
    uint8_t *p = buf;
    while (n) {
        size_t k = n > (4u << 20) ? (4u << 20) : n;
        if (plat_pread(fd, p, k, at) != (int)k) return 0;
        p += k;
        at += k;
        n -= k;
    }
    return 1;
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32;
}

void netarc_map_free(NetArcMap *m) {
    if (m->state == 1 && m->fd >= 0) plat_close(m->fd);
    free(m->rec);
    free(m->blob);
    memset(m, 0, sizeof(*m));
    m->fd = -1;
}

/* ---- the cache of the maps ---- */

#define CACHE_HEAD 160

static void cache_path(const char *path, char *out, size_t cap) {
    uint64_t h = 1469598103934665603ull;
    const char *s;
    char dir[PATH_CAP];
    for (s = path; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '\\') c = '/';
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        h = (h ^ c) * 1099511628211ull;
    }
    snprintf(dir, sizeof(dir), "%s/netdl", plat_cache_dir());
    plat_mkdir(dir);
    snprintf(out, cap, "%s/%016llx.map", dir, (unsigned long long)h);
}

static void put_time(uint8_t *p, const PlatTime *t) {
    put32(p, (uint32_t)t->year << 16 | (uint32_t)t->month << 8 | t->day);
    put32(p + 4, (uint32_t)t->hour << 16 | (uint32_t)t->minute << 8 | t->second);
    put32(p + 8, t->microsecond);
}

void netarc_map_save(const NetArcMap *m, int strict) {
    char cp[PATH_CAP];
    uint8_t h[CACHE_HEAD];
    int fd;
    if (m->state != 2 || !m->blob) return;
    cache_path(m->path, cp, sizeof(cp));
    memset(h, 0, sizeof(h));
    memcpy(h, "ORFMAPC1", 8);
    put64(h + 8, m->size);
    put_time(h + 16, &m->mtime);
    h[28] = (uint8_t)strict;
    memcpy(h + 32, m->sha, 32);
    memcpy(h + 64, m->cdsha, 32);
    memcpy(h + 96, m->mapsha, 32);
    put64(h + 128, m->members);
    put64(h + 136, m->blob_n);
    fd = plat_open(cp, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (fd < 0) return;
    if (plat_write(fd, h, sizeof(h)) != (int)sizeof(h) || plat_write(fd, m->blob, m->blob_n) != (int)m->blob_n) {
        plat_close(fd);
        plat_remove(cp);
        return;
    }
    plat_close(fd);
}

/* The map from the cache: the same size, date and rules; its blob read and checked (netarc_blob_read, its SHA-256). */
static int cache_load(NetArcMap *m, int strict) {
    char cp[PATH_CAP];
    uint8_t h[CACHE_HEAD], t[12], sha[32];
    uint64_t blob_n;
    int fd;
    cache_path(m->path, cp, sizeof(cp));
    fd = plat_open(cp, PLAT_O_READ);
    if (fd < 0) return 0;
    put_time(t, &m->mtime);
    blob_n = 0;
    if (plat_read(fd, h, sizeof(h)) != (int)sizeof(h) || memcmp(h, "ORFMAPC1", 8) != 0 || get64(h + 8) != m->size ||
        memcmp(h + 16, t, 12) != 0 || h[28] != (uint8_t)strict || (blob_n = get64(h + 136)) < NET_ARC_HEAD ||
        blob_n > NET_ARC_HEAD + (uint64_t)NET_ARC_PIECES * NET_ARC_REC || !(m->blob = malloc((size_t)blob_n)) ||
        plat_read(fd, m->blob, (size_t)blob_n) != (int)blob_n) {
        plat_close(fd);
        free(m->blob);
        m->blob = 0;
        return 0;
    }
    plat_close(fd);
    net_sha256(m->blob, (size_t)blob_n, sha);
    m->blob_n = (size_t)blob_n;
    if (memcmp(sha, h + 96, 32) != 0 ||
        !netarc_blob_read(m->blob, m->blob_n, m->size, get32(m->blob + 16), &m->rec, &m->n)) {
        free(m->blob);
        m->blob = 0;
        return 0;
    }
    memcpy(m->sha, h + 32, 32);
    memcpy(m->cdsha, h + 64, 32);
    memcpy(m->mapsha, h + 96, 32);
    m->members = get64(h + 128);
    m->cd_off = get64(m->blob + 20);
    m->cached = 1;
    m->state = 2;
    return 1;
}

void netarc_map_begin(NetArcMap *m, const char *path, int strict) {
    NetZip z;
    NetZipIo io;
    NetZipPiece *pc;
    PlatStat st;
    int r, n, k;
    netarc_map_free(m);
    str_copy(m->path, sizeof(m->path), path);
    m->state = 4;
    if (plat_stat(path, &st) != 0 || st.is_dir || st.size <= 0) {
        str_copy(m->why, sizeof(m->why), "it cannot be read");
        return;
    }
    m->size = (uint64_t)st.size;
    m->mtime = st.mtime;
    if (cache_load(m, strict)) return;
    m->fd = plat_open(path, PLAT_O_READ);
    if (m->fd < 0) {
        str_copy(m->why, sizeof(m->why), "it cannot be opened");
        return;
    }
    io.ctx = &m->fd;
    io.pread = netarc_fd_pread;
    io.size = m->size;
    r = netzip_read(&io, 1, strict, &z, m->why, sizeof(m->why));
    if (r != NETZIP_OK) {
        char w[160];
        if (r == NETZIP_PROGRAM) {
            snprintf(w, sizeof(w), "it holds a program (%s)", m->why);
            str_copy(m->why, sizeof(m->why), w);
        }
        plat_close(m->fd);
        m->fd = -1;
        m->state = 3;
        netzip_free(&z);
        return;
    }
    n = netzip_pieces(&z, m->size, 0, 0);
    if (n <= 0 || (uint32_t)n > NET_ARC_PIECES || !(pc = malloc(sizeof(NetZipPiece) * (size_t)n)) ||
        !(m->rec = calloc((size_t)n, sizeof(NetArcRec)))) {
        if (n > 0 && (uint32_t)n <= NET_ARC_PIECES) free(m->rec), m->rec = 0;
        str_copy(m->why, sizeof(m->why), "too many pieces, or no memory for them");
        plat_close(m->fd);
        m->fd = -1;
        m->state = 3;
        netzip_free(&z);
        return;
    }
    netzip_pieces(&z, m->size, pc, n);
    for (k = 0; k < n; k++) {
        m->rec[k].off = pc[k].off;
        m->rec[k].len = pc[k].len;
        m->rec[k].kind = pc[k].kind;
    }
    free(pc);
    m->n = (uint32_t)n;
    m->cd_off = z.cd_off;
    m->members = (uint64_t)z.n;
    netzip_free(&z);
    m->k = 0;
    m->at = 0;
    net_sha256_init(&m->whole);
    net_sha256_init(&m->piece);
    net_sha256_init(&m->cd);
    m->state = 1;
}

int netarc_map_step(NetArcMap *m, uint64_t *budget) {
    static uint8_t buf[1u << 20];
    uint64_t t0 = thread_now_us();
    if (m->state != 1) return 1;
    while (m->k < m->n) {
        NetArcRec *r = &m->rec[m->k];
        uint64_t left = r->off + r->len - m->at;
        size_t n = left < sizeof(buf) ? (size_t)left : sizeof(buf);
        if (*budget == 0) {
            m->us += (double)(thread_now_us() - t0);
            return 0;
        }
        if (n > *budget) n = (size_t)*budget;
        if (plat_pread(m->fd, buf, n, m->at) != (int)n) {
            str_copy(m->why, sizeof(m->why), "it could not be read whole");
            plat_close(m->fd);
            m->fd = -1;
            m->state = 4;
            return 1;
        }
        net_sha256_add(&m->whole, buf, n);
        net_sha256_add(&m->piece, buf, n);
        if (m->at >= m->cd_off) net_sha256_add(&m->cd, buf, n);
        m->at += n;
        *budget -= n;
        if (m->at == r->off + r->len) {
            net_sha256_end(&m->piece, r->sha);
            net_sha256_init(&m->piece);
            m->k++;
        }
    }
    plat_close(m->fd);
    m->fd = -1;
    net_sha256_end(&m->whole, m->sha);
    net_sha256_end(&m->cd, m->cdsha);
    {
        uint32_t k;
        m->blob_n = NET_ARC_HEAD + (size_t)m->n * NET_ARC_REC;
        m->blob = calloc(1, m->blob_n);
        if (!m->blob) {
            str_copy(m->why, sizeof(m->why), "no memory for its map");
            m->state = 4;
            return 1;
        }
        memcpy(m->blob, "ORFARC1", 8);
        put64(m->blob + 8, m->size);
        put32(m->blob + 16, m->n);
        put64(m->blob + 20, m->cd_off);
        memcpy(m->blob + 28, m->sha, 32);
        for (k = 0; k < m->n; k++) {
            uint8_t *q = m->blob + NET_ARC_HEAD + (size_t)k * NET_ARC_REC;
            put64(q, m->rec[k].off);
            put32(q + 8, m->rec[k].len);
            q[12] = m->rec[k].kind;
            memcpy(q + 16, m->rec[k].sha, 32);
        }
        net_sha256(m->blob, m->blob_n, m->mapsha);
    }
    m->us += (double)(thread_now_us() - t0);
    m->state = 2;
    return 1;
}

int netarc_blob_read(const uint8_t *blob, size_t len, uint64_t size, uint32_t pieces, NetArcRec **out, uint32_t *n) {
    uint32_t k, cnt;
    uint64_t at = 0;
    NetArcRec *r;
    *out = 0;
    *n = 0;
    if (len < NET_ARC_HEAD || memcmp(blob, "ORFARC1", 8) != 0) return 0;
    cnt = get32(blob + 16);
    if (get64(blob + 8) != size || cnt != pieces || cnt == 0 || cnt > NET_ARC_PIECES || len != NET_ARC_HEAD + (size_t)cnt * NET_ARC_REC) return 0;
    r = calloc(cnt, sizeof(NetArcRec));
    if (!r) return 0;
    for (k = 0; k < cnt; k++) {
        const uint8_t *q = blob + NET_ARC_HEAD + (size_t)k * NET_ARC_REC;
        r[k].off = get64(q);
        r[k].len = get32(q + 8);
        r[k].kind = q[12];
        memcpy(r[k].sha, q + 16, 32);
        if (r[k].off != at || r[k].len == 0 || r[k].len > NET_ZIP_PIECE || r[k].kind < NETZIP_HEAD || r[k].kind > NETZIP_TAIL) {
            free(r);
            return 0;
        }
        at += r[k].len;
    }
    if (at != size) {
        free(r);
        return 0;
    }
    *out = r;
    *n = cnt;
    return 1;
}

int netarc_cd_load(const char *path, uint64_t *size, uint8_t sha[32], uint8_t **blob, size_t *len, size_t max) {
    NetZip z;
    NetZipIo io;
    PlatStat st;
    char why[160];
    int fd, r;
    uint8_t *b;
    size_t n;
    *blob = 0;
    *len = 0;
    if (plat_stat(path, &st) != 0 || st.is_dir || st.size <= 0) return 0;
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return 0;
    io.ctx = &fd;
    io.pread = netarc_fd_pread;
    io.size = (uint64_t)st.size;
    r = netzip_read(&io, 0, 0, &z, why, sizeof(why));
    if (r == NETZIP_REFUSED || io.size - z.cd_off > max) {
        if (r != NETZIP_REFUSED) netzip_free(&z);
        plat_close(fd);
        return 0;
    }
    n = (size_t)(io.size - z.cd_off);
    b = malloc(n ? n : 1);
    if (!b || plat_pread(fd, b, n, z.cd_off) != (int)n) {
        free(b);
        netzip_free(&z);
        plat_close(fd);
        return 0;
    }
    netzip_free(&z);
    plat_close(fd);
    net_sha256(b, n, sha);
    *size = io.size;
    *blob = b;
    *len = n;
    return 1;
}

int netarc_cd_sha(const char *path, uint64_t *size, uint8_t sha[32]) {
    NetZip z;
    NetZipIo io;
    PlatStat st;
    char why[160];
    int fd, r;
    uint64_t at;
    NetSha256 h;
    uint8_t *buf;
    /* (its buffer its own: the server's hasher thread reads fingerprints too, protocol 22) */
    const size_t bufn = 1u << 16;
    if (plat_stat(path, &st) != 0 || st.is_dir || st.size <= 0) return 0;
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return 0;
    io.ctx = &fd;
    io.pread = netarc_fd_pread;
    io.size = (uint64_t)st.size;
    r = netzip_read(&io, 0, 0, &z, why, sizeof(why));
    if (r == NETZIP_REFUSED) {
        plat_close(fd);
        return 0;
    }
    buf = malloc(bufn);
    net_sha256_init(&h);
    for (at = z.cd_off; buf && at < io.size;) {
        size_t n = io.size - at < bufn ? (size_t)(io.size - at) : bufn;
        if (plat_pread(fd, buf, n, at) != (int)n) break;
        net_sha256_add(&h, buf, n);
        at += n;
    }
    free(buf);
    netzip_free(&z);
    plat_close(fd);
    if (at != io.size) return 0;
    net_sha256_end(&h, sha);
    *size = io.size;
    return 1;
}
