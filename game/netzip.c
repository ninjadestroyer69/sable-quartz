/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netzip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* A mod archive's layout read and checked (netzip.h). */

static uint32_t r16(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}
static uint32_t r32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t r64(const uint8_t *p) {
    return (uint64_t)r32(p) | (uint64_t)r32(p + 4) << 32;
}

static int no(char *why, size_t cap, const char *fmt, const char *arg) {
    if (why && cap) snprintf(why, cap, fmt, arg ? arg : "");
    return NETZIP_REFUSED;
}

int netzip_program(const char *name) {
    /* (not ".scr": a Windows screen saver elsewhere, but the game's own pit crew scripts here, text read by the game,
       GameData/Scripts and the mods' pit folders) */
    static const char *const k[] = {"exe", "dll", "com", "bat", "cmd", "ps1", "psm1", "psd1", "vbs", "vbe", "js", "jse", "wsf",
                                    "wsh", "msi", "msp", "mst", "cpl", "sys", "drv", "ocx", "ax", "asi", "lnk", "url", "reg", "hta",
                                    "jar", "py", "pyc", "pyw", "sh", "so", "dylib", "app", "pif", "inf", "chm", "efi", "xll", "gadget",
                                    "appx", "msix", "application", "ps2", "ws", "sct", "dmg", "pkg", "deb", "rpm", "apk", "vpk", "elf"};
    const char *dot = strrchr(name, '.'), *slash = strrchr(name, '/');
    size_t i;
    if (!dot || (slash && dot < slash)) return 0;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++)
        if (strcasecmp(dot + 1, k[i]) == 0) return 1;
    return 0;
}

/* A member's name: relative, no drive, stream, '..', control character, reserved name or segment ending with a dot or
   a space ('\' read as '/'; a final '/' is a folder's). */
static int name_ok(const uint8_t *s, size_t n) {
    size_t i, seg = 0;
    if (n == 0 || s[0] == '/' || s[0] == '\\') return 0;
    for (i = 0; i <= n; i++) {
        int c = i < n ? s[i] : '/';
        if (i < n && (c < 32 || c == 127 || c == ':' || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*')) return 0;
        if (c == '/' || c == '\\') {
            size_t len = i - seg;
            const uint8_t *g = s + seg;
            if (len == 0 && i < n) return 0;
            if (len > 0) {
                char stem[8];
                size_t k = 0, j;
                if ((len == 1 && g[0] == '.') || (len == 2 && g[0] == '.' && g[1] == '.')) return 0;
                if (g[len - 1] == '.' || g[len - 1] == ' ') return 0;
                for (j = 0; j < len && g[j] != '.' && k < sizeof(stem) - 1; j++) stem[k++] = (char)(g[j] >= 'a' && g[j] <= 'z' ? g[j] - 32 : g[j]);
                stem[k] = 0;
                if (j == len || g[j] == '.') {
                    if (!strcmp(stem, "CON") || !strcmp(stem, "PRN") || !strcmp(stem, "AUX") || !strcmp(stem, "NUL")) return 0;
                    if (k == 4 && (!strncmp(stem, "COM", 3) || !strncmp(stem, "LPT", 3)) && stem[3] >= '1' && stem[3] <= '9') return 0;
                }
            }
            seg = i + 1;
        }
    }
    return 1;
}

static int by_lh(const void *a, const void *b) {
    const NetZipMember *x = a, *y = b;
    return x->lh < y->lh ? -1 : x->lh > y->lh;
}

static int by_index(const void *a, const void *b) {
    const NetZipMember *x = a, *y = b;
    return x->index < y->index ? -1 : x->index > y->index;
}

void netzip_free(NetZip *z) {
    free(z->m);
    free(z->names);
    memset(z, 0, sizeof(*z));
}

static int zip_read(const NetZipIo *io, int local_headers, int strict, int names, NetZip *z, char *why, size_t cap);

int netzip_read(const NetZipIo *io, int local_headers, int strict, NetZip *z, char *why, size_t cap) {
    return zip_read(io, local_headers, strict, 0, z, why, cap);
}

/* netzip_dir's reader: the directory's bytes in memory, zeros before them (they hold no end record: the end's search
   reads up to 64 KiB before the end). */
typedef struct DirMem {
    const uint8_t *blob;
    uint64_t at;
    size_t len;
} DirMem;

static int dir_pread(void *ctx, void *buf, size_t n, uint64_t at) {
    const DirMem *d = ctx;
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

int netzip_dir(const uint8_t *blob, size_t len, uint64_t size, NetZip *z, char *why, size_t cap) {
    DirMem d;
    NetZipIo io;
    int r, i;
    memset(z, 0, sizeof(*z));
    if (!blob || len < 22 || len > size) return no(why, cap, "its directory's size is not one of the archive's%s", 0);
    d.blob = blob;
    d.len = len;
    d.at = size - len;
    io.ctx = &d;
    io.pread = dir_pread;
    io.size = size;
    r = zip_read(&io, 0, 1, 1, z, why, cap);
    if (r == NETZIP_REFUSED) return r;
    if (z->cd_off != size - len) {
        netzip_free(z);
        return no(why, cap, "its directory does not start where the bytes sent start%s", 0);
    }
    /* (sorted by their local headers: two at the same place would be one member under two names) */
    for (i = 1; i < z->n; i++)
        if (z->m[i].lh == z->m[i - 1].lh) {
            netzip_free(z);
            return no(why, cap, "two members at the same place%s", 0);
        }
    qsort(z->m, (size_t)z->n, sizeof(NetZipMember), by_index);
    return r;
}

static int zip_read(const NetZipIo *io, int local_headers, int strict, int names, NetZip *z, char *why, size_t cap) {
    uint8_t tail[65557], *cd = 0;
    size_t tn;
    long k;
    uint64_t eocd, n, cd_size, cd_off, at, tail_from;
    size_t cap_names = 0;
    int i, found = 0;
    memset(z, 0, sizeof(*z));
    if (why && cap) why[0] = 0;
    if (!io || io->size < 22) return no(why, cap, "not a zip (too short)%s", 0);
    tn = io->size < sizeof(tail) ? (size_t)io->size : sizeof(tail);
    if (!io->pread(io->ctx, tail, tn, io->size - tn)) return no(why, cap, "its end could not be read%s", 0);
    for (k = (long)tn - 22; k >= 0; k--) {
        /* the end record whose comment ends the file exactly (a byte after it would be hidden) */
        if (r32(tail + k) == 0x06054b50u && (size_t)k + 22 + r16(tail + k + 20) == tn) {
            found = 1;
            break;
        }
    }
    if (!found) return no(why, cap, "no end of central directory that ends the file%s", 0);
    eocd = io->size - tn + (uint64_t)k;
    if (r16(tail + k + 4) != 0 || r16(tail + k + 6) != 0) return no(why, cap, "a zip on several disks%s", 0);
    n = r16(tail + k + 10);
    cd_size = r32(tail + k + 12);
    cd_off = r32(tail + k + 16);
    tail_from = eocd;
    if (n == 0xFFFF || cd_size == 0xFFFFFFFFu || cd_off == 0xFFFFFFFFu) {
        uint8_t loc[20], z64[56];
        if (eocd < 76 || !io->pread(io->ctx, loc, 20, eocd - 20) || r32(loc) != 0x07064b50u || r64(loc + 8) > eocd - 76 ||
            !io->pread(io->ctx, z64, 56, r64(loc + 8)) || r32(z64) != 0x06064b50u)
            return no(why, cap, "a zip64 record is missing%s", 0);
        n = r64(z64 + 32);
        cd_size = r64(z64 + 40);
        cd_off = r64(z64 + 48);
        tail_from = r64(loc + 8);
        /* (the zip64 record, then its locator, then the end record: nothing between them) */
        if (r64(z64 + 4) > eocd || tail_from + 12 + r64(z64 + 4) + 20 != eocd) return no(why, cap, "bytes between the zip64 records%s", 0);
    }
    if (n > NET_ZIP_MEMBERS || cd_size > (512u << 20) || cd_off > tail_from || cd_size != tail_from - cd_off)
        return no(why, cap, "its central directory is out of its place%s", 0);
    cd = malloc(cd_size ? (size_t)cd_size : 1);
    z->m = calloc(n ? (size_t)n : 1, sizeof(NetZipMember));
    if (!cd || !z->m) {
        free(cd);
        netzip_free(z);
        return no(why, cap, "no memory for its directory%s", 0);
    }
    if (cd_size && !io->pread(io->ctx, cd, (size_t)cd_size, cd_off)) {
        free(cd);
        netzip_free(z);
        return no(why, cap, "its central directory could not be read%s", 0);
    }
    z->cd_off = cd_off;
    for (at = 0, i = 0; (uint64_t)i < n; i++) {
        const uint8_t *h = cd + at, *x, *xe;
        uint32_t nlen, xlen, clen;
        uint64_t usize, csize, lho;
        NetZipMember *m = &z->m[i];
        char name[NET_ZIP_NAME + 1];
        if (at + 46 > cd_size || r32(h) != 0x02014b50u) goto bad_cd;
        nlen = r16(h + 28);
        xlen = r16(h + 30);
        clen = r16(h + 32);
        if (at + 46 + nlen + xlen + clen > cd_size || nlen > NET_ZIP_NAME) goto bad_cd;
        if (r16(h + 34) != 0) goto bad_cd;
        m->flags = (uint16_t)r16(h + 8);
        m->method = (uint16_t)r16(h + 10);
        m->crc = r32(h + 16);
        csize = r32(h + 20);
        usize = r32(h + 24);
        lho = r32(h + 42);
        x = h + 46 + nlen;
        xe = x + xlen;
        while (x + 4 <= xe) {
            uint32_t tag = r16(x), len = r16(x + 2);
            const uint8_t *v = x + 4, *q = v, *qe = v + len;
            if (v + len > xe) goto bad_cd;
            if (tag == 0x0001) {
                if (usize == 0xFFFFFFFFu) {
                    if (q + 8 > qe) goto bad_cd;
                    usize = r64(q), q += 8;
                }
                if (csize == 0xFFFFFFFFu) {
                    if (q + 8 > qe) goto bad_cd;
                    csize = r64(q), q += 8;
                }
                if (lho == 0xFFFFFFFFu) {
                    if (q + 8 > qe) goto bad_cd;
                    lho = r64(q);
                }
            }
            x = v + len;
        }
        memcpy(name, h + 46, nlen);
        name[nlen] = 0;
        if (strict && (!name_ok(h + 46, nlen) || memchr(h + 46, 0, nlen))) {
            free(cd);
            netzip_free(z);
            return no(why, cap, "a member's name is not a safe relative path: %s", name);
        }
        if (strict && (m->flags & 1)) {
            free(cd);
            netzip_free(z);
            return no(why, cap, "an encrypted member: %s", name);
        }
        if (strict && (m->method == 0 ? csize != usize : m->method == 8 ? usize / NET_ZIP_RATIO > csize : 1)) {
            free(cd);
            netzip_free(z);
            return no(why, cap, "a member's sizes are not a stored or a deflated file's (a trapped archive): %s", name);
        }
        if (lho + 30 > cd_off || csize > cd_off) {
            free(cd);
            netzip_free(z);
            return no(why, cap, "a member out of the file: %s", name);
        }
        m->lh = lho;
        m->csize = csize;
        m->usize = usize;
        z->unpacked += usize;
        if (strict && z->unpacked > NET_ZIP_UNPACKED) {
            free(cd);
            netzip_free(z);
            return no(why, cap, "more than 256 GiB unpacked (a trapped archive)%s", 0);
        }
        if (strict && !z->program[0] && netzip_program(name)) snprintf(z->program, sizeof(z->program), "%s", name);
        m->index = (uint32_t)i;
        if (names) {
            /* (the pool grows by doubling: the directory's own bytes bound it) */
            if (z->names_n + nlen + 1 > cap_names) {
                size_t nc = cap_names ? cap_names * 2 : 65536;
                char *nn;
                while (nc < z->names_n + nlen + 1) nc *= 2;
                nn = realloc(z->names, nc);
                if (!nn) {
                    free(cd);
                    netzip_free(z);
                    return no(why, cap, "no memory for its names%s", 0);
                }
                z->names = nn;
                cap_names = nc;
            }
            m->name = (uint32_t)z->names_n;
            memcpy(z->names + z->names_n, name, (size_t)nlen + 1);
            z->names_n += (size_t)nlen + 1;
        }
        z->n = i + 1;
        at += 46 + nlen + xlen + clen;
    }
    free(cd);
    cd = 0;
    if (at != cd_size) {
        netzip_free(z);
        return no(why, cap, "bytes in its central directory past its members%s", 0);
    }
    qsort(z->m, (size_t)z->n, sizeof(NetZipMember), by_lh);
    if (local_headers) {
        uint64_t next = 0;
        for (i = 0; i < z->n; i++) {
            NetZipMember *m = &z->m[i];
            uint8_t lh[30];
            uint64_t limit = i + 1 < z->n ? z->m[i + 1].lh : cd_off, end;
            if (m->lh != next) {
                netzip_free(z);
                return no(why, cap, "bytes before a member's local header (hidden, or members over each other)%s", 0);
            }
            if (!io->pread(io->ctx, lh, 30, m->lh) || r32(lh) != 0x04034b50u) {
                netzip_free(z);
                return no(why, cap, "a member's local header is missing%s", 0);
            }
            m->data = m->lh + 30 + r16(lh + 26) + r16(lh + 28);
            end = m->data + m->csize;
            if (end > limit) {
                netzip_free(z);
                return no(why, cap, "a member's data runs over the next one%s", 0);
            }
            /* a data descriptor after it (bit 3): 12 to 24 bytes, its signature or not; nothing else */
            if (limit > end && (!(m->flags & 8) || limit - end > 24 || limit - end < 12)) {
                netzip_free(z);
                return no(why, cap, "bytes hidden after a member's data%s", 0);
            }
            m->end = limit;
            next = limit;
        }
        if (next != cd_off) {
            netzip_free(z);
            return no(why, cap, "bytes hidden before the central directory%s", 0);
        }
    }
    if (z->program[0]) {
        if (why && cap) snprintf(why, cap, "%s", z->program);
        return NETZIP_PROGRAM;
    }
    return NETZIP_OK;
bad_cd:
    free(cd);
    netzip_free(z);
    return no(why, cap, "its central directory is damaged%s", 0);
}

static int piece_add(NetZipPiece *out, int cap, int n, uint64_t off, uint64_t len, int kind) {
    while (len > 0) {
        uint32_t l = len > NET_ZIP_PIECE ? NET_ZIP_PIECE : (uint32_t)len;
        if (out && n < cap) {
            out[n].off = off;
            out[n].len = l;
            out[n].kind = (uint8_t)kind;
        }
        n++;
        off += l;
        len -= l;
    }
    return n;
}

int netzip_pieces(const NetZip *z, uint64_t size, NetZipPiece *out, int cap) {
    int i, n = 0;
    for (i = 0; i < z->n; i++) {
        const NetZipMember *m = &z->m[i];
        n = piece_add(out, cap, n, m->lh, m->data - m->lh, NETZIP_HEAD);
        n = piece_add(out, cap, n, m->data, m->csize, NETZIP_DATA);
        n = piece_add(out, cap, n, m->data + m->csize, m->end - (m->data + m->csize), NETZIP_TAIL);
    }
    n = piece_add(out, cap, n, z->cd_off, size - z->cd_off, NETZIP_TAIL);
    return n;
}
