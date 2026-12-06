/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The note of a server's copy (docs/MULTIPLAYER.md, "The servers' copies cleaned"; srvcopy.h). A server's archive kept
   apart from the player's of that name (protocol 21: Mods/Servers/<its fingerprint's first 8 bytes>/<its name>, or an
   item's files that differ, Mods/Servers/<its download's key>/<its name> (downloaded).zip) has beside it, in its folder,
   copy.ini: which archive it is (its name, its size and its directory's SHA-256), the server it came from, when it was
   downloaded and when a session last read it. Only a folder of Mods/Servers with a valid note is ever cleaned, by the
   game (srvcopy.c) or by the launcher's Empty (the Mods page): a file the player put there is never deleted.

   The text, in ASCII lines (the server's name as its bytes), at most SRVNOTE_MAX bytes:
       ; comments
       [Server copy]
       Version=1
       Kind=archive                  (archive: the server's archive whole; files: an item's files that differ)
       Key=<16 lowercase hex>        (the folder's name: an archive's, its directory's SHA-256's first 8 bytes)
       Archive=<its file name>       (a .zip of the names the port gives a copy)
       Size=<bytes>
       Directory SHA-256=<64 lowercase hex>
       Server=<its name (its address)> ("" not known: a copy from before the notes, adopted)
       Downloaded=YYYY-MM-DD hh:mm:ss UTC
       Last read=YYYY-MM-DD hh:mm:ss UTC
   This file is plain C without the machine (no plat.h): rfpc, the launcher and the fuzz target (tools/filefuzz) build
   it as it is. */

#define SRVNOTE_FILE "copy.ini"
#define SRVNOTE_MAX 4096
#define SRVNOTE_NAME 128
#define SRVNOTE_SERVER 160

enum { SRVNOTE_ARCHIVE = 1, SRVNOTE_FILES = 2 };

typedef struct SrvNote {
    int kind;                    /* SRVNOTE_ARCHIVE or SRVNOTE_FILES */
    char key[17];                /* its folder's name */
    char name[SRVNOTE_NAME];     /* the archive's file name in that folder */
    uint64_t size;
    uint8_t cdsha[32];           /* its directory's SHA-256 (netarc_cd_sha) */
    char server[SRVNOTE_SERVER]; /* "" not known */
    long long downloaded, last_read; /* seconds since 1970, UTC */
} SrvNote;

/* The note's text written into out (cap bytes, ended by a zero); its length, 0 when it does not fit or the note is not
   valid (srvnote_valid). */
size_t srvnote_write(const SrvNote *n, char *out, size_t cap);
/* The text of a note (len bytes, a zero not needed, at most SRVNOTE_MAX read) read into out: 1 a valid note
   (srvnote_valid), 0 anything else (out then zero). */
int srvnote_read(const char *text, size_t len, SrvNote *out);
/* 1 when every field is one a note holds: its kind, a key of 16 lowercase hex (an archive's: its directory's SHA-256's
   first 8 bytes), a name srvnote_name_ok takes, a server's name without a control character, dates from 1970 to 9999. */
int srvnote_valid(const SrvNote *n);
/* 1 when s is 16 lowercase hex digits (a copy's folder in Mods/Servers). */
int srvnote_key_ok(const char *s);
/* 1 when name is one the port gives a copy: 5 to SRVNOTE_NAME - 1 bytes of printable ASCII ending in .zip (any case),
   without / \ : * ? " < > |, not starting with a dot or a space. */
int srvnote_name_ok(const char *name);
/* 1 when name is an item's copy's: "<stem> (downloaded).zip", the stem of letters, digits, '_' and '-' (netdl.c
   item_copy_rel). */
int srvnote_item_name(const char *name);
/* A date (UTC) as seconds since 1970 (days from the civil date); -1 out of 1970..9999 or not a date. */
long long srvnote_seconds(int year, int month, int day, int hour, int minute, int second);
/* Seconds since 1970 as "YYYY-MM-DD hh:mm:ss UTC" (cap at least 24). */
void srvnote_date(long long t, char *out, size_t cap);
/* "<16 hex>" of the first 8 bytes of a SHA-256 (out: 17 bytes). */
void srvnote_hex8(const uint8_t sha[32], char out[17]);
