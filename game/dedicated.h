/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The dedicated server (spec_multijoueur 7; docs/MULTIPLAYER.md, "Step 5: the dedicated server and its votes" and "Step
   5: the dedicated server, a closed program"; manual, "Multiplayer: the dedicated server and its votes"):
   dedicated.exe, a closed program of Open-rFactor's releases beside rfpc.exe (the author's decision of 5 December 2026:
   the engine's sources are given, what is around it is given as a program), which the launcher's "Dedicated server"
   page starts with the game's words (+dedicated, +profile "<name>", +nowindow). It is the engine's objects and its own
   files (cmake/sources.cmake RFV_SOURCES_DEDICATED: the program, its circuits and its votes, the game's rules that need
   no session, its window). rfpc.exe, in the working repository too, and the Vita link dedicated_public.c instead: this
   interface with the dedicated server absent (+dedicated says so in the log and in a box, and the program ends). The
   engine keeps what a server without a car of its own is (net.h net_ded_set: no car, the dedicated bit, no migration)
   and what a player's game needs of a dedicated server: its join again at the next circuit (BYE 7, net_rejoin_take),
   its /vote and /callvote sent to it, the votes' buttons. */

/* What main.c gives the dedicated program at its start. */
typedef struct DedHost {
    void (*log)(const char *line);              /* a line of the log (log.txt) */
    void (*leave_session)(void);                /* the session left (the track unloaded, the network closed) */
    void (*test_step)(void);                    /* the test words' steps of a session that is not driven ("aipart" with
                                                   "aiat=", "hubwatch"), each turn while a session runs */
    void (*profile_dir)(char *out, size_t cap); /* the current profile's folder (its Multiplayer.ini) */
} DedHost;

/* ---- the platform (plat_pc.c, plat_pc_dinput.c), from the program's first line, any thread ---- */

/* 1 in the dedicated program (dedicated.exe), 0 in rfpc.exe: no game controller, no force feedback, no sound device, no
   single instance's lock, as rFactor Dedicated.exe (spec_multijoueur 7.3, 7.4). */
int ded_program(void);

/* ---- main.c ---- */

/* The program's start, right after the platform's: 1 the dedicated server runs (its stop's watch, its window unless
   +nowindow, its profile: DedicatedServer or the one +profile names); 0 the game; -1 the program ends now (rfpc.exe given
   +dedicated: a line of the log and a box say that the dedicated server is dedicated.exe). */
int ded_start(const DedHost *host);
/* 1 while the dedicated server runs: no video, no sound, none of the menus' pictures read or drawn, no input, no HUD,
   nothing drawn, the servers' copies never cleaned, the folders of Mods not read (main.c). */
int ded_on(void);
/* Each turn of the main loop, first: its pace (Dedicated Target Rate), its circuits, its window and the launcher's
   channel, the steps' hubs into their history (race_dedicated_frame); 1 the program ends (/shutdownserver,
   dedicated.stop, its window closed, no circuit to load), its server closed for everyone. */
int ded_turn(void);
/* The track's load it asks (APPS_REQ_LOAD_TRACK: its first or its next circuit), once; 0 none. */
int ded_request(void);
/* A track's load over (ok: 1 loaded, 0 failed): 1 its server opened on it, -1 the program ends (the server cannot be
   opened, the circuit could not be loaded), 0 not the dedicated server's (the game's pages go on). */
int ded_track_loaded(int ok);

/* ---- net.c (the host's session, net_dedicated) ---- */

/* A client's slash command (peer: its place, net.h net_peer_view): 1 taken (a vote, a call, /shutdownserver). */
int ded_command(int peer, const char *text);
/* The host's frame, in place of a player host's advance: the votes, the pause at zero players, the automatic advance. */
void ded_net_frame(double now);
