/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "netproto.h"

#include <stddef.h>

/* The multiplayer's session (docs/MULTIPLAYER.md, step 2; the game's rule: spec_multijoueur): a server (the host: it
   also drives) or a client, over the port's protocol (netproto.h) and reliable layer (netrel.h), on the machine's UDP
   sockets (plat.h). Who decides what is the game's (spec_multijoueur 12): each machine simulates the cars it drives
   and sends their states; the host simulates its own car and the AI, runs the session, relays every car; every machine
   shows the cars it does not simulate as remote cars (netcar.h). All of it runs on the main thread, in net_frame, between
   the frames' steps (none runs then); the steps read the remote cars through ai.c's remote source, at their own clock. */

enum { NET_ROLE_NONE = 0, NET_ROLE_HOST = 2, NET_ROLE_CLIENT = 3 };

/* The join's state for the pages (spec_multijoueur 3.5): idle, sending the request, accepted (the server's information
   known: the series, the track and its rules applied by the caller), refused or timed out (the reason's text). */
enum { NET_JOIN_IDLE = 0, NET_JOIN_TRYING = 1, NET_JOIN_ACCEPTED = 2, NET_JOIN_FAILED = 3 };

typedef void (*NetLogFn)(const char *line);
void net_set_log(NetLogFn fn);

/* The test words of autotest.txt (main.c): "mphost" (a server on the track loaded, the player driving), "mpjoin=ADDR"
   (join ADDR[:PORT] from the menus, the server's track and session then loaded), "mpname=NAME" (the driver's name for the
   run), "mpport=N" (Port Start; Query Port Start = N - 100), "mplan" (the
   LAN search at the menus, on the loopback in a test), "mpgap" (the gap lines, below), "mpdrive" (in the car at each new
   session, once it may be driven), "mpchat=TEXT@T" (a chat line T s into the session), "mpkick=T" (the host boots the
   first client T s in; "mpkickname=NAME" that client), "mpleave=T" (a client leaves T s in), "mpsilent=T0,T1" (a client
   sends no state of its car between those session clocks), "mpsay=K,T,TEXT" (a chat line or a command typed when the
   session of kind K reaches its clock T; several allowed; TEXT "#press:KIND": that button of the pages pressed, "#next": the host monitor's Next Session), "mpaitoggle" (the server's Allow AI Toggle 1), "mppass=TEXT"
   (the password a join answers with), "mpride=T" (a spectator's Passenger Select on the first client's car at the session's
   clock T), "mpswap=T[,V]" (the driver's Driver Hot Swap at T; with V the first moment from T the car is above V km/h), "mpquit=S" (the run ends S s of real time after its session
   began); "mpjoin=lan"
   with "mplan" joins the LAN search's first server. The pages' scripts are main.c's "mpcreatetest" and "mpjointest". A
   test run binds every socket to the loopback (127.0.0.1) only: nothing leaves the machine and no firewall prompt is
   raised. */
void net_test_read(const char *text);
/* The client's server gone (its host left, a boot, the connection lost) while its join was accepted: 1 once, 5 s after
   "Connection lost" was said; main.c then leaves the session for the main menu, as the game's network frame does
   (sub_533310, spec_multijoueur 8.8.1). */
int net_session_lost(void);
/* The program ends: the session closed, the router's ports given back (waited for, 1.5 s at most), the DHT's caches
   written (main.c's leave). */
void net_shutdown(void);
/* The labels and the seats (spec_multijoueur 2, 11.4: Display Laggy Labels, Show Seating): a field car's latency (s) when it
   is a remote car (laggy: above the server's Collision Fade Thresh), 1; a car's seats (ai_index -1 the machine's own),
   this machine's seat in it (-1 none) and role (3 driver, 2 passenger, 0 spectator), 1 on the network. */
int net_car_latency(int ai_index, float *latency, int *laggy);
int net_seating(int ai_index, int *count, int *own, int *role);
int net_test_host(void);
/* "mpdl=accept|refuse": the download box's answer in a test run (-1 none: the player answers). */
int net_test_download(void);
const char *net_test_join(void);
/* "mpjoinwait=S" (test): the seconds mpjoin=list waits after the list showed the server, before its click. */
float net_test_join_wait(void);
int net_test_lan(void);
/* A test run: sockets on the loopback only. */
void net_loopback_only(int on);

/* Multiplayer.ini of the current profile (spec_multijoueur 2), read with the game's defaults and bounds; path: the
   profile's folder ("" the defaults). */
void net_options_load(const char *profile_dir);
float net_option(const char *key, float fallback);
/* A key of Multiplayer.ini set (the rules page's server options, settings.c's second file): held to the game's bounds
   and written in the profile's Multiplayer.ini at once, its other lines kept. */
void net_option_set(const char *key, float v);

/* The creation page's fields (spec_multijoueur 3.4): Multiplayer.ini's Default Game Name (0), Join Password (1) and MOTD
   (2) as read; and set from the page when the server opens (written to the file, quotes and control characters left
   out). A running server keeps only its password's Argon2id key (netauth.h), never the password. */
const char *net_server_text(int which);
/* A server offers its files to its joiners: Multiplayer.ini's Enable Autodownloads, or the port choice ~Mod Downloads
   (spec_multijoueur 14; a client asks for them likewise with Request Autodownloads or the same choice). */
int net_downloads_served(void);
void net_server_texts_set(const char *name, const char *password, const char *motd);

int net_role(void);
int net_active(void);
/* The machine's player car's slot in the session (the server's numbering, 0..104), -1 none. */
int net_own_slot(void);
/* A client without a car of its own in the session: a spectator, or a passenger (spec_multijoueur 6); a player's
   server whose host gave his car at a hot swap and rides it (step 5's rest). */
int net_spectating(void);
/* Toggle AI Control allowed: always offline and on the server; on a client with the server's Allow AI Toggle
   (spec_multijoueur 8.7). Read by the steps (the server's information does not change during them). */
int net_ai_toggle_ok(void);

/* The server: its sockets on Port Start and Query Port Start (the next free ports when taken), for the track and
   session loaded (race.c, apps.c); 1 opened. */
int net_host_start(void);
/* A client: a join to "ADDR[:PORT]" (port 0 or none: the profile's Port Start). */
int net_join_start(const char *address);
/* The password the next join answers with (MULTI CLIENT PASSWORD ENTRY; "" none): kept here, never sent. */
void net_join_password(const char *password);
int net_join_state(char *why, size_t cap);
/* The reason JOIN FAILURE PAGE shows, set by the caller (protocol 21: this machine cannot load the server's files). */
void net_join_why(const char *why);
const NetServerInfo *net_server(void);
/* The client has loaded the server's track and chosen its car: its ready message (vehicle record, spec_multijoueur 8.2). */
void net_client_ready(void);
/* The client's track loaded (main.c): its session follows the server's (the session the server runs, from its start),
   then its ready message. */
void net_client_loaded(void);
/* Leaving (BYE to the other side, sockets closed). */
void net_close(const char *why);

/* Once a frame on the main thread, between the frames' steps: datagrams in and out, the handshake, the clock, the
   cars' states (the sampled ones sent at the game's rates), the relay, the timeouts. */
void net_frame(void);

/* The LAN search (spec_multijoueur 3.2): QUERY to the query ports, the answers listed (net_list_*). */
void net_lan_search(void);
/* The server list refreshed as the JOIN tab and Refresh do (spec_multijoueur 3.2, sub_535950): the LAN search, the
   favourites asked, and with Multiplayer Enum Type 1 (the Internet) and the port choice ~Internet List the DHT's
   Internet list (netfind.h: the servers already seen, every shard of the key), all at once. */
void net_list_refresh(void);
/* The server list's note on the Internet list (its first start from the public nodes, its cache, the servers it could
   not reach): 1 a line given. */
int net_list_note(char *out, size_t cap);
/* "mplist" (test): the list opened at the menus as the JOIN tab opens it. */
int net_test_list(void);
/* The network settings' Hosting Test (APP_BUTTON_TESTFIREWALL, spec_multijoueur 3.3): the ports opened as a server's
   (the router asked with ~Router Port) and reached from another port node; the game's texts on the page's message line.
   "mpreach" (test): pressed at the menus. */
void net_hosting_test(void);
int net_test_reach(void);
void net_add_server(const char *address);
/* The list's sorts (the column buttons, Game List Sort Method 0 name, 1 ping, 2 circuit, 3 players, 4 series; click 1: a
   button pressed, the game's toggle), its update under way, its Stop. */
void net_list_sort(int method, int click);
int net_list_busy(void);
void net_list_stop(void);
/* Changes each time the list is sorted again (a row picked by its place is then another server's). */
int net_list_generation(void);
int net_list_count(void);
/* The list shows a server's name alone, as the game's (docs/MULTIPLAYER.md, "The server list: the name alone"); these
   two say the rest to the log only (the test words' lines). A row of another version (protocol or network identity): 1
   and the words of its version ("protocol 7", its build). */
int net_list_other(int i, char *what, size_t cap);
/* How an Internet row is reached (docs/MULTIPLAYER.md, "The DHT made reliable"): "direct", "rendezvous", or
   "rendezvous, connecting N s" while a row shown from its signed record has not answered yet; 0 for a row of the LAN. */
int net_list_way(int i, char *what, size_t cap);
/* 1 while a row shown from its signed record has not answered yet. */
int net_list_pending(int i);
/* (This machine's own servers, the one it runs and the old ones under its host key, are never listed: net.c, the
   list's answers.) */
int net_list_entry(int i, NetServerInfo *si, char *address, size_t acap, int *ping_ms);
/* The cars in use (protocol 19, ~MP Used Cars; docs/MULTIPLAYER.md, "The cars in use"): a row of the list picked asks its
   server for them when its information says it gives them (Unique Vehicle Check on); the joined server's come with the
   session and at each change. net_used_car: 1 when the joined server's car of that VEH file is another driver's (his name
   in name; this player's own car, his held one too, is not), 0 otherwise or without a list. net_used_line: the list for a
   test's log. */
void net_used_ask(int row);
int net_used_car(const char *veh, char *name, size_t cap);
void net_used_line(char *out, size_t cap);
/* The favourites (bookmarks.xml of the profile's folder, spec_multijoueur 3.2): read, listed, one asked for its
   information (it comes into the list), the joined server added (the vote page's Bookmark). */
int net_bookmarks_load(const char *profile_dir);
int net_bookmark_count(void);
const char *net_bookmark_name(int i);
void net_bookmark_query(int i);
int net_bookmark_add(void);

/* A machine's own car crossed a timing line (results.c through race.c): the event to the server (and from it to every
   client). vslot: the local vehicle slot (0 the player, else the AI's). */
void net_cross(int vslot, int line, double crossing, float into, int lap, float fuel);
/* "mpgap" (test): each frame, every remote car as the frame draws it at the frame's game clock t: "mpgap drawn s=SLOT
   t=T p=X,Y,Z" (tools/netgap.py: the gap to its own machine's car and the frame-to-frame jumps). */
void net_gap_drawn(double t);
/* An effect of this machine's car (race.c's fx_record, vfx.h VfxRecord; car 0 the player, 1 + i the AI car i): its compact
   state, backfire or wall skid at the session clock t, sent to the other machines (protocol 15) when the car is this
   machine's own; nothing otherwise. */
void net_fx_local(int car, int kind, double t, const uint8_t *state, int n, const float *wall);
/* A change of this machine's car's damage (race.c's dents_take, physics.h PhysDent and PhysHub; car 0 the player, 1 + i
   the AI car i): kind 0 its body's operations, kind 1 its hubs, sent to the other machines (protocol 20) when the car is
   this machine's own; nothing otherwise. Called by the steps; net_frame sends them. */
void net_damage_local(int car, const NetDamage *d);
/* A remote car's crossings received, for ai.c (on the steps' thread: what net_frame queued). 1 one taken: its line and
   the crossing's local clock. */
int net_take_cross(int ai_index, int *line, double *crossing, float *into);

/* Chat (spec_multijoueur 4): a line typed (the chat box, the car's Realtime Chat); a slash command is the game's
   (/w, /ping, /set, /admin, /vote, the administrator's on the host). 1 handled. */
int net_chat_send(const char *text);
/* A Quick Chat line (the commands Quick Chat #1-#12): sent as a chat line, at most one every 0.667 s (spec_multijoueur
   4.2); the line's trailing spaces left out. */
void net_quick_chat(const char *text);
/* The last chat lines for the pages' boxes (0 newest). */
int net_chat_line(int i, char *out, size_t cap);
/* Passengers and hot swaps (spec_multijoueur 6.2): Passenger Select on a client watching a car (its field entry ai), and
   Driver Hot Swap (1 handled: in a multiplayer session; a player's server's host too, his own car). */
void net_passenger_select(int ai_index);
int net_hotswap(void);
/* The vote page's Setup (APP_BUTTON_MULTIPLAYER_SEND_SETUP, spec_multijoueur 3.6, 6.3): this player's garage setup sent
   to the driver picked in the grid (ai_pick: his field entry; -1 this machine's own car; -2 none: everybody) through the
   server; pressed again only 3 s later. 1 sent (the page says "You sent a garage setup."). A receiver keeps it as the
   game keeps it (Keep Received Setups: the profile's Settings/Received/<name><NN>.svm, "<name> sent a garage setup (see
   Received folder)"). */
int net_send_setup(int ai_pick);
/* The game's Request Replay (APP_BUTTON_MULTIPLAYER_REQUEST_REPLAY; spec_multijoueur 14): a client asks the server's
   replay (its session's replay written last), downloaded as the files of a join are (netdl.h) into this machine's
   replays; pressed again only 3 s later. 1 asked. */
int net_request_replay(void);
/* The host's Boot (spec_multijoueur 5.3) of the car of AI index ai (a client's car): 1 booted. */
int net_boot_ai(int ai_index, const char *reason);
/* Step 5 (the port's): the monitor's Boot (the car of AI index ai_pick), Add AI, Restart Race or Restart Weekend pressed
   on a client made administrator: sent to the server as a sealed command; 1 sent (0: not an administrator here). */
int net_admin_button(const char *kind, int ai_pick);
/* Step 5: a server without a car of its own (spec_multijoueur 5.2.1, 7.1, 8.6; docs/MULTIPLAYER.md, "Step 5: the
   dedicated server and its votes"): the dedicated server, dedicated.exe (dedicated.h), opens the server so (the session
   without a player; the dedicated bit of its information; never moved to a backup). Set before net_host_start; its
   options are Multiplayer.ini's (Dedicated Target Rate, Pause While Zero Players, the advance's delays, Allow Hotlap
   Completion, the votes'), which the dedicated program reads. Never set in rfpc.exe. */
void net_ded_set(int on);
int net_dedicated(void);
/* The ports a server holds now (its game port, its query port: Port Start and Query Port Start, or the first free one of
   the nine after each), 0 while it is not open; written in the dedicated server's status for the launcher. */
void net_host_ports(int *game, int *query);
/* What such a program reads and does through the engine (its circuit list, its votes, its window):
   - net_room_set: its room in place of Multiplayer.ini's Max MP Players (the circuit list's [SETTINGS] MaxClients=,
     2 to 104), kept across the loads of Multiplayer.ini; 0 none;
   - net_close_all: the server closed for everyone (the program's end), never passed to a backup;
   - net_close_next: the server closed for its clients with BYE 7 and that text (its next circuit: they join it again);
   - net_peer_view: the server's client at place k (0 up to the end): -1 past the last place, 0 none connected there,
     1 one (out filled; closing: booted, dropped soon; active: not closing, its ready message came and it drives a car
     of its own, neither a spectator nor a passenger); net_peer_tell: a line from the server to that client only;
   - net_system_message: a line of the server's to every machine (shown here too);
   - net_slot_view: a slot's car (1 used): this machine's (local), its role (NET_VR_*), its AI index here (-1 none), the
     client driving it (net_peer_view's place, -1 none), its driver's name;
   - net_admins_possible: 1 when the server can have administrators (Admin Password, SuperAdminPassword, or a key of
     admin_keys.txt);
   - net_flow_rates: the last stats window's flow out and in as measured (bytes a second: the session's datagrams and
     the downloads');
   - net_build: this build's name in the network identity ("unofficial build", or the official release's). */
#define NET_PEERS 104 /* the server's clients at most: net_peer_view's places */
typedef struct NetPeerView {
    int slot, closing, active, admin;
    uint32_t token;
    uint8_t key[32]; /* its player key proved at its join (zeros none) */
    int uid;         /* its unique id as the game's ban list writes it (signed) */
    char name[NET_NAME_MAX + 1];
    char addr[64]; /* its address without its port */
} NetPeerView;
typedef struct NetSlotView {
    int local, role, ai, peer;
    char name[NET_NAME_MAX + 1];
} NetSlotView;
void net_room_set(int max_clients);
void net_close_all(const char *why);
void net_close_next(const char *why);
int net_peer_view(int k, NetPeerView *out);
void net_peer_tell(int k, const char *line);
void net_system_message(const char *text);
int net_slot_view(int s, NetSlotView *out);
int net_admins_possible(void);
void net_flow_rates(double *out, double *in);
const char *net_build(void);
/* A client whose dedicated server loads its next circuit (BYE 7): the address to join again, 1 once (main.c joins it
   again when the session is left, its car kept); 2 when the server refused its car (Unique Vehicle Check, two drivers on
   one car at once, ~MP Used Cars): joined again for CLIENT TEAM SELECT, its car to choose again. */
int net_rejoin_take(char *addr, size_t cap);
/* VOTE_REMOTE_SERVER's buttons and the monitors' VOTE YES / VOTE NO (spec_multijoueur 5.2.1): the game's /callvote or
   /vote sent (BOOT and BAN: the driver of field entry ai_pick, -1 this machine's own car, -2 none). */
void net_vote_button(const char *kind, int ai_pick);

/* The host's Add AI and Next Session go through race.c / apps.c as offline; the field's new car is announced. */
void net_field_changed(void);
/* Edit Grid's Accept (MP HOST MODIFY QUALIFICATION ORDER, spec_multijoueur 8.4): the order was edited by hand on the
   host's page (race_grid_set done by the caller); a joiner after it makes the server warn. */
void net_grid_edited(void);

/* The slots for the pages and the logs: a slot's driver, vehicle, role (NET_VR_*), its node's ping (ms, -1). */
int net_slot_info(int slot, char *name, size_t ncap, char *veh, size_t vcap, int *role, int *ping);
/* The local AI index that shows a slot's car (-1 the machine's own player, or none). */
int net_slot_ai(int slot);

/* Test word "mpgap": each car this machine simulates at each of its steps' clocks ("mpgap own") and each car it shows
   at each 40 Hz tick ("mpgap shown": its shown pose, the age of the state it came from, the latency), for
   tools/netgap.py; also each crossing sent and received ("mpgap cross out", "mpgap cross in") and each contact's share
   given to a shown car ("mpgap kick"). */
/* The "net:" line of the log every 5 s: role, peers, datagrams and bytes each way, reliable messages sent again,
   duplicates, refused datagrams, the round trip, the car states sent and received per second. */
int net_stats_line(char *out, size_t cap);
