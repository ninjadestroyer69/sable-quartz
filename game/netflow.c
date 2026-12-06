/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netflow.h"

#include <stdlib.h>
#include <string.h>

/* The downloads' own flow (netflow.h). */

#define RING NET_FLOW_RING
#define TARGET_FREE 0.060f  /* s of added delay: the download box, the menus */
#define TARGET_QUIET 0.015f /* s: a race runs on either machine */
#define CWND_FIRST 10.0     /* segments (RFC 6928's initial window) */
#define CWND_MIN 2.0

int netflow_tx_open(NetFlowTx *t, double now) {
    memset(t, 0, sizeof(*t));
    t->seg = calloc(RING, sizeof(NetFlowSeg));
    t->data = malloc((size_t)RING * NET_FD_CHUNK);
    if (!t->seg || !t->data) {
        netflow_tx_close(t);
        return 0;
    }
    t->cwnd = CWND_FIRST;
    t->ssthresh = 1.0e9;
    t->rwnd = RING;
    t->target = TARGET_FREE;
    t->t0 = now;
    t->tok_t = now;
    t->m.hist_t = now;
    return 1;
}

void netflow_tx_carry(NetFlowTx *t, const NetFlowTx *from) {
    if (!from || from->m.srtt <= 0) return;
    t->cwnd = from->cwnd;
    t->ssthresh = from->ssthresh;
    /* (the round trip, the base delay and the losses' share; the current delay begins again) */
    t->m = from->m;
    t->m.cur_k = t->m.cur_n = 0;
    t->m.qdelay = 0;
}

void netflow_tx_close(NetFlowTx *t) {
    free(t->seg);
    free(t->data);
    memset(t, 0, sizeof(*t));
}

void netflow_tx_mode(NetFlowTx *t, double rate, int quiet) {
    t->rate = rate > 0 ? rate : 0;
    t->quiet = quiet != 0;
    t->target = quiet ? TARGET_QUIET : TARGET_FREE;
}

uint32_t netflow_tx_stamp(const NetFlowTx *t, double now) {
    double ms = (now - t->t0) * 1000.0;
    return ms > 0 ? (uint32_t)ms : 0;
}

const uint8_t *netflow_tx_bytes(const NetFlowTx *t, const NetFlowSeg *s) {
    return t->data + (size_t)(s - t->seg) * NET_FD_CHUNK;
}

NetFlowSeg *netflow_tx_lost(NetFlowTx *t) {
    uint32_t s;
    if (t->lost_n <= 0) return 0;
    for (s = t->base; s != t->next; s++) {
        NetFlowSeg *g = &t->seg[s % RING];
        if (g->seq == s && g->state == NF_LOST) return g;
    }
    t->lost_n = 0;
    return 0;
}

NetFlowSeg *netflow_tx_reserve(NetFlowTx *t, uint8_t **data) {
    uint32_t room = (uint32_t)(t->rwnd < RING ? t->rwnd : RING);
    NetFlowSeg *g;
    if (t->next - t->base >= room) return 0;
    g = &t->seg[t->next % RING];
    if (g->state != NF_FREE && g->state != NF_ACKED) return 0;
    memset(g, 0, sizeof(*g));
    g->seq = t->next;
    g->state = NF_FREE;
    if (data) *data = t->data + (size_t)(t->next % RING) * NET_FD_CHUNK;
    return g;
}

void netflow_tx_paced(NetFlowTx *t, int on) {
    t->paced = on;
}

int netflow_tx_may(NetFlowTx *t, double now, int bytes) {
    double w = t->cwnd < CWND_MIN ? CWND_MIN : t->cwnd;
    if ((double)t->out_n + 1.0 > w) return 0;
    if (t->paced && t->pace > 0) {
        /* the pace's bucket: 2 ms of it at most (16 segments at least) */
        double dt = now - t->pace_t, cap = t->pace * 0.002;
        if (cap < 16.0 * NET_FD_CHUNK) cap = 16.0 * NET_FD_CHUNK;
        if (dt > 0) t->pace_tok += t->pace * dt;
        t->pace_t = now;
        if (t->pace_tok > cap) t->pace_tok = cap;
        if (t->pace_tok < (double)bytes) return 0;
        t->pace_tok -= (double)bytes;
    }
    if (t->rate > 0) {
        double dt = now - t->tok_t, cap = t->rate * 0.05;
        if (cap < 2.0 * NET_FD_CHUNK) cap = 2.0 * NET_FD_CHUNK;
        if (dt > 0) t->tokens += t->rate * dt;
        t->tok_t = now;
        if (t->tokens > cap) t->tokens = cap;
        if (t->tokens < (double)bytes) return 0;
        t->tokens -= (double)bytes;
    }
    return 1;
}

void netflow_tx_sent(NetFlowTx *t, NetFlowSeg *s, double now) {
    if (s->state == NF_FREE && s->seq == t->next) t->next++;
    else if (s->state == NF_LOST) {
        t->lost_n--;
        t->resent_n++;
    } else if (s->state == NF_OUT) {
        t->out_n--;
    }
    s->state = NF_OUT;
    s->sent = now;
    s->xmit = ++t->xmit;
    if (s->tries < 255) s->tries++;
    t->out_n++;
    t->sent_n++;
}

float netflow_tx_rto(const NetFlowTx *t) {
    float r = t->m.srtt > 0 ? t->m.srtt + 4.0f * t->m.rttvar : 0.5f;
    if (r < 0.2f) r = 0.2f;
    if (r > 3.0f) r = 3.0f;
    return r;
}

int netflow_tx_idle(const NetFlowTx *t) {
    return t->base == t->next;
}

/* A loss's reduction: by half for congestion (the queue had risen past half the target, or more than a tenth lost), else
   by twice the share lost, 3 % to 20 %. */
static double loss_factor(const NetFlowMeter *m, float target) {
    double f = 1.0 - 2.0 * m->loss_share;
    if (f > 0.97) f = 0.97;
    if (f < 0.8) f = 0.8;
    return m->qdelay > target * 0.5f || m->loss_share > 0.1 ? 0.5 : f;
}

/* The room left below the target, -1 .. 1 (LEDBAT's off_target over the target). */
static double room(const NetFlowMeter *m, float target) {
    double off = (target - m->qdelay) / target;
    return off > 1.0 ? 1.0 : off < -1.0 ? -1.0 : off;
}

/* A reduction of the window (once per round trip: until the segments sent before it are acknowledged). */
static void reduce(NetFlowTx *t, double factor) {
    t->cwnd *= factor;
    if (t->cwnd < CWND_MIN) t->cwnd = CWND_MIN;
    t->ssthresh = t->cwnd;
    t->reducing = 1;
    t->recover = t->next;
}

static void acked(NetFlowTx *t, NetFlowSeg *g, int *n, uint64_t *bytes, uint32_t *high) {
    if (g->state == NF_OUT) t->out_n--;
    else if (g->state == NF_LOST) t->lost_n--;
    else return;
    g->state = NF_ACKED;
    (*n)++;
    *bytes += g->len;
    if (g->xmit > *high) *high = g->xmit;
}

/* The round trip measured (for the downloads: the newest segment's stamp echoed, less the receiver's hold): RFC 6298's
   smoothed values; the current delay the least of the last NET_FLOW_CUR (the frames' quantization filtered), the base
   delay the least of two minutes (LEDBAT's), the queue their difference. */
void netflow_meter_rtt(NetFlowMeter *m, float s, double now) {
    int k;
    float cur, base = 0;
    if (m->srtt <= 0) {
        m->srtt = s;
        m->rttvar = s * 0.5f;
    } else {
        float e = m->srtt > s ? m->srtt - s : s - m->srtt;
        m->rttvar = 0.75f * m->rttvar + 0.25f * e;
        m->srtt = 0.875f * m->srtt + 0.125f * s;
    }
    m->cur[m->cur_k] = s;
    m->cur_k = (m->cur_k + 1) % NET_FLOW_CUR;
    if (m->cur_n < NET_FLOW_CUR) m->cur_n++;
    cur = m->cur[0];
    for (k = 1; k < m->cur_n; k++)
        if (m->cur[k] < cur) cur = m->cur[k];
    if (m->hist_t <= 0) m->hist_t = now;
    if (now - m->hist_t > 10.0) {
        m->hist_k = (m->hist_k + 1) % NET_FLOW_HIST;
        m->hist[m->hist_k] = s;
        m->hist_t = now;
    } else if (m->hist[m->hist_k] <= 0 || s < m->hist[m->hist_k]) {
        m->hist[m->hist_k] = s;
    }
    for (k = 0; k < NET_FLOW_HIST; k++)
        if (m->hist[k] > 0 && (base <= 0 || m->hist[k] < base)) base = m->hist[k];
    m->qdelay = cur > base ? cur - base : 0;
}

/* The losses' share, smoothed over about 64. */
void netflow_meter_loss(NetFlowMeter *m, int got, int lost) {
    if (got + lost > 0) {
        double w = (double)(got + lost) / 64.0;
        m->loss_share += (w > 1.0 ? 1.0 : w) * ((double)lost / (double)(got + lost) - m->loss_share);
    }
}

int netflow_tx_ack(NetFlowTx *t, const NetFack *a, double now) {
    int n = 0, lost = 0, i;
    uint64_t bytes = 0;
    uint32_t high = 0, s, end;
    /* (a cum before base is an old acknowledgement, whose map may still tell something; past next it is refused) */
    if ((int32_t)(a->cum - t->next) > 0) return -1;
    t->rwnd = a->window;
    /* Everything before cum, then the map after it. */
    end = (int32_t)(a->cum - t->base) > 0 ? a->cum : t->base;
    for (s = t->base; s != end; s++) {
        NetFlowSeg *g = &t->seg[s % RING];
        if (g->seq == s) acked(t, g, &n, &bytes, &high);
    }
    /* (the highest segment this acknowledgement says received: only the holes below it may be losses; the runs past the
       FACK's NET_FACK_RANGES are not said, and a segment there is no loss) */
    if ((int32_t)(a->cum - 1 - t->high_said) > 0 || !t->said) t->high_said = a->cum - 1, t->said = 1;
    for (i = 0; i < a->nranges; i++) {
        uint32_t j, last = a->cum + a->ranges[i].start + a->ranges[i].len;
        if ((int32_t)(last - t->high_said) > 0) t->high_said = last;
        for (j = 0; j < a->ranges[i].len; j++) {
            s = a->cum + 1u + a->ranges[i].start + j;
            if ((int32_t)(s - t->base) < 0) continue;
            if ((int32_t)(s - t->next) >= 0) break;
            if (t->seg[s % RING].seq == s) acked(t, &t->seg[s % RING], &n, &bytes, &high);
        }
    }
    while (t->base != t->next && t->seg[t->base % RING].state == NF_ACKED) {
        t->seg[t->base % RING].state = NF_FREE;
        t->base++;
    }
    if (high > t->xmit_acked) t->xmit_acked = high;
    {
        double s_rtt = now - t->t0 - (double)a->echo / 1000.0 - (double)a->hold / 1000.0;
        if (a->echo && s_rtt >= 0 && s_rtt < 10.0 && (double)a->echo / 1000.0 <= now - t->t0 + 0.001) netflow_meter_rtt(&t->m, (float)s_rtt, now);
    }
    /* A segment in flight that three later sendings overtook is lost (the receiver has them, not it). */
    if (n > 0) {
        for (s = t->base; s != t->next; s++) {
            NetFlowSeg *g = &t->seg[s % RING];
            if ((int32_t)(s - t->high_said) >= 0) break;
            if (g->seq == s && g->state == NF_OUT && g->xmit + 3 <= t->xmit_acked) {
                g->state = NF_LOST;
                t->out_n--;
                t->lost_n++;
                lost++;
            }
        }
    }
    /* The losses' share, smoothed over about 64 segments. */
    netflow_meter_loss(&t->m, n, lost);
    if (t->reducing && (int32_t)(t->base - t->recover) >= 0) t->reducing = 0;
    if (lost && !t->reducing) {
        /* Congestion (the queue had risen, or more than a tenth lost: a full queue or a policer) halves the window; a loss
           with no queue (a line's random loss) takes off twice the share lost (3 % at least, 20 % at most). */
        reduce(t, loss_factor(&t->m, t->target));
        t->losses++;
    } else if (n > 0) {
        if (t->cwnd < t->ssthresh) {
            t->cwnd += n;
            if (t->m.qdelay > t->target * 0.5f) t->ssthresh = t->cwnd;
        } else {
            double gain = t->cwnd / 4.0 > 1.0 ? t->cwnd / 4.0 : 1.0;
            t->cwnd += gain * room(&t->m, t->target) * (double)n / t->cwnd;
        }
        if (t->m.qdelay > t->target * 2.0f && !t->reducing) reduce(t, 0.85);
    }
    if (t->cwnd < CWND_MIN) t->cwnd = CWND_MIN;
    if (t->cwnd > RING) t->cwnd = RING;
    t->acked_bytes += bytes;
    /* The pace (a sender that sends between frames, netflow_tx_paced): the window over the round trip, a quarter more
       while it grows (the queue stays the target's), the segments spread instead of a frame's burst. */
    if (t->m.srtt > 0) t->pace = t->cwnd * (double)NET_FD_CHUNK / (double)t->m.srtt * (t->cwnd < t->ssthresh ? 2.0 : 1.25);
    return n;
}

void netflow_tx_timers(NetFlowTx *t, double now) {
    float rto = netflow_tx_rto(t);
    uint32_t s;
    int late = 0;
    for (s = t->base; s != t->next; s++) {
        NetFlowSeg *g = &t->seg[s % RING];
        if (g->seq != s || g->state != NF_OUT) continue;
        if (now - g->sent > rto * (float)(1 << (g->tries > 4 ? 3 : g->tries - 1))) {
            g->state = NF_LOST;
            t->out_n--;
            t->lost_n++;
            late++;
        }
    }
    if (late && !t->reducing) {
        reduce(t, 0.5);
        t->timeouts++;
    }
}

/* ---- the receiver ---- */

int netflow_rx_open(NetFlowRx *r) {
    memset(r, 0, sizeof(*r));
    r->slot = calloc(RING, sizeof(NetFlowSlot));
    r->data = malloc((size_t)RING * NET_FD_CHUNK);
    if (!r->slot || !r->data) {
        netflow_rx_close(r);
        return 0;
    }
    return 1;
}

void netflow_rx_close(NetFlowRx *r) {
    free(r->slot);
    free(r->data);
    memset(r, 0, sizeof(*r));
}

void netflow_rx_reset(NetFlowRx *r) {
    if (r->slot) memset(r->slot, 0, sizeof(NetFlowSlot) * RING);
    r->cum = r->high = 0;
    r->stamp = 0;
    r->stamp_t = 0;
    r->fresh = 0;
    r->ack_t = 0;
}

int netflow_rx_put(NetFlowRx *r, const NetFdata *d, double now) {
    NetFlowSlot *s;
    if (!r->slot) return 0;
    /* (an old one too is acknowledged again: the sender's acknowledgement may have been lost) */
    r->fresh++;
    r->stamp = d->stamp;
    r->stamp_t = now;
    if ((int32_t)(d->seq - r->cum) < 0) {
        r->dups++;
        return 0;
    }
    if (d->seq - r->cum >= RING || d->len == 0 || d->len > NET_FD_CHUNK) {
        r->outside++;
        return 0;
    }
    s = &r->slot[d->seq % RING];
    if (s->on) {
        r->dups++;
        return 0;
    }
    s->on = 1;
    s->item = d->item;
    s->file = d->file;
    s->offset = d->offset;
    s->len = d->len;
    memcpy(r->data + (size_t)(d->seq % RING) * NET_FD_CHUNK, d->data, d->len);
    if ((int32_t)(d->seq + 1 - r->high) > 0) r->high = d->seq + 1;
    r->got++;
    return 1;
}

int netflow_rx_take(NetFlowRx *r, NetFlowSlot *out, const uint8_t **data) {
    uint32_t k;
    if (!r->slot) return 0;
    k = r->cum % RING;
    if (!r->slot[k].on) return 0;
    *out = r->slot[k];
    *data = r->data + (size_t)k * NET_FD_CHUNK;
    r->slot[k].on = 0;
    r->cum++;
    if ((int32_t)(r->high - r->cum) < 0) r->high = r->cum;
    return 1;
}

void netflow_rx_ack(NetFlowRx *r, NetFack *out, double now, int racing) {
    uint32_t n = r->high - r->cum > 1 ? r->high - r->cum - 1 : 0, i;
    double hold = (now - r->stamp_t) * 1000.0;
    out->stream = 0;
    out->cum = r->cum;
    out->window = RING;
    out->flags = racing ? NET_FACK_RACING : 0;
    out->echo = r->stamp;
    out->hold = (uint16_t)(hold < 0 ? 0 : hold > 60000.0 ? 60000 : hold);
    out->nranges = 0;
    if (n > RING - 1) n = RING - 1;
    /* the runs of segments received after cum, the first NET_FACK_RANGES (the oldest gaps matter first) */
    for (i = 0; i < n && r->slot && out->nranges < NET_FACK_RANGES;) {
        uint32_t j;
        if (!r->slot[(r->cum + 1 + i) % RING].on) {
            i++;
            continue;
        }
        for (j = i; j < n && r->slot[(r->cum + 1 + j) % RING].on; j++) {
        }
        out->ranges[out->nranges].start = i;
        out->ranges[out->nranges].len = (uint16_t)(j - i);
        out->nranges++;
        i = j;
    }
    r->fresh = 0;
    r->ack_t = now;
}

/* ---- the session's own rate (netflow.h, NetFlowRate) ---- */

void netflow_rate_init(NetFlowRate *r, double top, double floor, double now) {
    memset(r, 0, sizeof(*r));
    r->top = top > 1.0 ? top : 1.0;
    r->floor = floor < r->top ? floor : r->top;
    r->bps = r->top;
    r->least = r->top;
    r->t = r->cut_t = now;
    r->m.hist_t = now;
}

void netflow_rate_bounds(NetFlowRate *r, double top, double floor) {
    int at_top = r->bps >= r->top * 0.999;
    if (top < 1.0) top = 1.0;
    if (floor > top) floor = top;
    r->top = top;
    r->floor = floor;
    if (at_top || r->bps > top) r->bps = top;
    if (r->bps < floor) r->bps = floor;
}

double netflow_rate_frame(NetFlowRate *r, float rtt, unsigned got, unsigned lost, double now) {
    double dt = now - r->t, span;
    int dg, dl;
    if (!r->started) {
        r->started = 1;
        r->got0 = got;
        r->lost0 = lost;
        r->t = now;
        return r->bps;
    }
    dg = (int)(got - r->got0);
    dl = (int)(lost - r->lost0);
    r->got0 = got;
    r->lost0 = lost;
    r->t = now;
    if (dt < 0) dt = 0;
    if (dt > 0.25) dt = 0.25;
    if (rtt > 0) {
        int k;
        float least = 0, base = 0;
        netflow_meter_rtt(&r->m, rtt, now);
        if (now - r->win_t >= 0.5) {
            for (k = NET_FLOW_RATE_WIN - 1; k > 0; k--) r->win[k] = r->win[k - 1];
            r->win[0] = rtt;
            r->win_t = now;
        } else if (r->win[0] <= 0 || rtt < r->win[0]) {
            r->win[0] = rtt;
        }
        for (k = 0; k < NET_FLOW_RATE_WIN; k++)
            if (r->win[k] > 0 && (least <= 0 || r->win[k] < least)) least = r->win[k];
        for (k = 0; k < NET_FLOW_HIST; k++)
            if (r->m.hist[k] > 0 && (base <= 0 || r->m.hist[k] < base)) base = r->m.hist[k];
        r->queue = least > base ? least - base : 0;
    }
    if (dg < 0 || dl < 0) dg = dl = 0;
    netflow_meter_loss(&r->m, dg, dl);
    r->losses += (unsigned)dl;
    /* one reduction a round trip (a tenth of a second at least: the frames' and the acknowledgements' pace), the room
       below the target taken in between */
    span = r->m.srtt > 0.1f ? r->m.srtt : 0.1;
    if (now - r->cut_t >= span) {
        double off = (NET_FLOW_RATE_TARGET - r->queue) / NET_FLOW_RATE_TARGET;
        if (dl > 0 && (r->queue > NET_FLOW_RATE_TARGET || r->m.loss_share > 0.1)) {
            r->bps *= r->m.loss_share > 0.1 ? 0.5 : 0.75;
            r->cut_t = now;
            r->cuts++;
        } else if (r->queue > NET_FLOW_RATE_TARGET * 2.0f) {
            r->bps *= 0.85;
            r->cut_t = now;
            r->cuts++;
        } else {
            r->bps += (off > 1.0 ? 1.0 : off < -1.0 ? -1.0 : off) * 0.1 * r->top * dt;
        }
    }
    if (r->bps > r->top) r->bps = r->top;
    if (r->bps < r->floor) r->bps = r->floor;
    if (r->bps < r->least) r->least = r->bps;
    return r->bps;
}
