/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "nethash.h"
#include "netproto.h"

#include <stddef.h>
#include <stdint.h>

/* A downloaded file's bytes as they travel (docs/MULTIPLAYER.md, "The downloads' speed"; netdl.h): stored (the file's
   own bytes) or deflated (a member of a zip of the server's Mods folder, its compressed bytes sent as the archive holds
   them, never compressed again: the client keeps them as they came, as its own zip's member). Checked as they come: a
   deflated file is inflated on the way (raw deflate, zlib) into a small buffer, never kept; the content's SHA-256 and
   CRC-32 and its size are counted. Against a trapped archive: the size the manifest announces is at most deflate's own
   largest ratio of the compressed size (netproto.h net_dl_sizes_ok, NET_WIRE_RATIO), the inflating stops at the first
   byte past the announced size, the stream must end with the last compressed byte (nothing after it, nothing missing),
   and the whole is refused unless the size, the SHA-256 and the CRC-32 are the manifest's. Nothing is written here. */

typedef struct NetWire {
    int method;
    uint64_t size, wsize;   /* announced: the content's bytes, the bytes on the way */
    uint64_t in, out;       /* taken so far, made so far */
    NetSha256 sha;
    uint32_t crc;
    void *z;                /* the inflater (deflated only) */
    int ended;              /* the deflate stream's end met */
    char why[96];           /* the refusal's reason */
} NetWire;

/* Begins a file (its inflater made for a deflated one); 0 refused (why: the sizes, no memory). */
int netwire_begin(NetWire *w, int method, uint64_t size, uint64_t wsize);
/* The next bytes on the way (at most the announced wire size in all): 1 taken, 0 refused (why). */
int netwire_add(NetWire *w, const uint8_t *p, size_t n);
/* The file's end: every byte on the way came, the stream ended there, the size, the SHA-256 and the CRC-32 are the
   announced ones; 1 yes, 0 refused (why). The inflater freed either way. */
int netwire_end(NetWire *w, const uint8_t sha[32], uint32_t crc);
/* The content's SHA-256 and CRC-32 once every byte on the way came and the stream ended at the announced size (the
   server's own hashing of a zip's deflated member: netdl.c); 1 yes, 0 not (why). The inflater freed either way. */
int netwire_result(NetWire *w, uint8_t sha[32], uint32_t *crc);
/* Frees the inflater (a file given up). */
void netwire_free(NetWire *w);
