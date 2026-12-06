/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"

#include <stddef.h>
#include <stdint.h>

/* Mod archives (a port feature, the player's wish of 27 November 2026; port choice ~Mod Archives, PORTING "Mod
   archives (port choice)"). The .zip and .7z files of the game's Mods folder (<game>/Mods, read only; a folder at its
   top is read as a mod too, below, nothing deeper) are mounted, at the start, as if their content were unpacked under
   the game's folder: every reader of the game sees their files through plat.h's file functions, which this layer
   implements over the machine's own (plat_sys_*): a file's search, a folder's listing (the vehicles, the tracks, the
   rFm, the talents, the sounds...), the MAS of a SearchPath, the names compared as name_fs_cmp compares them. A folder
   of Mods is read the same way (~Mod Folders, below).

   - Where an archive's content starts: modarc.h, arc_mounts (GameData\, rFactor\GameData\, Vehicles\, Locations\...).
   - Conflicts (the player's rule of 28 November 2026): the archive that holds the rFm of the series in use (the
     selected mod, modfs_select) is read first, before the game's folder and the other archives, as the game reads the
     files of a mod unpacked over its folder; an archive without an rFm never is. For the other files a file of the
     game's folder is read before any archive's (the machine's file functions are asked first; with ~Mods Folder Only,
     below, only a file of the game's own content or one outside the catalogue's folders), and between two
     archives the one last in alphabetical order (the names without case) is read: zz_patch.zip replaces what it holds.
     An entry made over another archive's file (modarc.h ArcOver: the launcher's rain tyres) is read above the file
     the rule gives only when that file is the very one it was made over. The log lists the conflicts.
   - A stored member is read where it is, inside the archive; a compressed one (deflate, a 7z block) is unpacked once
     into the port's cache (plat_cache_dir()/mods/<the archive's key>/), never into the game's folders, at the first
     time it is opened (a 7z's block whole: every file of it). The cache of an archive is made again when the archive's
     size or date changes, and removed when the archive is gone.
   - Nothing is ever written in an archive or under its files: a write goes to the machine as before (plat_sys_open).
   - A RAR archive is not read (the UnRAR licence does not allow it in a GPL program): the log says so and asks for a
     .zip or a .7z.
   - Mods folder only (port choice ~Mods Folder Only, the user's wish of 3 December 2026; PORTING "Mods folder only
     (port choice)"): under rFm, GameData\Vehicles, GameData\Locations and GameData\Talent a loose file or folder of the
     game's folder that is not the game's own content (stocklist.h) is not there for the port: not listed, not opened,
     not stat'ed, never read before an archive's file of the same path (the archives' rule below it is unchanged). The
     rest of the game's folder is read as before.
   Without an archive in Mods (or with ~Mod Archives 0) nothing is mounted, and without ~Mods Folder Only every call is
   then the machine's own. */

typedef void (*ModfsLog)(const char *line);

/* ~Mods Folder Only (port.h; read at the start, called before modfs_mount): on 1, the loose files and folders of root
   that are not the game's own content under the catalogue's four folders are left out (above). The log gets one line
   for each item left out (the top-most: a mod's folder once, not its files), then a count. Returns the items left out
   (0 when off). Called once, on the main thread, before any other thread reads a file. */
int modfs_only_mods(const char *root, int on, ModfsLog log);
/* 1 when the loose file or folder at path (absolute) is left out by ~Mods Folder Only. */
int modfs_loose_ignored(const char *path);

/* Mounts the archives of <root>/Mods. mode: 0 none, 1 the .zip files, 2 the .zip and .7z files (port_value of
   PORT_MOD_ARCHIVES, read at the start). disabled: the archives' file names the player turned off, '|' between them
   (plat_mods_disabled()). The log gets one line per archive, the conflicts, the index and the cache. Returns the
   number of archives mounted. Called once, on the main thread, before any other thread reads a file. */
int modfs_mount(const char *root, int mode, const char *disabled, ModfsLog log);
/* The archives of the Mods folder mounted again (a download added one there, netdl.h): the index made again under its
   lock (every reader on any thread waits meanwhile), the series' archive chosen again for rfm_path. The number of
   archives mounted, -1 when the mod archives are off (~Mod Archives 0: no archive is read). */
int modfs_remount(const char *root, const char *disabled, const char *rfm_path, ModfsLog log);
/* The lines kept since the last call (the unpacking done on any thread: what, how long, how big) written to the log
   by the calling thread. */
void modfs_flush(ModfsLog log);
/* The number of archives mounted. */
int modfs_count(void);

/* What a change of the series' archive changed: the files read from another place than before, and of them those
   under GameData\Vehicles, GameData\Locations or rFm (or a VEH, GDB, rFm anywhere: the catalogue's), the sounds (.wav,
   .mp3, .sfx), the MAS files and those under UIData; the time the change took. */
typedef struct ModfsChange {
    int files, catalog, sounds, mas, ui;
    unsigned us;
} ModfsChange;
/* The series in use (PORTING "Mod archives (port choice)"): rfm_path, the full path of its rFm file ("" none). The
   archive whose member is that file (the game's folder does not have it) becomes the series' archive: its files are
   read before the game's own and the other archives'. At the start with the profile's series, before the menus read
   their files, and each time the game opens a mod (apps.c open_mod); on the main thread, while nothing is loading.
   Returns the series' archive (-1 none); out (may be 0) tells what changed, and the log gets one line when it did. */
int modfs_select(const char *rfm_path, ModfsLog log, ModfsChange *out);
/* ~Mod Menus (port.h; read at the start, before the first modfs_select): 1 the series' archive's files under UIData
   (the menus: UI.OSC, its MAS files) read first too, as the game with the mod unpacked over its folder; 0 (the default)
   every file under UIData read as without a series' archive: the game's menus whatever the series. */
void modfs_set_menus(int on);
/* The folders of Mods (port choice ~Mod Folders; docs/MODS.md, "A mod as a folder (for modders)"; PORTING "A folder
   of Mods as a mod"). A folder at the top of Mods (Mods\<name>\; Set aside, Downloading and Showrooms, Open-rFactor's
   own, and a name starting with a dot are never mods) is mounted as an archive would be: its walk is its list (modarc.h
   ARC_DIR), its content found where an archive's is, in the archives' order as the zip it is packed into
   (<name>.zip, just before an archive of that name), with the same rules of conflicts and of the series' archive.
   Its files are opened, stat'ed and read where they are, as they are at that moment (a file changed is seen at its
   next opening: the next session's load), never cached, never written; the names (a file added or removed) are read
   again at the next mount (the next start). An archive whose name without its extension is a mounted folder's is
   left for it (the log says so). Offline only (the user's decision of 4 December 2026): modfs_set_folders(0) before
   a mount or a remount (the multiplayer, the dedicated server) reads the archives alone, the folders not even
   walked; -1 the same for the port choice ~Mod Folders 0 (the log says which). 1 (the default) reads them. */
void modfs_set_folders(int mode);
int modfs_folders(void);
/* The folders of Mods that may be mods at the last mount (mounted, empty, turned off, or not read because the rule is
   off: the remount that switches the rule changes nothing without one). */
int modfs_folder_count(void);
/* The folders of Mods mounted now. */
int modfs_folders_mounted(void);
/* A session loads (main.c): with a folder mounted, the generation changes (modfs_generation), so that what a reader
   keeps of a file (a MAS's directory) is checked against the file as it is now, the modder's changes read. */
void modfs_folders_fresh(void);
/* 1 when the port reads the file at path from a folder of Mods (as modfs_from_archive decides where it reads it). */
int modfs_from_folder(const char *path);
/* A folder of root's Mods (mounted or not) holding a series' rFm of that file name (under an rFm folder at most 4
   folders down, the folders GameData, UIData, Vehicles and Locations not walked): 1 and the folder's name. The
   multiplayer's message ("This mod is a folder"). */
int modfs_folder_has(const char *root, const char *file, char *folder, size_t cap);
/* Changed each time modfs_select changes a file read: what a reader keeps of a file (a MAS's directory) is read
   again when it changed (mas.c). */
unsigned modfs_generation(void);
/* The series' archive's file name, "" none. */
const char *modfs_selected(void);
/* 1 when the port reads the file at path from a mod archive (the series' archive's file before the game's own, or a
   file the game's folder does not have): the steering pack is for the game's own cars only (steering.c). */
int modfs_from_archive(const char *path);
/* Port tool (the track survey): the file name of the archive the port reads the file at path from (as
   modfs_from_archive decides it), 1; 0 when it is read from the machine's folders. */
int modfs_archive_of(const char *path, char *name, size_t cap);
/* The same, and the archive's file (its full path: a session's copy is under Mods/Servers; fcap 0 none). */
int modfs_archive_file(const char *path, char *name, size_t cap, char *file, size_t fcap);

/* The multiplayer session's archives (docs/MULTIPLAYER.md, "Same name, other content"; netdl.h): during a session the
   track and the cars are the server's archives, each known by its name and its fingerprint. paths: the archives, under
   Mods, that hold them on this machine, in the server's order (the series' archive last): the player's own when it is
   the same (its name and its fingerprint), else the copy a download made (Mods/<name> when that name was free, else
   Mods/Servers/<its fingerprint>/<its name>, never over the player's file), then the items' archives a download made.
   Their files are read before the series' archive and every other archive (UIData aside: the menus stay the player's),
   by the server's own rule among them (the last in this order) and with the game's folder (the game's file first,
   except under the session's series' archive); the series' archive becomes the session's one that holds the series'
   rFm. A copy under Mods/Servers is mounted only while it is
   in the session (MODFS_SERVERS is never a mod, offline or online). n 0 ends the session (the player's own rules
   again). Returns the files read from another place than before (out may be 0), 0 when the set is the same, -1 when
   the index must be made again (a server's copy to mount or to leave): the caller calls modfs_remount. Main thread,
   while nothing loads.
   Protocol 22 (the views): a session's archive the player has otherwise than the server (another of its name, which the
   server cannot send whole) is read as the server's: views[v] names it (rel, one of paths), the parts that follow it in
   paths (parts_first, parts_n: the server's members it lacked or had otherwise, kept apart under Mods/Servers, read
   above it) and keep, the server's members under GameData and rFm it has the same (modfs_keep_key of each one's path
   as mounted, size and CRC-32; sorted, copied here): its other members there are hidden while the session lasts (the
   server's archive has them otherwise or not at all), its parts and it read as one archive (the series' archive one of
   them holds is the group). A view that comes, changes (its digest sum) or goes makes the index again (-1). */
#define MODFS_SESSION_MAX 128
#define MODFS_SESSION_PATH 112
#define MODFS_SERVERS "Servers"
#define MODFS_VIEWS 16
typedef struct ModfsView {
    char rel[MODFS_SESSION_PATH];
    int parts_first, parts_n;
    const uint64_t *keep;
    int nkeep;
    uint64_t sum;
} ModfsView;
/* A member's key for a view: its path under the game's folder as mounted (the archive's name through its mounts, in
   UTF-8, before the machine's code page; its case aside), its size and CRC-32. */
uint64_t modfs_keep_key(const char *rel, uint64_t size, uint32_t crc);
int modfs_session(const char *const *paths, int n, const ModfsView *views, int nviews, ModfsLog log, ModfsChange *out);
/* 1 when the file at path is read from one of the session's archives (the catalogue keeps that track of a name). */
int modfs_session_has(const char *path);
/* The size and CRC-32 of the file plat_open gives at path when it is a zip's member (its central directory's record,
   nothing read), 1; 0 otherwise (the caller reads the file). The multiplayer's comparison of a server's files (netdl.c). */
int modfs_member_crc(const char *path, uint64_t *size, uint32_t *crc);
/* The downloads' zip members sent as they are (docs/MULTIPLAYER.md, "The downloads' speed"; netdl.c): when the file
   plat_open gives at path is a deflated member of a zip of the Mods folder, its archive's path, its compressed bytes'
   first byte in it and their count, its unpacked size and its CRC-32 (the archive's central directory's), 1; 0 for a
   file of the machine's folders, a stored member, a 7z's file or none. The compressed bytes are then read from the
   archive with plat_open and plat_pread, never unpacked. */
typedef struct ModfsRaw {
    char archive[PATH_CAP];
    uint64_t at, packed, size;
    uint32_t crc;
} ModfsRaw;
int modfs_member_deflated(const char *path, ModfsRaw *out);
/* Port tool ("carsurvey"): the first n bytes of the file plat_open gives at path, without unpacking a compressed member
   into the cache (its start inflated in memory; a 7z's member is opened as plat_open opens it). The count read. */
size_t modfs_peek(const char *path, void *buf, size_t n);
/* The showrooms (a port feature, the user's wish of 4 December 2026; docs/MODS.md, "Showrooms"; PORTING "The showroom
   picked (port choice)"). Mods/Showrooms is Open-rFactor's own folder (never a mod: not mounted as one offline, online
   or by the dedicated server): each zip, 7z or folder in it that holds a Vview.scn somewhere (any depth, without case)
   is a showroom pack, named by its file's or folder's name (an archive's without its extension). The folder of its
   shallowest Vview.scn is its base: a folder's is read in place, an archive's files under that folder are mounted at
   each mount (modfs_mount, modfs_remount) as <root>/Mods/Showrooms/<its name>/, nowhere else; the log gets one line
   per pack. modfs_showroom: the base of the pack of that name (without case), absolute, 1; 0 when the last mount found
   none (none there, no Vview.scn in it, a 7z with ~Mod Archives 1, ~Mod Archives 0: nothing of Mods is read). */
int modfs_showroom(const char *name, char *base, size_t cap);
/* The showroom packs found at the last mount. */
int modfs_showroom_count(void);
/* Port tool (test word "modcheck"): every name the archives and the game's folder both have, read now through
   plat_open: its bytes' CRC-32 against the member the rule gives and against the game's loose file, one line for each
   file whose two versions differ, then the counts. */
void modfs_check(ModfsLog log);
