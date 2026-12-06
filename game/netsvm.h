/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "netproto.h"

#include <stddef.h>
#include <stdint.h>

/* A setup file from the network (docs/MULTIPLAYER.md, step 3; the game's rule: spec_multijoueur 6.3): the vote page's
   Setup sends the player's garage setup to the others, the server with Fixed Setups sends its fixed setup to each
   client's node. The game sends the garage's notches (sub_5B3D30) and the receiver writes them as a .svm file
   (sub_5B77B0); the port sends the .svm text its own garage writes (garage.c), and this is its reader: bounded, fuzzed
   (tools/netfuzz), never executed, its result only a text file under the port's own folder.

   netsvm_check reads at most NET_SVM_MAX bytes of text and keeps it only when every line is one the game's setup files
   hold (spec_garage_moniteur 6.2, 6.3): empty, a comment ("//..."), a section of the game's ([GENERAL], [LEFTFENDER],
   [RIGHTFENDER], [FRONTWING], [REARWING], [BODYAERO], [SUSPENSION], [CONTROLS], [ENGINE], [DRIVELINE], [FRONTLEFT],
   [FRONTRIGHT], [REARLEFT], [REARRIGHT], [BASIC]), or a key the game's reader takes (a name of letters and digits ending
   with "Setting", or Notes, Symmetric, Downforce, Balance, Ride, Gearing, Custom) with its value's form: a notch (an
   integer of at most 6 digits) and an optional "//text", VehicleClassSetting's quoted class, UpgradeSetting's "(a,b)",
   Notes' quoted text, Symmetric's and Custom's 0 or 1, the four sliders' decimal. A line holds at most NETSVM_LINE bytes
   and no control character (a tab aside); a file at most NETSVM_LINES lines and one key line at least. One line off the
   rules refuses the whole file (the game's "is an illegal .SVM file"). The text kept is written to out with its lines
   ended by "\n" (cap at least n + 2): its length, 0 refused (why says the first fault). blank_notes (the sender's side):
   each Notes line written Notes="" whatever it held, as the game sends no notes (its message holds the notches only). */
#define NETSVM_LINE 255
#define NETSVM_LINES 400
int netsvm_check(const char *in, int n, char *out, int cap, int blank_notes, char *why, size_t wcap);

/* A file name made of a driver's name (the game names a received setup after its sender, sub_526750): printable ASCII
   only, each of <>:"/\|?* and every other byte made '_', no leading space, no trailing dot or space, a reserved name of
   Windows (CON, PRN, AUX, NUL, COM1-9, LPT1-9) prefixed with '_', at most 40 bytes; "Unknown" when nothing is left. */
void netsvm_file_base(const char *name, char *out, size_t cap);

/* One sender's setup being received (the parts in their order: the reliable layer keeps it). netsvm_rx_add takes a part
   read by net_read_svm: 1 when the setup is whole and its SHA-256 the one its parts gave (rx->text holds total bytes and
   a NUL), 0 not yet, -1 the part does not follow the last one (a new serial's first part starts again; anything else is
   dropped), -2 whole but its SHA-256 another (changed on the way: refused). */
typedef struct NetSvmRx {
    int on;
    uint8_t what, from, to;
    uint16_t serial;
    int next, total, got;
    uint8_t sha[32];
    char text[NET_SVM_MAX + 1];
} NetSvmRx;
int netsvm_rx_add(NetSvmRx *rx, const NetSvm *m);
