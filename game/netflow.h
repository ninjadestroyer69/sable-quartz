/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "netproto.h"

#include <stdint.h>

/* The downloads' own flow (port choice; docs/MULTIPLAYER.md, "The downloads' speed"; the author's trial of 2 December
   2026: inside the budget the game gives a client, 64 kbit/s without Upstream Rated KBPS, a mod of 689 MiB would have
   taken 35 hours). The game sends a file within the server's budget for the client (spec_multijoueur 10.3, 14), one file
   at a time; the port keeps that budget for the session's own messages (the cars, the race) and sends the files' bytes
   outside it and outside the session's reliable layer, as numbered segments of a stream (FDATA) that the receiver
   acknowledges once a frame (FACK: its next expected segment and the runs of those received after it, SACK's blocks),
   under a congestion
   control of its own, LEDBAT's (RFC 6817) with TCP's slow start and loss recovery:
   - a window of segments in flight that doubles each round trip while everything is acknowledged and the delay stays
     low (slow start), then grows by the room left below a target of added delay (LEDBAT: the round trip above the least
     seen in the last two minutes is the queue the stream builds at the narrowest link of the path);
   - while that queue stays under the target it grows by a quarter of itself each round trip at most (in proportion to
     the room left); it recedes when the queue passes the target (in proportion), at once by 15 % when it passes twice
     the target, and on a loss, once per round trip: by half when the queue had risen or more than a tenth of the
     segments were lost (congestion: a full queue, a policer), else by twice the share lost (3 % to 20 %: a line's
     random loss, which a halving would take for congestion);
   - a segment is sent again when three segments sent after it were acknowledged, or when its retransmission time passed
     (RFC 6298's, doubled at each try);
   - the receiver's ring (NET_FLOW_RING segments past its next expected one) and a ceiling of bytes per second (the port
     choice ~Download Rate Limit, 0 none) bound it; a quiet stream (a race running on either machine) has a target of
     15 ms of added delay, a free one (the download box, the menus) 60 ms.
   Each side's ring is allocated once per stream, nothing per segment. Main thread only. */

#define NET_FLOW_HIST 12 /* the base delay's minima, one per 10 s (two minutes) */
#define NET_FLOW_CUR 8   /* the current delay: the least of the last round trips measured (a frame's wait filtered) */

enum { NF_FREE = 0, NF_OUT = 1, NF_LOST = 2, NF_ACKED = 3 };

typedef struct NetFlowSeg {
    uint32_t seq;    /* its number in the stream */
    uint32_t xmit;   /* the order of its last sending (a segment sent again takes a new one) */
    uint32_t offset; /* what it carries: item, file (or piece), the first byte, the count */
    uint32_t file;
    uint16_t len;
    uint8_t item, state, tries;
    double sent;     /* s */
} NetFlowSeg;

/* The measures of a stream (its round trips and its losses): RFC 6298's smoothed round trip, the current delay (the least
   of the last NET_FLOW_CUR round trips: a frame's wait filtered), the base delay (the least of two minutes, LEDBAT's),
   the queue their difference, the share of the segments or datagrams lost (smoothed over about 64). The downloads'
   flow and the session's own rate (NetFlowRate below) use them alike. */
typedef struct NetFlowMeter {
    float srtt, rttvar;      /* s */
    float hist[NET_FLOW_HIST]; /* the least round trip of each 10 s */
    int hist_k;
    double hist_t;
    float cur[NET_FLOW_CUR]; /* the last round trips (the current delay: their least) */
    int cur_k, cur_n;
    float qdelay;            /* s */
    double loss_share;
} NetFlowMeter;

/* A round trip measured (s) at now. */
void netflow_meter_rtt(NetFlowMeter *m, float s, double now);
/* got delivered and lost lost since the last call: the losses' share. */
void netflow_meter_loss(NetFlowMeter *m, int got, int lost);

typedef struct NetFlowTx {
    NetFlowSeg *seg;         /* NET_FLOW_RING, slot seq % NET_FLOW_RING */
    uint8_t *data;           /* NET_FLOW_RING x NET_FD_CHUNK: the bytes, kept until acknowledged */
    uint32_t base, next;     /* the oldest segment not acknowledged; the next new one */
    uint32_t xmit, xmit_acked; /* the sendings' counter; the latest sending acknowledged */
    uint32_t high_said;      /* the highest segment an acknowledgement said received (holes below it only are losses) */
    int said;
    int out_n, lost_n;       /* segments in flight; segments to send again */
    double cwnd, ssthresh;   /* segments */
    uint32_t recover;        /* no other reduction before this segment is acknowledged */
    int reducing;
    NetFlowMeter m;          /* its round trips, queue and losses */
    float target;            /* s */
    int quiet;
    int rwnd;                /* the receiver's ring past base */
    double rate, tokens, tok_t; /* the ceiling (B/s, 0 none) and its bucket */
    int paced;               /* a sender between frames: the pace below */
    double pace, pace_tok, pace_t; /* the window over the round trip (B/s) and its bucket */
    double t0;               /* the stamps' origin */
    /* for the log */
    uint64_t acked_bytes;
    unsigned sent_n, resent_n, losses, timeouts;
} NetFlowTx;

/* The sender's stream: 1 opened (its rings allocated), 0 out of memory. */
int netflow_tx_open(NetFlowTx *t, double now);
void netflow_tx_close(NetFlowTx *t);
/* A new stream to the same peer goes on from where the one before left the window, the round trip and the base delay
   (the next item's files: no new slow start). */
void netflow_tx_carry(NetFlowTx *t, const NetFlowTx *from);
/* The ceiling (B/s, 0 none) and the quiet target (a race runs on either machine). */
void netflow_tx_mode(NetFlowTx *t, double rate, int quiet);
/* The next segment to send again (the oldest lost), 0 none. */
NetFlowSeg *netflow_tx_lost(NetFlowTx *t);
/* A new segment's slot (seq = next) when the window, the receiver's ring and the ring take one; its bytes' room in *data
   (NET_FD_CHUNK); 0 none. The caller fills it, then netflow_tx_sent. */
NetFlowSeg *netflow_tx_reserve(NetFlowTx *t, uint8_t **data);
/* A sender that sends between frames (its own thread): its segments spread at the pace (the window over the round
   trip) instead of a frame's burst. */
void netflow_tx_paced(NetFlowTx *t, int on);
/* Whether the window has room for one more segment in flight (new or sent again), and the ceiling's bucket for bytes;
   1 yes (the bytes taken from the bucket). */
int netflow_tx_may(NetFlowTx *t, double now, int bytes);
/* A segment (new or sent again) just sent. */
void netflow_tx_sent(NetFlowTx *t, NetFlowSeg *s, double now);
/* A segment's bytes. */
const uint8_t *netflow_tx_bytes(const NetFlowTx *t, const NetFlowSeg *s);
/* The stamp of a sending (ms from the stream's start). */
uint32_t netflow_tx_stamp(const NetFlowTx *t, double now);
/* The receiver's acknowledgement: the segments it has, the round trip, the window. The count of segments newly
   acknowledged, -1 an acknowledgement out of the stream (refused). */
int netflow_tx_ack(NetFlowTx *t, const NetFack *a, double now);
/* The retransmission timers: a segment out longer than its time is lost. Once a frame. */
void netflow_tx_timers(NetFlowTx *t, double now);
/* Every segment sent was acknowledged. */
int netflow_tx_idle(const NetFlowTx *t);
/* The retransmission time, s. */
float netflow_tx_rto(const NetFlowTx *t);

/* The receiver's ring. */
typedef struct NetFlowSlot {
    uint8_t on, item;
    uint16_t len;
    uint32_t file, offset;
} NetFlowSlot;
typedef struct NetFlowRx {
    NetFlowSlot *slot;       /* NET_FLOW_RING */
    uint8_t *data;           /* NET_FLOW_RING x NET_FD_CHUNK */
    uint32_t cum, high;      /* the next segment expected; one past the highest received */
    uint32_t stamp;          /* the newest segment's stamp and arrival (s) */
    double stamp_t;
    int fresh;               /* segments since the last acknowledgement */
    double ack_t;
    uint64_t got;
    unsigned dups, outside;
} NetFlowRx;

int netflow_rx_open(NetFlowRx *r);
void netflow_rx_close(NetFlowRx *r);
/* A new stream: nothing received. */
void netflow_rx_reset(NetFlowRx *r);
/* A segment received (its stream checked by the caller): 1 kept, 0 dropped (had already, or past the ring). */
int netflow_rx_put(NetFlowRx *r, const NetFdata *d, double now);
/* The next segment in order, taken: its description and bytes (valid until the next put); 0 none. */
int netflow_rx_take(NetFlowRx *r, NetFlowSlot *out, const uint8_t **data);
/* The acknowledgement to send now (racing: NET_FACK_RACING), its stream left to the caller. */
void netflow_rx_ack(NetFlowRx *r, NetFack *out, double now, int racing);

/* The session's own rate (port choice ~MP Net Rate; docs/MULTIPLAYER.md, "The modern network"; the author's choice of
   4 December 2026: one modern network, no declared connection): the bytes a second one stream of the session may send
   (the server's relay to one client, a client's own car to its server), found on the line itself rather than taken
   from the player's word (spec_multijoueur 10.1). It starts at what the stream needs at its full rate (top). Its queue is
   the least round trip of the last 1.5 to 2 s over the least of two minutes (the downloads' base): a session's round
   trips carry the line's jitter and the frames' waits (and the reliable layer's, the other end's wait before its next
   datagram, which its acknowledgement rides), which the least of a few seconds leaves out, so that only a queue that
   holds is seen. Once per round trip at
   most: losses with a queue past the target (a full queue's drops) take off a quarter, more than a tenth lost (a
   line that drops without queuing) halves it; a queue past twice the target takes off 15 %; else it moves by the room
   left below the target (LEDBAT's proportion), 10 % of top a second at most, up while the queue stays under the target
   (slowly: a line that freed itself), down above it. A line's random losses without a queue (a few in a hundred, Wi-Fi)
   are counted, not followed. It never goes under floor (the stream's lowest rate: the game's lowest) nor above top. The
   measures are the connection's (netrel.h: its datagrams' acknowledgements, their round trips). Main thread only,
   nothing allocated. */
#define NET_FLOW_RATE_TARGET 0.02f /* s of queue: a race runs over it */
#define NET_FLOW_RATE_WIN 4        /* half seconds of round trips whose least is the current one */

typedef struct NetFlowRate {
    NetFlowMeter m;
    double bps, top, floor;  /* the bytes a second allowed, at most (the full rate), at least */
    unsigned got0, lost0;    /* the connection's counts at the last frame */
    float win[NET_FLOW_RATE_WIN]; /* the least round trip of this half second and of the ones before (s, 0 none) */
    double win_t;
    float queue;             /* s: the least of win over the base */
    double t, cut_t;         /* the last frame; the last reduction (none other within a round trip) */
    int started;
    /* for the log: the reductions and the least allowed since the last line */
    unsigned cuts, losses;
    double least;
} NetFlowRate;

void netflow_rate_init(NetFlowRate *r, double top, double floor, double now);
/* What the stream needs changed (cars came or left, the other end's rate): its bounds, the rate kept within them (at
   top when it was at the top before). */
void netflow_rate_bounds(NetFlowRate *r, double top, double floor);
/* Once a frame: a round trip measured since the last frame (s, 0 none) and the connection's cumulative counts of
   datagrams known delivered and lost; the bytes a second allowed now. */
double netflow_rate_frame(NetFlowRate *r, float rtt, unsigned got, unsigned lost, double now);
