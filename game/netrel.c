/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netrel.h"

#include <string.h>

/* The port's reliable layer (netrel.h). Numbers wrap at 2^16; "newer" is the signed difference. */

static int newer(uint16_t a, uint16_t b) {
    return (int16_t)(uint16_t)(a - b) > 0;
}

void netrel_init(NetConn *c, double now) {
    int k;
    memset(c, 0, sizeof(*c));
    for (k = 0; k < NET_REL_WINDOW; k++) c->out[k].sent = -1.0;
    c->last_recv = c->last_send = now;
}

int netrel_pending(const NetConn *c) {
    int k, n = 0;
    for (k = 0; k < NET_REL_WINDOW; k++) n += c->out[k].on;
    return n;
}

float netrel_take_rtt(NetConn *c) {
    float s = c->rtt_fresh;
    c->rtt_fresh = 0;
    return s;
}

int netrel_queue(NetConn *c, int type, const uint8_t *data, int len) {
    NetRelOut *o = &c->out[c->rseq_out % NET_REL_WINDOW];
    if (o->on || len < 0 || len > NET_PAYLOAD || type <= 0 || type >= NET_TYPES) return 0;
    o->on = 1;
    o->type = (uint8_t)type;
    o->rseq = c->rseq_out++;
    o->len = (uint16_t)len;
    o->sent = -1.0;
    o->tries = 0;
    o->pkt = 0;
    if (len > 0) memcpy(o->data, data, (size_t)len);
    return 1;
}

/* The retransmission time (RFC 6298: the smoothed round trip and four times its deviation), held to 0.1 .. 1 s; 0.25 s
   before the first measure. */
float netrel_rto(const NetConn *c) {
    float r = c->rtt > 0 ? c->rtt + 4.0f * c->rtt_var : 0.25f;
    if (r < 0.1f) r = 0.1f;
    if (r > 1.0f) r = 1.0f;
    return r;
}

static int put(NetConn *c, double now, uint32_t token, int type, int flags, uint16_t rseq, const uint8_t *data, int len, uint8_t *out) {
    NetHeader h;
    if (len < 0 || len > NET_PAYLOAD) return 0;
    memset(&h, 0, sizeof(h));
    h.version = NET_PROTOCOL;
    h.type = (uint8_t)type;
    h.flags = (uint8_t)flags;
    h.token = token;
    h.seq = c->seq_out++;
    h.ack = c->have_in ? c->ack_in : 0;
    h.ack_bits = c->have_in ? c->ack_bits : 0;
    h.rseq = rseq;
    h.len = (uint16_t)len;
    net_header_write(out, &h);
    if (len > 0) memcpy(out + NET_HEADER, data, (size_t)len);
    {
        int k = h.seq % NET_REL_HISTORY;
        c->sent[k].seq = h.seq;
        c->sent[k].on = 1;
        c->sent[k].pend = 1;
        c->sent[k].t = now;
    }
    c->ack_owed = 0;
    c->in_unacked = 0;
    c->last_send = now;
    c->pkts_out++;
    c->bytes_out += (unsigned)(NET_HEADER + len);
    return NET_HEADER + len;
}

int netrel_pack(NetConn *c, double now, uint32_t token, int type, const uint8_t *data, int len, uint8_t *out) {
    return put(c, now, token, type, 0, 0, data, len, out);
}

int netrel_due(NetConn *c, double now, uint32_t token, uint8_t *out) {
    NetRelOut *best = 0;
    float rto = netrel_rto(c);
    int k, n;
    for (k = 0; k < NET_REL_WINDOW; k++) {
        NetRelOut *o = &c->out[k];
        if (!o->on) continue;
        /* The retransmission time doubles with each try (to 4 times), as a lost line's backoff. */
        if (o->sent >= 0 && now - o->sent < rto * (float)(o->tries < 3 ? 1 << (o->tries - 1) : 4)) continue;
        if (!best || newer(best->rseq, o->rseq)) best = o;
    }
    if (!best) return 0;
    n = put(c, now, token, best->type, NET_F_RELIABLE, best->rseq, best->data, best->len, out);
    if (n > 0) {
        best->pkt = (uint16_t)(c->seq_out - 1);
        best->sent = now;
        if (best->tries++ > 0) c->resent++;
    }
    return n;
}

static int acked(uint16_t ack, uint32_t bits, uint16_t s) {
    uint16_t d = (uint16_t)(ack - s);
    if (d == 0) return 1;
    return d >= 1 && d <= 32 && (bits & (1u << (d - 1))) != 0;
}

/* The fates of the datagrams sent that an acknowledgement tells (the modern network's measures): received when it says
   so; lost when it is the newest read so far and says nothing of one 3 to 32 below it sent NET_REL_REORDER or more
   before it. */
static void fates(NetConn *c, uint16_t ack, uint32_t bits) {
    int k, newest = !c->have_ack || !newer(c->ack_hi, ack);
    double t_ack = c->sent[ack % NET_REL_HISTORY].t;
    if (newest) {
        c->ack_hi = ack;
        c->have_ack = 1;
    }
    for (k = 0; k < NET_REL_HISTORY; k++) {
        uint16_t d;
        if (!c->sent[k].pend) continue;
        d = (uint16_t)(ack - c->sent[k].seq);
        if (acked(ack, bits, c->sent[k].seq)) {
            c->sent[k].pend = 0;
            c->dg_got++;
        } else if (newest && d >= 3 && d <= 32 && t_ack - c->sent[k].t >= NET_REL_REORDER) {
            c->sent[k].pend = 0;
            c->dg_lost++;
        } else if (d > 32 && d < 0x8000) {
            /* out of every window now: not known */
            c->sent[k].pend = 0;
        }
    }
}

int netrel_receive(NetConn *c, const NetHeader *h, const uint8_t *payload, double now) {
    int k, fresh = 0;
    /* What the other side received: the reliable messages it acknowledged are done; the round trip of the newest. */
    for (k = 0; k < NET_REL_WINDOW; k++) {
        NetRelOut *o = &c->out[k];
        if (o->on && o->sent >= 0 && acked(h->ack, h->ack_bits, o->pkt)) o->on = 0;
    }
    k = h->ack % NET_REL_HISTORY;
    /* (an acknowledgement of a datagram this side sent: the other side had received one, else its numbers are 0) */
    if (c->sent[k].seq == h->ack && (c->sent[k].on || c->sent[k].pend || c->have_ack)) fates(c, h->ack, h->ack_bits);
    if (c->sent[k].on && c->sent[k].seq == h->ack) {
        float s = (float)(now - c->sent[k].t);
        if (s < 0) s = 0;
        if (c->rtt_fresh <= 0 || s < c->rtt_fresh) c->rtt_fresh = s > 1.0e-5f ? s : 1.0e-5f;
        if (c->rtt <= 0) {
            c->rtt = s > 1.0e-4f ? s : 1.0e-4f;
            c->rtt_var = s * 0.5f;
        } else {
            float e = c->rtt > s ? c->rtt - s : s - c->rtt;
            c->rtt_var = 0.75f * c->rtt_var + 0.25f * e;
            c->rtt = 0.875f * c->rtt + 0.125f * s;
        }
        if (c->rtt_best <= 0 || s < c->rtt_best) c->rtt_best = s;
        c->sent[k].on = 0;
    }
    /* This datagram's own number. */
    if (!c->have_in) {
        c->have_in = 1;
        c->ack_in = h->seq;
        c->ack_bits = 0;
        fresh = 1;
    } else if (newer(h->seq, c->ack_in)) {
        uint16_t d = (uint16_t)(h->seq - c->ack_in);
        if (d < 32) c->ack_bits = (c->ack_bits << d) | (1u << (d - 1));
        else c->ack_bits = d == 32 ? 1u << 31 : 0;
        c->ack_in = h->seq;
        fresh = 1;
    } else {
        uint16_t d = (uint16_t)(c->ack_in - h->seq);
        if (d >= 1 && d <= 32 && !(c->ack_bits & (1u << (d - 1)))) {
            c->ack_bits |= 1u << (d - 1);
            fresh = 1;
        }
    }
    if (fresh) c->in_unacked++;
    c->last_recv = now;
    c->pkts_in++;
    c->bytes_in += (unsigned)(NET_HEADER + h->len);
    if (!(h->flags & NET_F_RELIABLE)) {
        if (!fresh) {
            c->dups++;
            return 0;
        }
        return 1;
    }
    /* A reliable message: acknowledged whatever its fate (it is in the numbers above), kept in its place of the window,
       given once. */
    c->ack_owed++;
    {
        int16_t d = (int16_t)(uint16_t)(h->rseq - c->rseq_in);
        NetRelIn *in;
        if (d < 0) {
            c->dups++;
            return 0;
        }
        if (d >= NET_REL_WINDOW || h->len > NET_PAYLOAD || h->type == NET_NONE || h->type >= NET_TYPES) {
            c->refused++;
            return 0;
        }
        in = &c->in[h->rseq % NET_REL_WINDOW];
        if (in->on) {
            c->dups++;
            return 0;
        }
        in->on = 1;
        in->type = h->type;
        in->len = h->len;
        if (h->len > 0 && payload) memcpy(in->data, payload, h->len);
        return 2;
    }
}

int netrel_take(NetConn *c, int *type, uint8_t *out, int *len) {
    NetRelIn *in = &c->in[c->rseq_in % NET_REL_WINDOW];
    if (!in->on) return 0;
    *type = in->type;
    *len = in->len;
    if (in->len > 0) memcpy(out, in->data, in->len);
    in->on = 0;
    c->rseq_in++;
    return 1;
}
