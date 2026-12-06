/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netwire.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* A downloaded file's bytes as they travel, checked (netwire.h). */

static int refuse(NetWire *w, const char *why) {
    snprintf(w->why, sizeof(w->why), "%s", why);
    return 0;
}

void netwire_free(NetWire *w) {
    if (w->z) {
        inflateEnd((z_stream *)w->z);
        free(w->z);
        w->z = 0;
    }
}

int netwire_begin(NetWire *w, int method, uint64_t size, uint64_t wsize) {
    memset(w, 0, sizeof(*w));
    w->method = method;
    w->size = size;
    w->wsize = wsize;
    w->crc = (uint32_t)crc32(0L, Z_NULL, 0);
    net_sha256_init(&w->sha);
    if (!net_dl_sizes_ok(method, size, wsize)) return refuse(w, "its sizes are not a stored or a deflated file's (a trapped archive?)");
    if (method == NET_WIRE_DEFLATE) {
        z_stream *z = calloc(1, sizeof(z_stream));
        if (!z) return refuse(w, "no memory for its inflater");
        if (inflateInit2(z, -15) != Z_OK) {
            free(z);
            return refuse(w, "its inflater could not be made");
        }
        w->z = z;
    }
    return 1;
}

static void content(NetWire *w, const uint8_t *p, size_t n) {
    net_sha256_add(&w->sha, p, n);
    w->crc = (uint32_t)crc32(w->crc, p, (uInt)n);
    w->out += n;
}

int netwire_add(NetWire *w, const uint8_t *p, size_t n) {
    if (w->why[0]) return 0;
    if (n > w->wsize - w->in) return refuse(w, "more bytes than its announced size on the way");
    w->in += n;
    if (w->method == NET_WIRE_STORED) {
        content(w, p, n);
        return 1;
    }
    {
        z_stream *z = (z_stream *)w->z;
        uint8_t out[16384];
        if (!z) return refuse(w, "no inflater");
        z->next_in = (Bytef *)p;
        z->avail_in = (uInt)n;
        for (;;) {
            uint64_t room = w->size - w->out;
            /* (one byte more than the announced size is room enough to see it exceeded: no more is ever made) */
            size_t cap = room + 1 < sizeof(out) ? (size_t)room + 1 : sizeof(out), made;
            int r;
            if (w->ended) {
                if (z->avail_in > 0) return refuse(w, "bytes after the end of its deflated stream");
                break;
            }
            z->next_out = out;
            z->avail_out = (uInt)cap;
            r = inflate(z, Z_NO_FLUSH);
            made = cap - z->avail_out;
            if (r != Z_OK && r != Z_STREAM_END && r != Z_BUF_ERROR) return refuse(w, "its deflated bytes are not a valid stream");
            if (made > room) return refuse(w, "it inflates past its announced size (a trapped archive)");
            content(w, out, made);
            if (r == Z_STREAM_END) {
                w->ended = 1;
                continue;
            }
            if ((z->avail_in == 0 && z->avail_out != 0) || (r == Z_BUF_ERROR && made == 0)) break;
        }
    }
    return 1;
}

int netwire_result(NetWire *w, uint8_t sha[32], uint32_t *crc) {
    int ok = 0;
    if (!w->why[0]) {
        if (w->in != w->wsize) refuse(w, "fewer bytes than its announced size on the way");
        else if (w->method == NET_WIRE_DEFLATE && !w->ended) refuse(w, "its deflated stream does not end");
        else if (w->out != w->size) refuse(w, "its size differs from the announced one");
        else {
            net_sha256_end(&w->sha, sha);
            *crc = w->crc;
            ok = 1;
        }
    }
    netwire_free(w);
    return ok;
}

int netwire_end(NetWire *w, const uint8_t sha[32], uint32_t crc) {
    uint8_t got[32];
    int ok = 0;
    if (!w->why[0]) {
        if (w->in != w->wsize) refuse(w, "fewer bytes than its announced size on the way");
        else if (w->method == NET_WIRE_DEFLATE && !w->ended) refuse(w, "its deflated stream does not end");
        else if (w->out != w->size) refuse(w, "its size differs from the manifest's");
        else {
            net_sha256_end(&w->sha, got);
            if (memcmp(got, sha, 32) != 0) refuse(w, "its SHA-256 differs from the manifest's");
            else if (w->crc != crc) refuse(w, "its CRC-32 differs from the manifest's");
            else ok = 1;
        }
    }
    netwire_free(w);
    return ok;
}
