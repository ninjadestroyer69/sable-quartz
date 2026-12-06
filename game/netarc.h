/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "nethash.h"
#include "netzip.h"
#include "plat.h"

#include <stddef.h>
#include <stdint.h>

/* A mod archive sent whole, the same at the end (docs/MULTIPLAYER.md, "The downloads' speed"; the author's decision of
   2 December 2026; netzip.h for the layout and its rules). Its map: the pieces of netzip_pieces in the file's order,
   each with its place, its count, its kind and the SHA-256 of its bytes; the whole file's SHA-256; the SHA-256 of the
   directory's bytes (from the directory to the end: the same for two copies of the same archive). The map travels as a
   blob of the downloads' flow, checked against the SHA-256 the server announces for it; each piece is checked against
   its SHA-256 as it comes, the whole file against its own at the end, all in the file's order (no byte read twice).

   The client builds the archive in its file's order, each piece from where it has its bytes: the same piece (count and
   SHA-256) of another archive of its own (its map made the same way: netarc_digest), the part a download that stopped
   kept (its journal), or the server's stream. */

#define NET_ARC_PIECES (1u << 20) /* pieces of one archive at most (a mod of 100,000 files and 40 GiB: about 220,000) */
#define NET_ARC_REC 48            /* a piece's record in the map's blob */
#define NET_ARC_HEAD 64           /* the blob's header */

typedef struct NetArcRec {
    uint64_t off;
    uint32_t len;
    uint8_t kind;
    uint8_t sha[32];
} NetArcRec;

/* An archive's map being made or made (the server's of its own archives, the client's of the archives it has). */
typedef struct NetArcMap {
    char path[512];
    uint64_t size;
    int state;               /* 0 not begun, 1 being made, 2 made, 3 not sent whole (why), 4 cannot be read */
    char why[160];
    NetArcRec *rec;
    uint32_t n;
    uint8_t sha[32], cdsha[32], mapsha[32];
    uint64_t cd_off, members;
    /* the making: the piece under way, the file, the sums */
    uint32_t k;
    uint64_t at;
    int fd;
    NetSha256 whole, piece, cd;
    uint8_t *blob;           /* the map as it travels (NET_ARC_HEAD + n x NET_ARC_REC) */
    size_t blob_n;
    double us;               /* the time it took */
    int cached;              /* read from the cache of the maps (netarc_map_begin), not made again */
    PlatTime mtime;          /* the file's date when it was made */
} NetArcMap;

/* Begins a map of the archive at path (strict 0: the layout alone, the names' and programs' rules not applied: a
   test's server, mpdlbad=3). A map made before for the same file (its path, size and date) is read from the cache of
   the maps (plat_cache_dir()/netdl/<the path's FNV-1a>.map: a header, the map's blob, checked against its SHA-256):
   state 2 at once, nothing read again (a mod of 40 GiB is hashed once, not at each start). */
void netarc_map_begin(NetArcMap *m, const char *path, int strict);
/* Makes the map a slice of at most *budget bytes read (taken from it); 1 done (state 2, 3 or 4), 0 not yet. */
int netarc_map_step(NetArcMap *m, uint64_t *budget);
/* Writes a made map (state 2) into the cache of the maps. */
void netarc_map_save(const NetArcMap *m, int strict);
void netarc_map_free(NetArcMap *m);

/* A blob received (its SHA-256 checked first by the caller): its records into out (allocated, *n), checked: a header
   of the port's, the size, contiguous pieces from 0 to the size, each of 1..NET_ZIP_PIECE bytes, a known kind, the
   count announced. 1 taken. */
int netarc_blob_read(const uint8_t *blob, size_t len, uint64_t size, uint32_t pieces, NetArcRec **out, uint32_t *n);

/* netzip's reader over a plat.h handle (ctx: the int handle). */
int netarc_fd_pread(void *ctx, void *buf, size_t n, uint64_t at);
/* A zip file's directory bytes' SHA-256 (from the directory to the end), its size; 1 read (a zip whose end is sound). */
int netarc_cd_sha(const char *path, uint64_t *size, uint8_t sha[32]);
/* The same, and those bytes in memory (protocol 22: the directory a server sends, netdl.c), at most max of them
   (*blob allocated, *len its bytes); 1 read. */
int netarc_cd_load(const char *path, uint64_t *size, uint8_t sha[32], uint8_t **blob, size_t *len, size_t max);
