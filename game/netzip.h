/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* A mod archive sent whole (docs/MULTIPLAYER.md, "The downloads' speed"; the author's decision of 2 December 2026: "the
   same ZIP as the server's at the end", "only the parts of the client's ZIP that changed"): a zip of the server's Mods
   folder travels as it is, byte for byte, in pieces each with its SHA-256, and the client keeps every piece it already
   has. This file reads a zip's layout and checks it, without unpacking anything (a bounded reader, fuzzed by
   tools/filefuzz): the end of the central directory (zip64's too), each member's record and local header, and the
   rules an archive sent whole must follow, on the server before it offers it and on the client before it mounts it:
   - every byte of the file belongs to something: the members' local headers and data in order from byte 0, a data
     descriptor after a member that announces one, the central directory, its end (zip64's records); no byte hidden
     between them, no member over another;
   - each member's name a relative path: no drive or ':' (an alternate stream), no leading '/', no '..' segment, no
     control character, no name Windows reserves, no segment ending with a dot or a space;
   - each member stored (as many bytes each way) or deflated within deflate's own ratio (NET_ZIP_RATIO bytes from one),
     not encrypted; the unpacked total within NET_ZIP_UNPACKED;
   - no program: a member that is an executable, a library, a script or a plugin (the extensions of netzip_program)
     makes the archive one that is not sent whole (its items' files then go one by one, the allowed types only).
   The pieces (netzip_pieces): each member's local header, its data from its first byte in pieces of NET_ZIP_PIECE at
   most, a descriptor's bytes, the central directory and its end in pieces of NET_ZIP_PIECE: the same member's data
   gives the same pieces in any archive, whatever its place. */

#define NET_ZIP_PIECE (4u << 20)          /* a piece's bytes at most */
#define NET_ZIP_RATIO 1032u               /* deflate's largest ratio */
#define NET_ZIP_MEMBERS 1000000           /* members of one archive at most */
#define NET_ZIP_UNPACKED (256ull << 30)   /* the members' unpacked bytes at most */
#define NET_ZIP_NAME 1024                 /* a member's name, bytes */

typedef struct NetZipIo {
    void *ctx;
    int (*pread)(void *ctx, void *buf, size_t n, uint64_t at); /* 1 when all n bytes were read */
    uint64_t size;
} NetZipIo;

typedef struct NetZipMember {
    uint32_t index;  /* its place in the central directory */
    uint32_t name;   /* netzip_dir: its name's first byte in NetZip.names (its bytes as the directory gives them) */
    uint64_t lh;     /* its local header's first byte */
    uint64_t data;   /* its data's first byte (local headers read), else 0 */
    uint64_t csize, usize;
    uint64_t end;    /* one past its last byte, its descriptor included (local headers read) */
    uint32_t crc;
    uint16_t method, flags;
} NetZipMember;

typedef struct NetZip {
    NetZipMember *m; /* in the order of their local headers */
    int n;
    uint64_t cd_off; /* the central directory's first byte; the file's end is the io's size */
    uint64_t unpacked;
    char program[96]; /* the first member that is a program, "" none */
    char *names;      /* netzip_dir: the members' names, each ended by a zero (0 otherwise) */
    size_t names_n;
} NetZip;

enum { NETZIP_REFUSED = 0, NETZIP_OK = 1, NETZIP_PROGRAM = 2 };
/* Reads a zip's layout through io and checks it (local_headers: each member's local header read too, its data's place
   and its descriptor: the whole file accounted for; strict: the members' rules too, else the layout alone: the bytes of
   one's own archives as sources, a test's server). NETZIP_OK, NETZIP_PROGRAM (the layout sound, a program among the
   members: z->program, why), or NETZIP_REFUSED (why). netzip_free in every case. */
int netzip_read(const NetZipIo *io, int local_headers, int strict, NetZip *z, char *why, size_t cap);
void netzip_free(NetZip *z);
/* Protocol 22 (docs/MULTIPLAYER.md, "Same name, other content"): a zip's central directory alone, the `len` last bytes of
   an archive of `size` bytes (its directory from byte size - len to its end records), as a server sends it to a client
   that has another archive of that name and that the server cannot send whole. Read and checked as netzip_read checks a
   zip strictly without its local headers (its end and zip64's records, each record, each name a safe relative path of
   NET_ZIP_NAME bytes at most, no encryption, stored or deflated within deflate's ratio, NET_ZIP_MEMBERS members and
   NET_ZIP_UNPACKED bytes at most), and: the directory starts exactly at size - len, no two members' local headers at
   the same place. The members come in the directory's order, each with its name (z->names). NETZIP_OK, NETZIP_PROGRAM
   (a program among the members: its name in why) or NETZIP_REFUSED (why); netzip_free in every case. A bounded reader of
   what a server sends: tools/netfuzz's target "zipdir". */
int netzip_dir(const uint8_t *blob, size_t len, uint64_t size, NetZip *z, char *why, size_t cap);
/* 1 when the name's extension is a program's (an executable, a library, a script, a plugin, a shortcut). */
int netzip_program(const char *name);

typedef struct NetZipPiece {
    uint64_t off;
    uint32_t len;
    uint8_t kind;    /* NETZIP_HEAD a member's local header, NETZIP_DATA its data, NETZIP_TAIL a descriptor or the
                        directory */
} NetZipPiece;
enum { NETZIP_HEAD = 1, NETZIP_DATA = 2, NETZIP_TAIL = 3 };
/* The pieces of a zip read with its local headers, in the file's order, covering it whole; out may be 0 (the count
   only). The count. */
int netzip_pieces(const NetZip *z, uint64_t size, NetZipPiece *out, int cap);
