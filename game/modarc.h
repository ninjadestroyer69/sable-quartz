/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The formats of the mod archives (a port feature, not the game's: PORTING "Mod archives (port choice)"): the .zip and
   .7z files of the game's Mods folder, read where they are, never unpacked into the game's folders. Shared by the
   program (modfs.c mounts them under the game's folder) and the PC's launcher (its Mods page, its packer's check), so
   that both read an archive the same way. Self-contained: the archive is read through an ArcIo, zlib inflates a zip's
   members, the LZMA SDK (third_party/lzma, public domain) a 7z's blocks. Nothing here writes a file.

   Names come out in UTF-8, '/' between their segments: a zip's in UTF-8 when its flag (bit 11) or its Unicode path
   field (0x7075) says so, else in the zip's own code page 437; a 7z's from UTF-16. A segment that is empty or ".", a
   drive ("C:") and a leading slash are dropped; an entry with a ".." segment is set aside (it would name a file outside
   the archive's root), as is the "__MACOSX" folder of the Mac's zips. */

enum { ARC_NONE = 0, ARC_ZIP = 1, ARC_7Z = 2, ARC_RAR = 3, ARC_DIR = 4 };

/* The archive's bytes: pread gives 1 when all n bytes at `at` were read. */
typedef struct ArcIo {
    void *ctx;
    int (*pread)(void *ctx, void *buf, size_t n, uint64_t at);
    uint64_t size;
} ArcIo;

/* A date as the archive gives it: a zip's DOS date and time (local time, two seconds), a 7z's file time (UTC). 0s when
   the archive gives none. */
typedef struct ArcTime {
    unsigned short year, month, day, hour, minute, second;
} ArcTime;

enum { ARC_STORED = 0, ARC_DEFLATE = 8, ARC_7Z_BLOCK = 0x7A };
#define ARC_NO_FOLDER 0xFFFFFFFFu

typedef struct ArcEntry {
    const char *name;  /* UTF-8, in the list's names (0 once arc_list_drop_names ran) */
    uint64_t size;     /* unpacked bytes */
    uint64_t packed;   /* a zip's stored bytes */
    uint64_t at;       /* a zip: its local header's offset; a 7z: the file's index */
    uint64_t offset;   /* a 7z: its first byte in its block's unpacked stream */
    uint32_t crc;
    uint32_t folder;   /* a 7z: its block, ARC_NO_FOLDER for an empty file or a folder */
    ArcTime mtime;
    uint16_t method;   /* a zip: 0 stored, 8 deflate, any other not read; a 7z: ARC_7Z_BLOCK */
    uint8_t is_dir, has_crc;
    uint8_t readable;  /* 0: a method, an encryption or a block the port does not read (ArcList.why) */
} ArcEntry;

/* An entry made over another archive's file (a port feature: Open-rFactor's launcher writes such entries, the rain
   tyres of the cars in archives, docs/PORTING_PC.md "The tyres manager"): a zip's central directory gives it in an
   extra field of id 0x524F (the bytes "OR"), whose data are "ORF", the version 1, the CRC-32 (4 bytes) and the size
   (8 bytes) of the file it was made from, then a note in UTF-8 for the launcher. modfs.c mounts such an entry only over
   that very file: where the file at its path in the archives before it has that size and CRC; else it is set aside. */
#define ARC_OVER_ID 0x524Fu
typedef struct ArcOver {
    int entry;
    uint32_t crc;
    uint64_t size;
    char *note; /* the field's text, 0 once arc_list_drop_names ran */
} ArcOver;

typedef struct ArcList {
    int kind;
    ArcEntry *e;
    int n;
    char *names;
    size_t bytes;          /* what the list holds (entries, names, a 7z's database) */
    uint32_t folders;      /* a 7z's blocks */
    int unreadable;        /* entries the port does not read */
    int set_aside;         /* entries dropped by their name (".." segment, __MACOSX) */
    char why[160];         /* the first reason an entry is not read */
    void *sz;              /* a 7z: its database, kept for the unpacking */
    ArcOver *over;         /* the entries made over another archive's file, in the entries' order (none: 0) */
    int nover;
} ArcList;

/* A folder of the Mods folder read as an archive (ARC_DIR, a port feature: docs/MODS.md, "A mod as a folder (for
   modders)"; PORTING "Mod archives (port choice)", its folders): its list made from the caller's own walk of the
   folder, one arc_dir_add per file and per folder, its name relative to the folder ('/' or '' between its segments,
   cleaned as an archive's names are: a ".." segment or the Mac's __MACOSX set aside). Its entries are files read in
   place by the caller (method ARC_STORED, no CRC: has_crc 0, readable 1), never unpacked: the rest of this header
   (arc_mounts, arc_map) reads such a list as any other. arc_dir_end ends it (0: no memory, the list freed). */
typedef struct ArcBuild {
    ArcList *l;
    int cap;
    uint32_t *name_at;
    size_t names_cap, names_used;
    int failed;
} ArcBuild;
void arc_dir_begin(ArcBuild *b, ArcList *l);
void arc_dir_add(ArcBuild *b, const char *name, uint64_t size, const ArcTime *mtime, int is_dir);
int arc_dir_end(ArcBuild *b);

/* ARC_ZIP, ARC_7Z or ARC_RAR from the first bytes of a file (its signature), ARC_NONE otherwise. */
int arc_kind(const uint8_t *head, size_t n);
/* ARC_ZIP, ARC_7Z or ARC_RAR from a file name's extension (.zip, .7z, .rar, without case), ARC_NONE otherwise. */
int arc_kind_of_name(const char *name);
/* Reads an archive's directory (a zip's central directory, a 7z's header). 1 on success; 0 and err otherwise. */
int arc_list(ArcList *l, const ArcIo *io, char *err, size_t cap);
/* A zip's directory read without its first bytes (protocol 22: a server's central directory alone, the bytes before it
   not here: netdl.c), as arc_list reads a zip's. */
int arc_list_zip(ArcList *l, const ArcIo *io, char *err, size_t cap);
/* Frees the names once the caller has its own copy (the entries stay; the notes of ArcOver go too). */
void arc_list_drop_names(ArcList *l);
void arc_list_free(ArcList *l);
/* The file an entry was made over (ArcOver), 0 for an ordinary entry. */
const ArcOver *arc_over(const ArcList *l, int entry);

/* Where an archive's content starts (mods found online start at GameData\, rFactor\GameData\, Vehicles\,
   Locations\...): the entries under `from` ("" the whole archive, else a folder with its final '/') appear under `to`
   (relative to the game's folder: "" its root, else a folder with its final '/'). arc_mounts finds them:
   - the shallowest folders (at most 3 deep) that hold a GameData, rFm or UIData folder: each is the game's root;
   - else the shallowest that hold a Vehicles or Locations folder: each is GameData;
   - else the archive's .veh files (or else its .gdb files) make it a car (a track) folder: an archive whose entries
     all sit in one folder is mounted in GameData/Vehicles/ (GameData/Locations/), that folder under its own name; an
     archive with entries at its top is GameData/Vehicles/<the archive's name>/.
   Returns the count (0: no game content found). */
#define ARC_MOUNTS_MAX 8
typedef struct ArcMount {
    char from[192];
    char to[192];
} ArcMount;
int arc_mounts(const ArcList *l, const char *stem, ArcMount *out, int cap);
/* An entry's path under the game's folder through the mounts (the first one that holds it); 0 when it is outside
   them all. */
int arc_map(const ArcMount *m, int n, const char *name, char *out, size_t cap);

/* Unpacking: the bytes of each entry handed to a sink, one entry after the other. begin: 0 to skip the entry's bytes;
   end: ok 1 when every byte came and its CRC matched. */
typedef struct ArcSink {
    void *ctx;
    int (*begin)(void *ctx, int entry);
    int (*write)(void *ctx, const void *p, size_t n);
    void (*end)(void *ctx, int entry, int ok);
} ArcSink;
/* A zip member's first byte in the archive (its local header read); 0 when the header is not there. */
uint64_t arc_zip_data(const ArcIo *io, const ArcEntry *e);
/* A zip member (stored or deflated) into the sink. 1 when it came whole with its CRC. */
int arc_unpack_zip(const ArcList *l, const ArcIo *io, int entry, const ArcSink *s, char *err, size_t cap);
/* Every file of a 7z block into the sink, in their order. A block of one LZMA, LZMA2 or copy coder is decoded as a
   stream (the decoder's dictionary, at most the block's size, is all it holds); any other (filters, BCJ2) is decoded
   whole in memory when it is at most mem_cap bytes, else refused. *mem: the most bytes the decoding held. */
int arc_unpack_7z(const ArcList *l, const ArcIo *io, uint32_t folder, const ArcSink *s, uint64_t mem_cap, uint64_t *mem,
                  char *err, size_t cap);
/* The memory the decoding of a 7z block needs (its dictionary, or its whole size when it is not a stream), 0 when the
   block is not known. */
uint64_t arc_7z_block_memory(const ArcList *l, uint32_t folder, int *streamed);
