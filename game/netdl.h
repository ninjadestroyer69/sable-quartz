/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "modfs.h"
#include "netproto.h"

#include <stddef.h>
#include <stdint.h>

/* The mods downloaded when joining (docs/MULTIPLAYER.md, step 3; the game's rule: spec_multijoueur 14). The server offers
   the session's items (the series' rFm, the track, the field's vehicles); a client that lacks an item's key file asks
   for its manifest (each file's path, size and SHA-256, the mod's authors and source from its own files), shows one box
   (the names, the total size, the authors, the server) and downloads only after the player accepts; an item's missing
   files come as one stream of the downloads' own flow (netflow.h: outside the session's reliable layer and outside
   the budget the game gives a client, which stays the race's, the session's messages always first), each file is
   checked against its SHA-256, and is kept in one zip per item in the Mods folder of a folder that is the port's own (an Open-rFactor copy, the
   Vita's folder), never the player's installation; the archives are then mounted and the lists read again. Only data
   travels: the types on an allow-list, the paths checked (netdl_path_check), each file's size within its type's limit,
   the free space checked first. Every message is read by netproto.c's bounded reader. */

enum { NETDL_IDLE = 0, NETDL_WAIT = 1, NETDL_ASK = 2, NETDL_GET = 3, NETDL_DONE = 4 };
/* The box's kinds beside the items' (NET_DL_RFM...): an archive sent whole, an archive updated, (protocol 22) the
   members of an archive of the server's that differ from this machine's of its name or are missing here, kept apart. */
enum { NET_DL_ARCHIVE = 5, NET_DL_UPDATE = 6, NET_DL_DIFF = 7 };
#define NET_DL_BOX (NET_DL_ITEMS + NET_DL_ARCS)

/* A path of a manifest, relative to the game's folder: '\' as '/', refused (0, why set) when empty, absolute, with a
   drive or a ':' (an alternate stream), a '..' or '.' or empty segment, a segment ending with a dot or a space, a
   reserved name of Windows (CON, PRN, AUX, NUL, COM1-9, LPT1-9, with or without an extension), a character outside
   printable ASCII or one of <>"|?*, longer than NET_DL_PATH, outside the folders a download may write (GameData/
   Vehicles, GameData/Locations, rFm, ReplayFridge for the server's replay), or of a type off the allow-list. out: the
   normalised path. */
int netdl_path_check(const char *in, char *out, size_t cap, char *why, size_t wcap);
/* The largest size of a file of that type the port takes (0: not on the allow-list), and where the limit comes from
   (*source: the format's own limit or the port's reader's). */
uint64_t netdl_type_limit(const char *path, const char **source);

typedef void (*NetDlLog)(const char *line);
/* Whether this machine has a track (by its GDB's name) or a car (by its VEH's): the caller's catalogue. */
void netdl_set_known(int (*fn)(int kind, const char *name));
/* Sends a FILES message (reliable) to a peer (the server's: its index; the client's: -1 the server); 1 queued. */
typedef int (*NetDlSend)(int peer, const uint8_t *payload, int len);
/* The reliable messages a peer's window still takes. */
typedef int (*NetDlRoom)(int peer);
/* Sends a bare datagram of the downloads' flow (NET_FDATA from the server, NET_FACK from the client: netflow.h) to a peer
   (-1 the server); 1 the socket took it, 0 not now. */
typedef int (*NetDlRaw)(int peer, int type, const uint8_t *payload, int len);

/* ---- the server ---- */
/* Opened with the session (the game's folder, the senders); Enable Autodownloads decides whether it offers. */
void netdl_host_open(const char *root, int enabled, NetDlSend send, NetDlRoom room, NetDlRaw raw, NetDlLog log);
void netdl_host_close(void);
/* The session's items as the server has them: the rFm file's path, the track's GDB path, the vehicles' VEH paths (the
   field's, in its slots' order); set again when the field changes. */
void netdl_host_items(const char *rfm_path, const char *gdb_path, const char *const *veh_paths, int n);
/* A client accepted: the offer (an empty one when Enable Autodownloads is off, so that the client does not wait). */
void netdl_host_offer(int peer);
void netdl_host_in(int peer, const NetFiles *f);
/* A client's acknowledgement of the stream it receives (FACK). */
void netdl_host_ack(int peer, const NetFack *a);
/* Each frame, once: the frame's slice of hashing (the archives' maps, the manifests), quiet while somebody races. */
void netdl_host_tick(double now, int quiet);
/* Each frame, after the session's own messages to every peer: the offer, the manifests, then the stream's segments;
   quiet: a race runs on this machine (the stream stays discreet, netflow.h). The file bytes sent. */
double netdl_host_frame(int peer, double now, int quiet);
void netdl_host_drop(int peer);
/* The server's replay (spec_multijoueur 14: REPLAYFILE, the Request Replay button): the file a client may ask for, ""
   none. */
void netdl_host_replay(const char *path);

/* ---- the client ---- */
/* The join accepted: the folder downloads go to (the game's; refused unless it is the port's own), the server's name and
   address for the box, whether the server serves (its information's bit) and this player asks (Request Autodownloads). */
void netdl_client_start(const char *root, const char *own_root, const char *server, const char *address, int served, int asked,
                        NetDlSend send, NetDlRaw raw, NetDlLog log);
void netdl_client_stop(void);
void netdl_client_in(const NetFiles *f);
/* A segment of the stream (FDATA). */
void netdl_client_data(const NetFdata *d);
/* Each frame: the stream's acknowledgement; racing: this machine drives in a session (told to the server). */
void netdl_client_frame(double now, int racing);
int netdl_client_state(void);
/* The box (one per join): its lines (the server, each item with its size, authors and source, the total), the total. */
typedef struct NetDlBox {
    char server[96];
    int items;                       /* the archives sent whole first, then the items */
    char name[NET_DL_BOX][NET_DL_NAME + 1];
    int kind[NET_DL_BOX];
    uint64_t bytes[NET_DL_BOX];      /* to receive */
    uint64_t whole[NET_DL_BOX];      /* an archive's size */
    int files[NET_DL_BOX];
    char authors[NET_DL_BOX][NET_DL_TEXT + 1];
    char source[NET_DL_BOX][NET_DL_TEXT + 1];
    int notes;                       /* the archives not sent whole, and why */
    char note[NET_DL_ARCS][NET_DL_NAME + NET_DL_TEXT + 4];
    uint64_t total;
    uint64_t kept;   /* of the total, the bytes a download that stopped kept (Mods/Downloading): not asked again */
    uint64_t free_space;
    int no_room;     /* the free space does not take it: the box only says so */
    int not_own;     /* the game's folder is the player's installation: downloads are not written there */
} NetDlBox;
int netdl_client_box(NetDlBox *out);
void netdl_client_answer(int accept);
/* The download under way: the file's name and the share done (0..1) of everything; 0 none. */
int netdl_client_progress(char *file, size_t cap, float *share);
/* The download's speed (bytes a second on the way, smoothed over about two seconds) and the time it still needs at that
   speed (s); 0 while it is not known yet (the first half second's bytes). */
int netdl_client_speed(double *bytes_per_s, double *seconds_left);
/* 1 once after archives were added, by this download or by one that stopped before its end (the caller mounts them
   and reads its lists again: at the menus, before the next join looks for its files). */
int netdl_client_added(void);
/* Protocol 21 (docs/MULTIPLAYER.md, "Same name, other content"), once the join's files are settled (NETDL_DONE): why
   this machine cannot join, in the player's language (an archive of the server's name here that differs and that the
   server cannot send whole, a file the server cannot send, the download refused or not made), 1; 0 it can. */
int netdl_client_refusal(char *why, size_t cap);
/* The session's archives (modfs.h modfs_session): their paths under Mods (each `each` bytes in paths, cap at most), the
   server's archives in its order (its series' last), then the items' archives a download made. The count; 0 none (the
   server serves no files, or this machine asks none: the join by the names alone). Protocol 22: an archive of this
   machine's read as the server's of that name is followed by its parts, and has its view (views, vcap at most: *nviews;
   their keys stay this module's until the next join). */
int netdl_client_session(char *paths, size_t each, int cap, ModfsView *views, int vcap, int *nviews);
/* Asks the server's replay (spec_multijoueur 14, Request Replay: REPLAYFILE): its manifest, the box, the file checked
   against its SHA-256 and kept in the replays' folder of the port's own (replay_dir: ReplayDir under plat_own_root, where
   the page of the replays lists them) under the server's name of it, " (2)"... when this machine has one of that name. 1
   asked (0: a download under way, or no server). netdl_client_replay_got: 1 once after a replay was kept. */
int netdl_client_ask_replay(void);
int netdl_client_replay_got(void);
/* Test words (net.c): "mpdlbad=1" a server whose manifests carry a forged entry each (the first item a path out of the
   game's folder, the second a library, the third a texture over its type's limit, the next ones a reserved name of
   Windows), to see the client refuse them; "mpdlbad=2" a server whose items each announce their most packed deflated
   file with a third of its compressed bytes' content (a trapped member: it inflates past it, the client must stop it);
   "mpdlfree=MIB" a client that takes its free space as that much. */
void netdl_test(int bad, double free_mib);
