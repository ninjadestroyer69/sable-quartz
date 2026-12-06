/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The servers' copies cleaned (docs/MULTIPLAYER.md, "The servers' copies cleaned"; the author's request of 5 December
   2026). A server's archive the player has another of that name of is kept apart in Mods/Servers (protocol 21, netdl.c:
   Mods/Servers/<its fingerprint's first 8 bytes>/<its name>, or an item's files that differ in
   Mods/Servers/<its download's key>/<its name> (downloaded).zip), read only in that server's sessions (modfs.h
   modfs_session). Each copy has its note beside it (srvnote.h: copy.ini, which archive, which server, when downloaded,
   when last read), and the game deletes the copies no longer needed, at its start and back at the menus after an online
   session, never during a session, a join or a download; the copy of the session in progress is never deleted. A copy
   goes when:
   - the player now has the same archive as Mods/<its name> (its size and directory's SHA-256): it is no longer read;
   - no session read it for ~MP Server Copies Days days (0: never by its age);
   - the copies take more than ~MP Server Copies Max GiB (0: no limit): the least recently read first, until they are
     back under it.
   Only a folder of Mods/Servers with a valid note is cleaned, its archive the one its note names (its size and its
   directory's SHA-256 read again before it goes): a file the player put there is never deleted. A copy from before the
   notes (Servers/<16 hex>/<name>.zip without one) is adopted at the first meeting, its file's date as its last read:
   only when its name and its recomputed fingerprint are a copy's (the folder named by the directory's SHA-256, or an
   item's copy's name). A copy deleted is downloaded again at the next session on its server (the download box, as
   any download). Never in the player's own installation (downloads never go there: plat_own_root). */

#include "srvnote.h"

typedef void (*SrvCopyLog)(const char *line);

/* A copy a download just made (netdl.c): Mods/<rel>, rel "Servers/<key>/<name>"; its note written (its fingerprint read
   from the file), downloaded and last read now, from server ("" not known). */
void srvcopy_made(const char *root, const char *rel, const char *server, SrvCopyLog log);
/* The session's archives (apps.c apps_net_session: the paths under Mods modfs_session reads): each copy among them
   (under Servers) read now: its note's last read set to now (a copy without a note adopted), the server's name noted.
   They are in use, never deleted, until the next call (n 0: the session over). */
void srvcopy_session(const char *root, const char *const *rels, int n, const char *server, SrvCopyLog log);
/* The cleaning (above), on the main thread while nothing loads: days ~MP Server Copies Days, max_gib ~MP Server Copies
   Max. Each copy deleted is logged (what, how big, why), then a summary. Returns the copies deleted (-1: not now, a
   join or a download under way). */
int srvcopy_clean(const char *root, double days, double max_gib, SrvCopyLog log);
