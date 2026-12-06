/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "netproto.h"

#include <stdint.h>

/* The port's reliable layer over UDP (port choice, docs/MULTIPLAYER.md "Libraries considered": the author's choice of
   1 December 2026, in place of ENet): one connection's numbering of its datagrams and of its reliable messages. Every
   datagram carries its number and the acknowledgement of the other side's (the newest number and a mask of the 32
   before); a reliable message is sent again, in a new datagram, until a datagram that carried it is acknowledged, and is
   given to the session in its order, once (a later one waits in a window of NET_REL_WINDOW). The unreliable messages
   (the car states, the clock) are given at once, the duplicates dropped. No allocation: a connection is one block. */

#define NET_REL_WINDOW 32 /* reliable messages in flight or waiting for their turn, per connection (the quota) */
#define NET_REL_HISTORY 64
#define NET_REL_ACK_EVERY 16 /* datagrams received without one sent: an acknowledgement owed (half the window of 32: every
                                datagram falls in the window of one of them) */
#define NET_REL_REORDER 0.03 /* s: a datagram is known lost once one sent this much later is acknowledged without it (a
                                line's jitter reorders the datagrams of one frame: not losses) */

typedef struct NetRelOut {
    uint8_t on;
    uint8_t type;
    uint16_t rseq;
    uint16_t len;
    uint16_t pkt;     /* the datagram that carried it last */
    double sent;      /* when, s; < 0 never */
    int tries;
    uint8_t data[NET_PAYLOAD];
} NetRelOut;

typedef struct NetRelIn {
    uint8_t on;
    uint8_t type;
    uint16_t len;
    uint8_t data[NET_PAYLOAD];
} NetRelIn;

typedef struct NetConn {
    uint16_t seq_out;  /* the next datagram's number */
    uint16_t ack_in;   /* the newest datagram received */
    uint32_t ack_bits;
    int have_in;       /* a datagram was received */
    uint16_t rseq_out; /* the next reliable message's number */
    uint16_t rseq_in;  /* the next reliable message to give */
    NetRelOut out[NET_REL_WINDOW];
    NetRelIn in[NET_REL_WINDOW];
    struct {
        uint16_t seq;
        uint8_t on;      /* its round trip not measured yet */
        uint8_t pend;    /* its fate not known yet (the modern network's measures) */
        double t;
    } sent[NET_REL_HISTORY];
    float rtt, rtt_var;  /* s, smoothed (RFC 6298's weights) */
    float rtt_best;      /* the best round trip seen */
    float rtt_fresh;     /* the least round trip measured since the session last took it (netrel_take_rtt), 0 none */
    double last_recv, last_send;
    int ack_owed;        /* reliable messages received since the last datagram sent */
    int in_unacked;      /* datagrams received since the last one sent (their acknowledgement owed: NET_REL_ACK_EVERY) */
    /* The modern network's measures (netflow.h, NetFlowRate): the datagrams sent that the other side's acknowledgements
       showed received, and those they showed lost (a hole three or more below the newest acknowledged: the other side
       got three sent after it; one that leaves the window of 32 unseen is not counted either way). */
    uint16_t ack_hi;     /* the newest acknowledgement read */
    int have_ack;
    unsigned dg_got, dg_lost;
    /* Counters for the log: datagrams and bytes each way, reliable messages sent again, received duplicates and
       datagrams refused. */
    unsigned pkts_out, pkts_in, bytes_out, bytes_in, resent, dups, refused;
} NetConn;

void netrel_init(NetConn *c, double now);
/* Queues a reliable message; 0 when the window is full (the session drops such a peer: "BUFFER FULL ON SEND TO
   NODE", spec_multijoueur 15). */
int netrel_queue(NetConn *c, int type, const uint8_t *data, int len);
/* Writes one datagram (header + payload) into out (NET_MTU): an unreliable message of type (data, len), with the
   connection's acknowledgements; returns its size, 0 when it does not fit. */
int netrel_pack(NetConn *c, double now, uint32_t token, int type, const uint8_t *data, int len, uint8_t *out);
/* The next reliable message due (never sent, or not acknowledged within the retransmission time) as a datagram; its
   size, 0 none due. Call until 0. */
int netrel_due(NetConn *c, double now, uint32_t token, uint8_t *out);
/* A received datagram's header (already read by net_header_read): its acknowledgements taken, its own number noted.
   Returns 1 when the datagram is new (to be read), 0 a duplicate or one too old. A reliable message is then given
   through netrel_take, in its order. */
int netrel_receive(NetConn *c, const NetHeader *h, const uint8_t *payload, double now);
/* The next unreliable message is the datagram itself; the next reliable message in order: its type and length, data
   copied to out (NET_PAYLOAD); 0 none. */
int netrel_take(NetConn *c, int *type, uint8_t *out, int *len);
/* Reliable messages still waiting for their acknowledgement. */
int netrel_pending(const NetConn *c);
/* The least round trip measured since the last call (s), 0 none. */
float netrel_take_rtt(NetConn *c);
/* The retransmission time, s. */
float netrel_rto(const NetConn *c);
