/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netproto.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The port's protocol (netproto.h; docs/MULTIPLAYER.md, "The protocol's shape"): bounded readers and writers. A reader
   goes through the payload with a cursor that never reads past n; any field out of its bounds, any byte left over or
   missing marks the message bad and nothing of it is used. */

typedef struct Rd {
    const uint8_t *p;
    int n, at, bad;
} Rd;

typedef struct Wr {
    uint8_t *p;
    int cap, at, bad;
} Wr;

static const uint8_t *rd_take(Rd *r, int k) {
    const uint8_t *q;
    if (r->bad || k < 0 || r->n - r->at < k) {
        r->bad = 1;
        return 0;
    }
    q = r->p + r->at;
    r->at += k;
    return q;
}

static unsigned rd_u8(Rd *r) {
    const uint8_t *q = rd_take(r, 1);
    return q ? q[0] : 0;
}

static unsigned rd_u16(Rd *r) {
    const uint8_t *q = rd_take(r, 2);
    return q ? (unsigned)q[0] | (unsigned)q[1] << 8 : 0;
}

static uint32_t rd_u32(Rd *r) {
    const uint8_t *q = rd_take(r, 4);
    return q ? (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24 : 0;
}

static double rd_f64(Rd *r, double lo, double hi) {
    const uint8_t *q = rd_take(r, 8);
    uint64_t u = 0;
    double v;
    int i;
    if (!q) return 0;
    for (i = 7; i >= 0; i--) u = u << 8 | q[i];
    memcpy(&v, &u, 8);
    if (!isfinite(v) || v < lo || v > hi) {
        r->bad = 1;
        return 0;
    }
    return v;
}

static float rd_f32(Rd *r, float lo, float hi) {
    uint32_t u = rd_u32(r);
    float v;
    memcpy(&v, &u, 4);
    if (r->bad || !isfinite(v) || v < lo || v > hi) {
        r->bad = 1;
        return 0;
    }
    return v;
}

static unsigned rd_range(Rd *r, unsigned v, unsigned lo, unsigned hi) {
    if (v < lo || v > hi) r->bad = 1;
    return v;
}

static void rd_bytes(Rd *r, void *out, int k) {
    const uint8_t *q = rd_take(r, k);
    if (q) memcpy(out, q, (size_t)k);
    else memset(out, 0, (size_t)k);
}

/* A text: its length on a byte, at most max, then its bytes; no control character. out holds max + 1. */
static void rd_text(Rd *r, char *out, int max) {
    int k = (int)rd_u8(r), i;
    const uint8_t *q;
    out[0] = 0;
    if (k > max) {
        r->bad = 1;
        return;
    }
    q = rd_take(r, k);
    if (!q) return;
    for (i = 0; i < k; i++) {
        if (q[i] < 32 || q[i] == 127) {
            r->bad = 1;
            return;
        }
        out[i] = (char)q[i];
    }
    out[k] = 0;
}

static int rd_end(Rd *r) {
    return !r->bad && r->at == r->n;
}

static uint8_t *wr_take(Wr *w, int k) {
    uint8_t *q;
    if (w->bad || w->cap - w->at < k) {
        w->bad = 1;
        return 0;
    }
    q = w->p + w->at;
    w->at += k;
    return q;
}

static void wr_u8(Wr *w, unsigned v) {
    uint8_t *q = wr_take(w, 1);
    if (q) q[0] = (uint8_t)v;
}

static void wr_u16(Wr *w, unsigned v) {
    uint8_t *q = wr_take(w, 2);
    if (q) q[0] = (uint8_t)v, q[1] = (uint8_t)(v >> 8);
}

static void wr_u32(Wr *w, uint32_t v) {
    uint8_t *q = wr_take(w, 4);
    if (q) q[0] = (uint8_t)v, q[1] = (uint8_t)(v >> 8), q[2] = (uint8_t)(v >> 16), q[3] = (uint8_t)(v >> 24);
}

static void wr_f64(Wr *w, double v) {
    uint64_t u;
    uint8_t *q = wr_take(w, 8);
    int i;
    memcpy(&u, &v, 8);
    for (i = 0; q && i < 8; i++) q[i] = (uint8_t)(u >> (8 * i));
}

static void wr_f32(Wr *w, float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    wr_u32(w, u);
}

static void wr_bytes(Wr *w, const void *in, int k) {
    uint8_t *q = wr_take(w, k);
    if (q) memcpy(q, in, (size_t)k);
}

/* A text as rd_text reads it: cut at max bytes; a control character is written as a space (never refused here: the
   writer's own text, a name of the profile). */
static void wr_text(Wr *w, const char *s, int max) {
    int k = 0, i;
    uint8_t *q;
    while (s && s[k] && k < max) k++;
    wr_u8(w, (unsigned)k);
    q = wr_take(w, k);
    for (i = 0; q && i < k; i++) {
        uint8_t c = (uint8_t)s[i];
        q[i] = c < 32 || c == 127 ? ' ' : c;
    }
}

static int wr_end(Wr *w) {
    return w->bad ? 0 : w->at;
}

int net_text_ok(const char *s, int max) {
    int i;
    if (!s) return 0;
    for (i = 0; s[i]; i++) {
        uint8_t c = (uint8_t)s[i];
        if (i >= max || c < 32 || c == 127) return 0;
    }
    return 1;
}

/* ---- the header ---- */

int net_header_read(const uint8_t *d, int n, NetHeader *h) {
    Rd r = {d, n, 0, 0};
    const uint8_t *m;
    memset(h, 0, sizeof(*h));
    if (!d || n < NET_HEADER || n > NET_MTU) return -1;
    m = rd_take(&r, 4);
    if (m[0] != NET_MAGIC0 || m[1] != NET_MAGIC1 || m[2] != NET_MAGIC2 || m[3] != NET_MAGIC3) return -1;
    h->version = (uint16_t)rd_u16(&r);
    h->type = (uint8_t)rd_u8(&r);
    h->flags = (uint8_t)rd_u8(&r);
    h->token = rd_u32(&r);
    h->seq = (uint16_t)rd_u16(&r);
    h->ack = (uint16_t)rd_u16(&r);
    h->ack_bits = rd_u32(&r);
    h->rseq = (uint16_t)rd_u16(&r);
    h->len = (uint16_t)rd_u16(&r);
    if (r.bad || h->len != n - NET_HEADER) return -1;
    if (h->version != NET_PROTOCOL) return -2;
    if (h->type >= NET_TYPES || (h->flags & ~NET_F_RELIABLE) != 0) return -1;
    if (!(h->flags & NET_F_RELIABLE) && h->rseq != 0) return -1;
    /* An empty datagram (acknowledgements, keep-alive) is never a reliable message. */
    if (h->type == NET_NONE && (h->flags & NET_F_RELIABLE)) return -1;
    return NET_HEADER;
}

static void put16(uint8_t *d, unsigned v) {
    d[0] = (uint8_t)v;
    d[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *d, uint32_t v) {
    put16(d, v & 0xFFFFu);
    put16(d + 2, v >> 16);
}

void net_header_write(uint8_t *d, const NetHeader *h) {
    d[0] = NET_MAGIC0;
    d[1] = NET_MAGIC1;
    d[2] = NET_MAGIC2;
    d[3] = NET_MAGIC3;
    put16(d + 4, h->version);
    d[6] = h->type;
    d[7] = h->flags;
    put32(d + 8, h->token);
    put16(d + 12, h->seq);
    put16(d + 14, h->ack);
    put32(d + 16, h->ack_bits);
    put16(d + 20, h->rseq);
    put16(d + 22, h->len);
}

/* ---- the server's information ---- */

static void rd_si(Rd *r, NetServerInfo *o) {
    int k;
    rd_text(r, o->name, NET_GAME_MAX);
    rd_text(r, o->rfm, NET_RFM_MAX);
    rd_text(r, o->track, NET_TRACK_MAX);
    rd_text(r, o->build, NET_BUILD_MAX);
    rd_bytes(r, o->identity, 32);
    o->game_port = (uint16_t)rd_range(r, rd_u16(r), 1025, 65535);
    o->session = (uint8_t)rd_range(r, rd_u8(r), 0, 7);
    o->phase = (uint8_t)rd_range(r, rd_u8(r), 0, 8);
    o->max_players = (uint8_t)rd_range(r, rd_u8(r), 2, 104);
    o->players = (uint8_t)rd_range(r, rd_u8(r), 0, o->max_players);
    o->race_laps = (uint16_t)rd_range(r, rd_u16(r), 0, 1500);
    o->race_minutes = (uint16_t)rd_range(r, rd_u16(r), 0, 1440);
    o->start_type = (uint8_t)rd_range(r, rd_u8(r), 0, 4);
    o->time_scale = (uint8_t)rd_range(r, rd_u8(r), 0, 60);
    o->start_minute = (uint16_t)rd_range(r, rd_u16(r), 0, 1439);
    o->flag_rules = (uint8_t)rd_range(r, rd_u8(r), 0, 2);
    o->damage = (uint8_t)rd_range(r, rd_u8(r), 0, 200);
    o->fuel_mult = (uint8_t)rd_range(r, rd_u8(r), 0, 7);
    o->tyre_mult = (uint8_t)rd_range(r, rd_u8(r), 0, 7);
    o->mech_fail = (uint8_t)rd_range(r, rd_u8(r), 0, 2);
    o->fixed_setups = (uint8_t)rd_range(r, rd_u8(r), 0, 1);
    o->fixed_upgrades = (uint8_t)rd_range(r, rd_u8(r), 0, 1);
    o->parc_ferme = (uint8_t)rd_range(r, rd_u8(r), 0, 1);
    o->ai_strength = (uint8_t)rd_range(r, rd_u8(r), 0, 120);
    for (k = 0; k < NET_AIDS; k++) o->aids[k] = (uint8_t)rd_range(r, rd_u8(r), 0, 3);
    o->forced_view = (uint8_t)rd_range(r, rd_u8(r), 0, 4);
    o->fade_ms = (uint16_t)rd_range(r, rd_u16(r), 0, 65000);
    o->hz = (uint16_t)rd_range(r, rd_u16(r), NET_HZ_MIN, NET_HZ_MAX);
    o->bits = (uint16_t)rd_range(r, rd_u16(r), 0, NET_SI_BITS);
    o->time_left_ms = rd_u32(r);
    o->laps_left = (uint16_t)rd_range(r, rd_u16(r), 0, 1500);
    o->ses_n = (uint8_t)rd_range(r, rd_u8(r), 1, NET_SESSIONS);
    for (k = 0; k < o->ses_n && !r->bad; k++) {
        o->ses_kind[k] = (uint8_t)rd_range(r, rd_u8(r), 0, 7);
        o->ses_ms[k] = (uint32_t)rd_range(r, rd_u32(r), 0, 1440u * 60000u);
        o->ses_laps[k] = (uint16_t)rd_range(r, rd_u16(r), 0, 1500);
    }
    o->serial = (uint16_t)rd_u16(r);
    o->rule_n = (uint8_t)rd_range(r, rd_u8(r), 0, NET_RULES);
    for (k = 0; k < o->rule_n && !r->bad; k++) o->rule[k] = rd_f32(r, -1.0e6f, 1.0e6f);
    o->public_port = (uint16_t)rd_u16(r);
    o->way = (uint8_t)rd_range(r, rd_u8(r), 0, NET_WAY_CLOSED);
    o->way6 = (uint8_t)rd_range(r, rd_u8(r), 0, NET_WAY_CLOSED);
    rd_bytes(r, o->sid, 8);
    o->public_port6 = (uint16_t)rd_u16(r);
    rd_bytes(r, o->key, 32);
}

static void wr_si(Wr *w, const NetServerInfo *s) {
    int k;
    wr_text(w, s->name, NET_GAME_MAX);
    wr_text(w, s->rfm, NET_RFM_MAX);
    wr_text(w, s->track, NET_TRACK_MAX);
    wr_text(w, s->build, NET_BUILD_MAX);
    wr_bytes(w, s->identity, 32);
    wr_u16(w, s->game_port);
    wr_u8(w, s->session);
    wr_u8(w, s->phase);
    wr_u8(w, s->max_players);
    wr_u8(w, s->players);
    wr_u16(w, s->race_laps);
    wr_u16(w, s->race_minutes);
    wr_u8(w, s->start_type);
    wr_u8(w, s->time_scale);
    wr_u16(w, s->start_minute);
    wr_u8(w, s->flag_rules);
    wr_u8(w, s->damage);
    wr_u8(w, s->fuel_mult);
    wr_u8(w, s->tyre_mult);
    wr_u8(w, s->mech_fail);
    wr_u8(w, s->fixed_setups);
    wr_u8(w, s->fixed_upgrades);
    wr_u8(w, s->parc_ferme);
    wr_u8(w, s->ai_strength);
    for (k = 0; k < NET_AIDS; k++) wr_u8(w, s->aids[k]);
    wr_u8(w, s->forced_view);
    wr_u16(w, s->fade_ms);
    wr_u16(w, s->hz);
    wr_u16(w, s->bits);
    wr_u32(w, s->time_left_ms);
    wr_u16(w, s->laps_left);
    wr_u8(w, s->ses_n);
    for (k = 0; k < s->ses_n && k < NET_SESSIONS; k++) {
        wr_u8(w, s->ses_kind[k]);
        wr_u32(w, s->ses_ms[k]);
        wr_u16(w, s->ses_laps[k]);
    }
    wr_u16(w, s->serial);
    wr_u8(w, s->rule_n > NET_RULES ? NET_RULES : s->rule_n);
    for (k = 0; k < s->rule_n && k < NET_RULES; k++) wr_f32(w, s->rule[k]);
    wr_u16(w, s->public_port);
    wr_u8(w, s->way);
    wr_u8(w, s->way6);
    wr_bytes(w, s->sid, 8);
    wr_u16(w, s->public_port6);
    wr_bytes(w, s->key, 32);
}

/* ---- the messages ---- */

#define READER(name, T) int net_read_##name(const uint8_t *p, int n, T *o) { \
        Rd r = {p, n, 0, 0}; \
        memset(o, 0, sizeof(*o)); \
        if (!p || n < 0 || n > NET_PAYLOAD) return 0;
#define READER_END \
        return rd_end(&r); \
    }
#define WRITER(name, T) int net_write_##name(uint8_t *p, int cap, const T *m) { \
        Wr w = {p, cap, 0, 0};
#define WRITER_END \
        return wr_end(&w); \
    }

READER(nat, NetNat)
    int k;
    o->kind = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_NAT_KINDS);
    o->which = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->nonce = rd_u32(&r);
    o->id = rd_u32(&r);
    {
        /* each address: its family (0 IPv4, 1 IPv6), then its 4 or 16 bytes */
        const uint8_t *a, *b;
        o->a_v6 = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        a = rd_take(&r, o->a_v6 ? 16 : 4);
        if (a) memcpy(o->a_ip, a, o->a_v6 ? 16 : 4);
        o->b_v6 = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        b = rd_take(&r, o->b_v6 ? 16 : 4);
        if (b) memcpy(o->b_ip, b, o->b_v6 ? 16 : 4);
    }
    o->a_port = (uint16_t)rd_u16(&r);
    o->b_port = (uint16_t)rd_u16(&r);
    for (k = 0; k < 2; k++) o->port[k] = (uint16_t)rd_u16(&r);
    if (o->kind == NET_NAT_REACH_ASK && (o->port[0] < 1025 || o->port[1] < 1025)) r.bad = 1;
    /* a rendezvous names one address and its port */
    if (o->kind == NET_NAT_RDV_JOIN && !o->a_port) r.bad = 1;
READER_END
WRITER(nat, NetNat)
    int k;
    wr_u8(&w, m->kind);
    wr_u8(&w, m->which);
    wr_u32(&w, m->nonce);
    wr_u32(&w, m->id);
    wr_u8(&w, m->a_v6 ? 1 : 0);
    wr_bytes(&w, m->a_ip, m->a_v6 ? 16 : 4);
    wr_u8(&w, m->b_v6 ? 1 : 0);
    wr_bytes(&w, m->b_ip, m->b_v6 ? 16 : 4);
    wr_u16(&w, m->a_port);
    wr_u16(&w, m->b_port);
    for (k = 0; k < 2; k++) wr_u16(&w, m->port[k]);
WRITER_END

READER(svm, NetSvm)
    o->what = (uint8_t)rd_range(&r, rd_u8(&r), NET_SVM_SENT, NET_SVM_FIXED);
    o->from = (uint8_t)rd_u8(&r);
    o->to = (uint8_t)rd_u8(&r);
    if ((o->from >= NET_SLOTS && o->from != 255) || (o->to >= NET_SLOTS && o->to != 255)) r.bad = 1;
    o->serial = (uint16_t)rd_u16(&r);
    o->part = (uint8_t)rd_u8(&r);
    o->parts = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_SVM_PARTS);
    o->total = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_SVM_MAX);
    o->len = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_SVM_PART);
    rd_bytes(&r, o->sha, 32);
    /* The parts' framing: as many as the total needs, each full but the last, this one within them. */
    if (!r.bad) {
        unsigned need = ((unsigned)o->total + NET_SVM_PART - 1) / NET_SVM_PART, at = (unsigned)o->part * NET_SVM_PART;
        if (o->parts != need || o->part >= o->parts || at >= o->total ||
            o->len != (o->total - at < NET_SVM_PART ? o->total - at : NET_SVM_PART))
            r.bad = 1;
    }
    if (!r.bad) {
        int k;
        rd_bytes(&r, o->data, o->len);
        for (k = 0; k < o->len && !r.bad; k++) {
            if (o->data[k] == 0) r.bad = 1;
        }
    }
READER_END
WRITER(svm, NetSvm)
    wr_u8(&w, m->what);
    wr_u8(&w, m->from);
    wr_u8(&w, m->to);
    wr_u16(&w, m->serial);
    wr_u8(&w, m->part);
    wr_u8(&w, m->parts);
    wr_u16(&w, m->total);
    wr_u16(&w, m->len);
    wr_bytes(&w, m->sha, 32);
    wr_bytes(&w, m->data, m->len > NET_SVM_PART ? NET_SVM_PART : m->len);
WRITER_END

READER(rpask, NetRpAsk)
    o->serial = (uint16_t)rd_u16(&r);
    o->t0_ms = rd_u32(&r);
    o->t1_ms = rd_u32(&r);
    if (!r.bad && (o->t1_ms <= o->t0_ms || o->t1_ms - o->t0_ms < 500 || o->t1_ms - o->t0_ms > 10000 || o->t1_ms > 4000000000u))
        r.bad = 1;
READER_END
WRITER(rpask, NetRpAsk)
    wr_u16(&w, m->serial);
    wr_u32(&w, m->t0_ms);
    wr_u32(&w, m->t1_ms);
WRITER_END

READER(rpwin, NetRpWin)
    o->serial = (uint16_t)rd_u16(&r);
    o->status = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_RP_REASONS);
    o->part = (uint16_t)rd_u16(&r);
    o->parts = (uint16_t)rd_u16(&r);
    o->total = rd_u32(&r);
    o->len = (uint16_t)rd_u16(&r);
    if (!r.bad && o->status) {
        /* a refusal: no part */
        if (o->part || o->parts || o->total || o->len) r.bad = 1;
    } else if (!r.bad) {
        /* the parts' framing: as many as the total needs, each full but the last, this one within them */
        unsigned need = (o->total + NET_RP_PART - 1) / NET_RP_PART, at = (unsigned)o->part * NET_RP_PART;
        if (o->total < 1 || o->total > NET_RP_MAX || o->parts != need || o->part >= o->parts || at >= o->total ||
            o->len != (o->total - at < NET_RP_PART ? o->total - at : NET_RP_PART))
            r.bad = 1;
        else
            rd_bytes(&r, o->data, o->len);
    }
READER_END
WRITER(rpwin, NetRpWin)
    wr_u16(&w, m->serial);
    wr_u8(&w, m->status);
    wr_u16(&w, m->part);
    wr_u16(&w, m->parts);
    wr_u32(&w, m->total);
    wr_u16(&w, m->len);
    if (!m->status) wr_bytes(&w, m->data, m->len > NET_RP_PART ? NET_RP_PART : m->len);
WRITER_END

READER(query, NetQuery)
    o->nonce = rd_u32(&r);
    o->ask = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_ASK_USED);
READER_END
WRITER(query, NetQuery)
    wr_u32(&w, m->nonce);
    wr_u8(&w, m->ask);
WRITER_END

/* Protocol 19's cars in use: the parts' framing as the total needs (one empty part for none), each car's slot within the
   field, its VEH's name never empty, a tag only on a held car. */
READER(used, NetUsed)
    int k;
    o->nonce = rd_u32(&r);
    rd_bytes(&r, o->sid, 8);
    o->serial = (uint16_t)rd_u16(&r);
    o->part = (uint8_t)rd_u8(&r);
    o->parts = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_USED_PARTS);
    o->total = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_USED_MAX);
    o->count = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_USED_PART);
    if (!r.bad) {
        unsigned need = o->total ? ((unsigned)o->total + NET_USED_PART - 1) / NET_USED_PART : 1, at = (unsigned)o->part * NET_USED_PART;
        unsigned rest = o->total > at ? o->total - at : 0;
        if (o->parts != need || o->part >= o->parts || o->count != (rest < NET_USED_PART ? rest : NET_USED_PART)) r.bad = 1;
    }
    for (k = 0; k < o->count && !r.bad; k++) {
        NetUsedCar *c = &o->car[k];
        static const uint8_t none[8];
        c->slot = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS - 1);
        c->held = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        rd_bytes(&r, c->tag, 8);
        rd_text(&r, c->veh, NET_VEH_MAX);
        rd_text(&r, c->name, NET_NAME_MAX);
        if (!r.bad && (!c->veh[0] || (!c->held && memcmp(c->tag, none, 8) != 0))) r.bad = 1;
    }
READER_END
WRITER(used, NetUsed)
    int k;
    wr_u32(&w, m->nonce);
    wr_bytes(&w, m->sid, 8);
    wr_u16(&w, m->serial);
    wr_u8(&w, m->part);
    wr_u8(&w, m->parts);
    wr_u8(&w, m->total);
    wr_u8(&w, m->count);
    for (k = 0; k < m->count && k < NET_USED_PART; k++) {
        const NetUsedCar *c = &m->car[k];
        wr_u8(&w, c->slot);
        wr_u8(&w, c->held);
        wr_bytes(&w, c->tag, 8);
        wr_text(&w, c->veh, NET_VEH_MAX);
        wr_text(&w, c->name, NET_NAME_MAX);
    }
WRITER_END

READER(info, NetInfo)
    o->nonce = rd_u32(&r);
    rd_si(&r, &o->si);
READER_END
WRITER(info, NetInfo)
    wr_u32(&w, m->nonce);
    wr_si(&w, &m->si);
WRITER_END

int net_read_info_head(const uint8_t *p, int n, NetInfo *o) {
    Rd r = {p, n, 0, 0};
    NetServerInfo *s = &o->si;
    memset(o, 0, sizeof(*o));
    if (!p || n < 0 || n > NET_PAYLOAD) return 0;
    o->nonce = rd_u32(&r);
    rd_text(&r, s->name, NET_GAME_MAX);
    rd_text(&r, s->rfm, NET_RFM_MAX);
    rd_text(&r, s->track, NET_TRACK_MAX);
    rd_text(&r, s->build, NET_BUILD_MAX);
    rd_bytes(&r, s->identity, 32);
    s->game_port = (uint16_t)rd_range(&r, rd_u16(&r), 1025, 65535);
    s->session = (uint8_t)rd_range(&r, rd_u8(&r), 0, 7);
    s->phase = (uint8_t)rd_range(&r, rd_u8(&r), 0, 8);
    s->max_players = (uint8_t)rd_range(&r, rd_u8(&r), 2, 104);
    s->players = (uint8_t)rd_range(&r, rd_u8(&r), 0, s->max_players);
    return !r.bad;
}

READER(hello, NetHello)
    rd_bytes(&r, o->identity, 32);
    o->platform = (uint8_t)rd_range(&r, rd_u8(&r), 1, 3);
    o->spectator = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    rd_bytes(&r, o->nonce, 16);
    rd_bytes(&r, o->pub, 32);
READER_END
WRITER(hello, NetHello)
    wr_bytes(&w, m->identity, 32);
    wr_u8(&w, m->platform);
    wr_u8(&w, m->spectator);
    wr_bytes(&w, m->nonce, 16);
    wr_bytes(&w, m->pub, 32);
WRITER_END

READER(challenge, NetChallenge)
    rd_bytes(&r, o->nonce, 16);
    rd_bytes(&r, o->cookie, 16);
    rd_bytes(&r, o->pub, 32);
    rd_bytes(&r, o->salt, 16);
    o->flags = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_CH_PASSWORD);
READER_END
WRITER(challenge, NetChallenge)
    wr_bytes(&w, m->nonce, 16);
    wr_bytes(&w, m->cookie, 16);
    wr_bytes(&w, m->pub, 32);
    wr_bytes(&w, m->salt, 16);
    wr_u8(&w, m->flags);
WRITER_END

READER(refuse, NetRefuse)
    o->reason = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_REFUSE_MAX);
    rd_text(&r, o->text, NET_TEXT_MAX);
READER_END
WRITER(refuse, NetRefuse)
    wr_u8(&w, m->reason);
    wr_text(&w, m->text, NET_TEXT_MAX);
WRITER_END

READER(join, NetJoin)
    rd_bytes(&r, o->nonce, 16);
    rd_bytes(&r, o->cookie, 16);
    rd_bytes(&r, o->pub, 32);
    rd_bytes(&r, o->box_nonce, 24);
    rd_bytes(&r, o->box_mac, 16);
    rd_bytes(&r, o->box, 32);
    rd_text(&r, o->name, NET_NAME_MAX);
    o->nation = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_NATIONS - 1);
    o->unique_id = (uint16_t)rd_u16(&r);
    o->hz = (uint16_t)rd_range(&r, rd_u16(&r), NET_HZ_MIN, NET_HZ_MAX);
    o->spectator = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->platform = (uint8_t)rd_range(&r, rd_u8(&r), 1, 3);
    rd_bytes(&r, o->key, 32);
    rd_bytes(&r, o->list4, 6);
    rd_bytes(&r, o->list6, 18);
    rd_bytes(&r, o->ksig, 64);
    o->rslot = (uint8_t)rd_u8(&r);
    if (o->rslot >= NET_SC_SLOT && o->rslot != 255) r.bad = 1;
    rd_bytes(&r, o->rproof, 32);
    /* A driver has a name (the game's profile has one). */
    if (!o->name[0]) r.bad = 1;
READER_END
WRITER(join, NetJoin)
    wr_bytes(&w, m->nonce, 16);
    wr_bytes(&w, m->cookie, 16);
    wr_bytes(&w, m->pub, 32);
    wr_bytes(&w, m->box_nonce, 24);
    wr_bytes(&w, m->box_mac, 16);
    wr_bytes(&w, m->box, 32);
    wr_text(&w, m->name, NET_NAME_MAX);
    wr_u8(&w, m->nation);
    wr_u16(&w, m->unique_id);
    wr_u16(&w, m->hz);
    wr_u8(&w, m->spectator);
    wr_u8(&w, m->platform);
    wr_bytes(&w, m->key, 32);
    wr_bytes(&w, m->list4, 6);
    wr_bytes(&w, m->list6, 18);
    wr_bytes(&w, m->ksig, 64);
    wr_u8(&w, m->rslot);
    wr_bytes(&w, m->rproof, 32);
WRITER_END

static uint64_t rd_u64(Rd *r, uint64_t hi) {
    uint64_t lo = rd_u32(r), up = rd_u32(r), v = lo | (up << 32);
    if (v > hi) r->bad = 1;
    return v;
}

static void wr_u64(Wr *w, uint64_t v) {
    wr_u32(w, (uint32_t)v);
    wr_u32(w, (uint32_t)(v >> 32));
}

READER(files, NetFiles)
    int k;
    o->kind = (uint8_t)rd_range(&r, rd_u8(&r), NET_FL_OFFER, NET_FL_KINDS - 1);
    switch (o->kind) {
    case NET_FL_OFFER:
        o->first = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_ITEMS - 1);
        o->total = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_ITEMS - 1);
        o->count = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_OFFER_PART);
        o->arcs = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_ARCS);
        if (o->first + o->count > o->total || (o->count == 0 && o->total != 0)) r.bad = 1;
        for (k = 0; k < o->count && !r.bad; k++) {
            o->items[k].kind = (uint8_t)rd_range(&r, rd_u8(&r), NET_DL_RFM, NET_DL_VEHICLE);
            rd_text(&r, o->items[k].name, NET_DL_NAME);
            o->items[k].files = (uint16_t)rd_range(&r, rd_u16(&r), 0, NET_DL_FILES);
            o->items[k].bytes = rd_u64(&r, NET_DL_MAX_BYTES);
            if (!o->items[k].name[0]) r.bad = 1;
        }
        break;
    case NET_FL_WANT:
        o->count = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_DL_ITEMS);
        for (k = 0; k < o->count && !r.bad; k++) o->want[k] = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_ITEMS - 1);
        break;
    case NET_FL_MANIFEST:
        o->item = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_IDS - 1);
        o->file_first = (uint16_t)rd_range(&r, rd_u16(&r), 0, NET_DL_FILES - 1);
        o->count = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_DL_ENTRIES);
        if (o->file_first + o->count > NET_DL_FILES) r.bad = 1;
        for (k = 0; k < o->count && !r.bad; k++) {
            rd_text(&r, o->e[k].path, NET_DL_PATH);
            o->e[k].size = rd_u64(&r, NET_DL_MAX_BYTES);
            rd_bytes(&r, o->e[k].sha, 32);
            o->e[k].wire = (uint8_t)rd_u8(&r);
            o->e[k].wsize = rd_u64(&r, NET_DL_MAX_BYTES);
            o->e[k].crc = rd_u32(&r);
            /* a file stored or deflated within deflate's own ratio (a trapped archive's sizes refused here already) */
            if (!o->e[k].path[0] || !net_dl_sizes_ok(o->e[k].wire, o->e[k].size, o->e[k].wsize)) r.bad = 1;
        }
        break;
    case NET_FL_CREDIT:
        o->item = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_IDS - 1);
        o->item_kind = (uint8_t)rd_range(&r, rd_u8(&r), NET_DL_RFM, NET_DL_REPLAY);
        rd_text(&r, o->name, NET_DL_NAME);
        o->total_files = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_DL_FILES);
        rd_text(&r, o->authors, NET_DL_TEXT);
        rd_text(&r, o->source, NET_DL_TEXT);
        o->held = (uint16_t)rd_range(&r, rd_u16(&r), 0, NET_DL_FILES);
        rd_text(&r, o->held_text, NET_DL_TEXT);
        if (!o->name[0]) r.bad = 1;
        break;
    case NET_FL_GET:
        o->mode = (uint8_t)rd_range(&r, rd_u8(&r), NET_GET_FILES, NET_GET_DIR);
        o->item = (uint8_t)rd_range(&r, rd_u8(&r), 0, o->mode == NET_GET_FILES ? NET_DL_IDS - 1 : NET_DL_ARCS - 1);
        o->stream = (uint16_t)rd_u16(&r);
        o->parts = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_DL_LIST_PARTS);
        o->part = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_LIST_PARTS - 1);
        o->offset = rd_u64(&r, NET_DL_MAX_BYTES);
        o->rate = rd_u32(&r);
        if (o->part >= o->parts) r.bad = 1;
        if (o->mode == NET_GET_FILES) {
            o->list_n = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_DL_LIST);
            for (k = 0; k < o->list_n && !r.bad; k++) o->list[k] = (uint16_t)rd_range(&r, rd_u16(&r), 0, NET_DL_FILES - 1);
        } else {
            o->range_n = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_DL_RANGES);
            for (k = 0; k < o->range_n && !r.bad; k++) {
                o->ranges[k].first = (uint32_t)rd_range(&r, rd_u32(&r), 0, NET_DL_PIECES - 1);
                o->ranges[k].count = (uint32_t)rd_range(&r, rd_u32(&r), 1, NET_DL_PIECES);
                if ((uint64_t)o->ranges[k].first + o->ranges[k].count > NET_DL_PIECES) r.bad = 1;
            }
            /* the map, the directory: one range {0, 1} */
            if ((o->mode == NET_GET_MAP || o->mode == NET_GET_DIR) && (o->range_n != 1 || o->ranges[0].first != 0 || o->ranges[0].count != 1))
                r.bad = 1;
        }
        break;
    case NET_FL_ARCHIVE:
        o->item = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_ARCS - 1);
        rd_text(&r, o->name, NET_DL_NAME);
        o->asize = rd_u64(&r, NET_DL_ARC_MAX);
        rd_bytes(&r, o->asha, 32);
        rd_bytes(&r, o->cdsha, 32);
        rd_bytes(&r, o->mapsha, 32);
        o->pieces = (uint32_t)rd_range(&r, rd_u32(&r), 0, NET_DL_PIECES);
        o->members = rd_u64(&r, 1000000);
        o->amask = rd_u32(&r);
        o->amask |= (uint64_t)rd_u32(&r) << 32;
        o->whole = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        rd_text(&r, o->source, NET_DL_TEXT);
        o->dirlen = (uint32_t)rd_range(&r, rd_u32(&r), 0, NET_DL_DIR_MAX);
        if (!o->name[0] || (o->whole && (o->pieces == 0 || o->asize == 0))) r.bad = 1;
        /* (a directory offered: an archive not sent whole whose size holds it and its end record) */
        if (o->dirlen && (o->whole || o->dirlen < 22 || o->dirlen > o->asize)) r.bad = 1;
        break;
    case NET_FL_MEMBERS:
        o->item = (uint8_t)rd_range(&r, rd_u8(&r), NET_DL_CHUNK0, NET_DL_IDS - 1);
        o->arc = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_ARCS - 1);
        o->parts = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_DL_LIST_PARTS);
        o->part = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_LIST_PARTS - 1);
        if (o->part >= o->parts) r.bad = 1;
        o->range_n = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_DL_RANGES);
        for (k = 0; k < o->range_n && !r.bad; k++) {
            o->ranges[k].first = (uint32_t)rd_range(&r, rd_u32(&r), 0, NET_DL_MEMBERS - 1);
            o->ranges[k].count = (uint32_t)rd_range(&r, rd_u32(&r), 1, NET_DL_FILES);
            if ((uint64_t)o->ranges[k].first + o->ranges[k].count > NET_DL_MEMBERS) r.bad = 1;
        }
        break;
    case NET_FL_STOP:
        o->item = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_IDS - 1);
        o->stream = (uint16_t)rd_u16(&r);
        break;
    case NET_FL_NO:
        o->item = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_IDS - 1);
        o->file = (uint16_t)rd_range(&r, rd_u16(&r), 0, NET_DL_FILES - 1);
        o->why = (uint8_t)rd_range(&r, rd_u8(&r), 1, 3);
        break;
    default: r.bad = 1; break;
    }
READER_END
WRITER(files, NetFiles)
    int k;
    wr_u8(&w, m->kind);
    switch (m->kind) {
    case NET_FL_OFFER:
        wr_u8(&w, m->first);
        wr_u8(&w, m->total);
        wr_u8(&w, m->count);
        wr_u8(&w, m->arcs);
        for (k = 0; k < m->count && k < NET_DL_OFFER_PART; k++) {
            wr_u8(&w, m->items[k].kind);
            wr_text(&w, m->items[k].name, NET_DL_NAME);
            wr_u16(&w, m->items[k].files);
            wr_u64(&w, m->items[k].bytes);
        }
        break;
    case NET_FL_WANT:
        wr_u8(&w, m->count);
        for (k = 0; k < m->count && k < NET_DL_ITEMS; k++) wr_u8(&w, m->want[k]);
        break;
    case NET_FL_MANIFEST:
        wr_u8(&w, m->item);
        wr_u16(&w, m->file_first);
        wr_u8(&w, m->count);
        for (k = 0; k < m->count && k < NET_DL_ENTRIES; k++) {
            wr_text(&w, m->e[k].path, NET_DL_PATH);
            wr_u64(&w, m->e[k].size);
            wr_bytes(&w, m->e[k].sha, 32);
            wr_u8(&w, m->e[k].wire);
            wr_u64(&w, m->e[k].wsize);
            wr_u32(&w, m->e[k].crc);
        }
        break;
    case NET_FL_CREDIT:
        wr_u8(&w, m->item);
        wr_u8(&w, m->item_kind);
        wr_text(&w, m->name, NET_DL_NAME);
        wr_u16(&w, m->total_files);
        wr_text(&w, m->authors, NET_DL_TEXT);
        wr_text(&w, m->source, NET_DL_TEXT);
        wr_u16(&w, m->held);
        wr_text(&w, m->held_text, NET_DL_TEXT);
        break;
    case NET_FL_GET:
        wr_u8(&w, m->mode);
        wr_u8(&w, m->item);
        wr_u16(&w, m->stream);
        wr_u8(&w, m->parts);
        wr_u8(&w, m->part);
        wr_u64(&w, m->offset);
        wr_u32(&w, m->rate);
        if (m->mode == NET_GET_FILES) {
            wr_u16(&w, m->list_n);
            for (k = 0; k < m->list_n && k < NET_DL_LIST; k++) wr_u16(&w, m->list[k]);
        } else {
            wr_u16(&w, m->range_n);
            for (k = 0; k < m->range_n && k < NET_DL_RANGES; k++) {
                wr_u32(&w, m->ranges[k].first);
                wr_u32(&w, m->ranges[k].count);
            }
        }
        break;
    case NET_FL_ARCHIVE:
        wr_u8(&w, m->item);
        wr_text(&w, m->name, NET_DL_NAME);
        wr_u64(&w, m->asize);
        wr_bytes(&w, m->asha, 32);
        wr_bytes(&w, m->cdsha, 32);
        wr_bytes(&w, m->mapsha, 32);
        wr_u32(&w, m->pieces);
        wr_u64(&w, m->members);
        wr_u32(&w, (uint32_t)m->amask);
        wr_u32(&w, (uint32_t)(m->amask >> 32));
        wr_u8(&w, m->whole);
        wr_text(&w, m->source, NET_DL_TEXT);
        wr_u32(&w, m->dirlen);
        break;
    case NET_FL_MEMBERS:
        wr_u8(&w, m->item);
        wr_u8(&w, m->arc);
        wr_u8(&w, m->parts);
        wr_u8(&w, m->part);
        wr_u16(&w, m->range_n);
        for (k = 0; k < m->range_n && k < NET_DL_RANGES; k++) {
            wr_u32(&w, m->ranges[k].first);
            wr_u32(&w, m->ranges[k].count);
        }
        break;
    case NET_FL_STOP:
        wr_u8(&w, m->item);
        wr_u16(&w, m->stream);
        break;
    case NET_FL_NO:
        wr_u8(&w, m->item);
        wr_u16(&w, m->file);
        wr_u8(&w, m->why);
        break;
    default: w.bad = 1; break;
    }
WRITER_END

int net_dl_sizes_ok(int wire, uint64_t size, uint64_t wsize) {
    if (wire == NET_WIRE_STORED) return size == wsize;
    if (wire != NET_WIRE_DEFLATE || wsize == 0) return 0;
    if (size / NET_WIRE_RATIO > wsize) return 0;
    return wsize <= size + size / 256 + 64;
}

/* The downloads' flow (netflow.h): a segment and its acknowledgement. */
READER(fdata, NetFdata)
    o->stream = (uint16_t)rd_u16(&r);
    o->seq = rd_u32(&r);
    o->stamp = rd_u32(&r);
    o->item = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_DL_IDS - 1);
    o->file = (uint32_t)rd_range(&r, rd_u32(&r), 0, NET_DL_PIECES - 1);
    o->offset = rd_u32(&r);
    o->len = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_FD_CHUNK);
    if ((uint64_t)o->offset + o->len > NET_DL_MAX_BYTES) r.bad = 1;
    if (!r.bad) rd_bytes(&r, o->data, o->len);
READER_END
WRITER(fdata, NetFdata)
    unsigned len = m->len > NET_FD_CHUNK ? NET_FD_CHUNK : m->len;
    wr_u16(&w, m->stream);
    wr_u32(&w, m->seq);
    wr_u32(&w, m->stamp);
    wr_u8(&w, m->item);
    wr_u32(&w, m->file);
    wr_u32(&w, m->offset);
    wr_u16(&w, len);
    wr_bytes(&w, m->data, len);
WRITER_END

READER(fack, NetFack)
    o->stream = (uint16_t)rd_u16(&r);
    o->cum = rd_u32(&r);
    o->window = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_FLOW_RING);
    o->flags = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_FACK_RACING);
    o->echo = rd_u32(&r);
    o->hold = (uint16_t)rd_range(&r, rd_u16(&r), 0, 60000);
    o->nranges = (uint16_t)rd_range(&r, rd_u16(&r), 0, NET_FACK_RANGES);
    {
        int k;
        uint32_t next = 0;
        for (k = 0; k < o->nranges && !r.bad; k++) {
            o->ranges[k].start = (uint32_t)rd_range(&r, rd_u32(&r), 0, NET_FLOW_RING - 2);
            o->ranges[k].len = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_FLOW_RING - 1);
            /* in order and apart, within the receiver's ring */
            if (o->ranges[k].start < next || o->ranges[k].start + o->ranges[k].len > NET_FLOW_RING - 1) r.bad = 1;
            next = o->ranges[k].start + o->ranges[k].len + 1;
        }
    }
READER_END
WRITER(fack, NetFack)
    int k, nr = m->nranges > NET_FACK_RANGES ? NET_FACK_RANGES : m->nranges;
    wr_u16(&w, m->stream);
    wr_u32(&w, m->cum);
    wr_u16(&w, m->window);
    wr_u8(&w, m->flags);
    wr_u32(&w, m->echo);
    wr_u16(&w, m->hold);
    wr_u16(&w, (unsigned)nr);
    for (k = 0; k < nr; k++) {
        wr_u32(&w, m->ranges[k].start);
        wr_u16(&w, m->ranges[k].len);
    }
WRITER_END

READER(session, NetSession)
    o->token = rd_u32(&r);
    o->node = (uint8_t)rd_range(&r, rd_u8(&r), 1, 104);
    o->clock = rd_f64(&r, -1.0e7, 1.0e7);
    rd_si(&r, &o->si);
    rd_bytes(&r, o->skey, 32);
    rd_bytes(&r, o->box_nonce, 24);
    rd_bytes(&r, o->box_mac, 16);
    rd_bytes(&r, o->box, 32);
    o->hold = (uint16_t)rd_range(&r, rd_u16(&r), 0, 3600);
    if (o->token == 0) r.bad = 1;
READER_END
WRITER(session, NetSession)
    wr_u32(&w, m->token);
    wr_u8(&w, m->node);
    wr_f64(&w, m->clock);
    wr_si(&w, &m->si);
    wr_bytes(&w, m->skey, 32);
    wr_bytes(&w, m->box_nonce, 24);
    wr_bytes(&w, m->box_mac, 16);
    wr_bytes(&w, m->box, 32);
    wr_u16(&w, m->hold);
WRITER_END

READER(ready, NetReady)
    rd_text(&r, o->veh, NET_VEH_MAX);
    rd_text(&r, o->skin, NET_VEH_MAX);
    rd_bytes(&r, o->upgrade, 8);
    o->spectator = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    if (!o->spectator && !o->veh[0]) r.bad = 1;
READER_END
WRITER(ready, NetReady)
    wr_text(&w, m->veh, NET_VEH_MAX);
    wr_text(&w, m->skin, NET_VEH_MAX);
    wr_bytes(&w, m->upgrade, 8);
    wr_u8(&w, m->spectator);
WRITER_END

READER(verify, NetVerify)
    int k;
    o->slot = (uint8_t)rd_u8(&r);
    if (o->slot >= NET_SLOTS && o->slot != 255) r.bad = 1;
    o->why = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->clock = rd_f64(&r, -1.0e7, 1.0e7);
    o->count = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS);
    for (k = 0; k < o->count && !r.bad; k++) {
        o->car_slot[k] = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS - 1);
        o->laps[k] = (uint16_t)rd_range(&r, rd_u16(&r), 0, 9999);
        o->time_ms[k] = rd_u32(&r);
    }
READER_END
WRITER(verify, NetVerify)
    int k;
    wr_u8(&w, m->slot);
    wr_u8(&w, m->why);
    wr_f64(&w, m->clock);
    wr_u8(&w, m->count);
    for (k = 0; k < m->count && k < NET_SLOTS; k++) {
        wr_u8(&w, m->car_slot[k]);
        wr_u16(&w, m->laps[k]);
        wr_u32(&w, m->time_ms[k]);
    }
WRITER_END

READER(check, NetCheck)
    int k;
    o->count = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_CHECK_MAX);
    for (k = 0; k < o->count && !r.bad; k++) {
        o->kind[k] = (uint8_t)rd_range(&r, rd_u8(&r), 1, 15);
        rd_bytes(&r, o->sha[k], 32);
    }
READER_END
WRITER(check, NetCheck)
    int k;
    wr_u8(&w, m->count);
    for (k = 0; k < m->count && k < NET_CHECK_MAX; k++) {
        wr_u8(&w, m->kind[k]);
        wr_bytes(&w, m->sha[k], 32);
    }
WRITER_END

READER(vehicle, NetVehicle)
    o->slot = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS - 1);
    o->role = (uint8_t)rd_range(&r, rd_u8(&r), 0, 31);
    rd_text(&r, o->name, NET_NAME_MAX);
    rd_text(&r, o->skin, NET_VEH_MAX);
    rd_text(&r, o->veh, NET_VEH_MAX);
    o->nation = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_NATIONS - 1);
    o->unique_id = (uint16_t)rd_u16(&r);
    rd_bytes(&r, o->upgrade, 8);
    o->laps = (uint16_t)rd_range(&r, rd_u16(&r), 0, 9999);
    o->time_ms = rd_u32(&r);
    /* The pit (-1..51) and the garage spot (-1..2), each a signed byte; both -1 or both set. */
    {
        unsigned a = rd_u8(&r), b = rd_u8(&r);
        int pit = a >= 128 ? (int)a - 256 : (int)a, spot = b >= 128 ? (int)b - 256 : (int)b;
        if (pit < -1 || pit > 51 || spot < -1 || spot > 2 || (pit < 0) != (spot < 0)) r.bad = 1;
        o->pit = (int8_t)pit;
        o->spot = (int8_t)spot;
    }
    o->co_n = (uint8_t)rd_range(&r, rd_u8(&r), 0, 3);
    if (r.bad || o->co_n > 3) o->co_n = 0;
    {
        int k;
        for (k = 0; k < o->co_n && k < 3; k++) {
            rd_text(&r, o->co_name[k], NET_NAME_MAX);
            o->co_uid[k] = (uint16_t)rd_u16(&r);
            if (!o->co_name[k][0]) r.bad = 1;
        }
    }
    if ((o->role & NET_VR_PRESENT) && !(o->role & NET_VR_SPECTATOR) && !o->veh[0]) r.bad = 1;
READER_END
WRITER(vehicle, NetVehicle)
    wr_u8(&w, m->slot);
    wr_u8(&w, m->role);
    wr_text(&w, m->name, NET_NAME_MAX);
    wr_text(&w, m->skin, NET_VEH_MAX);
    wr_text(&w, m->veh, NET_VEH_MAX);
    wr_u8(&w, m->nation);
    wr_u16(&w, m->unique_id);
    wr_bytes(&w, m->upgrade, 8);
    wr_u16(&w, m->laps);
    wr_u32(&w, m->time_ms);
    wr_u8(&w, (unsigned)(uint8_t)(m->pit < 0 || m->spot < 0 ? -1 : m->pit));
    wr_u8(&w, (unsigned)(uint8_t)(m->pit < 0 || m->spot < 0 ? -1 : m->spot));
    {
        int k, n = m->co_n > 3 ? 3 : m->co_n;
        wr_u8(&w, (unsigned)n);
        for (k = 0; k < n; k++) {
            wr_text(&w, m->co_name[k], NET_NAME_MAX);
            wr_u16(&w, m->co_uid[k]);
        }
    }
WRITER_END

static float le_f32(const uint8_t *p) {
    uint32_t u = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    float v;
    memcpy(&v, &u, 4);
    return v;
}

/* The compact state's floats: the position (3 floats at 26) within the replay's bounds of a track (x, z within
   32 768 m, y within 4 096 m: the replay's packing of a position) and the orientation's three angles (at 38) finite and
   within 10 rad. */
int net_car_bytes_ok(const uint8_t *d) {
    int k;
    for (k = 0; k < 3; k++) {
        float v = le_f32(d + 26 + 4 * k), lim = k == 1 ? 4096.0f : 32768.0f;
        if (!isfinite(v) || v < -lim || v > lim) return 0;
        v = le_f32(d + 38 + 4 * k);
        if (!isfinite(v) || v < -10.0f || v > 10.0f) return 0;
    }
    return 1;
}

/* The short form: the position (3 floats), the orientation as the replay's packed quaternion (4 bytes), the speed along
   the car's heading at 1/32 m/s (16 bits). */
static int short_ok(const uint8_t *d) {
    int k;
    for (k = 0; k < 3; k++) {
        float v = le_f32(d + 4 * k), lim = k == 1 ? 4096.0f : 32768.0f;
        if (!isfinite(v) || v < -lim || v > lim) return 0;
    }
    return 1;
}

READER(cars, NetCars)
    int k;
    o->count = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_CARS_MAX);
    for (k = 0; k < o->count && !r.bad; k++) {
        NetCar *c = &o->car[k];
        unsigned g;
        c->slot = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS - 1);
        g = rd_u8(&r);
        c->gear = (int8_t)(g >= 128 ? (int)g - 256 : (int)g);
        if (c->gear < -1 || c->gear > 40) r.bad = 1;
        c->short_form = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        c->stamp_ms = rd_u32(&r);
        rd_bytes(&r, c->data, c->short_form ? NET_CAR_SHORT : NET_CAR_BYTES);
        if (!r.bad && !(c->short_form ? short_ok(c->data) : net_car_bytes_ok(c->data))) r.bad = 1;
    }
READER_END
WRITER(cars, NetCars)
    int k;
    wr_u8(&w, m->count);
    for (k = 0; k < m->count && k < NET_CARS_MAX; k++) {
        const NetCar *c = &m->car[k];
        wr_u8(&w, c->slot);
        wr_u8(&w, (unsigned)(uint8_t)c->gear);
        wr_u8(&w, c->short_form);
        wr_u32(&w, c->stamp_ms);
        wr_bytes(&w, c->data, c->short_form ? NET_CAR_SHORT : NET_CAR_BYTES);
    }
WRITER_END

READER(event, NetEvent)
    o->slot = (uint8_t)rd_u8(&r);
    if (o->slot >= NET_SLOTS && o->slot != 255) r.bad = 1;
    o->kind = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_EV_KINDS - 1);
    o->stamp_ms = rd_u32(&r);
    o->size = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_EVENT_MAX);
    rd_bytes(&r, o->data, r.bad ? 0 : o->size);
READER_END
WRITER(event, NetEvent)
    wr_u8(&w, m->slot);
    wr_u8(&w, m->kind);
    wr_u32(&w, m->stamp_ms);
    wr_u8(&w, m->size > NET_EVENT_MAX ? NET_EVENT_MAX : m->size);
    wr_bytes(&w, m->data, m->size > NET_EVENT_MAX ? NET_EVENT_MAX : m->size);
WRITER_END

int net_read_crossing(const NetEvent *e, NetCrossing *o) {
    Rd r = {e->data, e->size, 0, 0};
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_CROSSING) return 0;
    o->line = (uint8_t)rd_range(&r, rd_u8(&r), 0, 2);
    o->lap = (uint16_t)rd_range(&r, rd_u16(&r), 0, 9999);
    o->crossing = rd_f64(&r, -1.0e7, 1.0e7);
    o->into_lap = rd_f32(&r, -1.0f, 1.0e6f);
    o->fuel = (uint8_t)rd_u8(&r);
    return rd_end(&r);
}

void net_make_crossing(NetEvent *e, const NetCrossing *c) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = NET_EV_CROSSING;
    wr_u8(&w, c->line);
    wr_u16(&w, c->lap);
    wr_f64(&w, c->crossing);
    wr_f32(&w, c->into_lap);
    wr_u8(&w, c->fuel);
    e->size = (uint8_t)wr_end(&w);
}

int net_read_session_ev(const NetEvent *e, NetSessionEv *o) {
    Rd r = {e->data, e->size, 0, 0};
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_SESSION) return 0;
    o->session = (uint8_t)rd_range(&r, rd_u8(&r), 0, 7);
    o->how = (uint8_t)rd_range(&r, rd_u8(&r), 0, 2);
    o->serial = (uint16_t)rd_u16(&r);
    o->clock = rd_f64(&r, -1.0e7, 1.0e7);
    return rd_end(&r);
}

void net_make_session_ev(NetEvent *e, const NetSessionEv *s) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = NET_EV_SESSION;
    wr_u8(&w, s->session);
    wr_u8(&w, s->how);
    wr_u16(&w, s->serial);
    wr_f64(&w, s->clock);
    e->size = (uint8_t)wr_end(&w);
}

/* The standings and the grid: a count, then that many distinct slots. */
static int read_order(const NetEvent *e, int kind, NetStandings *o) {
    Rd r = {e->data, e->size, 0, 0};
    uint8_t seen[NET_SLOTS];
    int k;
    memset(o, 0, sizeof(*o));
    memset(seen, 0, sizeof(seen));
    if (e->kind != kind) return 0;
    o->count = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS);
    for (k = 0; k < o->count && !r.bad; k++) {
        o->slot[k] = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS - 1);
        if (!r.bad && seen[o->slot[k]]++) r.bad = 1;
    }
    return rd_end(&r);
}

static void make_order(NetEvent *e, int kind, const NetStandings *s) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    int k, n = s->count > NET_SLOTS ? NET_SLOTS : s->count;
    e->kind = (uint8_t)kind;
    wr_u8(&w, (unsigned)n);
    for (k = 0; k < n; k++) wr_u8(&w, s->slot[k]);
    e->size = (uint8_t)wr_end(&w);
}

int net_read_standings(const NetEvent *e, NetStandings *o) {
    return read_order(e, NET_EV_STANDINGS, o);
}

void net_make_standings(NetEvent *e, const NetStandings *s) {
    make_order(e, NET_EV_STANDINGS, s);
}

int net_read_grid(const NetEvent *e, NetStandings *o) {
    return read_order(e, NET_EV_GRID, o);
}

void net_make_grid(NetEvent *e, const NetStandings *s) {
    make_order(e, NET_EV_GRID, s);
}

/* A time of the race control: -1 (none) or a session clock within 0..1e7 s. */
static float rd_time(Rd *r) {
    float v = rd_f32(r, -1.0f, 1.0e7f);
    if (!r->bad && v < 0 && v != -1.0f) r->bad = 1;
    return v;
}

int net_read_control(const NetEvent *e, NetControl *o) {
    Rd r = {e->data, e->size, 0, 0};
    int k;
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_CONTROL) return 0;
    o->serial = (uint16_t)rd_u16(&r);
    o->session = (uint8_t)rd_range(&r, rd_u8(&r), 0, 7);
    o->phase = (uint8_t)rd_range(&r, rd_u8(&r), 0, 8);
    o->started = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->walk = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->green = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->yellow = (uint8_t)rd_range(&r, rd_u8(&r), 0, 6);
    o->pits_closed = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->checkered = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->extra_laps = (uint16_t)rd_range(&r, rd_u16(&r), 0, 1000);
    o->race_laps = (uint16_t)rd_range(&r, rd_u16(&r), 0, 1500);
    o->race_minutes = (uint16_t)rd_range(&r, rd_u16(&r), 0, 1440);
    o->formation_t0 = rd_time(&r);
    o->lights_t0 = rd_time(&r);
    o->green_at = rd_time(&r);
    o->green_time = rd_time(&r);
    o->zones = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_ZONES);
    for (k = 0; k < o->zones && !r.bad; k++) {
        o->zone_dist[k] = rd_f32(&r, 0.0f, 1.0e5f);
        o->zone_until[k] = rd_f32(&r, 0.0f, 1.0e7f);
    }
    o->sc = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SC_BITS);
    /* The safety car leads only while it is in the session. */
    if (o->sc && !(o->sc & NET_SC_SHOWN)) r.bad = 1;
    return rd_end(&r);
}

void net_make_control(NetEvent *e, const NetControl *c) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    int k, n = c->zones > NET_ZONES ? NET_ZONES : c->zones;
    e->kind = NET_EV_CONTROL;
    wr_u16(&w, c->serial);
    wr_u8(&w, c->session);
    wr_u8(&w, c->phase);
    wr_u8(&w, c->started);
    wr_u8(&w, c->walk);
    wr_u8(&w, c->green);
    wr_u8(&w, c->yellow);
    wr_u8(&w, c->pits_closed);
    wr_u8(&w, c->checkered);
    wr_u16(&w, c->extra_laps);
    wr_u16(&w, c->race_laps);
    wr_u16(&w, c->race_minutes);
    wr_f32(&w, c->formation_t0);
    wr_f32(&w, c->lights_t0);
    wr_f32(&w, c->green_at);
    wr_f32(&w, c->green_time);
    wr_u8(&w, (unsigned)n);
    for (k = 0; k < n; k++) {
        wr_f32(&w, c->zone_dist[k]);
        wr_f32(&w, c->zone_until[k]);
    }
    wr_u8(&w, c->sc & NET_SC_BITS);
    e->size = (uint8_t)wr_end(&w);
}

/* The server's weather: what, the session's serial, then the setup (the seeds, the mode, the start, the scale, the two
   clouds' maps) or the 14 bytes of the state. */
int net_read_weather(const NetEvent *e, NetWeather *o) {
    Rd r = {e->data, e->size, 0, 0};
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_WEATHER) return 0;
    o->what = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->serial = (uint16_t)rd_u16(&r);
    if (r.bad) return 0;
    if (o->what == 0) {
        o->seed = rd_u32(&r);
        o->m4_seed = rd_u32(&r);
        o->mode = (uint8_t)rd_range(&r, rd_u8(&r), 0, 6);
        o->start = rd_f64(&r, 0.0, 86400.0);
        o->scale = rd_f32(&r, 0.0f, 60.0f);
        rd_text(&r, o->cloud_s, 31);
        rd_text(&r, o->cloud_r, 31);
        /* A map's name is a plain name of the track's LOGOMAP.MAS (the game draws a CLOUDS* and a CLOUDR*): letters,
           digits, '_', '-' and '.', no folder; empty when the track has none. */
        {
            const char *nm[2] = {o->cloud_s, o->cloud_r}, *pre[2] = {"CLOUDS", "CLOUDR"};
            int k, i;
            for (k = 0; k < 2 && !r.bad; k++) {
                if (!nm[k][0]) continue;
                for (i = 0; i < 6; i++) {
                    char c = nm[k][i];
                    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
                    if (c != pre[k][i]) r.bad = 1;
                }
                for (i = 0; nm[k][i] && !r.bad; i++) {
                    char c = nm[k][i];
                    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) r.bad = 1;
                }
                if (!r.bad && strstr(nm[k], "..")) r.bad = 1;
            }
        }
    } else {
        rd_bytes(&r, o->state, 14);
        /* The scale x 4 within the game's 0..60 (spec_meteo 2.1), the start within the day's 96 quarters. */
        if (!r.bad && (o->state[13] > 240 || (o->state[12] & 0x7F) > 96)) r.bad = 1;
    }
    return rd_end(&r);
}

void net_make_weather(NetEvent *e, const NetWeather *m) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = NET_EV_WEATHER;
    wr_u8(&w, m->what ? 1u : 0u);
    wr_u16(&w, m->serial);
    if (!m->what) {
        wr_u32(&w, m->seed);
        wr_u32(&w, m->m4_seed);
        wr_u8(&w, m->mode);
        wr_f64(&w, m->start);
        wr_f32(&w, m->scale);
        wr_text(&w, m->cloud_s, 31);
        wr_text(&w, m->cloud_r, 31);
    } else {
        wr_bytes(&w, m->state, 14);
    }
    e->size = (uint8_t)wr_end(&w);
}

int net_read_status(const NetEvent *e, NetStatus *o) {
    Rd r = {e->data, e->size, 0, 0};
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_STATUS) return 0;
    o->status = (uint8_t)rd_range(&r, rd_u8(&r), 0, 3);
    o->why = (uint8_t)rd_range(&r, rd_u8(&r), 0, 15);
    o->laps = (uint16_t)rd_range(&r, rd_u16(&r), 0, 9999);
    o->finish_t = rd_f32(&r, 0.0f, 1.0e7f);
    return rd_end(&r);
}

void net_make_status(NetEvent *e, const NetStatus *s) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = NET_EV_STATUS;
    wr_u8(&w, s->status);
    wr_u8(&w, s->why);
    wr_u16(&w, s->laps);
    wr_f32(&w, s->finish_t);
    e->size = (uint8_t)wr_end(&w);
}

int net_read_penalty(const NetEvent *e, NetPenalty *o) {
    Rd r = {e->data, e->size, 0, 0};
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_PENALTY) return 0;
    o->add = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->type = (uint8_t)rd_range(&r, rd_u8(&r), 0, o->add ? 2 : 3);
    o->secs = (uint8_t)rd_range(&r, rd_u8(&r), 0, 60);
    return rd_end(&r);
}

void net_make_penalty(NetEvent *e, const NetPenalty *p) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = NET_EV_PENALTY;
    wr_u8(&w, p->add);
    wr_u8(&w, p->type);
    wr_u8(&w, p->secs);
    e->size = (uint8_t)wr_end(&w);
}

int net_read_laps(const NetEvent *e, int *delta) {
    Rd r = {e->data, e->size, 0, 0};
    unsigned v;
    *delta = 0;
    if (e->kind != NET_EV_LAPS) return 0;
    v = rd_u8(&r);
    *delta = v >= 128 ? (int)v - 256 : (int)v;
    if (*delta < -10 || *delta > 10 || *delta == 0) r.bad = 1;
    return rd_end(&r);
}

void net_make_laps(NetEvent *e, int delta) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = NET_EV_LAPS;
    wr_u8(&w, (unsigned)(uint8_t)(int8_t)delta);
    e->size = (uint8_t)wr_end(&w);
}

int net_read_mass(const NetEvent *e, int *kg) {
    Rd r = {e->data, e->size, 0, 0};
    *kg = 0;
    if (e->kind != NET_EV_MASS) return 0;
    *kg = (int)rd_u8(&r);
    return rd_end(&r);
}

void net_make_mass(NetEvent *e, int kg) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = NET_EV_MASS;
    wr_u8(&w, (unsigned)(kg < 0 ? 0 : kg > 255 ? 255 : kg));
    e->size = (uint8_t)wr_end(&w);
}

/* A passenger's ride: the slots (0..104, 255 none), the name (at most NET_NAME_MAX bytes, no control character). */
int net_read_ride(const NetEvent *e, NetRide *o) {
    Rd r = {e->data, e->size, 0, 0};
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_RIDE) return 0;
    o->ride = (uint8_t)rd_u8(&r);
    o->old = (uint8_t)rd_u8(&r);
    if ((o->ride >= NET_SLOTS && o->ride != 255) || (o->old >= NET_SLOTS && o->old != 255)) r.bad = 1;
    rd_text(&r, o->name, NET_NAME_MAX);
    return rd_end(&r);
}

void net_make_ride(NetEvent *e, const NetRide *x) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = NET_EV_RIDE;
    wr_u8(&w, x->ride);
    wr_u8(&w, x->old);
    wr_text(&w, x->name, NET_NAME_MAX);
    e->size = (uint8_t)wr_end(&w);
}

/* A hot swap's time (NET_EV_SWAPAT) or the swap with the car's state (NET_EV_SWAP). */
int net_read_swap(const NetEvent *e, NetSwap *o) {
    Rd r = {e->data, e->size, 0, 0};
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_SWAPAT && e->kind != NET_EV_SWAP) return 0;
    o->slot = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS - 2);
    o->at = rd_f32(&r, 0.0f, 1.0e7f);
    rd_text(&r, o->name, NET_NAME_MAX);
    o->pit = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    if (e->kind == NET_EV_SWAP) {
        NetInner in;
        o->has_state = 1;
        rd_bytes(&r, o->inner, NET_INNER_BYTES);
        o->laps = (uint16_t)rd_range(&r, rd_u16(&r), 0, 9999);
        o->setups = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        o->lap_open = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        o->s1 = (uint8_t)rd_range(&r, rd_u8(&r), 0, 3);
        o->lap_start = rd_f32(&r, -1.0f, 1.0e7f);
        o->split[0] = rd_f32(&r, 0.0f, 1.0e6f);
        o->split[1] = rd_f32(&r, 0.0f, 1.0e6f);
        o->best = rd_f32(&r, 0.0f, 1.0e6f);
        o->last = rd_f32(&r, 0.0f, 1.0e6f);
        if (!r.bad && !net_inner_unpack(o->inner, &in)) r.bad = 1;
    }
    return rd_end(&r);
}

void net_make_swap(NetEvent *e, const NetSwap *x) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    e->kind = x->has_state ? NET_EV_SWAP : NET_EV_SWAPAT;
    wr_u8(&w, x->slot);
    wr_f32(&w, x->at);
    wr_text(&w, x->name, NET_NAME_MAX);
    wr_u8(&w, x->pit);
    if (x->has_state) {
        wr_bytes(&w, x->inner, NET_INNER_BYTES);
        wr_u16(&w, x->laps);
        wr_u8(&w, x->setups);
        wr_u8(&w, x->lap_open);
        wr_u8(&w, x->s1);
        wr_f32(&w, x->lap_start);
        wr_f32(&w, x->split[0]);
        wr_f32(&w, x->split[1]);
        wr_f32(&w, x->best);
        wr_f32(&w, x->last);
    }
    e->size = (uint8_t)wr_end(&w);
}

/* The game's 120 bytes of a swap (sub_56B270, sub_572CE0): 21 per wheel, then nine floats. sub_433340's rounding of
   (v - lo) k; below the range 0, above it 0xFFFF. */
static unsigned inner_q(float v, float lo, float hi, float k) {
    float q;
    if (!(v >= lo)) return 0;
    if (v > hi) return 0xFFFFu;
    q = (v - lo) * k;
    return q >= 65535.0f ? 0xFFFFu : (unsigned)(q + 0.5f);
}

static unsigned get16(const uint8_t *d) {
    return (unsigned)d[0] | (unsigned)d[1] << 8;
}

static void put_f32(uint8_t *d, float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    d[0] = (uint8_t)u, d[1] = (uint8_t)(u >> 8), d[2] = (uint8_t)(u >> 16), d[3] = (uint8_t)(u >> 24);
}

static float get_f32(const uint8_t *d) {
    uint32_t u = (uint32_t)d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 24;
    float v;
    memcpy(&v, &u, 4);
    return v;
}

void net_inner_pack(const NetInner *in, uint8_t out[NET_INNER_BYTES]) {
    int i, k;
    memset(out, 0, NET_INNER_BYTES);
    for (i = 0; i < 4; i++) {
        uint8_t *d = out + 21 * i;
        d[0] = in->off[i] ? 1 : 0;
        d[1] = in->corner[i] ? 1 : 0;
        d[2] = in->flat[i] ? 1 : 0;
        /* The bends' sum in the game's unit: 0 and below -0.1 are 0 (none), above 1 the top. */
        put16(d + 3, in->bend[i] == 0.0f ? 0u : inner_q(in->bend[i], -0.1f, 1.0f, 59577.273f));
        for (k = 0; k < 3; k++) put16(d + 5 + 2 * k, inner_q(in->tread[i][k], -100.0f, 1000.0f, 59.577274f));
        put16(d + 11, inner_q(in->carcass[i], -100.0f, 1000.0f, 59.577274f));
        put16(d + 13, inner_q(in->wear[i], 0.0f, 1.0f, 65535.0f));
        put16(d + 15, inner_q(in->brake_temp[i], -100.0f, 5000.0f, 12.85f));
        put16(d + 17, inner_q(in->disc[i], 0.0f, 0.1f, 655350.0f));
        put16(d + 19, inner_q(in->disc_fail[i], 0.0f, 0.1f, 655350.0f));
    }
    put_f32(out + 84, in->fuel);
    for (k = 0; k < 7; k++) put_f32(out + 88 + 4 * k, in->aero[k]);
    put_f32(out + 116, in->life > 3.4028235e38f ? 3.4028235e38f : in->life);
}

int net_inner_unpack(const uint8_t *d, NetInner *o) {
    int i, k;
    memset(o, 0, sizeof(*o));
    for (i = 0; i < 4; i++) {
        const uint8_t *w = d + 21 * i;
        float b;
        if (w[0] > 1 || w[1] > 1 || w[2] > 1) return 0;
        o->off[i] = w[0];
        o->corner[i] = w[1];
        o->flat[i] = w[2];
        /* The bends back (sub_572CE0): below 0 none. */
        b = (float)get16(w + 3) * 0.000016784925f - 0.1f;
        o->bend[i] = b < 0 ? -1.0f : b;
        for (k = 0; k < 3; k++) o->tread[i][k] = (float)get16(w + 5 + 2 * k) * 0.016784925f - 100.0f;
        o->carcass[i] = (float)get16(w + 11) * 0.016784925f - 100.0f;
        o->wear[i] = (float)get16(w + 13) * 0.000015259022f;
        o->brake_temp[i] = (float)get16(w + 15) * 0.077821009f - 100.0f;
        o->disc[i] = (float)get16(w + 17) * 0.0000015259022f;
        o->disc_fail[i] = (float)get16(w + 19) * 0.0000015259022f;
    }
    o->fuel = get_f32(d + 84);
    if (!isfinite(o->fuel) || o->fuel < 0 || o->fuel > 10000.0f) return 0;
    for (k = 0; k < 7; k++) {
        o->aero[k] = get_f32(d + 88 + 4 * k);
        if (!isfinite(o->aero[k]) || o->aero[k] < -1.0e6f || o->aero[k] > 1.0e6f) return 0;
    }
    o->life = get_f32(d + 116);
    if (!isfinite(o->life) || o->life < 0) return 0;
    return 1;
}

/* A part of a swap's setup: first + count within total (at most 4096 settings). */
int net_read_setup(const NetEvent *e, NetSetup *o) {
    Rd r = {e->data, e->size, 0, 0};
    int k;
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_SETUP) return 0;
    o->first = (uint16_t)rd_u16(&r);
    o->total = (uint16_t)rd_range(&r, rd_u16(&r), 1, 4096);
    o->count = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_SETUP_PART);
    if ((unsigned)o->first + o->count > o->total) r.bad = 1;
    for (k = 0; k < o->count && !r.bad; k++) o->v[k] = (uint16_t)rd_u16(&r);
    return rd_end(&r);
}

void net_make_setup(NetEvent *e, const NetSetup *x) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    int k;
    e->kind = NET_EV_SETUP;
    wr_u16(&w, x->first);
    wr_u16(&w, x->total);
    wr_u8(&w, x->count);
    for (k = 0; k < x->count && k < NET_SETUP_PART; k++) wr_u16(&w, x->v[k]);
    e->size = (uint8_t)wr_end(&w);
}

/* The effects: their count, then each record: its slot, kind and time; a compact state's 6 or 16 bytes; a wall skid's
   point (3 floats), its normal (3 bytes, /127) and amount (a byte, /255). */
int net_read_fx(const NetEvent *e, NetFx *o) {
    Rd r = {e->data, e->size, 0, 0};
    int k, j;
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_FX) return 0;
    o->count = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_FX_MAX);
    for (k = 0; k < o->count && !r.bad; k++) {
        NetFxRec *x = &o->rec[k];
        x->slot = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SLOTS - 1);
        x->kind = (uint8_t)rd_range(&r, rd_u8(&r), 0, 2);
        x->dt_ms = (int16_t)((int)rd_range(&r, rd_u16(&r), 0, 20000) - 10000);
        if (r.bad) break;
        if (x->kind == 0) {
            x->n = (uint8_t)rd_u8(&r);
            if (x->n != 6 && x->n != 16) r.bad = 1;
            rd_bytes(&r, x->state, r.bad ? 0 : x->n);
        } else if (x->kind == 2) {
            for (j = 0; j < 3; j++) x->wall[j] = rd_f32(&r, -1.0e5f, 1.0e5f);
            for (j = 0; j < 3; j++) {
                int b = (int)(int8_t)rd_u8(&r);
                x->wall[3 + j] = (float)(b < -127 ? -127 : b) / 127.0f;
            }
            x->wall[6] = (float)rd_u8(&r) / 255.0f;
        }
    }
    return rd_end(&r);
}

void net_make_fx(NetEvent *e, const NetFx *f) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    int k, j, n = f->count > NET_FX_MAX ? NET_FX_MAX : f->count;
    e->kind = NET_EV_FX;
    wr_u8(&w, (unsigned)n);
    for (k = 0; k < n; k++) {
        const NetFxRec *x = &f->rec[k];
        int dt = x->dt_ms < -10000 ? -10000 : x->dt_ms > 10000 ? 10000 : x->dt_ms;
        wr_u8(&w, x->slot);
        wr_u8(&w, x->kind);
        wr_u16(&w, (unsigned)(dt + 10000));
        if (x->kind == 0) {
            int m = x->n == 6 ? 6 : 16;
            wr_u8(&w, (unsigned)m);
            wr_bytes(&w, x->state, m);
        } else if (x->kind == 2) {
            for (j = 0; j < 3; j++) wr_f32(&w, x->wall[j] < -1.0e5f ? -1.0e5f : x->wall[j] > 1.0e5f ? 1.0e5f : x->wall[j]);
            for (j = 0; j < 3; j++) {
                float c = x->wall[3 + j] * 127.0f;
                int b = c < -127.0f ? -127 : c > 127.0f ? 127 : (int)(c < 0 ? c - 0.5f : c + 0.5f);
                wr_u8(&w, (unsigned)(uint8_t)(int8_t)b);
            }
            {
                float a = x->wall[6] * 255.0f;
                wr_u8(&w, a < 0 ? 0u : a > 255.0f ? 255u : (unsigned)(a + 0.5f));
            }
        }
    }
    e->size = (uint8_t)wr_end(&w);
}

/* A pit stop: its state, plan and stop/go, then its fourteen times. */
int net_read_stop(const NetEvent *e, NetStop *o) {
    Rd r = {e->data, e->size, 0, 0};
    float *t[14];
    int k;
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_STOP) return 0;
    o->state = (uint8_t)rd_u8(&r);
    if (o->state != 0 && (o->state < 2 || o->state > 4)) r.bad = 1;
    o->plan = (uint8_t)rd_range(&r, rd_u8(&r), 0, 15);
    o->stopgo = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    t[0] = &o->call, t[1] = &o->app, t[2] = &o->t0, t[3] = &o->until;
    for (k = 0; k < 4; k++) t[4 + k] = &o->up[k], t[8 + k] = &o->down[k];
    t[12] = &o->flow_t0, t[13] = &o->flow_end;
    for (k = 0; k < 14; k++) *t[k] = rd_f32(&r, -1.0f, 1.0e7f);
    return rd_end(&r);
}

void net_make_stop(NetEvent *e, const NetStop *s) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    const float *t[14];
    int k;
    e->kind = NET_EV_STOP;
    wr_u8(&w, s->state);
    wr_u8(&w, s->plan & 15u);
    wr_u8(&w, s->stopgo ? 1u : 0u);
    t[0] = &s->call, t[1] = &s->app, t[2] = &s->t0, t[3] = &s->until;
    for (k = 0; k < 4; k++) t[4 + k] = &s->up[k], t[8 + k] = &s->down[k];
    t[12] = &s->flow_t0, t[13] = &s->flow_end;
    for (k = 0; k < 14; k++) {
        float v = *t[k];
        wr_f32(&w, !(v >= -1.0f) ? -1.0f : v > 1.0e7f ? 1.0e7f : v);
    }
    e->size = (uint8_t)wr_end(&w);
}

/* A car's damage (protocol 20): its kind, then its body's operations (each its type, time, point and vector) or its
   hubs (their time, each wheel's shift, turn and set, the pieces hanging and the halves torn off). A writer holds each
   value within what the reader takes. */
static float dmg_bound(float v, float lo, float hi) {
    return !(v >= lo) ? lo : v > hi ? hi : v;
}

int net_read_damage(const NetEvent *e, NetDamage *o) {
    Rd r = {e->data, e->size, 0, 0};
    int k, j;
    memset(o, 0, sizeof(*o));
    if (e->kind != NET_EV_DAMAGE) return 0;
    o->kind = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    if (r.bad) return 0;
    if (o->kind == 0) {
        o->count = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_DMG_OPS);
        for (k = 0; k < o->count && !r.bad; k++) {
            NetDent *d = &o->op[k];
            d->type = (uint8_t)rd_range(&r, rd_u8(&r), 0, 2);
            d->time = rd_f32(&r, 0, 1.0e7f);
            for (j = 0; j < 3; j++) d->p[j] = rd_f32(&r, -50.0f, 50.0f);
            for (j = 0; j < 3; j++) d->v[j] = rd_f32(&r, -50.0f, 50.0f);
        }
    } else {
        o->time = rd_f32(&r, 0, 1.0e7f);
        for (k = 0; k < 4; k++) {
            for (j = 0; j < 3; j++) o->shift[k][j] = rd_f32(&r, -1.0f, 1.0f);
            for (j = 0; j < 2; j++) o->turn[k][j] = rd_f32(&r, -3.1415927f, 3.1415927f);
            o->set[k] = rd_f32(&r, 0, 1000.0f);
        }
        o->semi = rd_u32(&r);
        o->cut = rd_u32(&r);
    }
    return rd_end(&r);
}

void net_make_damage(NetEvent *e, const NetDamage *d) {
    Wr w = {e->data, NET_EVENT_MAX, 0, 0};
    int k, j;
    e->kind = NET_EV_DAMAGE;
    wr_u8(&w, d->kind ? 1u : 0u);
    if (!d->kind) {
        int n = d->count < 1 ? 1 : d->count > NET_DMG_OPS ? NET_DMG_OPS : d->count;
        wr_u8(&w, (unsigned)n);
        for (k = 0; k < n; k++) {
            const NetDent *o = &d->op[k];
            wr_u8(&w, o->type > 2 ? 0u : o->type);
            wr_f32(&w, dmg_bound(o->time, 0, 1.0e7f));
            for (j = 0; j < 3; j++) wr_f32(&w, dmg_bound(o->p[j], -50.0f, 50.0f));
            for (j = 0; j < 3; j++) wr_f32(&w, dmg_bound(o->v[j], -50.0f, 50.0f));
        }
    } else {
        wr_f32(&w, dmg_bound(d->time, 0, 1.0e7f));
        for (k = 0; k < 4; k++) {
            for (j = 0; j < 3; j++) wr_f32(&w, dmg_bound(d->shift[k][j], -1.0f, 1.0f));
            for (j = 0; j < 2; j++) wr_f32(&w, dmg_bound(d->turn[k][j], -3.1415927f, 3.1415927f));
            wr_f32(&w, dmg_bound(d->set[k], 0, 1000.0f));
        }
        wr_u32(&w, d->semi);
        wr_u32(&w, d->cut);
    }
    e->size = (uint8_t)wr_end(&w);
}

READER(chat, NetChat)
    o->from = (uint8_t)rd_u8(&r);
    o->to = (uint8_t)rd_u8(&r);
    rd_text(&r, o->text, NET_CHAT_MAX);
    if (!o->text[0]) r.bad = 1;
READER_END
WRITER(chat, NetChat)
    wr_u8(&w, m->from);
    wr_u8(&w, m->to);
    wr_text(&w, m->text, NET_CHAT_MAX);
WRITER_END

READER(seal, NetSeal)
    o->count = rd_u32(&r);
    if (o->count == 0) r.bad = 1;
    rd_bytes(&r, o->nonce, 24);
    rd_bytes(&r, o->mac, 16);
    o->size = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_CHAT_MAX);
    if (!r.bad) rd_bytes(&r, o->data, o->size);
READER_END
WRITER(seal, NetSeal)
    if (m->count == 0 || m->size < 1 || m->size > NET_CHAT_MAX) w.bad = 1;
    wr_u32(&w, m->count);
    wr_bytes(&w, m->nonce, 24);
    wr_bytes(&w, m->mac, 16);
    wr_u8(&w, m->size);
    if (!w.bad) wr_bytes(&w, m->data, m->size);
WRITER_END

READER(clock, NetClock)
    o->answer = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
    o->seq = rd_u32(&r);
    o->t_client = rd_f64(&r, -1.0e9, 1.0e9);
    o->t_server = rd_f64(&r, -1.0e7, 1.0e7);
READER_END
WRITER(clock, NetClock)
    wr_u8(&w, m->answer);
    wr_u32(&w, m->seq);
    wr_f64(&w, m->t_client);
    wr_f64(&w, m->t_server);
WRITER_END

READER(bye, NetBye)
    o->reason = (uint8_t)rd_range(&r, rd_u8(&r), 0, 8);
    rd_text(&r, o->text, NET_TEXT_MAX);
    if (!r.bad && o->reason == 8) {
        /* protocol 16: the first server's address */
        o->v6 = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        rd_bytes(&r, o->ip, 16);
        o->port = (uint16_t)rd_range(&r, rd_u16(&r), 1, 65535);
    }
READER_END
WRITER(bye, NetBye)
    wr_u8(&w, m->reason);
    wr_text(&w, m->text, NET_TEXT_MAX);
    if (m->reason == 8) {
        if (m->v6 > 1 || !m->port) w.bad = 1;
        wr_u8(&w, m->v6);
        wr_bytes(&w, m->ip, 16);
        wr_u16(&w, m->port);
    }
WRITER_END

/* ---- the server's migration (step 5) ---- */

/* Each kind's fields, in this order: the kind and the epoch, then BKEY the key and the reach; NAME the slot, the
   session, the key and the session key's signature; STATE the nonce, the MAC, the size and the sealed bytes; TELL the
   silence; ANNOUNCE the slot, the session, the clock and the backup key's signature; PROBE and HOME the session, the
   nonce and the signature (PROBE's zeros). BACKUP, GO, ASK and HERE have nothing more. */
READER(migrate, NetMigrate)
    o->kind = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_MG_KINDS - 1);
    o->epoch = (uint16_t)rd_range(&r, rd_u16(&r), 1, 65535);
    switch (r.bad ? 0 : o->kind) {
    case NET_MG_BKEY:
        rd_bytes(&r, o->key, 32);
        o->reach = (uint8_t)rd_range(&r, rd_u8(&r), 0, 104);
        break;
    case NET_MG_NAME:
        o->slot = (uint8_t)rd_u8(&r);
        if (o->slot >= NET_SC_SLOT && o->slot != 255) r.bad = 1;
        rd_bytes(&r, o->sid, 8);
        rd_bytes(&r, o->key, 32);
        rd_bytes(&r, o->sig, 64);
        break;
    case NET_MG_STATE:
        rd_bytes(&r, o->nonce, 24);
        rd_bytes(&r, o->mac, 16);
        o->size = (uint16_t)rd_range(&r, rd_u16(&r), 1, NET_MG_SEALED);
        if (!r.bad) rd_bytes(&r, o->data, o->size);
        break;
    case NET_MG_TELL: o->silent_ms = (uint16_t)rd_u16(&r); break;
    case NET_MG_ANNOUNCE:
        o->slot = (uint8_t)rd_u8(&r);
        if (o->slot >= NET_SC_SLOT && o->slot != 255) r.bad = 1;
        rd_bytes(&r, o->sid, 8);
        o->clock = rd_f64(&r, -1.0, 1.0e7);
        rd_bytes(&r, o->sig, 64);
        break;
    case NET_MG_PROBE:
    case NET_MG_HOME: {
        int k, any = 0;
        rd_bytes(&r, o->sid, 8);
        rd_bytes(&r, o->nonce, 24);
        rd_bytes(&r, o->sig, 64);
        for (k = 0; k < 64; k++) any |= o->sig[k];
        /* a question carries no signature: its zeros only make it as long as its answer */
        if (o->kind == NET_MG_PROBE && any) r.bad = 1;
        break;
    }
    default: break;
    }
READER_END
WRITER(migrate, NetMigrate)
    wr_u8(&w, m->kind);
    wr_u16(&w, m->epoch);
    switch (m->kind) {
    case NET_MG_BKEY:
        wr_bytes(&w, m->key, 32);
        wr_u8(&w, m->reach);
        break;
    case NET_MG_NAME:
        wr_u8(&w, m->slot);
        wr_bytes(&w, m->sid, 8);
        wr_bytes(&w, m->key, 32);
        wr_bytes(&w, m->sig, 64);
        break;
    case NET_MG_STATE:
        wr_bytes(&w, m->nonce, 24);
        wr_bytes(&w, m->mac, 16);
        wr_u16(&w, m->size);
        if (m->size > NET_MG_SEALED) w.bad = 1;
        else wr_bytes(&w, m->data, m->size);
        break;
    case NET_MG_TELL: wr_u16(&w, m->silent_ms); break;
    case NET_MG_ANNOUNCE:
        wr_u8(&w, m->slot);
        wr_bytes(&w, m->sid, 8);
        wr_f64(&w, m->clock);
        wr_bytes(&w, m->sig, 64);
        break;
    case NET_MG_PROBE:
    case NET_MG_HOME: {
        static const uint8_t zero[64];
        wr_bytes(&w, m->sid, 8);
        wr_bytes(&w, m->nonce, 24);
        wr_bytes(&w, m->kind == NET_MG_PROBE ? zero : m->sig, 64);
        break;
    }
    default: break;
    }
WRITER_END

int net_mg_signed(const NetMigrate *m, uint8_t out[96]) {
    static const char tag[] = "Open-rFactor moves 13";
    Wr w = {out, 96, 0, 0};
    wr_bytes(&w, tag, (int)sizeof(tag) - 1);
    wr_u8(&w, m->kind);
    wr_bytes(&w, m->sid, 8);
    wr_u16(&w, m->epoch);
    wr_u8(&w, m->slot);
    if (m->kind == NET_MG_NAME) wr_bytes(&w, m->key, 32);
    else if (m->kind == NET_MG_HOME) wr_bytes(&w, m->nonce, 24);
    else wr_f64(&w, m->clock);
    return wr_end(&w);
}

int net_join_signed(const NetJoin *j, int retake, uint8_t out[128]) {
    static const char tag_key[] = "Open-rFactor join key 13", tag_back[] = "Open-rFactor retake 13";
    Wr w = {out, 128, 0, 0};
    if (retake) wr_bytes(&w, tag_back, (int)sizeof(tag_back) - 1);
    else wr_bytes(&w, tag_key, (int)sizeof(tag_key) - 1);
    wr_bytes(&w, j->cookie, 16);
    wr_bytes(&w, j->nonce, 16);
    wr_bytes(&w, j->pub, 32);
    wr_u8(&w, j->rslot);
    return wr_end(&w);
}

static float rd_lt(Rd *r) {
    float v = rd_f32(r, -1.0f, 1.0e7f);
    if (v < 0 && v != -1.0f) r->bad = 1;
    return v;
}

int net_read_mrec(const uint8_t *p, int n, int at, NetMRec *o) {
    Rd r = {p, n, at, 0};
    int k;
    memset(o, 0, sizeof(*o));
    if (!p || n < 0 || n > NET_MG_SEALED || at < 0 || at >= n) return -1;
    o->type = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_MR_KINDS - 1);
    switch (r.bad ? 0 : o->type) {
    case NET_MR_PEER:
        o->slot = (uint8_t)rd_u8(&r);
        if (o->slot >= NET_SC_SLOT && o->slot != 255) r.bad = 1;
        o->token = rd_u32(&r);
        if (o->token == 0) r.bad = 1;
        o->node = (uint8_t)rd_range(&r, rd_u8(&r), 1, 104);
        o->v6 = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        rd_bytes(&r, o->ip, 16);
        o->port = (uint16_t)rd_u16(&r);
        if (o->port == 0) r.bad = 1;
        rd_text(&r, o->name, NET_NAME_MAX);
        if (!o->name[0]) r.bad = 1;
        o->uid = (uint16_t)rd_u16(&r);
        o->hz = (uint16_t)rd_range(&r, rd_u16(&r), NET_HZ_MIN, NET_HZ_MAX);
        o->nation = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_NATIONS - 1);
        o->platform = (uint8_t)rd_range(&r, rd_u8(&r), 1, 3);
        o->spectator = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        o->admin = (uint8_t)rd_range(&r, rd_u8(&r), 0, 2);
        o->ride = (uint8_t)rd_u8(&r);
        if (o->ride >= NET_SLOTS && o->ride != 255) r.bad = 1;
        rd_bytes(&r, o->secret, 16);
        rd_bytes(&r, o->pkey, 32);
        rd_bytes(&r, o->chan, 32);
        break;
    case NET_MR_CAR:
        o->slot = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SC_SLOT - 1);
        rd_bytes(&r, o->inner, NET_INNER_BYTES);
        o->gear = (int8_t)(int)rd_range(&r, rd_u8(&r), 0, 41) - 1;
        o->laps = (uint16_t)rd_range(&r, rd_u16(&r), 0, 9999);
        o->lap_open = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        o->s1 = (uint8_t)rd_range(&r, rd_u8(&r), 0, 3);
        o->lap_start = rd_lt(&r);
        for (k = 0; k < 2; k++) o->split[k] = rd_f32(&r, 0, 1.0e6f);
        o->best = rd_f32(&r, 0, 1.0e6f);
        o->last = rd_f32(&r, 0, 1.0e6f);
        {
            NetInner in;
            if (!r.bad && !net_inner_unpack(o->inner, &in)) r.bad = 1;
        }
        break;
    case NET_MR_SLOT:
        o->slot = (uint8_t)rd_range(&r, rd_u8(&r), 0, NET_SC_SLOT - 1);
        rd_bytes(&r, o->secret, 16);
        rd_bytes(&r, o->pkey, 32);
        o->held = rd_f32(&r, 0, 86400.0f);
        break;
    case NET_MR_GONE:
        rd_text(&r, o->name, NET_NAME_MAX);
        rd_text(&r, o->veh, NET_VEH_MAX);
        if (!o->name[0]) r.bad = 1;
        o->uid = (uint16_t)rd_u16(&r);
        rd_bytes(&r, o->upgrade, 8);
        o->laps = (uint16_t)rd_range(&r, rd_u16(&r), 0, 9999);
        break;
    case NET_MR_OPTS:
        o->count = (uint8_t)rd_range(&r, rd_u8(&r), 1, NET_MR_OPTS_MAX);
        for (k = 0; !r.bad && k < o->count; k++) o->opt[k] = rd_f32(&r, -3.0e38f, 3.0e38f);
        break;
    case NET_MR_SERVER:
        o->pw_on = (uint8_t)rd_range(&r, rd_u8(&r), 0, 1);
        rd_bytes(&r, o->pw_salt, 16);
        rd_bytes(&r, o->pw_key, 32);
        rd_text(&r, o->admin_pw, NET_TEXT_MAX);
        rd_text(&r, o->super_pw, NET_TEXT_MAX);
        o->hold = (uint16_t)rd_range(&r, rd_u16(&r), 0, 3600);
        break;
    case NET_MR_ADMKEY:
        o->admin = (uint8_t)rd_range(&r, rd_u8(&r), 1, 2);
        rd_bytes(&r, o->pkey, 32);
        rd_text(&r, o->name, NET_NAME_MAX);
        break;
    default: break;
    }
    return r.bad ? -1 : r.at;
}

int net_write_mrec(uint8_t *p, int cap, const NetMRec *m) {
    Wr w = {p, cap, 0, 0};
    int k;
    wr_u8(&w, m->type);
    switch (m->type) {
    case NET_MR_PEER:
        wr_u8(&w, m->slot);
        wr_u32(&w, m->token);
        wr_u8(&w, m->node);
        wr_u8(&w, m->v6);
        wr_bytes(&w, m->ip, 16);
        wr_u16(&w, m->port);
        wr_text(&w, m->name, NET_NAME_MAX);
        wr_u16(&w, m->uid);
        wr_u16(&w, m->hz);
        wr_u8(&w, m->nation);
        wr_u8(&w, m->platform);
        wr_u8(&w, m->spectator);
        wr_u8(&w, m->admin);
        wr_u8(&w, m->ride);
        wr_bytes(&w, m->secret, 16);
        wr_bytes(&w, m->pkey, 32);
        wr_bytes(&w, m->chan, 32);
        break;
    case NET_MR_CAR:
        wr_u8(&w, m->slot);
        wr_bytes(&w, m->inner, NET_INNER_BYTES);
        wr_u8(&w, (unsigned)(m->gear + 1));
        wr_u16(&w, m->laps);
        wr_u8(&w, m->lap_open);
        wr_u8(&w, m->s1);
        wr_f32(&w, m->lap_start);
        for (k = 0; k < 2; k++) wr_f32(&w, m->split[k]);
        wr_f32(&w, m->best);
        wr_f32(&w, m->last);
        break;
    case NET_MR_SLOT:
        wr_u8(&w, m->slot);
        wr_bytes(&w, m->secret, 16);
        wr_bytes(&w, m->pkey, 32);
        wr_f32(&w, m->held);
        break;
    case NET_MR_GONE:
        wr_text(&w, m->name, NET_NAME_MAX);
        wr_text(&w, m->veh, NET_VEH_MAX);
        wr_u16(&w, m->uid);
        wr_bytes(&w, m->upgrade, 8);
        wr_u16(&w, m->laps);
        break;
    case NET_MR_OPTS:
        wr_u8(&w, m->count);
        if (m->count > NET_MR_OPTS_MAX) w.bad = 1;
        for (k = 0; !w.bad && k < m->count; k++) wr_f32(&w, m->opt[k]);
        break;
    case NET_MR_SERVER:
        wr_u8(&w, m->pw_on);
        wr_bytes(&w, m->pw_salt, 16);
        wr_bytes(&w, m->pw_key, 32);
        wr_text(&w, m->admin_pw, NET_TEXT_MAX);
        wr_text(&w, m->super_pw, NET_TEXT_MAX);
        wr_u16(&w, m->hold);
        break;
    case NET_MR_ADMKEY:
        if (m->admin < 1 || m->admin > 2) w.bad = 1;
        wr_u8(&w, m->admin);
        wr_bytes(&w, m->pkey, 32);
        wr_text(&w, m->name, NET_NAME_MAX);
        break;
    default: w.bad = 1; break;
    }
    return wr_end(&w);
}

/* ---- the favourites' file (bookmarks.xml, sub_535520): a reader of a local file, bounded and fuzzed as the messages ---- */

/* The first place of needle (k bytes) in [p, e), 0 none. */
static const char *find_in(const char *p, const char *e, const char *needle, size_t k) {
    for (; p && e - p >= (ptrdiff_t)k; p++) {
        if (memcmp(p, needle, k) == 0) return p;
    }
    return 0;
}

/* "<tag>text</tag>" inside [p, e): the text, the XML's five entities read back, at most cap - 1 bytes (longer: cut), a
   control character refusing the tag. 1 found. */
static int xml_tag(const char *p, const char *e, const char *tag, char *out, size_t cap) {
    static const struct {
        const char *ent;
        char c;
    } k_ent[5] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
    char open[24], close[24];
    const char *a, *b;
    size_t n = 0, lo, lc;
    out[0] = 0;
    lo = (size_t)snprintf(open, sizeof(open), "<%s>", tag);
    lc = (size_t)snprintf(close, sizeof(close), "</%s>", tag);
    a = find_in(p, e, open, lo);
    if (!a) return 0;
    a += lo;
    b = find_in(a, e, close, lc);
    if (!b) return 0;
    while (a < b) {
        int k, hit = 0;
        char c = *a;
        for (k = 0; k < 5 && c == '&'; k++) {
            size_t l = strlen(k_ent[k].ent);
            if ((size_t)(b - a) >= l && memcmp(a, k_ent[k].ent, l) == 0) {
                c = k_ent[k].c;
                a += l;
                hit = 1;
                break;
            }
        }
        if (!hit) {
            if ((unsigned char)c < 32 || c == 127) return 0;
            a++;
        }
        if (n + 1 < cap) out[n++] = c;
    }
    out[n] = 0;
    return 1;
}

int net_read_bookmarks(const char *text, int n, NetBookmark *out, int cap) {
    const char *p = text, *e = text ? text + (n > 0 ? n : 0) : 0, *b;
    int count = 0;
    if (!text || n <= 0 || n > 65536) return 0;
    while (count < cap && (b = find_in(p, e, "<bookmark>", 10)) != 0) {
        const char *end = find_in(b, e, "</bookmark>", 11);
        char val[16];
        NetBookmark *m = &out[count];
        long port;
        if (!end) break;
        memset(m, 0, sizeof(*m));
        if (xml_tag(b, end, "name", m->name, sizeof(m->name)) && m->name[0] && xml_tag(b, end, "ip", m->ip, sizeof(m->ip)) && m->ip[0] &&
            xml_tag(b, end, "port", val, sizeof(val)) && (port = strtol(val, 0, 10)) >= 1 && port <= 65535) {
            xml_tag(b, end, "comment", m->comment, sizeof(m->comment));
            m->port = (int)port;
            count++;
        }
        p = end + 11;
    }
    return count;
}
