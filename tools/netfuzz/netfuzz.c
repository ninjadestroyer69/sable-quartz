/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The multiplayer's fuzz targets (docs/MULTIPLAYER.md, "Security for this step"): every reader of the port's protocol
   (game/netproto.c: the messages, the events' payloads, the favourites' file), the reliable layer (game/netrel.c), the
   hashes' published vectors (game/nethash.c), and step 4's: the DHT's messages (game/netdht.c, a node fed as it is on
   the network) and the router's answers (game/netgate.c: SSDP, HTTP, the device's XML, SOAP, NAT-PMP, PCP); protocol
   22's: a server's archive's central directory alone (game/netzip.c netzip_dir).

   Two ways to run it (tools/netfuzz/build.py builds both):
   - with libFuzzer (clang -fsanitize=fuzzer,address,undefined; Linux CI): LLVMFuzzerTestOneInput below;
   - standalone (zig cc -fsanitize=undefined, any machine): "netfuzz selftest" checks the vectors and that every
     message read back equals what was written; "netfuzz run SECONDS [SEED]" feeds the targets random and mutated
     datagrams (valid messages with bits flipped, bytes changed, cut short, lengthened, length fields at their limits)
     for that long. Each input is copied to the very end of a page whose next page cannot be read (VirtualAlloc /
     mmap), so that a read one byte past the input stops the run, as AddressSanitizer would on the heap.
   A run ends with the count of inputs per target and how many each reader accepted. Exit code 0: no fault. */

#include "netaddr.h"
#include "netdht.h"
#include "netgate.h"
#include "netproto.h"
#include "netrel.h"
#include "nethash.h"
#include "netauth.h"
#include "netflow.h"
#include "netcheat.h"
#include "netrpwin.h"
#include "netsvm.h"
#include "netzip.h"
#include "third_party/monocypher/monocypher-ed25519.h"
#include "third_party/monocypher/monocypher.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

enum { T_HEADER, T_QUERY, T_INFO, T_HELLO, T_CHALLENGE, T_REFUSE, T_JOIN, T_SESSION, T_READY, T_VERIFY, T_CHECK, T_VEHICLE,
       T_CARS, T_EVENT, T_CHAT, T_CLOCK, T_BYE, T_EVENTS, T_REL, T_BOOK, T_FILES, T_NAT, T_DHT, T_SSDP, T_HTTP, T_DESC, T_SOAP,
       T_NATPMP, T_PCP, T_SVM, T_SVMTEXT, T_REFLECT, T_DHT6, T_DESC6, T_FDATA, T_FACK, T_FLOW, T_ITEM, T_MIGRATE, T_MREC, T_SEAL,
       T_CHEAT, T_RPASK, T_RPWIN, T_RPW, T_USED, T_ZIPDIR,
       T_COUNT };
static const char *const k_names[T_COUNT] = {"header", "query", "info", "hello", "challenge", "refuse", "join", "session",
                                             "ready", "verify", "check", "vehicle", "cars", "event", "chat", "clock", "bye",
                                             "event payloads", "reliable layer", "bookmarks.xml", "files (downloads)",
                                             "nat (step 4)", "dht (KRPC)", "router: SSDP", "router: HTTP", "router: XML",
                                             "router: SOAP", "router: NAT-PMP", "router: PCP", "svm (setup parts)",
                                             "svm text (a setup)", "dht reflection (rendezvous)", "dht IPv6 (KRPC, BEP 32)",
                                             "router: XML (IPv6 firewall)", "fdata (the downloads' flow)",
                                             "fack (the downloads' flow)", "the downloads' flow (sender and receiver)",
                                             "dht BEP 44 record (a player's)", "migrate (step 5)",
                                             "migrate: the server's state records (step 5)",
                                             "seal (a sealed command, step 5)",
                                             "the cheating checks (states and crossings)",
                                             "rpask (the re-simulation's ask)",
                                             "rpwin (a window's part or a refusal)",
                                             "the re-simulation's window (netrpwin.c, inflated)",
                                             "used (the cars in use, protocol 19)",
                                             "zipdir (a server's directory alone, protocol 22)",
};
static unsigned long g_runs[T_COUNT], g_ok[T_COUNT];

/* The input being read (its target first), written to netfuzz_crash.bin when an invariant breaks. */
static const uint8_t *g_cur;
static size_t g_cur_n;
static int g_cur_t;

/* Every accepted message must hold its bounds: what the session reads of it afterwards is checked here too. */
static void must(int cond, const char *what) {
    if (!cond) {
        FILE *f = fopen("netfuzz_crash.bin", "wb");
        fprintf(stderr, "netfuzz: invariant broken: %s (target %d, %u bytes, written to netfuzz_crash.bin)\n", what, g_cur_t,
                (unsigned)g_cur_n);
        if (f) {
            uint8_t t = (uint8_t)g_cur_t;
            fwrite(&t, 1, 1, f);
            if (g_cur_n) fwrite(g_cur, 1, g_cur_n, f);
            fclose(f);
        }
        abort();
    }
}

static void check_text(const char *s, int max) {
    must(net_text_ok(s, max), "a text accepted out of its bounds");
}

/* The cheating checks' world for the fuzzing (netcheat.h): its answers from the input's first byte. */
static int fz_place(void *ctx, const float p[3]) {
    (void)p;
    return (*(const uint8_t *)ctx >> 2) & 1;
}
static int fz_ground(void *ctx, const float p[3], float *h) {
    if ((*(const uint8_t *)ctx >> 3) & 1) return 0;
    *h = p[1];
    return 1;
}
static int fz_along(void *ctx, const float p[3], int *hint, float *along) {
    if ((*(const uint8_t *)ctx >> 4) & 1) return 0;
    *hint = (*hint + 1) & 1023;
    *along = fmodf(fabsf(p[0]), 2418.0f);
    return 1;
}

/* The checks' input: its first byte the world's, then records of NC_REC bytes: an operation (0 a state, 1 a crossing, 2
   the watch forgotten), the wall clock's, the session clock's and the stamp's steps (1/200 s; the stamp's signed), the
   position and the velocity as received (six floats' bits: not finite, huge, anything). */
#define NC_REC 28
/* The re-simulation's window (netrpwin.h) as the server reads it once inflated: every count and number within its
   bounds, and what it wrote back reads again the same. */
static int fuzz_rpw(const uint8_t *p, int nn) {
    static uint8_t back[RPW_RAW_MAX];
    RpWindow w, w2;
    size_t m;
    int k, i;
    if (!rpw_read(p, (size_t)nn, &w)) return 0;
    must(w.nkeys >= 0 && w.nkeys <= RPW_KEYS_MAX && w.nports >= 0 && w.nports <= RPW_PORTS_MAX && w.nsettings >= 0 &&
         w.nsettings <= RPW_SETTINGS_MAX, "rpw: counts");
    must(w.state && w.state_bytes > 0 && w.state_bytes <= RPW_STATE_MAX, "rpw: state");
    must(w.call && w.calls >= RPW_CALLS_MIN && w.calls <= RPW_CALLS_MAX, "rpw: calls");
    for (k = 0; k < w.nkeys; k++) must(isfinite(w.keys[k]) || isnan(w.keys[k]), "rpw: key"); /* NaN: the key missing */
    for (k = 0; k < w.nports; k++) must(isfinite(w.ports[k]), "rpw: choice");
    for (k = 0; k < 3; k++) must(isfinite(w.end_pos[k]), "rpw: end");
    for (i = 0; i < w.calls; i++) {
        const RpwCall *c = &w.call[i];
        must(c->passes >= 1 && c->passes <= RPW_PASSES_MAX && c->dt > 0 && c->dt <= 0.05f && isfinite(c->clock1), "rpw: call");
        must(rpw_env_ok(&c->env), "rpw: environment");
        for (k = 0; k < c->passes; k++) {
            const RpwPass *q = &c->pass[k];
            must(isfinite(q->steer) && isfinite(q->throttle) && isfinite(q->brake) && isfinite(q->handbrake) && isfinite(q->clutch),
                 "rpw: commands");
        }
        for (k = 0; k < 3; k++) must(isfinite(c->wake_end[0][k]) && isfinite(c->wake_end[1][k]), "rpw: wake");
    }
    m = rpw_write(&w, back, sizeof(back));
    must(m > 0 && rpw_read(back, m, &w2), "rpw: written back");
    must(w2.calls == w.calls && w2.state_bytes == w.state_bytes && memcmp(w2.state, w.state, (size_t)w.state_bytes) == 0 &&
         w2.sig == w.sig && w2.end_hash == w.end_hash, "rpw: read again");
    rpw_free(&w2);
    rpw_free(&w);
    return 1;
}

static int fuzz_cheat(const uint8_t *p, int nn) {
    static NetCheatCar car;
    NetCheatWorld w;
    NetCheatReport r[4];
    uint8_t wb = nn > 0 ? p[0] : 0;
    double wall = 0, now = 0, stamp = 0;
    int at, k, reports = 0;
    netcheat_reset(&car);
    memset(&w, 0, sizeof(w));
    w.ctx = &wb;
    w.place = fz_place;
    w.ground = fz_ground;
    w.along = fz_along;
    w.top = (wb & 1) ? 0 : 80.0f;
    w.lap = (wb & 2) ? 0 : 2418.0f;
    w.rtt = (float)(wb >> 5) * 0.1f;
    for (at = 1; at + NC_REC <= nn; at += NC_REC) {
        const uint8_t *q = p + at;
        float f[6];
        int op = q[0] % 3, moved = -1, got;
        wall += q[1] / 200.0;
        now += q[2] / 200.0;
        stamp += (int8_t)q[3] / 200.0;
        memcpy(f, q + 4, sizeof(f));
        if (op == 0) {
            got = netcheat_state(&car, &w, wall, now, stamp, f, f + 3, q[2] & 1u, r, 4, &moved);
            must(got >= 0 && got <= 4 && (moved == 0 || moved == 1), "cheat: reports or move");
            for (k = 0; k < got; k++) {
                char text[256];
                int m = netcheat_text(&r[k], 0, text, sizeof(text));
                must(r[k].kind > 0 && r[k].kind < NETCHEAT_KINDS && m > 0 && strlen(text) < sizeof(text), "cheat: report");
                reports++;
            }
        } else if (op == 1) {
            netcheat_cross(&car, q[4] % 4, stamp + (int8_t)q[5] / 50.0);
        } else {
            netcheat_reset(&car);
        }
        must(car.x_n >= 0 && car.x_n <= NETCHEAT_XQ && car.r_n >= 0 && car.r_n <= NETCHEAT_RING && car.r_head >= 0 &&
                 car.r_head < NETCHEAT_RING, "cheat: its rings");
    }
    return reports >= 0;
}

static void check_si(const NetServerInfo *s) {
    int k;
    check_text(s->name, NET_GAME_MAX);
    check_text(s->rfm, NET_RFM_MAX);
    check_text(s->track, NET_TRACK_MAX);
    check_text(s->build, NET_BUILD_MAX);
    must(s->session <= 7 && s->phase <= 8 && s->players <= s->max_players && s->max_players <= 104, "server info");
    for (k = 0; k < NET_AIDS; k++) must(s->aids[k] <= 3, "aids");
    must(s->ses_n >= 1 && s->ses_n <= NET_SESSIONS && s->rule_n <= NET_RULES, "server info's weekend");
    for (k = 0; k < s->ses_n; k++) must(s->ses_kind[k] <= 7 && s->ses_laps[k] <= 1500, "server info's session");
}

/* The downloads' flow's script (netflow.h): a sender and a receiver, the input as operations: segments sent, delivered
   (all, every second one, in reverse), the receiver's acknowledgements to the sender, an acknowledgement made of the
   input's bytes, time passing. The windows' counts and the order of what the receiver gives stay true whatever comes. */
static void flow_script(const uint8_t *d, size_t n) {
    static NetFlowTx tx;
    static NetFlowRx rx;
    static NetFdata q[64];
    static NetFack a;
    int qn = 0, k;
    double now = 1.0;
    size_t i = 0;
    uint32_t taken = 0;
    if (!netflow_tx_open(&tx, now) || !netflow_rx_open(&rx)) return;
    while (i < n) {
        unsigned op = d[i++];
        now += 0.002 * (op >> 4);
        switch (op & 7) {
        case 0: /* the sender sends what its window takes (new or lost), up to the queue */
            netflow_tx_timers(&tx, now);
            while (qn < 64) {
                NetFlowSeg *g = netflow_tx_lost(&tx);
                uint8_t *buf;
                if (!g) {
                    g = netflow_tx_reserve(&tx, &buf);
                    if (!g) break;
                    g->len = (uint16_t)(1 + (op >> 3) % NET_FD_CHUNK);
                    g->offset = g->seq;
                    memset(buf, (int)(g->seq & 255), g->len);
                }
                if (!netflow_tx_may(&tx, now, g->len)) break;
                netflow_tx_sent(&tx, g, now);
                q[qn].seq = g->seq, q[qn].len = g->len, q[qn].offset = g->offset, q[qn].stamp = netflow_tx_stamp(&tx, now);
                memcpy(q[qn].data, netflow_tx_bytes(&tx, g), g->len);
                qn++;
            }
            break;
        case 1: /* the queue delivered: all, every second one, or backwards */
            for (k = 0; k < qn; k++) {
                int j = (op & 8) ? qn - 1 - k : k;
                if ((op & 16) && (k & 1)) continue;
                netflow_rx_put(&rx, &q[j], now);
            }
            qn = 0;
            break;
        case 2: { /* the receiver gives what is in order */
            NetFlowSlot sl;
            const uint8_t *b;
            while (netflow_rx_take(&rx, &sl, &b)) {
                must(sl.len >= 1 && sl.len <= NET_FD_CHUNK && sl.offset == taken && b[0] == (uint8_t)(taken & 255), "flow order");
                taken++;
            }
            break;
        }
        case 3: /* the receiver's acknowledgement to the sender */
            netflow_rx_ack(&rx, &a, now, (int)(op >> 7));
            must(a.nranges <= NET_FACK_RANGES && a.cum == rx.cum, "flow ack");
            netflow_tx_ack(&tx, &a, now);
            break;
        default: { /* an acknowledgement made of the next bytes (read by its reader first) */
            int l = i < n ? d[i++] : 0;
            uint8_t buf[NET_PAYLOAD];
            if ((size_t)l > n - i) l = (int)(n - i);
            memset(buf, 0, sizeof(buf));
            memcpy(buf, d + i, (size_t)l);
            i += (size_t)l;
            if (net_read_fack(buf, l, &a)) netflow_tx_ack(&tx, &a, now);
            break;
        }
        }
        must(tx.out_n >= 0 && tx.lost_n >= 0 && tx.next - tx.base <= NET_FLOW_RING, "flow sender counts");
        must(tx.cwnd >= 2.0 && tx.cwnd <= NET_FLOW_RING, "flow window");
        must((int32_t)(rx.high - rx.cum) >= 0 && rx.high - rx.cum <= NET_FLOW_RING, "flow receiver");
    }
    netflow_tx_close(&tx);
    netflow_rx_close(&rx);
}

/* One reliable layer's script: the input as operations on two connections (A, B); A's measures drive the modern
   network's rate (netflow.h, NetFlowRate), which stays within its bounds. */
static void rel_script(const uint8_t *d, size_t n) {
    static NetConn a, b;
    static NetFlowRate rate;
    uint8_t dg[NET_MTU], out[NET_PAYLOAD];
    double now = 0, bps;
    size_t i = 0;
    int type, len, k;
    unsigned sent_a = 0;
    netrel_init(&a, 0);
    netrel_init(&b, 0);
    netflow_rate_init(&rate, 6000.0, 1254.0, 0);
    while (i < n) {
        unsigned op = d[i++];
        now += 0.001 * (op >> 4);
        switch (op & 7) {
        case 0: { /* A queues a reliable message of the next bytes */
            int l = i < n ? d[i++] : 0;
            if ((size_t)l > n - i) l = (int)(n - i);
            netrel_queue(&a, 1 + (int)(op >> 3) % (NET_TYPES - 1), d + i, l);
            i += (size_t)l;
            break;
        }
        case 1: /* A's due datagrams go to B (all, or every second one) */
            for (k = 0; (len = netrel_due(&a, now, 1, dg)) > 0 && k < 64; k++) {
                NetHeader h;
                if ((op & 8) && (k & 1)) continue;
                if (net_header_read(dg, len, &h) == NET_HEADER) netrel_receive(&b, &h, dg + NET_HEADER, now);
            }
            break;
        case 2: /* B takes what is in order */
            while (netrel_take(&b, &type, out, &len)) must(len >= 0 && len <= NET_PAYLOAD && type > 0 && type < NET_TYPES, "take");
            break;
        case 3: { /* B acknowledges to A with an empty datagram */
            NetHeader h;
            len = netrel_pack(&b, now, 1, NET_NONE, 0, 0, dg);
            if (net_header_read(dg, len, &h) == NET_HEADER) netrel_receive(&a, &h, 0, now);
            break;
        }
        default: { /* a datagram made of the next bytes, read as received by A or B */
            NetHeader h;
            int l = i < n ? d[i++] : 0, off;
            uint8_t buf[NET_MTU];
            if ((size_t)l > n - i) l = (int)(n - i);
            memset(buf, 0, sizeof(buf));
            buf[0] = NET_MAGIC0, buf[1] = NET_MAGIC1, buf[2] = NET_MAGIC2, buf[3] = NET_MAGIC3;
            buf[4] = NET_PROTOCOL;
            if (l > NET_MTU - 4) l = NET_MTU - 4;
            memcpy(buf + 4, d + i, (size_t)l);
            i += (size_t)l;
            /* half the time with a consistent length field, so that the reliable layer sees it */
            if (op & 8) {
                int tot = NET_HEADER + (l > NET_HEADER - 4 ? l - (NET_HEADER - 4) : 0);
                buf[22] = (uint8_t)(tot - NET_HEADER), buf[23] = (uint8_t)((tot - NET_HEADER) >> 8);
                buf[4] = NET_PROTOCOL, buf[5] = 0;
                l = tot - 4;
            }
            off = net_header_read(buf, 4 + l, &h);
            if (off == NET_HEADER) netrel_receive((op & 16) ? &a : &b, &h, buf + NET_HEADER, now);
            break;
        }
        }
        must(netrel_pending(&a) <= NET_REL_WINDOW && netrel_pending(&b) <= NET_REL_WINDOW, "pending");
        sent_a += a.pkts_out, a.pkts_out = 0;
        must(a.dg_got + a.dg_lost <= sent_a, "fates");
        bps = netflow_rate_frame(&rate, netrel_take_rtt(&a), a.dg_got, a.dg_lost, now);
        must(bps >= rate.floor && bps <= rate.top && rate.queue >= 0 && rate.m.loss_share >= 0 && rate.m.loss_share <= 1.0, "rate");
    }
}

/* The DHT's target (step 4): one node of game/netdht.c kept across the inputs, its queries to the fuzz's address kept
   pending, an input read as a datagram from that address with its transaction number put back to the one last sent
   there (so that the answers' path is fuzzed, not only the queries'). */
static Dht *g_fdht, *g_fdht6;
static uint8_t g_ftid[2][4];
static int g_ftid_ok[2];
static double g_ft;
static const PlatAddr g_ffrom = {{203, 0, 113, 9}, 6881};
/* (an IPv6 node's address: a global one, 2a00:1450:4007:80b::200e) */
static const PlatAddr g_ffrom6 = {{0x2a, 0x00, 0x14, 0x50, 0x40, 0x07, 0x08, 0x0b, 0, 0, 0, 0, 0, 0, 0x20, 0x0e}, 6881, 1, 0};
static uint64_t g_frng = 88172645463325252ull;

static void fz_send(void *ctx, const PlatAddr *to, const uint8_t *d, int n) {
    int i, f = (int)(intptr_t)ctx;
    must(n > 0 && n <= 1400, "dht datagram size");
    must(na_public(to) && to->port != 0 && to->v6 == f, "dht sends to a refused address (or of the other family)");
    must(dht_bencode_check(d, n), "dht sends a message it would refuse");
    for (i = 0; i + 9 <= n; i++) {
        if (memcmp(d + i, "1:t4:", 5) == 0 && na_eq(to, f ? &g_ffrom6 : &g_ffrom)) {
            memcpy(g_ftid[f], d + i + 5, 4);
            g_ftid_ok[f] = 1;
            break;
        }
    }
}

/* BEP 42's test of the self-test: the transaction number of the last query sent. */
static uint8_t g_b42_tid[4];
static int g_b42_ok;
static void b42_send(void *ctx, const PlatAddr *to, const uint8_t *d, int n) {
    int i;
    (void)ctx, (void)to;
    for (i = 0; i + 9 <= n; i++) {
        if (memcmp(d + i, "1:t4:", 5) == 0) {
            memcpy(g_b42_tid, d + i + 5, 4);
            g_b42_ok = 1;
            break;
        }
    }
}

static int fz_random(void *out, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) {
        g_frng ^= g_frng << 13, g_frng ^= g_frng >> 7, g_frng ^= g_frng << 17;
        ((uint8_t *)out)[i] = (uint8_t)g_frng;
    }
    return 1;
}

/* The two nodes, IPv4's and IPv6's, siblings (BEP 32: "want", nodes6), as netfind.c runs them on one socket; f the one
   the input is fed to. */
static int fuzz_dht_f(const uint8_t *p, size_t n, int f) {
    static uint8_t buf[1500];
    static const uint8_t key[DHT_ID] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    static unsigned count;
    DhtStats a, b;
    Dht *d;
    const PlatAddr *from = f ? &g_ffrom6 : &g_ffrom;
    int i, ok;
    if (!g_fdht) {
        DhtIo io;
        memset(&io, 0, sizeof(io));
        io.send = fz_send;
        io.random = fz_random;
        g_fdht = dht_new(&io, 0);
        io.ctx = (void *)(intptr_t)1;
        io.v6 = 1;
        g_fdht6 = dht_new(&io, 0);
        dht_set_sibling(g_fdht, g_fdht6);
    }
    d = f ? g_fdht6 : g_fdht;
    if (n > sizeof(buf)) n = sizeof(buf);
    memcpy(buf, p, n);
    g_ft += 0.05;
    if ((count++ & 63) == 0) {
        dht_add_contact(d, from, g_ft);
        dht_search(d, key, (count & 64) != 0, 34297, (count & 128) != 0, g_ft);
    }
    dht_tick(g_fdht, g_ft);
    dht_tick(g_fdht6, g_ft);
    if (g_ftid_ok[f]) {
        for (i = 0; i + 9 <= (int)n; i++) {
            if (memcmp(buf + i, "1:t4:", 5) == 0) {
                memcpy(buf + i + 5, g_ftid[f], 4);
                break;
            }
        }
    }
    dht_stats(d, &a);
    dht_input(d, from, buf, (int)n, g_ft);
    dht_stats(d, &b);
    must(b.known <= 160 * DHT_K && b.searches <= DHT_SEARCHES && b.stored_keys <= 256, "dht tables");
    ok = b.refused == a.refused && b.in > a.in;
    ok |= dht_bencode_check(p, (int)n);
    {
        /* the other family's node too: never fed from an address of this one */
        DhtStats c;
        dht_stats(f ? g_fdht : g_fdht6, &c);
        must(c.known <= 160 * DHT_K && c.searches <= DHT_SEARCHES, "dht sibling's tables");
    }
    return ok;
}

static int fuzz_dht(const uint8_t *p, size_t n) {
    return fuzz_dht_f(p, n, 0);
}

/* BEP 44's vectors (the BEP's own: "12:Hello World!" at seq 1, with and without the salt "foobar") put into a node as the
   network would (a get for its token, then the put), given back by a get; a forged signature refused (206); SHA-1's
   FIPS vector. 1 when all hold. */
static uint8_t g_b44_last[1500];
static int g_b44_n;
static void seed_add(int t, const uint8_t *d, int n);
/* a player's record (netfind.c's): its IPv4 address, it hosts, protocol 12 */
static const char k_rec4[] = "d2:a46:\x01\x02\x03\x04\x1a\xe1" "1:hi1e1:pi12ee";
static void b44_send(void *ctx, const PlatAddr *to, const uint8_t *d, int n) {
    (void)ctx, (void)to;
    if (n > (int)sizeof(g_b44_last)) n = (int)sizeof(g_b44_last);
    memcpy(g_b44_last, d, (size_t)n);
    g_b44_n = n;
}

static void hex_in(const char *h, uint8_t *o, int n) {
    int i;
    for (i = 0; i < n; i++) {
        unsigned v = 0;
        sscanf(h + 2 * i, "%2x", &v);
        o[i] = (uint8_t)v;
    }
}

static int b44_put_get(Dht *d, const char *salt, const char *sighex, const char *targethex, int forge) {
    static const PlatAddr from = {{203, 0, 113, 5}, 6881};
    uint8_t q[600], k[32], sig[64], target[20], tok[8];
    int n, i, got = 0;
    hex_in("77ff84905a91936367c01360803104f92432fcd904a43511876df5cdf3e7e548", k, 32);
    hex_in(sighex, sig, 64);
    hex_in(targethex, target, 20);
    if (forge) sig[5] ^= 1;
    n = 0;
    memcpy(q + n, "d1:ad2:id20:", 12), n += 12;
    memset(q + n, 0x33, 20), n += 20;
    memcpy(q + n, "6:target20:", 11), n += 11;
    memcpy(q + n, target, 20), n += 20;
    memcpy(q + n, "e1:q3:get1:t2:aa1:y1:qe", 23), n += 23;
    seed_add(T_DHT, q, n);
    g_b44_n = 0;
    dht_input(d, &from, q, n, 1.0);
    for (i = 0; i + 17 <= g_b44_n; i++) {
        if (memcmp(g_b44_last + i, "5:token8:", 9) == 0) memcpy(tok, g_b44_last + i + 9, 8), got = 1;
    }
    if (!got) return 0;
    n = 0;
    memcpy(q + n, "d1:ad2:id20:", 12), n += 12;
    memset(q + n, 0x33, 20), n += 20;
    memcpy(q + n, "1:k32:", 6), n += 6;
    memcpy(q + n, k, 32), n += 32;
    if (salt) n += snprintf((char *)q + n, sizeof(q) - (size_t)n, "4:salt%d:%s", (int)strlen(salt), salt);
    memcpy(q + n, "3:seqi1e3:sig64:", 16), n += 16;
    memcpy(q + n, sig, 64), n += 64;
    memcpy(q + n, "5:token8:", 9), n += 9;
    memcpy(q + n, tok, 8), n += 8;
    memcpy(q + n, "1:v12:Hello World!e1:q3:put1:t2:bb1:y1:qe", 41), n += 41;
    seed_add(T_DHT, q, n);
    dht_input(d, &from, q, n, 1.1);
    n = 0;
    memcpy(q + n, "d1:ad2:id20:", 12), n += 12;
    memset(q + n, 0x33, 20), n += 20;
    memcpy(q + n, "6:target20:", 11), n += 11;
    memcpy(q + n, target, 20), n += 20;
    memcpy(q + n, "e1:q3:get1:t2:cc1:y1:qe", 23), n += 23;
    g_b44_n = 0;
    dht_input(d, &from, q, n, 1.2);
    for (i = 0; i + 18 <= g_b44_n; i++) {
        if (memcmp(g_b44_last + i, "1:v12:Hello World!", 18) == 0) return 1;
    }
    return 0;
}

static int bep44_vectors(void) {
    static const char v1[] = "305ac8aeb6c9c151fa120f120ea2cfb923564e11552d06a5d856091e5e853cff1260d3f39e4999684aa92eb73ffd136e6f4f3ecbfda0ce53a1608ecd7ae21f01";
    static const char v2[] = "6834284b6b24c3204eb2fea824d82f88883a3d95e8b4a21b8c0ded553d17d17ddf9a8a7104b1258f30bed3787e6cb896fca78c58f8e03b5f18f14951a87d9a08";
    uint8_t h[20], want[20];
    DhtIo io;
    Dht *d, *d2;
    int ok = 1;
    const uint8_t *s;
    int sl;
    long long iv;
    net_sha1("abc", 3, h);
    hex_in("a9993e364706816aba3e25717850c26c9cd0d89d", want, 20);
    if (memcmp(h, want, 20) != 0) ok = 0;
    memset(&io, 0, sizeof(io));
    io.send = b44_send;
    io.random = fz_random;
    d = dht_new(&io, 0);
    d2 = dht_new(&io, 0);
    if (!b44_put_get(d, 0, v1, "4a533d47ec9c7d95b1ad75f576cffc641853b750", 0)) ok = 0;
    if (!b44_put_get(d, "foobar", v2, "411eba73b6f087ca51a3795d9c8c938d365e32c1", 0)) ok = 0;
    if (b44_put_get(d2, 0, v1, "4a533d47ec9c7d95b1ad75f576cffc641853b750", 1)) ok = 0;
    dht_free(d);
    dht_free(d2);
    /* a record's fields (netfind.c's: a4, h) read by the same bounded reader */
    if (dht_item_field((const uint8_t *)k_rec4, (int)sizeof(k_rec4) - 1, "a4", &s, &sl, 0) != 1 || sl != 6 || s[0] != 1 ||
        dht_item_field((const uint8_t *)k_rec4, (int)sizeof(k_rec4) - 1, "h", 0, 0, &iv) != 2 || iv != 1)
        ok = 0;
    return ok;
}

static int fuzz_target(int t, const uint8_t *p, size_t n) {
    static union {
        NetHeader h;
        NetQuery q;
        NetInfo i;
        NetHello he;
        NetChallenge c;
        NetRefuse r;
        NetJoin j;
        NetSession s;
        NetReady re;
        NetVerify v;
        NetCheck ch;
        NetVehicle ve;
        NetCars ca;
        NetEvent e;
        NetChat cht;
        NetClock cl;
        NetBye b;
        NetFiles f;
        NetNat na;
        NetSvm sv;
        NetFdata fd;
        NetFack fk;
        NetMigrate mg;
        NetSeal sl;
        NetRpAsk ra;
        NetRpWin rw;
        NetUsed us;
    } u;
    int ok = 0, k, nn = (int)(n > 100000 ? 100000 : n);
    g_cur = p;
    g_cur_n = n;
    g_cur_t = t;
    switch (t) {
    case T_HEADER: ok = net_header_read(p, nn, &u.h) == NET_HEADER; if (ok) must(u.h.len == nn - NET_HEADER && u.h.type < NET_TYPES, "header"); break;
    case T_QUERY: ok = net_read_query(p, nn, &u.q); if (ok) must(u.q.ask <= NET_ASK_USED, "query ask"); break;
    case T_INFO: {
        /* (and its head, as a list of another version reads it: the same fields as the whole when both read) */
        static NetInfo hd;
        ok = net_read_info(p, nn, &u.i);
        if (ok) check_si(&u.i.si);
        if (net_read_info_head(p, nn, &hd)) {
            check_text(hd.si.name, NET_GAME_MAX), check_text(hd.si.rfm, NET_RFM_MAX), check_text(hd.si.track, NET_TRACK_MAX);
            check_text(hd.si.build, NET_BUILD_MAX);
            must(hd.si.players <= hd.si.max_players && hd.si.max_players >= 2 && hd.si.max_players <= 104 && hd.si.game_port >= 1025, "info head");
            if (ok) must(strcmp(hd.si.name, u.i.si.name) == 0 && hd.si.game_port == u.i.si.game_port && hd.si.players == u.i.si.players, "info head");
        } else {
            must(!ok, "info head");
        }
        break;
    }
    case T_HELLO: ok = net_read_hello(p, nn, &u.he); break;
    case T_CHALLENGE: ok = net_read_challenge(p, nn, &u.c); break;
    case T_REFUSE: ok = net_read_refuse(p, nn, &u.r); if (ok) check_text(u.r.text, NET_TEXT_MAX); break;
    case T_JOIN: ok = net_read_join(p, nn, &u.j); if (ok) { check_text(u.j.name, NET_NAME_MAX); must(u.j.nation < NET_NATIONS, "nation"); } break;
    case T_SESSION: ok = net_read_session(p, nn, &u.s); if (ok) { check_si(&u.s.si); must(u.s.token != 0, "token"); } break;
    case T_READY: ok = net_read_ready(p, nn, &u.re); if (ok) { check_text(u.re.veh, NET_VEH_MAX); check_text(u.re.skin, NET_VEH_MAX); } break;
    case T_VERIFY: ok = net_read_verify(p, nn, &u.v); if (ok) { must(u.v.count <= NET_SLOTS, "verify count"); for (k = 0; k < u.v.count; k++) must(u.v.car_slot[k] < NET_SLOTS, "verify slot"); } break;
    case T_CHECK: ok = net_read_check(p, nn, &u.ch); if (ok) must(u.ch.count <= NET_CHECK_MAX, "check count"); break;
    case T_VEHICLE: ok = net_read_vehicle(p, nn, &u.ve); if (ok) { must(u.ve.slot < NET_SLOTS, "vehicle slot"); check_text(u.ve.name, NET_NAME_MAX); check_text(u.ve.veh, NET_VEH_MAX); } break;
    case T_CARS:
        ok = net_read_cars(p, nn, &u.ca);
        if (ok) {
            must(u.ca.count >= 1 && u.ca.count <= NET_CARS_MAX, "cars count");
            for (k = 0; k < u.ca.count; k++) must(u.ca.car[k].slot < NET_SLOTS && (u.ca.car[k].short_form || net_car_bytes_ok(u.ca.car[k].data)), "car");
        }
        break;
    case T_EVENT: ok = net_read_event(p, nn, &u.e); if (ok) must(u.e.size <= NET_EVENT_MAX, "event size"); break;
    case T_CHAT: ok = net_read_chat(p, nn, &u.cht); if (ok) check_text(u.cht.text, NET_CHAT_MAX); break;
    case T_SEAL:
        /* step 5: a client's sealed command (the server opens it only after this reader took it) */
        ok = net_read_seal(p, nn, &u.sl);
        if (ok) must(u.sl.count >= 1 && u.sl.size >= 1 && u.sl.size <= NET_CHAT_MAX, "seal count or size");
        break;
    case T_CHEAT: ok = fuzz_cheat(p, nn); break;
    case T_RPASK:
        ok = net_read_rpask(p, nn, &u.ra);
        if (ok) must(u.ra.t1_ms > u.ra.t0_ms && u.ra.t1_ms - u.ra.t0_ms >= 500 && u.ra.t1_ms - u.ra.t0_ms <= 10000, "rpask span");
        break;
    case T_RPWIN:
        ok = net_read_rpwin(p, nn, &u.rw);
        if (ok && u.rw.status) {
            must(u.rw.status <= NET_RP_REASONS && !u.rw.part && !u.rw.parts && !u.rw.total && !u.rw.len, "rpwin refusal");
        } else if (ok) {
            must(u.rw.parts >= 1 && u.rw.parts <= NET_RP_MAX / NET_RP_PART && u.rw.part < u.rw.parts, "rpwin parts");
            must(u.rw.total >= 1 && u.rw.total <= NET_RP_MAX && u.rw.parts == (u.rw.total + NET_RP_PART - 1) / NET_RP_PART, "rpwin total");
            must(u.rw.len >= 1 && u.rw.len <= NET_RP_PART && (uint32_t)u.rw.part * NET_RP_PART + u.rw.len <= u.rw.total, "rpwin framing");
        }
        break;
    case T_RPW: ok = fuzz_rpw(p, nn); break;
    case T_USED:
        ok = net_read_used(p, nn, &u.us);
        if (ok) {
            /* protocol 19: the parts' framing, each car within the field with a name and a VEH, a tag only when held */
            unsigned need = u.us.total ? ((unsigned)u.us.total + NET_USED_PART - 1) / NET_USED_PART : 1;
            must(u.us.total <= NET_USED_MAX && u.us.parts == need && u.us.part < u.us.parts, "used parts");
            must(u.us.count <= NET_USED_PART && (unsigned)u.us.part * NET_USED_PART + u.us.count <= u.us.total &&
                 (u.us.count == NET_USED_PART || (unsigned)u.us.part + 1 == u.us.parts), "used framing");
            for (k = 0; k < u.us.count; k++) {
                static const uint8_t none[8];
                const NetUsedCar *c = &u.us.car[k];
                check_text(c->veh, NET_VEH_MAX);
                check_text(c->name, NET_NAME_MAX);
                must(c->slot < NET_SLOTS && c->held <= 1 && c->veh[0] && (c->held || memcmp(c->tag, none, 8) == 0), "used car");
            }
        }
        break;
    case T_CLOCK: ok = net_read_clock(p, nn, &u.cl); break;
    case T_BYE:
        ok = net_read_bye(p, nn, &u.b);
        if (ok) {
            check_text(u.b.text, NET_TEXT_MAX);
            must(u.b.reason <= 8, "bye reason");
            /* protocol 16: the first server's address, its family 0..1 and its port never 0 */
            if (u.b.reason == 8) must(u.b.v6 <= 1 && u.b.port >= 1, "bye address");
        }
        break;
    case T_FILES:
        ok = net_read_files(p, nn, &u.f);
        if (ok) {
            must(u.f.kind >= NET_FL_OFFER && u.f.kind < NET_FL_KINDS && u.f.item < NET_DL_IDS, "files kind or item");
            if (u.f.kind == NET_FL_OFFER || u.f.kind == NET_FL_WANT || u.f.kind == NET_FL_ARCHIVE) must(u.f.item < NET_DL_ITEMS, "files item");
            if (u.f.kind == NET_FL_MEMBERS) {
                /* protocol 22: a part's number, its archive, its parts, its runs within the directory's members */
                must(u.f.item >= NET_DL_CHUNK0 && u.f.item < NET_DL_IDS && u.f.arc < NET_DL_ARCS && u.f.part < u.f.parts, "members part");
                must(u.f.range_n >= 1 && u.f.range_n <= NET_DL_RANGES, "members runs");
                for (k = 0; k < u.f.range_n; k++)
                    must(u.f.ranges[k].count >= 1 && u.f.ranges[k].count <= NET_DL_FILES &&
                             (uint64_t)u.f.ranges[k].first + u.f.ranges[k].count <= NET_DL_MEMBERS, "members run");
            }
            if (u.f.kind == NET_FL_OFFER) {
                must(u.f.count <= NET_DL_OFFER_PART && u.f.first + u.f.count <= u.f.total && u.f.total < NET_DL_ITEMS, "offer");
                for (k = 0; k < u.f.count; k++) check_text(u.f.items[k].name, NET_DL_NAME);
            }
            if (u.f.kind == NET_FL_MANIFEST) {
                must(u.f.count >= 1 && u.f.count <= NET_DL_ENTRIES && u.f.file_first + u.f.count <= NET_DL_FILES, "manifest");
                for (k = 0; k < u.f.count; k++) {
                    check_text(u.f.e[k].path, NET_DL_PATH), must(u.f.e[k].size <= NET_DL_MAX_BYTES, "size");
                    must(net_dl_sizes_ok(u.f.e[k].wire, u.f.e[k].size, u.f.e[k].wsize) && u.f.e[k].size / NET_WIRE_RATIO <= u.f.e[k].wsize,
                         "manifest sizes (stored, or deflated within its ratio)");
                }
            }
            if (u.f.kind == NET_FL_GET) {
                must(u.f.parts >= 1 && u.f.parts <= NET_DL_LIST_PARTS && u.f.part < u.f.parts && u.f.offset <= NET_DL_MAX_BYTES, "get parts");
                if (u.f.mode == NET_GET_FILES) {
                    must(u.f.list_n >= 1 && u.f.list_n <= NET_DL_LIST, "get list");
                    for (k = 0; k < u.f.list_n; k++) must(u.f.list[k] < NET_DL_FILES, "get file");
                } else {
                    must(u.f.mode <= NET_GET_DIR && u.f.item < NET_DL_ARCS && u.f.range_n >= 1 && u.f.range_n <= NET_DL_RANGES, "get ranges");
                    for (k = 0; k < u.f.range_n; k++)
                        must(u.f.ranges[k].count >= 1 && (uint64_t)u.f.ranges[k].first + u.f.ranges[k].count <= NET_DL_PIECES, "get range");
                }
            }
            if (u.f.kind == NET_FL_ARCHIVE) {
                must(u.f.item < NET_DL_ARCS && u.f.asize <= NET_DL_ARC_MAX && u.f.pieces <= NET_DL_PIECES && u.f.whole <= 1, "archive");
                check_text(u.f.name, NET_DL_NAME), check_text(u.f.source, NET_DL_TEXT);
                must(u.f.name[0] && (!u.f.whole || (u.f.pieces && u.f.asize)), "archive whole");
                must(u.f.dirlen <= NET_DL_DIR_MAX && (!u.f.dirlen || (!u.f.whole && u.f.dirlen >= 22 && u.f.dirlen <= u.f.asize)), "archive directory");
            }
            if (u.f.kind == NET_FL_WANT) for (k = 0; k < u.f.count; k++) must(u.f.want[k] < NET_DL_ITEMS, "want");
            if (u.f.kind == NET_FL_CREDIT) {
                /* protocol 21: the files of the item the server cannot send, the first one named */
                must(u.f.total_files >= 1 && u.f.total_files <= NET_DL_FILES && u.f.held <= NET_DL_FILES, "credit counts");
                check_text(u.f.name, NET_DL_NAME), check_text(u.f.authors, NET_DL_TEXT), check_text(u.f.source, NET_DL_TEXT);
                check_text(u.f.held_text, NET_DL_TEXT);
            }
        }
        break;
    case T_FDATA:
        ok = net_read_fdata(p, nn, &u.fd);
        if (ok) must(u.fd.len >= 1 && u.fd.len <= NET_FD_CHUNK && u.fd.item < NET_DL_IDS && u.fd.file < NET_DL_PIECES &&
                     (uint64_t)u.fd.offset + u.fd.len <= NET_DL_MAX_BYTES, "fdata");
        break;
    case T_FACK:
        ok = net_read_fack(p, nn, &u.fk);
        if (ok) {
            must(u.fk.window >= 1 && u.fk.window <= NET_FLOW_RING && u.fk.nranges <= NET_FACK_RANGES && u.fk.hold <= 60000 &&
                     u.fk.flags <= NET_FACK_RACING, "fack");
            for (k = 0; k < u.fk.nranges; k++)
                must(u.fk.ranges[k].len >= 1 && u.fk.ranges[k].start + u.fk.ranges[k].len <= NET_FLOW_RING - 1 &&
                         (k == 0 || u.fk.ranges[k].start > u.fk.ranges[k - 1].start + u.fk.ranges[k - 1].len), "fack ranges");
        }
        break;
    case T_FLOW: flow_script(p, n); ok = 1; break;
    case T_MIGRATE:
        /* step 5: the server that moves (its backup named, its state, the questions, the announcement) */
        ok = net_read_migrate(p, nn, &u.mg);
        if (ok) {
            uint8_t sb[96];
            must(u.mg.kind >= NET_MG_BACKUP && u.mg.kind < NET_MG_KINDS && u.mg.epoch >= 1, "migrate kind or epoch");
            if (u.mg.kind == NET_MG_STATE) must(u.mg.size >= 1 && u.mg.size <= NET_MG_SEALED, "migrate state size");
            if (u.mg.kind == NET_MG_BKEY) must(u.mg.reach <= 104, "migrate reach");
            if (u.mg.kind == NET_MG_NAME || u.mg.kind == NET_MG_ANNOUNCE) {
                must(u.mg.slot < NET_SC_SLOT || u.mg.slot == 255, "migrate slot");
                must(net_mg_signed(&u.mg, sb) > 0, "migrate signed bytes");
            }
            if (u.mg.kind == NET_MG_ANNOUNCE) must(u.mg.clock >= -1.0 && u.mg.clock <= 1.0e7, "migrate clock");
            if (u.mg.kind == NET_MG_PROBE) {
                /* protocol 16: the question of the two machines' return carries no signature, only its zeros */
                static const uint8_t zero[64];
                must(memcmp(u.mg.sig, zero, 64) == 0, "probe signature");
            }
            if (u.mg.kind == NET_MG_HOME) must(net_mg_signed(&u.mg, sb) > 0, "home signed bytes");
        }
        break;
    case T_MREC: {
        /* step 5: an opened STATE's records one after the other, as the backup reads them (every one valid or none) */
        static NetMRec rec;
        int at = 0, next, cnt = 0, lim = nn > NET_MG_SEALED ? NET_MG_SEALED : nn;
        while (at < lim && (next = net_read_mrec(p, lim, at, &rec)) > at) {
            must(next <= lim && rec.type >= 1 && rec.type < NET_MR_KINDS, "record past the state or of no kind");
            if (rec.type == NET_MR_PEER) {
                must((rec.slot < NET_SC_SLOT || rec.slot == 255) && rec.token && rec.node >= 1 && rec.node <= 104 && rec.port, "peer record");
                must(rec.admin <= 2 && (rec.ride < NET_SLOTS || rec.ride == 255) && rec.nation < NET_NATIONS && rec.platform >= 1 && rec.platform <= 3,
                     "peer record's rights");
                check_text(rec.name, NET_NAME_MAX);
                must(rec.name[0] != 0, "peer record's name");
            }
            if (rec.type == NET_MR_CAR) {
                NetInner in;
                must(rec.slot < NET_SC_SLOT && rec.gear >= -1 && rec.gear <= 40 && rec.laps <= 9999 && net_inner_unpack(rec.inner, &in), "car record");
            }
            if (rec.type == NET_MR_SLOT) must(rec.slot < NET_SC_SLOT && rec.held >= 0 && rec.held <= 86400.0f, "slot record");
            if (rec.type == NET_MR_GONE) {
                check_text(rec.name, NET_NAME_MAX);
                check_text(rec.veh, NET_VEH_MAX);
                must(rec.laps <= 9999, "gone record");
            }
            if (rec.type == NET_MR_OPTS) {
                must(rec.count >= 1 && rec.count <= NET_MR_OPTS_MAX, "opts record");
                for (k = 0; k < rec.count; k++) must(isfinite(rec.opt[k]), "opts record's value");
            }
            if (rec.type == NET_MR_ADMKEY) {
                must(rec.admin >= 1 && rec.admin <= 2, "admkey record");
                check_text(rec.name, NET_NAME_MAX);
            }
            if (rec.type == NET_MR_SERVER) {
                check_text(rec.admin_pw, NET_TEXT_MAX);
                check_text(rec.super_pw, NET_TEXT_MAX);
                must(rec.pw_on <= 1 && rec.hold <= 3600, "server record");
            }
            at = next;
            cnt++;
        }
        ok = cnt > 0 && at == lim;
        break;
    }
    case T_NAT:
        ok = net_read_nat(p, nn, &u.na);
        if (ok) must(u.na.kind >= 1 && u.na.kind <= NET_NAT_KINDS && u.na.which <= 1, "nat kind");
        if (ok && u.na.kind == NET_NAT_REACH_ASK) must(u.na.port[0] >= 1025 && u.na.port[1] >= 1025, "nat reach ports");
        break;
    case T_SVM: {
        /* A setup's part, then the parts put together (netsvm_rx_add): never past the text's buffer. */
        static NetSvmRx rx;
        ok = net_read_svm(p, nn, &u.sv);
        if (ok) {
            int r;
            must(u.sv.what >= NET_SVM_SENT && u.sv.what <= NET_SVM_FIXED && u.sv.parts >= 1 && u.sv.parts <= NET_SVM_PARTS, "svm what, parts");
            must(u.sv.part < u.sv.parts && u.sv.total >= 1 && u.sv.total <= NET_SVM_MAX && u.sv.len >= 1 && u.sv.len <= NET_SVM_PART, "svm part");
            must(u.sv.part * NET_SVM_PART + u.sv.len <= u.sv.total, "svm framing");
            must((u.sv.from < NET_SLOTS || u.sv.from == 255) && (u.sv.to < NET_SLOTS || u.sv.to == 255), "svm slots");
            for (k = 0; k < u.sv.len; k++) must(u.sv.data[k] != 0, "svm byte");
            r = netsvm_rx_add(&rx, &u.sv);
            must(r >= -2 && r <= 1 && rx.got <= NET_SVM_MAX && rx.total <= NET_SVM_MAX, "svm rx");
            if (r == 1) must(rx.got == rx.total && rx.text[rx.total] == 0, "svm rx whole");
        }
        break;
    }
    case T_SVMTEXT: {
        /* A setup's text (netsvm_check): what it keeps is lines of the rules, each ended, read again the same; and a
           driver's name made a file name (netsvm_file_base). */
        static char out[NET_SVM_MAX + 2], again[NET_SVM_MAX + 2];
        char why[96], base[64];
        int len = netsvm_check((const char *)p, nn, out, (int)sizeof(out), (int)(n & 1), why, sizeof(why)), j, line = 0;
        ok = len > 0;
        if (ok) {
            must(len < (int)sizeof(out) && out[len] == 0 && out[len - 1] == '\n', "svm text end");
            for (j = 0; j < len; j++) {
                unsigned char c = (unsigned char)out[j];
                must(c != 0 && c != '\r' && (c >= 32 || c == '\t' || c == '\n') && c != 127, "svm text byte");
                line = c == '\n' ? 0 : line + 1;
                must(line <= NETSVM_LINE, "svm text line");
            }
            must(netsvm_check(out, len, again, (int)sizeof(again), 0, why, sizeof(why)) == len && memcmp(out, again, (size_t)len) == 0,
                 "svm text read again");
        }
        {
            char name[NET_NAME_MAX + 1];
            int m = nn < NET_NAME_MAX ? nn : NET_NAME_MAX;
            memcpy(name, p, (size_t)m);
            name[m] = 0;
            netsvm_file_base(name, base, sizeof(base));
            must(base[0] && strlen(base) <= 41, "svm file name");
            for (j = 0; base[j]; j++) must(base[j] >= 32 && base[j] < 127 && !strchr("<>:\"/\\|?*", base[j]), "svm file name byte");
            must(base[strlen(base) - 1] != '.' && base[strlen(base) - 1] != ' ', "svm file name end");
        }
        break;
    }
    case T_DHT: ok = fuzz_dht(p, n); break;
    case T_DHT6: ok = fuzz_dht_f(p, n, 1); break;
    case T_ITEM: {
        /* a player's signed record as netfind.c reads it (its value's fields, the bounded reader) */
        const uint8_t *s4 = 0;
        int l4 = 0;
        long long hv = 0;
        int k4 = dht_item_field(p, (int)n, "a4", &s4, &l4, 0);
        if (k4 == 1) must(s4 >= p && l4 >= 0 && s4 + l4 <= p + n, "record field outside its value");
        ok = k4 != 0 || dht_item_field(p, (int)n, "h", 0, 0, &hv) != 0;
        break;
    }
    case T_REFLECT: {
        /* the rendezvous's reflection (netdht.h): an answer's transaction number and the address it says it saw */
        uint32_t tid = 0;
        PlatAddr seen;
        ok = dht_reflect_answer(p, (int)n, &tid, &seen);
        if (ok) must(n > 0 && p[0] == 'd' && dht_bencode_check(p, (int)n), "reflection taken from a message the reader refuses");
        break;
    }
    case T_SSDP: {
        static const unsigned char gw[4] = {192, 168, 1, 1};
        char loc[256];
        ok = netgate_parse_ssdp(p, nn, gw, loc, sizeof(loc));
        if (ok) must(strncasecmp(loc, "http://192.168.1.1", 18) == 0 && strlen(loc) < sizeof(loc), "ssdp location");
        break;
    }
    case T_HTTP: {
        static uint8_t scratch[65537];
        const uint8_t *body = 0;
        int status = 0, bl = 0;
        ok = netgate_parse_http(p, nn, &status, &body, &bl, scratch, 65536);
        if (ok) must(status >= 0 && status <= 999 && bl >= 0 && bl <= 65536 && body && ((body >= p && body + bl <= p + nn) || body == scratch), "http body");
        break;
    }
    case T_DESC: {
        static const unsigned char gw[4] = {192, 168, 1, 1};
        char control[256], service[96];
        ok = netgate_parse_description((const char *)p, nn, gw, 5000, control, sizeof(control), service, sizeof(service));
        if (ok) must(strncasecmp(control, "http://192.168.1.1", 18) == 0 && strncmp(service, "urn:schemas-upnp-org:service:WAN", 32) == 0, "description");
        break;
    }
    case T_DESC6: {
        /* the IPv6 firewall's service (WANIPv6FirewallControl:1) of the same description: on the gateway's address only */
        static const unsigned char gw[4] = {192, 168, 1, 1};
        char control[256];
        ok = netgate_parse_description6((const char *)p, nn, gw, 5000, control, sizeof(control));
        if (ok) must(strncasecmp(control, "http://192.168.1.1", 18) == 0, "description (IPv6 firewall)");
        break;
    }
    case T_SOAP: {
        int code = 0;
        unsigned char ext[4] = {0, 0, 0, 0};
        ok = netgate_parse_soap((const char *)p, nn, &code, ext);
        if (ok) must(code >= 0 && code < 100000, "soap code");
        {
            /* the values the router's client reads by their tags (a fault's description, AddAnyPortMapping's port, the
               table's entry): printable, within their room */
            static const char *const tags[] = {"errorDescription", "NewReservedPort", "NewInternalPort", "NewInternalClient"};
            char v[24];
            int j, i;
            for (j = 0; j < 4; j++) {
                if (!netgate_parse_soap_value((const char *)p, nn, tags[j], v, sizeof(v))) continue;
                must(strlen(v) < sizeof(v), "soap value length");
                for (i = 0; v[i]; i++) must((unsigned char)v[i] >= 32 && (unsigned char)v[i] < 127, "soap value byte");
            }
        }
        break;
    }
    case T_NATPMP: {
        int op = 0, result = 0;
        unsigned short in = 0, ex = 0;
        uint32_t life = 0;
        unsigned char ip[4];
        ok = netgate_parse_natpmp(p, nn, &op, &result, &in, &ex, &life, ip);
        if (ok) must(op >= 0 && op < 128, "nat-pmp op");
        break;
    }
    case T_PCP: {
        static const uint8_t nonce[12] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2};
        int result = 0, version = 0;
        unsigned short in = 0, ex = 0;
        uint32_t life = 0;
        unsigned char ip[4];
        ok = netgate_parse_pcp(p, nn, nonce, &result, &in, &ex, &life, ip, &version);
        if (ok) must(version == 0 || version == 2, "pcp version");
        break;
    }
    case T_EVENTS: {
        NetEvent e;
        NetCrossing c;
        NetSessionEv s;
        NetStandings st;
        NetControl ctl;
        NetStatus sta;
        NetPenalty pen;
        NetWeather wx;
        NetRide rd;
        NetSwap sw;
        NetSetup su;
        int d, j;
        memset(&e, 0, sizeof(e));
        e.size = (uint8_t)(n > NET_EVENT_MAX ? NET_EVENT_MAX : n);
        memcpy(e.data, p, e.size);
        for (k = 1; k < NET_EV_KINDS; k++) {
            e.kind = (uint8_t)k;
            ok |= net_read_crossing(&e, &c) | net_read_session_ev(&e, &s);
            if (net_read_standings(&e, &st) || net_read_grid(&e, &st)) {
                ok = 1;
                must(st.count <= NET_SLOTS, "order count");
                for (j = 0; j < st.count; j++) must(st.slot[j] < NET_SLOTS, "order slot");
            }
            if (net_read_control(&e, &ctl)) {
                ok = 1;
                must(ctl.phase <= 8 && ctl.yellow <= 6 && ctl.zones <= NET_ZONES && ctl.race_laps <= 1500, "control");
                for (j = 0; j < ctl.zones; j++) must(ctl.zone_dist[j] >= 0 && ctl.zone_dist[j] <= 1.0e5f, "control zone");
            }
            if (net_read_status(&e, &sta)) {
                ok = 1;
                must(sta.status <= 3 && sta.why <= 15, "status");
            }
            if (net_read_penalty(&e, &pen)) {
                ok = 1;
                must(pen.type <= 3 && pen.secs <= 60, "penalty");
            }
            if (net_read_laps(&e, &d)) {
                ok = 1;
                must(d >= -10 && d <= 10 && d != 0, "laps");
            }
            if (net_read_weather(&e, &wx)) {
                ok = 1;
                must(wx.what <= 1 && wx.mode <= 6 && wx.start >= 0 && wx.start <= 86400.0 && wx.scale >= 0 && wx.scale <= 60.0f, "weather");
                check_text(wx.cloud_s, 31);
                check_text(wx.cloud_r, 31);
                must(!strchr(wx.cloud_s, '/') && !strchr(wx.cloud_s, '\\') && !strstr(wx.cloud_s, ".."), "weather cloud map");
                must(!strchr(wx.cloud_r, '/') && !strchr(wx.cloud_r, '\\') && !strstr(wx.cloud_r, ".."), "weather cloud map");
                must(wx.what == 0 || wx.state[13] <= 240, "weather scale");
            }
            if (k == NET_EV_CONTROL && net_read_control(&e, &ctl)) must(ctl.sc <= NET_SC_BITS && (!ctl.sc || (ctl.sc & NET_SC_SHOWN)), "control safety car");
            /* Protocol 4: the penalty mass, the passengers, the hot swaps and their setups. */
            if (net_read_mass(&e, &d)) {
                ok = 1;
                must(d >= 0 && d <= 255, "mass");
            }
            if (net_read_ride(&e, &rd)) {
                ok = 1;
                must((rd.ride < NET_SLOTS || rd.ride == 255) && (rd.old < NET_SLOTS || rd.old == 255), "ride");
                check_text(rd.name, NET_NAME_MAX);
            }
            if (net_read_swap(&e, &sw)) {
                ok = 1;
                must(sw.slot < NET_SLOTS - 1 && sw.at >= 0 && sw.at <= 1.0e7f, "swap");
                must(sw.laps <= 9999 && sw.setups <= 1 && sw.pit <= 1, "swap");
                must(sw.lap_open <= 1 && sw.s1 <= 3 && sw.lap_start >= -1.0f && sw.lap_start <= 1.0e7f && sw.best >= 0 && sw.best <= 1.0e6f &&
                         sw.last >= 0 && sw.last <= 1.0e6f && sw.split[0] >= 0 && sw.split[0] <= 1.0e6f && sw.split[1] >= 0 && sw.split[1] <= 1.0e6f,
                     "swap scoring");
                check_text(sw.name, NET_NAME_MAX);
                if (sw.has_state) {
                    /* Protocol 5: the game's inner state, read back within its ranges. */
                    NetInner in;
                    int w, j;
                    must(net_inner_unpack(sw.inner, &in), "swap inner");
                    for (w = 0; w < 4; w++) {
                        must(in.off[w] <= 1 && in.corner[w] <= 1 && in.flat[w] <= 1, "swap inner flags");
                        must(in.bend[w] == -1.0f || (in.bend[w] >= 0 && in.bend[w] <= 1.0001f), "swap inner bend");
                        for (j = 0; j < 3; j++) must(in.tread[w][j] >= -100.0f && in.tread[w][j] <= 1000.01f, "swap inner tread");
                        must(in.carcass[w] >= -100.0f && in.carcass[w] <= 1000.01f && in.wear[w] >= 0 && in.wear[w] <= 1.0001f, "swap inner tyre");
                        must(in.brake_temp[w] >= -100.0f && in.brake_temp[w] <= 5000.1f, "swap inner brake");
                        must(in.disc[w] >= 0 && in.disc[w] <= 0.10001f && in.disc_fail[w] >= 0 && in.disc_fail[w] <= 0.10001f, "swap inner disc");
                    }
                    must(isfinite(in.fuel) && in.fuel >= 0 && in.fuel <= 10000.0f && isfinite(in.life) && in.life >= 0, "swap inner floats");
                    for (j = 0; j < 7; j++) must(isfinite(in.aero[j]) && fabsf(in.aero[j]) <= 1.0e6f, "swap inner aero");
                }
            }
            if (net_read_setup(&e, &su)) {
                ok = 1;
                must(su.count >= 1 && su.count <= NET_SETUP_PART && su.total >= 1 && su.total <= 4096 && su.first + su.count <= su.total, "setup");
            }
            /* Protocol 20: a car's damage. */
            {
                NetDamage dm;
                if (net_read_damage(&e, &dm)) {
                    int q, m;
                    ok = 1;
                    must(dm.kind <= 1 && (dm.kind == 1 || (dm.count >= 1 && dm.count <= NET_DMG_OPS)), "damage count");
                    for (q = 0; dm.kind == 0 && q < dm.count; q++) {
                        must(dm.op[q].type <= 2 && dm.op[q].time >= 0 && dm.op[q].time <= 1.0e7f, "damage operation");
                        for (m = 0; m < 3; m++) must(fabsf(dm.op[q].p[m]) <= 50.0f && fabsf(dm.op[q].v[m]) <= 50.0f, "damage point");
                    }
                    for (q = 0; dm.kind == 1 && q < 4; q++) {
                        must(dm.set[q] >= 0 && dm.set[q] <= 1000.0f && fabsf(dm.turn[q][0]) <= 3.1415927f && fabsf(dm.turn[q][1]) <= 3.1415927f, "damage hub");
                        for (m = 0; m < 3; m++) must(fabsf(dm.shift[q][m]) <= 1.0f, "damage hub shift");
                    }
                }
            }
            /* Protocol 15: the cars' effects and pit stops. */
            {
                NetFx fx;
                NetStop sp;
                if (net_read_stop(&e, &sp)) {
                    int q;
                    ok = 1;
                    must((sp.state == 0 || (sp.state >= 2 && sp.state <= 4)) && sp.plan <= 15 && sp.stopgo <= 1, "stop");
                    must(sp.call >= -1.0f && sp.call <= 1.0e7f && sp.until >= -1.0f && sp.until <= 1.0e7f && sp.flow_end >= -1.0f &&
                         sp.flow_end <= 1.0e7f, "stop times");
                    for (q = 0; q < 4; q++) must(sp.up[q] >= -1.0f && sp.up[q] <= 1.0e7f && sp.down[q] >= -1.0f && sp.down[q] <= 1.0e7f, "stop jacks");
                }
                if (net_read_fx(&e, &fx)) {
                    ok = 1;
                    must(fx.count >= 1 && fx.count <= NET_FX_MAX, "fx count");
                    for (j = 0; j < fx.count; j++) {
                        const NetFxRec *x = &fx.rec[j];
                        must(x->slot < NET_SLOTS && x->kind <= 2 && x->dt_ms >= -10000 && x->dt_ms <= 10000, "fx record");
                        must(x->kind != 0 || x->n == 6 || x->n == 16, "fx state");
                        if (x->kind == 2) {
                            int q;
                            for (q = 0; q < 3; q++) must(x->wall[q] >= -1.0e5f && x->wall[q] <= 1.0e5f, "fx wall point");
                            for (q = 3; q < 6; q++) must(x->wall[q] >= -1.0f && x->wall[q] <= 1.0f, "fx wall normal");
                            must(x->wall[6] >= 0 && x->wall[6] <= 1.0f, "fx wall amount");
                        }
                    }
                }
            }
        }
        break;
    }
    case T_REL: rel_script(p, n); ok = 1; break;
    case T_ZIPDIR: {
        /* protocol 22: a server's directory alone (netzip_dir): the input's first 4 bytes the bytes before it in the
           archive, the rest the directory; every member's name a safe relative path within its bounds, in the
           directory's order, before the directory, no two at one place */
        static NetZip z;
        char why[160];
        uint64_t pre = n >= 4 ? (uint64_t)p[0] | (uint64_t)p[1] << 8 | (uint64_t)p[2] << 16 | (uint64_t)p[3] << 24 : 0;
        int r, j;
        if (n < 4) break;
        r = netzip_dir(p + 4, n - 4, pre + (n - 4), &z, why, sizeof(why));
        ok = r != NETZIP_REFUSED;
        if (ok) {
            must(z.n >= 0 && z.n <= NET_ZIP_MEMBERS && z.cd_off == pre && (z.n == 0 || z.names), "zipdir count");
            for (j = 0; j < z.n; j++) {
                const NetZipMember *m = &z.m[j];
                const char *nm;
                size_t len;
                must(m->index == (uint32_t)j && m->name < z.names_n && m->lh + 30 <= z.cd_off, "zipdir member");
                nm = z.names + m->name;
                len = strnlen(nm, z.names_n - m->name);
                must(len >= 1 && len <= NET_ZIP_NAME && len < z.names_n - m->name, "zipdir name bounds");
                must(nm[0] != '/' && nm[0] != '\\' && !strchr(nm, ':') && strncmp(nm, "../", 3) != 0 && !strstr(nm, "/../") &&
                         strcmp(nm, "..") != 0 && (len < 3 || strcmp(nm + len - 3, "/..") != 0),
                     "zipdir name (relative, no '..')");
                must(m->method == 0 ? m->csize == m->usize : m->method == 8, "zipdir method");
            }
        } else {
            must(z.m == 0 && z.names == 0 && z.n == 0, "zipdir refused and freed");
        }
        netzip_free(&z);
        break;
    }
    case T_BOOK: {
        static NetBookmark b[64];
        int m = net_read_bookmarks((const char *)p, nn, b, 64), j;
        must(m >= 0 && m <= 64, "bookmarks count");
        for (j = 0; j < m; j++) {
            must(b[j].name[0] && b[j].ip[0] && b[j].port >= 1 && b[j].port <= 65535, "bookmark");
            check_text(b[j].name, NET_GAME_MAX);
            check_text(b[j].ip, 63);
            check_text(b[j].comment, 95);
        }
        ok = m > 0;
        break;
    }
    }
    g_runs[t]++;
    g_ok[t] += ok != 0;
    return ok;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size < 1) return 0;
    fuzz_target(data[0] % T_COUNT, data + 1, size - 1);
    return 0;
}

#ifndef NETFUZZ_LIBFUZZER

/* ---- the standalone driver ---- */

static uint64_t g_rng;
static uint32_t rnd(void) {
    g_rng = g_rng * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(g_rng >> 33);
}

/* The guarded buffer: an input ends at the end of a readable page; the next page is not readable. */
static uint8_t *g_page;
static size_t g_page_size;
static void guard_init(void) {
#ifdef _WIN32
    SYSTEM_INFO si;
    DWORD old;
    GetSystemInfo(&si);
    g_page_size = si.dwPageSize;
    g_page = VirtualAlloc(0, 2 * g_page_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    VirtualProtect(g_page + g_page_size, g_page_size, PAGE_NOACCESS, &old);
#else
    g_page_size = (size_t)sysconf(_SC_PAGESIZE);
    g_page = mmap(0, 2 * g_page_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mprotect(g_page + g_page_size, g_page_size, PROT_NONE);
#endif
}

static const uint8_t *guarded(const uint8_t *d, size_t n) {
    uint8_t *p = g_page + g_page_size - n;
    memcpy(p, d, n);
    return p;
}

/* The corpus: one valid message per type, made with the writers. */
typedef struct Seed {
    int target;
    int n;
    uint8_t d[4096];
} Seed;
#define SEEDS_MAX 192
static Seed g_seed[SEEDS_MAX];
static int g_seeds;

static void fill_si(NetServerInfo *s) {
    int k;
    memset(s, 0, sizeof(*s));
    strcpy(s->name, "Loopback test server");
    strcpy(s->rfm, "OWChallenge06.rfm");
    strcpy(s->track, "Brianza_JR");
    strcpy(s->build, "unofficial build");
    for (k = 0; k < 32; k++) s->identity[k] = (uint8_t)(k * 7);
    s->game_port = 34397;
    s->session = 7;
    s->phase = 5;
    s->players = 3;
    s->max_players = 16;
    s->race_laps = 5;
    s->ses_n = 4;
    s->ses_kind[0] = 1, s->ses_kind[1] = 5, s->ses_kind[2] = 6, s->ses_kind[3] = 7;
    s->ses_ms[0] = 1200000, s->ses_ms[1] = 600000, s->ses_ms[2] = 300000, s->ses_ms[3] = 0;
    s->ses_laps[1] = 12, s->ses_laps[3] = 5;
    s->serial = 3;
    s->rule_n = NET_RULES;
    for (k = 0; k < NET_RULES; k++) s->rule[k] = (float)k * 0.5f;
    s->start_type = 1;
    s->time_scale = 1;
    s->start_minute = 840;
    s->flag_rules = 1;
    s->damage = 50;
    s->fuel_mult = 1;
    s->tyre_mult = 1;
    s->ai_strength = 90;
    for (k = 0; k < NET_AIDS; k++) s->aids[k] = (uint8_t)(k % 4);
    s->forced_view = 0;
    s->fade_ms = 700;
    s->hz = 60;
    s->bits = NET_SI_MUST_STOP | NET_SI_SPECTATORS;
    s->time_left_ms = 123456;
    s->laps_left = 4;
}

static void put_f32le(uint8_t *p, float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    p[0] = (uint8_t)u, p[1] = (uint8_t)(u >> 8), p[2] = (uint8_t)(u >> 16), p[3] = (uint8_t)(u >> 24);
}

static void seed_add(int t, const uint8_t *d, int n) {
    if (g_seeds >= SEEDS_MAX || n <= 0 || n > 4096) return;
    g_seed[g_seeds].target = t;
    g_seed[g_seeds].n = n;
    memcpy(g_seed[g_seeds].d, d, (size_t)n);
    g_seeds++;
}

static int g_fail;
#define ROUND(T, wr, rd, type, msg) do { \
        uint8_t b_[NET_MTU]; type back_; int n_ = wr(b_, NET_PAYLOAD, &msg); \
        if (n_ <= 0 || !rd(b_, n_, &back_)) { printf("selftest: %s does not read back\n", k_names[T]); g_fail++; } \
        else { uint8_t b2_[NET_MTU]; int n2_ = wr(b2_, NET_PAYLOAD, &back_); \
               if (n2_ != n_ || memcmp(b_, b2_, (size_t)n_) != 0) { printf("selftest: %s differs once read\n", k_names[T]); g_fail++; } \
               /* every shorter cut of a valid message is refused */ \
               { int c_; for (c_ = 0; c_ < n_; c_++) if (rd(b_, c_, &back_)) { printf("selftest: %s accepted cut at %d\n", k_names[T], c_); g_fail++; break; } } } \
        seed_add(T, b_, n_); } while (0)

static void hex(const uint8_t *d, int n, char *out) {
    int k;
    for (k = 0; k < n; k++) sprintf(out + 2 * k, "%02x", d[k]);
}

/* The password channel's primitives (game/netauth.c over Monocypher) against their published vectors: X25519 (RFC 7748
   6.1), Argon2id (RFC 9106 5.3), HMAC-SHA-512 (RFC 4231 test case 2); the proof's box opened, and refused once one bit
   of it is changed. */
static int unhex(const char *h, uint8_t *out, int n) {
    int k;
    for (k = 0; k < n; k++) {
        unsigned v;
        if (sscanf(h + 2 * k, "%2x", &v) != 1) return 0;
        out[k] = (uint8_t)v;
    }
    return 1;
}

static int auth_vectors(void) {
    uint8_t a[32], b[32], pa[32], pb[32], s1[32], s2[32], want[64], tag[32], mac[64];
    uint8_t pw[32], salt[16], secret[8], ad[12], key[32], nonce[24], box[32], bm[16], out[32], proof[32], ad32[32];
    void *work = malloc(32 * 1024);
    crypto_argon2_config cfg = {CRYPTO_ARGON2_ID, 32, 3, 4};
    crypto_argon2_inputs in;
    crypto_argon2_extras ex;
    int ok = 1;
    unhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", a, 32);
    unhex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", b, 32);
    netauth_keypair(a, pa);
    netauth_keypair(b, pb);
    crypto_x25519(s1, a, pb);
    crypto_x25519(s2, b, pa);
    unhex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", want, 32);
    ok &= memcmp(pa, want, 32) == 0;
    unhex("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", want, 32);
    ok &= memcmp(s1, want, 32) == 0 && memcmp(s2, want, 32) == 0;
    if (!ok) printf("selftest: X25519 (RFC 7748) differs\n");
    memset(pw, 1, 32);
    memset(salt, 2, 16);
    memset(secret, 3, 8);
    memset(ad, 4, 12);
    in.pass = pw, in.pass_size = 32, in.salt = salt, in.salt_size = 16;
    ex.key = secret, ex.key_size = 8, ex.ad = ad, ex.ad_size = 12;
    crypto_argon2(tag, 32, work, cfg, in, ex);
    free(work);
    unhex("0d640df58d78766c08c037a34a8b53c9d01ef0452d75b65eb52520e96b01e659", want, 32);
    if (memcmp(tag, want, 32) != 0) printf("selftest: Argon2id (RFC 9106) differs\n"), ok = 0;
    crypto_sha512_hmac(mac, (const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28);
    unhex("164b7a7bfcf819e2e395fbe73b56e0a387bd64222e831fd610270cd7ea2505549758bf75c05a994a6d034f65f8f0e6fdcaeab1a34d4a6b4b636e070a38bce737", want, 64);
    if (memcmp(mac, want, 64) != 0) printf("selftest: HMAC-SHA-512 (RFC 4231) differs\n"), ok = 0;
    if (!netauth_channel(a, pb, pa, pb, salt, salt, key)) printf("selftest: the channel refused a valid key\n"), ok = 0;
    netauth_channel(b, pa, pa, pb, salt, salt, s1);
    if (memcmp(key, s1, 32) != 0) printf("selftest: the two sides' channel keys differ\n"), ok = 0;
    memset(s2, 0, 32);
    if (netauth_channel(a, s2, pa, s2, salt, salt, s1)) printf("selftest: a low-order key accepted\n"), ok = 0;
    if (!netauth_password_key("secret", salt, tag)) printf("selftest: the password's key not made\n"), ok = 0;
    netauth_proof(tag, salt, salt, pa, pb, proof);
    memset(nonce, 7, 24);
    memset(ad32, 9, 32);
    netauth_seal(key, nonce, ad32, proof, bm, box);
    if (!netauth_open(key, nonce, ad32, bm, box, out) || !netauth_equal(out, proof)) printf("selftest: the proof's box not opened\n"), ok = 0;
    box[5] ^= 1;
    if (netauth_open(key, nonce, ad32, bm, box, out)) printf("selftest: a changed box opened\n"), ok = 0;
    printf("selftest: the password channel's vectors %s (X25519, Argon2id, HMAC-SHA-512, the sealed proof)\n", ok ? "match" : "FAIL");
    return ok;
}

/* The checks' own trial (netcheat.h): an honest car on a circle as long as the lap at 50 m/s, 20 states a second, its
   lines crossed where they are, for 200 s: nothing reported; then each cheat of the trials in rFactor from 100 s: moved
   300 m (a jump), its speeds sent 1.5 times (motion), its clock 25 % fast (clock), the lap's line claimed half a lap away
   (line, cut), 40 m over the ground (hover). The kinds reported, as bits; the first report's time in *first. */
static int st_place(void *ctx, const float p[3]) {
    (void)ctx;
    (void)p;
    return 0;
}
static int st_ground(void *ctx, const float p[3], float *h) {
    (void)ctx;
    *h = p[1];
    return 1;
}
static int st_along(void *ctx, const float p[3], int *hint, float *along) {
    float a = atan2f(p[2], p[0]);
    (void)ctx;
    *hint = 0;
    if (a < 0) a += 6.2831853f;
    *along = a / 6.2831853f * 2418.0f;
    return 1;
}
static unsigned cheat_run(int cheat, double *first, uint8_t *seed, int *seed_n) {
    static NetCheatCar c;
    NetCheatWorld w;
    NetCheatReport r[4];
    const double L = 2418.0, R = L / 6.283185307179586, v = 50.0, lap_t = L / v;
    unsigned kinds = 0;
    int i, k, n, cheat_line = 0;
    netcheat_reset(&c);
    memset(&w, 0, sizeof(w));
    w.place = st_place;
    w.ground = st_ground;
    w.along = st_along;
    w.top = 80.0f;
    w.lap = (float)L;
    w.rtt = 0.1f;
    *first = -1;
    if (seed_n) {
        seed[0] = 0;
        *seed_n = 1;
    }
    for (i = 0; i < 20 * 200; i++) {
        double t = 0.05 * i, ang = v / R * t, stamp = t;
        float p[6];
        p[0] = (float)(R * cos(ang)), p[1] = 0.3f, p[2] = (float)(R * sin(ang));
        p[3] = (float)(-v * sin(ang)), p[4] = 0, p[5] = (float)(v * cos(ang));
        if (t >= 100) {
            if (cheat == NETCHEAT_JUMP) p[0] += 300.0f;
            if (cheat == NETCHEAT_MOTION) p[3] *= 1.5f, p[5] *= 1.5f;
            if (cheat == NETCHEAT_CLOCK) stamp = 100 + (t - 100) * 1.25;
            if (cheat == NETCHEAT_HOVER) p[1] += 40.0f;
        }
        n = netcheat_state(&c, &w, t + 0.03, t + 0.03, stamp, p, p + 3, 0, r, 4, 0);
        for (k = 0; k < n; k++) {
            kinds |= 1u << r[k].kind;
            if (*first < 0) *first = t;
        }
        if (seed_n && i < 200 && *seed_n + 2 * NC_REC <= 4096) {
            uint8_t *q = seed + *seed_n;
            q[0] = 0, q[1] = 10, q[2] = 10, q[3] = 10;
            memcpy(q + 4, p, sizeof(p));
            *seed_n += NC_REC;
        }
        /* the lines its machine crosses in this twentieth of a second: sector 1 at a third of the lap, sector 2 at two
           thirds, the lap's at its end */
        for (k = 0; k < 3; k++) {
            double share = k == 0 ? 1.0 : k == 1 ? 1.0 / 3.0 : 2.0 / 3.0, tc = (floor(t / lap_t - share) + 1 + share) * lap_t;
            if (tc > t && tc <= t + 0.05) {
                netcheat_cross(&c, k, tc);
                if (seed_n && i < 200 && *seed_n + NC_REC <= 4096) {
                    uint8_t *q = seed + *seed_n;
                    memset(q, 0, NC_REC);
                    q[0] = 1, q[4] = (uint8_t)k;
                    *seed_n += NC_REC;
                }
            }
        }
        if (cheat == NETCHEAT_LINE && t >= 120 && !cheat_line) {
            cheat_line = 1;
            netcheat_cross(&c, 1, t - 0.5);
            netcheat_cross(&c, 0, t);
        }


    }
    return kinds;
}

static void cheat_selftest(void) {
    static uint8_t seed[4096];
    int seed_n = 0, k;
    double first;
    static const int cheats[] = {NETCHEAT_JUMP, NETCHEAT_MOTION, NETCHEAT_CLOCK, NETCHEAT_LINE, NETCHEAT_HOVER};
    unsigned kinds = cheat_run(0, &first, seed, &seed_n);
    if (kinds) printf("selftest: the cheating checks report an honest car (kinds 0x%x at %.2f s)\n", kinds, first), g_fail++;
    seed_add(T_CHEAT, seed, seed_n);
    for (k = 0; k < (int)(sizeof(cheats) / sizeof(cheats[0])); k++) {
        kinds = cheat_run(cheats[k], &first, 0, 0);
        if (!(kinds & (1u << cheats[k])) || (cheats[k] == NETCHEAT_LINE && !(kinds & (1u << NETCHEAT_CUT))))
            printf("selftest: the cheating checks miss a %s (kinds 0x%x)\n", netcheat_kind_name(cheats[k]), kinds), g_fail++;
        else
            printf("selftest: the cheating checks: a %s reported %.2f s after it began (kinds 0x%x)\n", netcheat_kind_name(cheats[k]),
                   first - (cheats[k] == NETCHEAT_LINE ? 120.0 : 100.0), kinds);
    }
}

static int selftest(void) {
    uint8_t h[32], key[16], msg[64];
    char x[65];
    int k;
    if (!auth_vectors()) g_fail++;
    cheat_selftest();
    {
        /* BEP 42's own examples (the address, the identifier's last byte, its first three bytes; the 21 bits checked),
           an identifier made from each taken, another address's refused, a local network's address always taken. */
        static const struct { uint8_t ip[4], rnd, id3[3]; } b42[5] = {
            {{124, 31, 75, 21}, 1, {0x5f, 0xbf, 0xbf}}, {{21, 75, 31, 124}, 86, {0x5a, 0x3c, 0xe9}},
            {{65, 23, 51, 170}, 22, {0xa5, 0xd4, 0x32}}, {{84, 124, 73, 14}, 65, {0x1b, 0x03, 0x21}},
            {{43, 213, 53, 83}, 90, {0xe5, 0x6f, 0x6c}}};
        static const uint8_t local[4] = {192, 168, 1, 141};
        uint8_t id[DHT_ID], rest[DHT_ID];
        int i, ok = 1;
        for (i = 0; i < 5; i++) {
            memset(rest, 0x5A, sizeof(rest));
            dht_bep42_id(b42[i].ip, b42[i].rnd, rest, id);
            if (id[0] != b42[i].id3[0] || id[1] != b42[i].id3[1] || (id[2] & 0xF8) != (b42[i].id3[2] & 0xF8) || id[DHT_ID - 1] != b42[i].rnd ||
                !dht_bep42_ok(id, b42[i].ip) || dht_bep42_ok(id, b42[(i + 1) % 5].ip))
                ok = 0;
        }
        memset(id, 0, sizeof(id));
        if (!dht_bep42_ok(id, local)) ok = 0;
        printf("selftest: BEP 42's examples %s\n", ok ? "match" : "FAIL");
        if (!ok) g_fail++;
        {
            /* A node that learns its public address from the answers of three nodes (their "ip": 198.51.100.7; one vote
               per node, three at least) makes its identifier from it, its table made again; two are not enough. */
            static const uint8_t pub[4] = {198, 51, 100, 7};
            DhtIo io;
            Dht *n2;
            int c;
            memset(&io, 0, sizeof(io));
            io.send = b42_send;
            io.random = fz_random;
            n2 = dht_new(&io, 0);
            for (c = 0; c < 3; c++) {
                PlatAddr a;
                uint8_t ans[200], nid[DHT_ID];
                int len = 0;
                if (c == 2 && dht_bep42_ok(dht_id(n2), pub)) printf("selftest: BEP 42: the identifier made from two nodes' votes\n"), g_fail++;
                memset(&a, 0, sizeof(a));
                a.ip[0] = 203, a.ip[1] = 0, a.ip[2] = 113, a.ip[3] = (uint8_t)(1 + c), a.port = 6881;
                g_b42_ok = 0;
                dht_add_contact(n2, &a, 1.0);
                dht_tick(n2, 1.0 + c);
                memset(nid, 0x30 + c, sizeof(nid));
                memcpy(ans + len, "d2:ip6:", 7), len += 7;
                memcpy(ans + len, pub, 4), len += 4;
                ans[len++] = 0x1a, ans[len++] = 0xe1;
                memcpy(ans + len, "1:rd2:id20:", 11), len += 11;
                memcpy(ans + len, nid, DHT_ID), len += DHT_ID;
                memcpy(ans + len, "e1:t4:", 6), len += 6;
                memcpy(ans + len, g_b42_tid, 4), len += 4;
                memcpy(ans + len, "1:y1:re", 7), len += 7;
                if (g_b42_ok) dht_input(n2, &a, ans, len, 1.1);
            }
            if (!dht_bep42_ok(dht_id(n2), pub)) printf("selftest: BEP 42: the identifier not made from the public address\n"), g_fail++;
            dht_free(n2);
        }
    }
    /* FIPS 180-4's examples (and the empty message). */
    static const struct { const char *in, *out; } v[3] = {
        {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"}};
    for (k = 0; k < 3; k++) {
        net_sha256(v[k].in, strlen(v[k].in), h);
        hex(h, 32, x);
        if (strcmp(x, v[k].out) != 0) {
            printf("selftest: SHA-256 of \"%s\" is %s\n", v[k].in, x);
            g_fail++;
        }
    }
    {
        /* A million "a" (FIPS 180-2's third example), fed in pieces. */
        NetSha256 s;
        uint8_t a[1000];
        memset(a, 'a', sizeof(a));
        net_sha256_init(&s);
        for (k = 0; k < 1000; k++) net_sha256_add(&s, a, sizeof(a));
        net_sha256_end(&s, h);
        hex(h, 32, x);
        if (strcmp(x, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") != 0) {
            printf("selftest: SHA-256 of a million a is %s\n", x);
            g_fail++;
        }
    }
    /* SipHash-2-4's paper, appendix A: key 00..0f, message 00..0e. */
    for (k = 0; k < 16; k++) key[k] = (uint8_t)k;
    for (k = 0; k < 15; k++) msg[k] = (uint8_t)k;
    if (net_siphash(key, msg, 15) != 0xa129ca6149be45e5ull) {
        printf("selftest: SipHash-2-4 vector\n");
        g_fail++;
    }
    if (net_siphash(key, msg, 0) != 0x726fdb47dd0e0e31ull) {
        printf("selftest: SipHash-2-4 of the empty message\n");
        g_fail++;
    }
    {
        NetQuery q = {0x12345678, NET_ASK_USED};
        NetInfo in;
        NetHello he;
        NetChallenge c;
        NetRefuse r = {NET_REFUSE_FULL, "The game is full."};
        NetJoin j;
        NetSession s;
        NetReady re;
        NetVerify ve;
        NetCheck ch;
        NetVehicle vh;
        NetCars ca;
        NetEvent e;
        NetChat cht = {3, 255, "Hello from the loopback"};
        NetClock cl = {1, 77, 1234.5, 456.25};
        NetBye b = {1, "You have been booted"};
        NetCrossing cr = {0, 3, 456.789, 81.25f, 128};
        NetSessionEv se = {7, 1, 12, 100.0};
        NetStandings st;
        memset(&in, 0, sizeof(in));
        in.nonce = 99;
        fill_si(&in.si);
        memset(&he, 0, sizeof(he));
        he.platform = 1;
        for (k = 0; k < 16; k++) he.nonce[k] = (uint8_t)(k + 1);
        memset(&c, 0x5A, sizeof(c));
        c.flags = NET_CH_PASSWORD;
        memset(&j, 0, sizeof(j));
        strcpy(j.name, "Test Driver");
        j.nation = 164;
        j.unique_id = 4321;
        j.hz = 30;
        j.platform = 1;
        memset(&s, 0, sizeof(s));
        s.token = 0xCAFEBABE;
        s.node = 1;
        s.clock = 42.5;
        fill_si(&s.si);
        memset(&re, 0, sizeof(re));
        strcpy(re.veh, "OWCHALLENGE_06.veh");
        strcpy(re.skin, "OWC_06");
        memset(re.upgrade, 3, 8);
        memset(&ve, 0, sizeof(ve));
        ve.slot = 2;
        ve.clock = 99.5;
        ve.count = NET_SLOTS;
        for (k = 0; k < NET_SLOTS; k++) ve.car_slot[k] = (uint8_t)k, ve.laps[k] = (uint16_t)k, ve.time_ms[k] = (uint32_t)k * 1000u;
        memset(&ch, 0, sizeof(ch));
        ch.count = NET_CHECK_MAX;
        for (k = 0; k < NET_CHECK_MAX; k++) ch.kind[k] = (uint8_t)(1 + k % 15), memset(ch.sha[k], k, 32);
        memset(&vh, 0, sizeof(vh));
        vh.slot = 104;
        vh.role = NET_VR_PRESENT | NET_VR_AI;
        strcpy(vh.name, "A.I. Driver");
        strcpy(vh.veh, "OWCHALLENGE_06.veh");
        vh.pit = 51;
        vh.spot = 2;
        memset(&ca, 0, sizeof(ca));
        ca.count = NET_CARS_MAX;
        for (k = 0; k < NET_CARS_MAX; k++) {
            ca.car[k].slot = (uint8_t)k;
            ca.car[k].gear = (int8_t)(k % 8 - 1);
            ca.car[k].short_form = (uint8_t)(k & 1);
            ca.car[k].stamp_ms = 1000u * (uint32_t)k;
            memset(ca.car[k].data, 0x11, NET_CAR_BYTES);
            if (ca.car[k].short_form) {
                put_f32le(ca.car[k].data, 1.5f), put_f32le(ca.car[k].data + 4, 2.0f), put_f32le(ca.car[k].data + 8, -3.0f);
            } else {
                int m;
                for (m = 0; m < 3; m++) put_f32le(ca.car[k].data + 26 + 4 * m, 10.0f * (float)m), put_f32le(ca.car[k].data + 38 + 4 * m, 0.5f);
            }
        }
        memset(&e, 0, sizeof(e));
        e.slot = 1;
        e.stamp_ms = 5000;
        net_make_crossing(&e, &cr);
        ROUND(T_QUERY, net_write_query, net_read_query, NetQuery, q);
        ROUND(T_INFO, net_write_info, net_read_info, NetInfo, in);
        ROUND(T_HELLO, net_write_hello, net_read_hello, NetHello, he);
        ROUND(T_CHALLENGE, net_write_challenge, net_read_challenge, NetChallenge, c);
        ROUND(T_REFUSE, net_write_refuse, net_read_refuse, NetRefuse, r);
        ROUND(T_JOIN, net_write_join, net_read_join, NetJoin, j);
        ROUND(T_SESSION, net_write_session, net_read_session, NetSession, s);
        ROUND(T_READY, net_write_ready, net_read_ready, NetReady, re);
        ROUND(T_VERIFY, net_write_verify, net_read_verify, NetVerify, ve);
        ROUND(T_CHECK, net_write_check, net_read_check, NetCheck, ch);
        ROUND(T_VEHICLE, net_write_vehicle, net_read_vehicle, NetVehicle, vh);
        ROUND(T_CARS, net_write_cars, net_read_cars, NetCars, ca);
        ROUND(T_EVENT, net_write_event, net_read_event, NetEvent, e);
        ROUND(T_CHAT, net_write_chat, net_read_chat, NetChat, cht);
        {
            /* step 5: a sealed command */
            NetSeal sl;
            memset(&sl, 0, sizeof(sl));
            sl.count = 3, sl.size = 12;
            memset(sl.nonce, 0x11, 24), memset(sl.mac, 0x22, 16), memset(sl.data, 0x33, 12);
            ROUND(T_SEAL, net_write_seal, net_read_seal, NetSeal, sl);
        }
        {
            /* protocol 17: the re-simulation's ask, a window's part, its last part, a refusal; and a small window */
            NetRpAsk ra;
            NetRpWin rw;
            static RpWindow w;
            static RpwCall calls[RPW_CALLS_MIN];
            static uint8_t state[64], raw[8192];
            size_t m;
            int i;
            ra.serial = 7, ra.t0_ms = 61000, ra.t1_ms = 63500;
            ROUND(T_RPASK, net_write_rpask, net_read_rpask, NetRpAsk, ra);
            memset(&rw, 0, sizeof(rw));
            rw.serial = 7, rw.part = 0, rw.parts = 3, rw.total = 2 * NET_RP_PART + 10, rw.len = NET_RP_PART;
            memset(rw.data, 0x5a, sizeof(rw.data));
            ROUND(T_RPWIN, net_write_rpwin, net_read_rpwin, NetRpWin, rw);
            rw.part = 2, rw.len = 10;
            ROUND(T_RPWIN, net_write_rpwin, net_read_rpwin, NetRpWin, rw);
            rw.len = 11;
            {
                uint8_t b[NET_MTU];
                NetRpWin x;
                int nb = net_write_rpwin(b, NET_PAYLOAD, &rw);
                if (nb > 0 && net_read_rpwin(b, nb, &x)) printf("selftest: rpwin past its total taken\n"), g_fail++;
            }
            memset(&rw, 0, sizeof(rw));
            rw.serial = 8, rw.status = 3;
            ROUND(T_RPWIN, net_write_rpwin, net_read_rpwin, NetRpWin, rw);
            memset(&w, 0, sizeof(w));
            w.sig = 0x1234567890abcdefull, w.nkeys = 3, w.nports = 2, w.nsettings = 4;
            w.keys[0] = 1, w.keys[2] = 0.5f, w.ports[1] = 2, w.settings[3] = 9;
            for (i = 0; i < (int)sizeof(state); i++) state[i] = (uint8_t)(i * 7);
            w.state = state, w.state_bytes = sizeof(state);
            w.calls = RPW_CALLS_MIN, w.call = calls;
            for (i = 0; i < RPW_CALLS_MIN; i++) {
                RpwCall *c = &calls[i];
                memset(c, 0, sizeof(*c));
                /* steps of 1/360 s (one each), the environment the same but at the 20th call */
                c->clock1 = 60.0 + (i + 1) / 360.0, c->dt = 1.0f / 360, c->passes = 1, c->select_gear = PHYS_NO_GEAR;
                c->env.wx.air = 20, c->env.wx.track = 25, c->env.dent_clock = i < 20 ? 60.0f : 61.0f;
                c->env.pass_grid = 1;
                c->pass[0].throttle = 0.5f, c->pass[0].steer = -0.25f * (float)i / RPW_CALLS_MIN;
                if (i == 9) c->wake_mid = 1, c->wake_end[0][1] = 3.0f;
            }
            w.end_hash = 42, w.end_pos[0] = 100;
            m = rpw_write(&w, raw, sizeof(raw));
            {
                RpWindow back;
                if (!m || !rpw_read(raw, m, &back)) {
                    printf("selftest: the re-simulation's window does not read back\n"), g_fail++;
                } else {
                    uint8_t again[8192];
                    size_t m2 = rpw_write(&back, again, sizeof(again));
                    size_t c;
                    if (m2 != m || memcmp(raw, again, m) != 0) printf("selftest: the re-simulation's window differs once read\n"), g_fail++;
                    rpw_free(&back);
                    for (c = 0; c < m; c++) {
                        if (rpw_read(raw, c, &back)) {
                            printf("selftest: the re-simulation's window accepted cut at %d\n", (int)c), g_fail++;
                            rpw_free(&back);
                            break;
                        }
                    }
                    seed_add(T_RPW, raw, (int)m);
                }
            }
        }
        {
            /* protocol 22: a server's directory alone (netzip_dir): three members (one a program), read back in the
               directory's order with their names; the same with a member over another's place, or a name with "..",
               refused */
            static uint8_t d[600];
            static const char *const nm[3] = {"GameData/Vehicles/Car/car.veh", "rFm/Series.rfm", "Tools/patch.exe"};
            static const uint32_t lh[3] = {0, 1000, 2000};
            int pass;
            for (pass = 0; pass < 3; pass++) {
                NetZip z;
                char why[160];
                size_t at = 0, l;
                int i, r;
                uint8_t pre[4] = {0xA0, 0x0F, 0, 0}; /* 4000 bytes before the directory */
                for (i = 0; i < 3; i++) {
                    const char *s = pass == 2 && i == 1 ? "rFm/../Series.rfm" : nm[i];
                    uint8_t *h = d + at;
                    l = strlen(s);
                    memset(h, 0, 46);
                    h[0] = 0x50, h[1] = 0x4b, h[2] = 1, h[3] = 2;
                    h[16] = (uint8_t)(0x11 * (i + 1));                     /* its CRC-32 */
                    h[20] = 100, h[24] = 100;                              /* stored, 100 bytes */
                    h[28] = (uint8_t)l;
                    {
                        uint32_t o = pass == 1 && i == 2 ? lh[1] : lh[i];
                        h[42] = (uint8_t)o, h[43] = (uint8_t)(o >> 8);
                    }
                    memcpy(h + 46, s, l);
                    at += 46 + l;
                }
                {
                    uint8_t *e = d + at;
                    memset(e, 0, 22);
                    e[0] = 0x50, e[1] = 0x4b, e[2] = 5, e[3] = 6;
                    e[8] = 3, e[10] = 3;
                    e[12] = (uint8_t)at, e[13] = (uint8_t)(at >> 8);
                    e[16] = 0xA0, e[17] = 0x0F;
                    at += 22;
                }
                r = netzip_dir(d, at, 4000 + at, &z, why, sizeof(why));
                if (pass == 0) {
                    if (r != NETZIP_PROGRAM || z.n != 3 || strcmp(z.names + z.m[1].name, nm[1]) != 0 || z.m[2].lh != 2000 || z.m[0].crc != 0x11)
                        printf("selftest: zipdir: a sound directory not read back (%s)\n", why), g_fail++;
                    {
                        static uint8_t s[4 + sizeof(d)];
                        memcpy(s, pre, 4);
                        memcpy(s + 4, d, at);
                        seed_add(T_ZIPDIR, s, (int)(4 + at));
                    }
                } else if (r != NETZIP_REFUSED) {
                    printf("selftest: zipdir: %s taken\n", pass == 1 ? "two members at one place" : "a name with '..'"), g_fail++;
                }
                netzip_free(&z);
            }
        }
        {
            /* protocol 19: the cars in use, a full list in its 7 parts (the first and the last), an empty one, one held car;
               and a part whose count does not match its total refused */
            static NetUsed us;
            uint8_t ub[NET_MTU];
            int i;
            memset(&us, 0, sizeof(us));
            us.nonce = 0x01020304, us.serial = 9, us.total = NET_USED_MAX, us.parts = NET_USED_PARTS, us.count = NET_USED_PART;
            memset(us.sid, 0x42, 8);
            for (i = 0; i < NET_USED_PART; i++) {
                us.car[i].slot = (uint8_t)i;
                memset(us.car[i].veh, 'v', NET_VEH_MAX);
                memset(us.car[i].name, 'n', NET_NAME_MAX);
            }
            ROUND(T_USED, net_write_used, net_read_used, NetUsed, us);
            us.part = NET_USED_PARTS - 1, us.count = NET_USED_MAX - (NET_USED_PARTS - 1) * NET_USED_PART;
            ROUND(T_USED, net_write_used, net_read_used, NetUsed, us);
            us.count++;
            if (net_read_used(ub, net_write_used(ub, NET_PAYLOAD, &us), &us)) { printf("selftest: used past its total taken\n"); g_fail++; }
            memset(&us, 0, sizeof(us));
            us.parts = 1;
            ROUND(T_USED, net_write_used, net_read_used, NetUsed, us);
            us.total = 1, us.count = 1, us.car[0].slot = 3, us.car[0].held = 1;
            memset(us.car[0].tag, 0x77, 8);
            strcpy(us.car[0].veh, "AMS_GT_07.veh"), strcpy(us.car[0].name, "Driver");
            ROUND(T_USED, net_write_used, net_read_used, NetUsed, us);
            us.car[0].held = 0;
            if (net_read_used(ub, net_write_used(ub, NET_PAYLOAD, &us), &us)) { printf("selftest: used: a tag on a car not held taken\n"); g_fail++; }
        }
        ROUND(T_CLOCK, net_write_clock, net_read_clock, NetClock, cl);
        ROUND(T_BYE, net_write_bye, net_read_bye, NetBye, b);
        {
            /* protocol 16: the BYE that sends the clients back to the first server (IPv4 and IPv6), and the writer that
               refuses a family above 1 or the port 0 */
            NetBye b4, b6, bad;
            uint8_t wb[NET_MTU];
            memset(&b4, 0, sizeof(b4)), memset(&b6, 0, sizeof(b6));
            b4.reason = 8, b4.ip[0] = 127, b4.ip[3] = 1, b4.port = 34797;
            strcpy(b4.text, "The server goes back to the first server");
            b6.reason = 8, b6.v6 = 1, b6.ip[15] = 1, b6.port = 65535;
            ROUND(T_BYE, net_write_bye, net_read_bye, NetBye, b4);
            ROUND(T_BYE, net_write_bye, net_read_bye, NetBye, b6);
            bad = b4, bad.port = 0;
            if (net_write_bye(wb, NET_PAYLOAD, &bad) > 0) { printf("selftest: a BYE 8 with the port 0 is written\n"); g_fail++; }
            bad = b4, bad.v6 = 2;
            if (net_write_bye(wb, NET_PAYLOAD, &bad) > 0) { printf("selftest: a BYE 8 with the family 2 is written\n"); g_fail++; }
        }
        {
            /* step 5: the migration's messages (a NAME, a STATE, an ANNOUNCE) and a STATE's records, each read back */
            static NetMigrate mn, ms, ma;
            static NetMRec rr[7], back;
            uint8_t buf[NET_MG_SEALED];
            int at = 0;
            NetInner ni;
            memset(&mn, 0, sizeof(mn));
            mn.kind = NET_MG_NAME, mn.epoch = 7, mn.slot = 3;
            memset(mn.sid, 0x5A, 8), memset(mn.key, 0x21, 32), memset(mn.sig, 0x33, 64);
            memset(&ms, 0, sizeof(ms));
            ms.kind = NET_MG_STATE, ms.epoch = 7, ms.size = NET_MG_SEALED;
            memset(ms.nonce, 1, 24), memset(ms.mac, 2, 16), memset(ms.data, 0x44, NET_MG_SEALED);
            memset(&ma, 0, sizeof(ma));
            ma.kind = NET_MG_ANNOUNCE, ma.epoch = 7, ma.slot = 255, ma.clock = 1234.5;
            memset(ma.sid, 0x5A, 8), memset(ma.sig, 0x77, 64);
            ROUND(T_MIGRATE, net_write_migrate, net_read_migrate, NetMigrate, mn);
            ROUND(T_MIGRATE, net_write_migrate, net_read_migrate, NetMigrate, ms);
            ROUND(T_MIGRATE, net_write_migrate, net_read_migrate, NetMigrate, ma);
            {
                /* protocol 16: the two machines' return, the question (its zeros) and the signed answer as long */
                static NetMigrate mp, mh;
                uint8_t wp[NET_MTU], wh[NET_MTU], sb[96];
                int np, nh;
                memset(&mp, 0, sizeof(mp)), memset(&mh, 0, sizeof(mh));
                mp.kind = NET_MG_PROBE, mp.epoch = 7;
                memset(mp.sid, 0x5A, 8), memset(mp.nonce, 0x3C, 24);
                mh = mp, mh.kind = NET_MG_HOME;
                memset(mh.sig, 0x6B, 64);
                ROUND(T_MIGRATE, net_write_migrate, net_read_migrate, NetMigrate, mp);
                ROUND(T_MIGRATE, net_write_migrate, net_read_migrate, NetMigrate, mh);
                np = net_write_migrate(wp, NET_PAYLOAD, &mp), nh = net_write_migrate(wh, NET_PAYLOAD, &mh);
                if (np <= 0 || np != nh) { printf("selftest: HOME is not as long as PROBE\n"); g_fail++; }
                /* a PROBE with a signature is refused */
                if (nh > 0) {
                    wh[0] = NET_MG_PROBE;
                    if (net_read_migrate(wh, nh, &mh)) { printf("selftest: a PROBE with a signature is read\n"); g_fail++; }
                }
                /* HOME's signature covers its nonce: two nonces, two signed texts */
                {
                    uint8_t s2[96];
                    int n1, n2;
                    mh = mp, mh.kind = NET_MG_HOME;
                    n1 = net_mg_signed(&mh, sb);
                    mh.nonce[23] ^= 1;
                    n2 = net_mg_signed(&mh, s2);
                    if (n1 <= 0 || n1 != n2 || memcmp(sb, s2, (size_t)n1) == 0) { printf("selftest: HOME's signed text misses its nonce\n"); g_fail++; }
                }
            }
            memset(rr, 0, sizeof(rr));
            rr[0].type = NET_MR_PEER, rr[0].slot = 4, rr[0].token = 0x12345678u, rr[0].node = 3, rr[0].port = 34500, rr[0].ip[0] = 127, rr[0].ip[3] = 1;
            strcpy(rr[0].name, "Alice"), rr[0].uid = 77, rr[0].hz = 60, rr[0].platform = 1, rr[0].admin = 2, rr[0].ride = 255;
            memset(rr[0].secret, 9, 16), memset(rr[0].pkey, 8, 32), memset(rr[0].chan, 6, 32);
            memset(&ni, 0, sizeof(ni));
            for (k = 0; k < 4; k++) ni.bend[k] = -1.0f, ni.wear[k] = 0.25f;
            ni.fuel = 40.0f, ni.life = 3000.0f;
            rr[1].type = NET_MR_CAR, rr[1].slot = 2, rr[1].gear = 4, rr[1].laps = 12, rr[1].lap_open = 1, rr[1].s1 = 1, rr[1].lap_start = 700.0f;
            rr[1].best = 61.25f, rr[1].last = 62.5f;
            net_inner_pack(&ni, rr[1].inner);
            rr[2].type = NET_MR_SLOT, rr[2].slot = 0, rr[2].held = 290.0f;
            memset(rr[2].secret, 5, 16);
            rr[3].type = NET_MR_GONE, strcpy(rr[3].name, "Bob"), strcpy(rr[3].veh, "OWCHALLENGE_06.veh"), rr[3].laps = 9;
            rr[4].type = NET_MR_OPTS, rr[4].count = NET_MR_OPTS_MAX;
            for (k = 0; k < NET_MR_OPTS_MAX; k++) rr[4].opt[k] = (float)k * 0.5f;
            rr[5].type = NET_MR_SERVER, rr[5].pw_on = 1, strcpy(rr[5].admin_pw, "admin"), strcpy(rr[5].super_pw, "super"), rr[5].hold = 300;
            rr[6].type = NET_MR_ADMKEY, rr[6].admin = 2, strcpy(rr[6].name, "Carol");
            memset(rr[6].pkey, 0x4B, 32);
            for (k = 0; k < 7; k++) {
                uint8_t one[NET_MG_SEALED], two[NET_MG_SEALED];
                int w1 = net_write_mrec(one, NET_MG_SEALED, &rr[k]), w2;
                if (w1 <= 0 || net_read_mrec(one, w1, 0, &back) != w1) {
                    printf("selftest: state record %d does not read back\n", k), g_fail++;
                    continue;
                }
                w2 = net_write_mrec(two, NET_MG_SEALED, &back);
                if (w2 != w1 || memcmp(one, two, (size_t)w1) != 0) printf("selftest: state record %d differs once read\n", k), g_fail++;
                if (w1 > 1 && net_read_mrec(one, w1 - 1, 0, &back) >= 0) printf("selftest: state record %d accepted cut\n", k), g_fail++;
                if (at + w1 <= NET_MG_SEALED) memcpy(buf + at, one, (size_t)w1), at += w1;
            }
            seed_add(T_MREC, buf, at);
        }
        {
            /* The downloads' messages (netdl.h): an offer, a want, a manifest's part, a credit, a request, a chunk, a
               refusal. */
            static NetFiles fo, fw, fm, fc, fg, fd, fn;
            memset(&fo, 0, sizeof(fo));
            fo.kind = NET_FL_OFFER, fo.first = 0, fo.total = 3, fo.count = 3;
            fo.items[0].kind = NET_DL_RFM, strcpy(fo.items[0].name, "Series.rfm"), fo.items[0].files = 1, fo.items[0].bytes = 900;
            fo.items[1].kind = NET_DL_TRACK, strcpy(fo.items[1].name, "Track.gdb"), fo.items[1].files = 12, fo.items[1].bytes = 30000000;
            fo.items[2].kind = NET_DL_VEHICLE, strcpy(fo.items[2].name, "Car.veh"), fo.items[2].files = 40, fo.items[2].bytes = 20000000;
            memset(&fw, 0, sizeof(fw));
            fw.kind = NET_FL_WANT, fw.count = 2, fw.want[0] = 1, fw.want[1] = 2;
            memset(&fm, 0, sizeof(fm));
            fm.kind = NET_FL_MANIFEST, fm.item = 1, fm.file_first = 5, fm.count = 2;
            strcpy(fm.e[0].path, "GameData/Locations/Track/Track.gdb"), fm.e[0].size = 1674, memset(fm.e[0].sha, 0x11, 32);
            fm.e[0].wire = NET_WIRE_STORED, fm.e[0].wsize = 1674, fm.e[0].crc = 0x12345678u;
            strcpy(fm.e[1].path, "GameData/Locations/Track/Track.mas"), fm.e[1].size = 14791319, memset(fm.e[1].sha, 0x22, 32);
            fm.e[1].wire = NET_WIRE_DEFLATE, fm.e[1].wsize = 6000000, fm.e[1].crc = 0x9ABCDEF0u;
            memset(&fc, 0, sizeof(fc));
            fc.kind = NET_FL_CREDIT, fc.item = 2, fc.item_kind = NET_DL_VEHICLE, strcpy(fc.name, "Car.veh"), fc.total_files = 40;
            strcpy(fc.authors, "Made by the test"), strcpy(fc.source, "http://example.invalid/");
            fc.held = 2, strcpy(fc.held_text, "GameData/Vehicles/Car/odd:name.gmt (a ':' in a name)");
            memset(&fg, 0, sizeof(fg));
            fg.kind = NET_FL_GET, fg.item = 1, fg.stream = 7, fg.parts = 2, fg.part = 1, fg.offset = 4096, fg.rate = 1 << 20, fg.list_n = NET_DL_LIST;
            for (k = 0; k < NET_DL_LIST; k++) fg.list[k] = (uint16_t)(k * 7 % NET_DL_FILES);
            memset(&fd, 0, sizeof(fd));
            fd.kind = NET_FL_STOP, fd.item = 1, fd.stream = 7;
            {
                /* an archive sent whole, its pieces asked by runs, its map */
                static NetFiles fa, fp, fmap;
                memset(&fa, 0, sizeof(fa));
                fa.kind = NET_FL_ARCHIVE, fa.item = 3, strcpy(fa.name, "Some Mod v1.1.zip"), fa.asize = 722000000ull, fa.pieces = 2300;
                fa.members = 1043, fa.amask = 0x8000000000000005ull, fa.whole = 1;
                memset(fa.asha, 0x41, 32), memset(fa.cdsha, 0x42, 32), memset(fa.mapsha, 0x43, 32);
                ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fa);
                fa.whole = 0, strcpy(fa.source, "it holds a program (plugin.dll)");
                ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fa);
                memset(&fp, 0, sizeof(fp));
                fp.kind = NET_FL_GET, fp.mode = NET_GET_PIECES, fp.item = 3, fp.stream = 9, fp.parts = 3, fp.part = 2, fp.range_n = NET_DL_RANGES;
                for (k = 0; k < NET_DL_RANGES; k++) fp.ranges[k].first = (uint32_t)(k * 17), fp.ranges[k].count = 5;
                ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fp);
                memset(&fmap, 0, sizeof(fmap));
                fmap.kind = NET_FL_GET, fmap.mode = NET_GET_MAP, fmap.item = 3, fmap.stream = 10, fmap.parts = 1, fmap.range_n = 1;
                fmap.ranges[0].count = 1;
                ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fmap);
                {
                    /* protocol 22: an archive not sent whole with its directory offered, the directory asked, the members
                       asked as a part; a directory longer than the archive refused */
                    static NetFiles fdir, fmem, bad;
                    uint8_t b[NET_MTU];
                    int bn;
                    fa.whole = 0, fa.dirlen = 15000000u;
                    ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fa);
                    bad = fa;
                    bad.asize = 1000, bad.dirlen = 2000;
                    bn = net_write_files(b, NET_PAYLOAD, &bad);
                    if (bn <= 0 || net_read_files(b, bn, &bad)) printf("selftest: a directory longer than its archive taken\n"), g_fail++;
                    fdir = fmap;
                    fdir.mode = NET_GET_DIR, fdir.stream = 11;
                    ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fdir);
                    memset(&fmem, 0, sizeof(fmem));
                    fmem.kind = NET_FL_MEMBERS, fmem.item = NET_DL_IDS - 1, fmem.arc = 3, fmem.parts = 2, fmem.part = 1;
                    fmem.range_n = NET_DL_RANGES;
                    for (k = 0; k < NET_DL_RANGES; k++) fmem.ranges[k].first = (uint32_t)(k * 8000), fmem.ranges[k].count = 30;
                    ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fmem);
                }
            }
            memset(&fn, 0, sizeof(fn));
            fn.kind = NET_FL_NO, fn.item = 2, fn.file = 3, fn.why = 2;
            ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fo);
            ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fw);
            ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fm);
            {
                /* a trapped archive's sizes: more than deflate's ratio, or a stored file of two sizes: refused */
                static NetFiles bad;
                uint8_t b[NET_MTU];
                int bn;
                bad = fm;
                bad.e[1].size = bad.e[1].wsize * (NET_WIRE_RATIO + 1);
                bn = net_write_files(b, NET_PAYLOAD, &bad);
                if (bn <= 0 || net_read_files(b, bn, &bad)) printf("selftest: a manifest past deflate's ratio taken\n"), g_fail++;
                bad = fm;
                bad.e[0].wsize = bad.e[0].size + 1;
                bn = net_write_files(b, NET_PAYLOAD, &bad);
                if (bn <= 0 || net_read_files(b, bn, &bad)) printf("selftest: a stored file of two sizes taken\n"), g_fail++;
            }
            ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fc);
            ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fg);
            ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fd);
            ROUND(T_FILES, net_write_files, net_read_files, NetFiles, fn);
        }
        {
            /* The downloads' flow (netflow.h): a full segment, an acknowledgement with its whole map; then a stream of
               3000 segments through a line that loses one in twenty and reverses each batch, delivered whole and in
               order. */
            static NetFdata fdt;
            static NetFack fak;
            static NetFlowTx tx;
            static NetFlowRx rx;
            uint32_t taken = 0, sent = 0;
            double now = 1.0;
            int round_n;
            memset(&fdt, 0, sizeof(fdt));
            fdt.stream = 3, fdt.seq = 1234567, fdt.stamp = 99, fdt.item = 5, fdt.file = 4000, fdt.offset = 4000000000u, fdt.len = NET_FD_CHUNK;
            memset(fdt.data, 0x5A, NET_FD_CHUNK);
            ROUND(T_FDATA, net_write_fdata, net_read_fdata, NetFdata, fdt);
            memset(&fak, 0, sizeof(fak));
            fak.stream = 3, fak.cum = 1000, fak.window = NET_FLOW_RING, fak.flags = NET_FACK_RACING, fak.echo = 77, fak.hold = 16;
            fak.nranges = NET_FACK_RANGES;
            for (k = 0; k < NET_FACK_RANGES; k++) fak.ranges[k].start = (uint32_t)(k * 40), fak.ranges[k].len = 20;
            ROUND(T_FACK, net_write_fack, net_read_fack, NetFack, fak);
            if (!netflow_tx_open(&tx, now) || !netflow_rx_open(&rx)) printf("selftest: flow rings\n"), g_fail++;
            for (round_n = 0; round_n < 4000 && taken < 3000; round_n++) {
                static NetFdata batch[NET_FLOW_RING];
                int bn = 0, j;
                NetFlowSlot sl;
                const uint8_t *b;
                now += 0.016;
                netflow_tx_timers(&tx, now);
                for (;;) {
                    NetFlowSeg *g = netflow_tx_lost(&tx);
                    uint8_t *buf;
                    if (!g) {
                        if (sent >= 3000 || !(g = netflow_tx_reserve(&tx, &buf))) break;
                        g->len = NET_FD_CHUNK, g->offset = g->seq;
                        memset(buf, (int)(g->seq & 255), NET_FD_CHUNK);
                    }
                    if (!netflow_tx_may(&tx, now, g->len)) break;
                    if (g->state == NF_FREE) sent++;
                    netflow_tx_sent(&tx, g, now);
                    batch[bn].seq = g->seq, batch[bn].len = g->len, batch[bn].offset = g->offset, batch[bn].stamp = netflow_tx_stamp(&tx, now);
                    memcpy(batch[bn].data, netflow_tx_bytes(&tx, g), g->len);
                    bn++;
                }
                now += 0.015;
                for (j = bn - 1; j >= 0; j--)
                    if ((((batch[j].seq + 7919u * (uint32_t)round_n) * 2654435761u) >> 24) % 20 != 0) netflow_rx_put(&rx, &batch[j], now);
                while (netflow_rx_take(&rx, &sl, &b)) {
                    if (sl.offset != taken || b[0] != (uint8_t)(taken & 255)) {
                        printf("selftest: flow out of order\n"), g_fail++;
                        break;
                    }
                    taken++;
                }
                netflow_rx_ack(&rx, &fak, now, 0);
                now += 0.015;
                netflow_tx_ack(&tx, &fak, now);
            }
            if (taken < 3000 || !netflow_tx_idle(&tx)) printf("selftest: flow did not deliver its stream (%u of 3000)\n", taken), g_fail++;
            else printf("selftest: the downloads' flow: 3000 segments delivered in order through a lossy line in %d rounds, window %.0f\n", round_n, tx.cwnd);
            netflow_tx_close(&tx);
            netflow_rx_close(&rx);
        }
        {
            /* Step 4: the NAT message of each kind; the DHT's four queries and an answer with nodes, values and a token;
               the router's answers (SSDP, HTTP in chunks, a device's description, SOAP, NAT-PMP, PCP). */
            static NetNat na;
            static const char *const dht[] = {
                "d1:ad2:id20:abcdefghij0123456789e1:q4:ping1:t2:aa1:y1:qe",
                "d1:ad2:id20:abcdefghij01234567896:target20:mnopqrstuvwxyz123456e1:q9:find_node1:t2:aa1:y1:qe",
                "d1:ad2:id20:abcdefghij01234567899:info_hash20:mnopqrstuvwxyz123456e1:q9:get_peers1:t2:aa1:y1:qe",
                "d1:ad2:id20:abcdefghij012345678912:implied_porti1e9:info_hash20:mnopqrstuvwxyz1234564:porti6881e5:token8:aoeusnthe1:q13:"
                "announce_peer1:t2:aa1:y1:qe",
                "d2:ip6:\x01\x02\x03\x04\x1a\xe1" "1:rd2:id20:abcdefghij01234567895:nodes52:"
                "AAAAAAAAAAAAAAAAAAAA" "\xcb\x00\x71\x0a\x1a\xe1" "BBBBBBBBBBBBBBBBBBBB" "\xcb\x00\x71\x0b\x1a\xe1"
                "5:token8:tokentok6:valuesl6:" "\xcb\x00\x71\x0c\x86\x19" "6:" "\xcb\x00\x71\x0d\x86\x19"
                "ee1:t4:TTTT1:v4:OR\x00\x01" "1:y1:re",
                "d1:eli201e23:A Generic Error Ocurrede1:t4:TTTT1:y1:ee"};
            static const char ssdp[] = "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n"
                                       "LOCATION: http://192.168.1.1:5000/rootDesc.xml\r\n\r\n";
            static const char http[] = "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\nTransfer-Encoding: chunked\r\n\r\n1b\r\n<?xml version=\"1.0\"?><root>\r\n"
                                       "7\r\n</root>\r\n0\r\n\r\n";
            static const char desc[] = "<?xml version=\"1.0\"?><root><URLBase>http://192.168.1.1:5000</URLBase><device><serviceList><service>"
                                       "<serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL>/ctl/IPConn</controlURL>"
                                       "</service><service><serviceType>urn:schemas-upnp-org:service:WANPPPConnection:1</serviceType>"
                                       "<controlURL>http://192.168.1.1:5000/ctl/PPP</controlURL></service></serviceList></device></root>";
            static const char soap[] = "<?xml version=\"1.0\"?><s:Envelope><s:Body><u:GetExternalIPAddressResponse><NewExternalIPAddress>198.51.100.23"
                                       "</NewExternalIPAddress></u:GetExternalIPAddressResponse></s:Body></s:Envelope>";
            static const char fault[] = "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>718</errorCode></UPnPError></detail></s:Fault>"
                                        "</s:Body></s:Envelope>";
            static const uint8_t pmp[16] = {0, 129, 0, 0, 0, 0, 0, 9, 0x86, 0x5d, 0x86, 0x5d, 0, 0, 0x0e, 0x10};
            static const uint8_t pmp_ext[12] = {0, 128, 0, 0, 0, 0, 0, 9, 198, 51, 100, 23};
            uint8_t pcp[60];
            int kk;
            {
                /* The setups (NET_SVM): a part, a setup put together from two parts, the text's reader on a setup as the
                   port's garage writes it (the port's own words, no file of the game), its notes blanked on the sending
                   side, a line of another kind refused, and a driver's name made a file name. */
                static const char svm_text[] =
                    "VehicleClassSetting=\"OWC OWChallenge\"\r\nUpgradeSetting=(0,0)\r\n//VEH=GAMEDATA\\VEHICLES\\TEST\\TEST.VEH\r\n"
                    "//UpgradeClass=\r\n//Note: settings commented out if using the default\r\n\r\n[GENERAL]\r\nNotes=\"my own notes\"\r\n"
                    "Symmetric=1\r\n//CGRightSetting=0//50.0:50.0\r\nFuelSetting=40//40L (12 laps)\r\n\r\n[FRONTWING]\r\nFWSetting=7//8\r\n"
                    "\r\n[DRIVELINE]\r\nFinalDriveSetting=3//3.95:1\r\nGear1Setting=12//13/39 (3.000)\r\nGear2Setting=14//15/34\r\n\r\n"
                    "[FRONTLEFT]\r\nCamberSetting=21//-1.8 deg\r\nPressureSetting=10//140 kPa\r\n\r\n[BASIC]\r\nDownforce=0.500000\r\n"
                    "Balance=0.500000\r\nRide=0.500000\r\nGearing=0.500000\r\nCustom=1\r\n\r\n";
                static char out[NET_SVM_MAX + 2];
                static NetSvm sv;
                static NetSvmRx rx;
                char why[96], base[64];
                int len, r1, r2;
                len = netsvm_check(svm_text, (int)sizeof(svm_text) - 1, out, (int)sizeof(out), 0, why, sizeof(why));
                if (len <= 0 || strstr(out, "\r") || !strstr(out, "Notes=\"my own notes\"\n")) printf("selftest: svm text (%s)\n", why), g_fail++;
                seed_add(T_SVMTEXT, (const uint8_t *)svm_text, (int)sizeof(svm_text) - 1);
                len = netsvm_check(svm_text, (int)sizeof(svm_text) - 1, out, (int)sizeof(out), 1, why, sizeof(why));
                if (len <= 0 || strstr(out, "my own notes") || !strstr(out, "Notes=\"\"\n")) printf("selftest: svm notes blanked\n"), g_fail++;
                if (netsvm_check("[GENERAL]\nPluginFile=evil.dll\n", 30, out, (int)sizeof(out), 0, why, sizeof(why)) != 0)
                    printf("selftest: svm took a key of another kind\n"), g_fail++;
                if (netsvm_check("[ENGINE]\nRevLimitSetting=1234567\n", 33, out, (int)sizeof(out), 0, why, sizeof(why)) != 0)
                    printf("selftest: svm took a 7-digit notch\n"), g_fail++;
                if (netsvm_check("[ENGINE]\nRevLimitSetting=123456\n", 32, out, (int)sizeof(out), 0, why, sizeof(why)) != 32)
                    printf("selftest: svm refused a 6-digit notch (%s)\n", why), g_fail++;
                netsvm_file_base(" ..\\COM1.Racer/<x>.", base, sizeof(base));
                if (strcmp(base, ".._COM1.Racer__x_") != 0) printf("selftest: svm file name \"%s\"\n", base), g_fail++;
                netsvm_file_base("aux", base, sizeof(base));
                if (strcmp(base, "_aux") != 0) printf("selftest: svm reserved name \"%s\"\n", base), g_fail++;
                memset(&sv, 0, sizeof(sv));
                sv.what = NET_SVM_SENT, sv.from = 3, sv.to = 255, sv.serial = 9, sv.part = 0, sv.parts = 2, sv.total = NET_SVM_PART + 100;
                sv.len = NET_SVM_PART;
                memset(sv.data, 'a', sizeof(sv.data));
                {
                    static char whole[NET_SVM_PART + 100];
                    memset(whole, 'a', sizeof(whole));
                    net_sha256(whole, sizeof(whole), sv.sha);
                }
                ROUND(T_SVM, net_write_svm, net_read_svm, NetSvm, sv);
                r1 = netsvm_rx_add(&rx, &sv);
                sv.part = 1, sv.len = 100;
                ROUND(T_SVM, net_write_svm, net_read_svm, NetSvm, sv);
                r2 = netsvm_rx_add(&rx, &sv);
                if (r1 != 0 || r2 != 1 || rx.got != NET_SVM_PART + 100 || rx.text[rx.got] != 0) printf("selftest: svm parts put together\n"), g_fail++;
                sv.part = 1;
                if (netsvm_rx_add(&rx, &sv) != -1) printf("selftest: svm part out of turn taken\n"), g_fail++;
                /* a byte changed on the way: the whole refused by its SHA-256 */
                sv.part = 0, sv.len = NET_SVM_PART;
                netsvm_rx_add(&rx, &sv);
                sv.part = 1, sv.len = 100, sv.data[5] = 'b';
                if (netsvm_rx_add(&rx, &sv) != -2) printf("selftest: svm changed on the way taken\n"), g_fail++;
            }
            for (kk = 1; kk <= NET_NAT_KINDS; kk++) {
                int f6;
                for (f6 = 0; f6 < 4; f6++) {
                    /* (protocol 10: each address IPv4 or IPv6) */
                    memset(&na, 0, sizeof(na));
                    na.kind = (uint8_t)kk, na.which = (uint8_t)(kk & 1), na.nonce = 0x01020304u * (unsigned)kk, na.id = 77;
                    na.a_v6 = (uint8_t)(f6 & 1), na.b_v6 = (uint8_t)(f6 >> 1);
                    if (na.a_v6) memcpy(na.a_ip, g_ffrom6.ip, 16);
                    else na.a_ip[0] = 198, na.a_ip[3] = 7;
                    if (na.b_v6) memcpy(na.b_ip, g_ffrom6.ip, 16), na.b_ip[15] = 0x0f;
                    else na.b_ip[0] = 198, na.b_ip[3] = 8;
                    na.a_port = 34297, na.b_port = 34397;
                    na.port[0] = 34397, na.port[1] = 34297;
                    ROUND(T_NAT, net_write_nat, net_read_nat, NetNat, na);
                }
            }
            for (kk = 0; kk < (int)(sizeof(dht) / sizeof(dht[0])); kk++) {
                int len = kk == 4 ? 213 : (int)strlen(dht[kk]);
                if (kk == 4) {
                    const char *e = dht[kk];
                    for (len = 0; !(e[len] == 'r' && e[len + 1] == 'e' && e[len + 2] == 0); len++) {
                    }
                    len += 2;
                }
                if (!dht_bencode_check((const uint8_t *)dht[kk], len)) printf("selftest: a DHT message refused (%d)\n", kk), g_fail++;
                seed_add(T_DHT, (const uint8_t *)dht[kk], len);
                if (kk < 4) seed_add(T_DHT6, (const uint8_t *)dht[kk], len);
                if (kk == 4) {
                    /* the rendezvous's reflection: the answer's "ip" (1.2.3.4:6881) and its transaction number "TTTT" */
                    uint32_t tid = 0;
                    PlatAddr seen;
                    if (!dht_reflect_answer((const uint8_t *)dht[kk], len, &tid, &seen) || tid != 0x54545454u || seen.ip[0] != 1 || seen.ip[3] != 4 ||
                        seen.port != 6881)
                        printf("selftest: the reflection's answer misread\n"), g_fail++;
                    if (dht_reflect_answer((const uint8_t *)dht[0], (int)strlen(dht[0]), &tid, &seen))
                        printf("selftest: a query taken as the reflection's answer\n"), g_fail++;
                    seed_add(T_REFLECT, (const uint8_t *)dht[kk], len);
                    seed_add(T_REFLECT, (const uint8_t *)"d2:ip6:\x7f\x00\x00\x01\x86\x19" "1:rd2:id20:abcdefghij0123456789e1:t4:TTTT1:y1:re", 61);
                    {
                        /* an IPv6 answer's "ip" (18 bytes): [::1]:6681 */
                        static const char r6[] = "d2:ip18:\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x01\x1a\x19" "1:rd2:id20:abcdefghij0123456789e1:t4:TTTT1:y1:re";
                        if (!dht_reflect_answer((const uint8_t *)r6, (int)sizeof(r6) - 1, &tid, &seen) || !seen.v6 || seen.ip[15] != 1 || seen.port != 6681)
                            printf("selftest: the reflection's IPv6 answer misread\n"), g_fail++;
                        seed_add(T_REFLECT, (const uint8_t *)r6, (int)sizeof(r6) - 1);
                    }
                }
            }
            seed_add(T_SSDP, (const uint8_t *)ssdp, (int)strlen(ssdp));
            seed_add(T_HTTP, (const uint8_t *)http, (int)strlen(http));
            seed_add(T_DESC, (const uint8_t *)desc, (int)strlen(desc));
            {
                /* IPv6 (protocol 10, BEP 32): the IPv6 firewall's service in a description; a find_node and a get_peers that
                   want both families' nodes; an IPv6 node's answer with nodes6, values of 18 bytes and its "ip" */
                static const char desc6[] = "<?xml version=\"1.0\"?><root><device><serviceList><service><serviceType>"
                                            "urn:schemas-upnp-org:service:WANIPv6FirewallControl:1</serviceType><controlURL>/ctl/IP6FCtl</controlURL>"
                                            "</service></serviceList></device></root>";
                static const char want[] = "d1:ad2:id20:abcdefghij01234567896:target20:mnopqrstuvwxyz1234564:wantl2:n42:n6ee1:q9:find_node1:t2:aa1:y1:qe";
                static const char want2[] = "d1:ad2:id20:abcdefghij01234567899:info_hash20:mnopqrstuvwxyz1234564:wantl2:n6ee1:q9:get_peers1:t2:aa1:y1:qe";
                static const char ans6[] = "d2:ip18:\x2a\x00\x14\x50\x40\x07\x08\x0b\0\0\0\0\0\0\x20\x0f\x1a\xe1"
                                           "1:rd2:id20:abcdefghij01234567896:nodes638:CCCCCCCCCCCCCCCCCCCC\x2a\x00\x14\x50\x40\x07\x08\x0b\0\0\0\0\0\0\x20\x10\x1a\xe1"
                                           "5:token8:tokentok6:valuesl18:\x2a\x00\x14\x50\x40\x07\x08\x0b\0\0\0\0\0\0\x20\x11\x86\x19" "ee"
                                           "1:t4:TTTT1:v4:OR\x00\x01" "1:y1:re";
                char control[256];
                if (!netgate_parse_description6(desc6, (int)strlen(desc6), (const unsigned char *)"\xc0\xa8\x01\x01", 5000, control, sizeof(control)) ||
                    strcmp(control, "http://192.168.1.1:5000/ctl/IP6FCtl") != 0)
                    printf("selftest: the IPv6 firewall's service misread\n"), g_fail++;
                if (!dht_bencode_check((const uint8_t *)want, (int)strlen(want)) || !dht_bencode_check((const uint8_t *)want2, (int)strlen(want2)) ||
                    !dht_bencode_check((const uint8_t *)ans6, (int)sizeof(ans6) - 1))
                    printf("selftest: an IPv6 DHT message refused\n"), g_fail++;
                seed_add(T_DESC6, (const uint8_t *)desc6, (int)strlen(desc6));
                seed_add(T_DESC6, (const uint8_t *)desc, (int)strlen(desc));
                seed_add(T_DHT, (const uint8_t *)want, (int)strlen(want));
                seed_add(T_DHT6, (const uint8_t *)want, (int)strlen(want));
                seed_add(T_DHT6, (const uint8_t *)want2, (int)strlen(want2));
                seed_add(T_DHT6, (const uint8_t *)ans6, (int)sizeof(ans6) - 1);
            }
            {
                /* BEP 44 (the DHT made reliable): its vectors through a node (their get and put kept as the DHT's seeds), a
                   player's record's fields; the record's seeds */
                int b44 = bep44_vectors();
                printf("selftest: BEP 44's vectors %s (signatures, targets, a forged one refused; SHA-1)\n", b44 ? "match" : "FAIL");
                if (!b44) g_fail++;
                static const char rec6[] = "d2:a618:\x2a\x00\x14\x50\x40\x07\x08\x0b\0\0\0\0\0\0\x20\x0f\x1a\xe1" "1:hi0e1:pi12ee";
                seed_add(T_ITEM, (const uint8_t *)k_rec4, (int)sizeof(k_rec4) - 1);
                seed_add(T_ITEM, (const uint8_t *)rec6, (int)sizeof(rec6) - 1);
            }
            seed_add(T_SOAP, (const uint8_t *)soap, (int)strlen(soap));
            seed_add(T_SOAP, (const uint8_t *)fault, (int)strlen(fault));
            seed_add(T_NATPMP, pmp, 16);
            seed_add(T_NATPMP, pmp_ext, 12);
            memset(pcp, 0, sizeof(pcp));
            pcp[0] = 2, pcp[1] = 0x81, pcp[7] = 0x10, pcp[6] = 0x0e;
            {
                static const uint8_t nonce[12] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2};
                memcpy(pcp + 24, nonce, 12);
            }
            pcp[36] = 17, pcp[40] = 0x86, pcp[41] = 0x5d, pcp[42] = 0x86, pcp[43] = 0x5d, pcp[54] = pcp[55] = 0xFF, pcp[56] = 198, pcp[57] = 51,
            pcp[58] = 100, pcp[59] = 23;
            seed_add(T_PCP, pcp, 60);
            {
                static const unsigned char gw[4] = {192, 168, 1, 1};
                char loc[256], ctl[256], svc[96];
                const uint8_t *body;
                int st, bl, code;
                unsigned char ext[4] = {0, 0, 0, 0};
                static uint8_t scr[4096];
                if (!netgate_parse_ssdp((const uint8_t *)ssdp, (int)strlen(ssdp), gw, loc, sizeof(loc))) printf("selftest: SSDP\n"), g_fail++;
                if (!netgate_parse_http((const uint8_t *)http, (int)strlen(http), &st, &body, &bl, scr, 4096) || st != 200 || bl != 34)
                    printf("selftest: HTTP chunked (%d bytes)\n", bl), g_fail++;
                if (!netgate_parse_description(desc, (int)strlen(desc), gw, 80, ctl, sizeof(ctl), svc, sizeof(svc)) ||
                    strcmp(ctl, "http://192.168.1.1:5000/ctl/IPConn") != 0)
                    printf("selftest: description\n"), g_fail++;
                if (!netgate_parse_soap(soap, (int)strlen(soap), &code, ext) || code || ext[0] != 198) printf("selftest: SOAP\n"), g_fail++;
                if (!netgate_parse_soap(fault, (int)strlen(fault), &code, ext) || code != 718) printf("selftest: SOAP fault\n"), g_fail++;
                {
                    /* the fault's description, AddAnyPortMapping's reserved port, the table's entry */
                    static const char any[] = "<s:Envelope><s:Body><u:AddAnyPortMappingResponse xmlns:u=\"urn:schemas-upnp-org:service:"
                                              "WANIPConnection:2\"><NewReservedPort>40017</NewReservedPort></u:AddAnyPortMappingResponse>"
                                              "</s:Body></s:Envelope>";
                    static const char entry[] = "<s:Envelope><s:Body><u:GetSpecificPortMappingEntryResponse><NewInternalPort>34397"
                                                "</NewInternalPort><NewInternalClient>192.168.1.141</NewInternalClient><NewEnabled>1"
                                                "</NewEnabled></u:GetSpecificPortMappingEntryResponse></s:Body></s:Envelope>";
                    static const char fault2[] = "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>501</errorCode><errorDescription>"
                                                 "Action Failed</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
                    char v[24];
                    if (!netgate_parse_soap_value(fault2, (int)strlen(fault2), "errorDescription", v, sizeof(v)) || strcmp(v, "Action Failed") != 0)
                        printf("selftest: SOAP fault's description\n"), g_fail++;
                    if (!netgate_parse_soap_value(any, (int)strlen(any), "NewReservedPort", v, sizeof(v)) || strcmp(v, "40017") != 0)
                        printf("selftest: SOAP reserved port\n"), g_fail++;
                    if (!netgate_parse_soap_value(entry, (int)strlen(entry), "NewInternalClient", v, sizeof(v)) || strcmp(v, "192.168.1.141") != 0)
                        printf("selftest: SOAP table entry\n"), g_fail++;
                    seed_add(T_SOAP, (const uint8_t *)fault2, (int)strlen(fault2));
                    seed_add(T_SOAP, (const uint8_t *)any, (int)strlen(any));
                    seed_add(T_SOAP, (const uint8_t *)entry, (int)strlen(entry));
                }
            }
        }
        {
            NetCrossing back;
            NetSessionEv sback;
            NetStandings stb;
            if (!net_read_crossing(&e, &back) || back.lap != 3 || back.crossing != cr.crossing) printf("selftest: crossing\n"), g_fail++;
            seed_add(T_EVENTS, e.data, e.size);
            net_make_session_ev(&e, &se);
            if (!net_read_session_ev(&e, &sback) || sback.serial != 12 || sback.how != 1) printf("selftest: session event\n"), g_fail++;
            seed_add(T_EVENTS, e.data, e.size);
            memset(&st, 0, sizeof(st));
            st.count = NET_SLOTS;
            for (k = 0; k < NET_SLOTS; k++) st.slot[k] = (uint8_t)(NET_SLOTS - 1 - k);
            net_make_standings(&e, &st);
            if (!net_read_standings(&e, &stb) || stb.count != NET_SLOTS || stb.slot[0] != NET_SLOTS - 1) printf("selftest: standings\n"), g_fail++;
            seed_add(T_EVENTS, e.data, e.size);
            net_make_grid(&e, &st);
            if (!net_read_grid(&e, &stb) || net_read_standings(&e, &stb)) printf("selftest: grid\n"), g_fail++;
            st.slot[1] = st.slot[0];
            net_make_grid(&e, &st);
            if (net_read_grid(&e, &stb)) printf("selftest: a slot twice in the grid accepted\n"), g_fail++;
            {
                NetControl c0, c1;
                NetStatus s0 = {2, 6, 12, 345.5f}, s1;
                NetPenalty p0 = {1, 0, 30}, p1;
                int d1;
                memset(&c0, 0, sizeof(c0));
                c0.serial = 9, c0.session = 7, c0.phase = 4, c0.started = 1, c0.yellow = 0, c0.extra_laps = 2, c0.race_laps = 5;
                c0.formation_t0 = -1.0f, c0.lights_t0 = 40.5f, c0.green_at = 47.25f, c0.green_time = -1.0f;
                c0.zones = NET_ZONES;
                for (k = 0; k < NET_ZONES; k++) c0.zone_dist[k] = 100.0f * (float)k, c0.zone_until[k] = 50.0f + (float)k;
                net_make_control(&e, &c0);
                if (!net_read_control(&e, &c1) || c1.lights_t0 != 40.5f || c1.zones != NET_ZONES || c1.zone_until[3] != 53.0f)
                    printf("selftest: race control\n"), g_fail++;
                seed_add(T_EVENTS, e.data, e.size);
                net_make_status(&e, &s0);
                if (!net_read_status(&e, &s1) || s1.status != 2 || s1.finish_t != 345.5f) printf("selftest: status\n"), g_fail++;
                seed_add(T_EVENTS, e.data, e.size);
                net_make_penalty(&e, &p0);
                if (!net_read_penalty(&e, &p1) || p1.secs != 30) printf("selftest: penalty\n"), g_fail++;
                seed_add(T_EVENTS, e.data, e.size);
                net_make_laps(&e, -3);
                if (!net_read_laps(&e, &d1) || d1 != -3) printf("selftest: laps\n"), g_fail++;
                seed_add(T_EVENTS, e.data, e.size);
                {
                    /* Protocol 15: the cars' effects (a compact state, a backfire, a wall skid). */
                    NetFx f0, f1;
                    memset(&f0, 0, sizeof(f0));
                    f0.count = 3;
                    f0.rec[0].slot = 4, f0.rec[0].kind = 0, f0.rec[0].dt_ms = -25, f0.rec[0].n = 16;
                    for (k = 0; k < 16; k++) f0.rec[0].state[k] = (uint8_t)(k * 17);
                    f0.rec[1].slot = 7, f0.rec[1].kind = 1, f0.rec[1].dt_ms = 0;
                    f0.rec[2].slot = 104, f0.rec[2].kind = 2, f0.rec[2].dt_ms = 125;
                    f0.rec[2].wall[0] = -120.5f, f0.rec[2].wall[1] = 3.25f, f0.rec[2].wall[2] = 880.0f;
                    f0.rec[2].wall[3] = 1.0f, f0.rec[2].wall[4] = 0, f0.rec[2].wall[5] = -1.0f, f0.rec[2].wall[6] = 0.5f;
                    net_make_fx(&e, &f0);
                    if (!net_read_fx(&e, &f1) || f1.count != 3 || f1.rec[0].n != 16 || memcmp(f1.rec[0].state, f0.rec[0].state, 16) != 0 ||
                        f1.rec[0].dt_ms != -25 || f1.rec[1].kind != 1 || f1.rec[2].wall[2] != 880.0f || f1.rec[2].wall[5] != -1.0f ||
                        f1.rec[2].dt_ms != 125)
                        printf("selftest: effects\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    f0.rec[0].n = 6;
                    net_make_fx(&e, &f0);
                    e.data[5] = 7; /* a compact state of 7 bytes */
                    if (net_read_fx(&e, &f1)) printf("selftest: an effects' state of 7 bytes accepted\n"), g_fail++;
                }
                {
                    /* Protocol 15: a pit stop. */
                    NetStop p0, p1;
                    memset(&p0, 0, sizeof(p0));
                    p0.state = 3, p0.plan = 9, p0.call = 301.5f, p0.app = 304.25f, p0.t0 = 309.0f, p0.until = 318.5f;
                    for (k = 0; k < 4; k++) p0.up[k] = 309.5f + (float)k, p0.down[k] = k == 1 ? 0 : 314.0f + (float)k;
                    p0.flow_t0 = 309.5f, p0.flow_end = 317.0f;
                    net_make_stop(&e, &p0);
                    if (!net_read_stop(&e, &p1) || memcmp(&p0, &p1, sizeof(p0)) != 0) printf("selftest: pit stop\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    e.data[0] = 1; /* a state the game has not */
                    if (net_read_stop(&e, &p1)) printf("selftest: a pit stop of state 1 accepted\n"), g_fail++;
                }
                {
                    /* Protocol 20: a car's damage, its body's operations then its hubs. */
                    NetDamage d0, d1;
                    memset(&d0, 0, sizeof(d0));
                    d0.kind = 0, d0.count = NET_DMG_OPS;
                    for (k = 0; k < NET_DMG_OPS; k++) {
                        d0.op[k].type = (uint8_t)(k == 4 ? 2 : 0), d0.op[k].time = 120.25f + (float)k;
                        d0.op[k].p[0] = 0.5f, d0.op[k].p[1] = 0.25f, d0.op[k].p[2] = -1.5f + (float)k, d0.op[k].v[0] = -0.125f, d0.op[k].v[2] = 0.0625f;
                    }
                    net_make_damage(&e, &d0);
                    if (!net_read_damage(&e, &d1) || memcmp(&d0, &d1, sizeof(d0)) != 0) printf("selftest: damage's operations\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    e.data[1] = NET_DMG_OPS + 1; /* more operations than an event holds */
                    if (net_read_damage(&e, &d1)) printf("selftest: a damage of %d operations accepted\n", NET_DMG_OPS + 1), g_fail++;
                    memset(&d0, 0, sizeof(d0));
                    d0.kind = 1, d0.time = 431.5f, d0.semi = 0x30u, d0.cut = 0x4u;
                    d0.shift[1][0] = -0.05f, d0.shift[1][2] = 0.1f, d0.turn[1][0] = 0.0698f, d0.turn[1][1] = -0.0349f, d0.set[1] = 1.25f;
                    net_make_damage(&e, &d0);
                    if (!net_read_damage(&e, &d1) || memcmp(&d0, &d1, sizeof(d0)) != 0) printf("selftest: damage's hubs\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    e.data[0] = 2; /* a kind the protocol has not */
                    if (net_read_damage(&e, &d1)) printf("selftest: a damage of kind 2 accepted\n"), g_fail++;
                }
                /* Protocol 3: the safety car's state in the race control, the weather's setup and state. */
                c0.sc = NET_SC_SHOWN | NET_SC_ON | NET_SC_WAIT;
                net_make_control(&e, &c0);
                if (!net_read_control(&e, &c1) || c1.sc != c0.sc) printf("selftest: race control's safety car\n"), g_fail++;
                seed_add(T_EVENTS, e.data, e.size);
                c0.sc = NET_SC_ON;
                net_make_control(&e, &c0);
                if (net_read_control(&e, &c1)) printf("selftest: a safety car leading but not shown accepted\n"), g_fail++;
                {
                    NetWeather w0, w1;
                    memset(&w0, 0, sizeof(w0));
                    w0.serial = 7, w0.seed = 0xDEADBEEFu, w0.m4_seed = 12345u, w0.mode = 6, w0.start = 50400.0, w0.scale = 2.5f;
                    strcpy(w0.cloud_s, "CLOUDS3.DDS");
                    strcpy(w0.cloud_r, "cloudr_1.tga");
                    net_make_weather(&e, &w0);
                    if (!net_read_weather(&e, &w1) || w1.seed != w0.seed || w1.start != w0.start || strcmp(w1.cloud_r, w0.cloud_r) != 0)
                        printf("selftest: weather setup\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    strcpy(w0.cloud_s, "CLOUDS../x");
                    net_make_weather(&e, &w0);
                    if (net_read_weather(&e, &w1)) printf("selftest: a cloud map with a path accepted\n"), g_fail++;
                    strcpy(w0.cloud_s, "SKY1.DDS");
                    net_make_weather(&e, &w0);
                    if (net_read_weather(&e, &w1)) printf("selftest: a cloud map of another name accepted\n"), g_fail++;
                    w0.what = 1;
                    for (k = 0; k < 12; k++) w0.state[k] = (uint8_t)(17 * k);
                    w0.state[12] = 0x80 | 56;
                    w0.state[13] = 4;
                    net_make_weather(&e, &w0);
                    if (!net_read_weather(&e, &w1) || memcmp(w1.state, w0.state, 14) != 0) printf("selftest: weather state\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    w0.state[13] = 250;
                    net_make_weather(&e, &w0);
                    if (net_read_weather(&e, &w1)) printf("selftest: a weather scale over 60 accepted\n"), g_fail++;
                }
                {
                    /* Protocol 4: the penalty mass, a passenger's ride, a hot swap's time and state, a setup's part. */
                    NetRide r0, r1;
                    NetSwap x0, x1;
                    NetSetup u0, u1;
                    int kg;
                    net_make_mass(&e, 150);
                    if (!net_read_mass(&e, &kg) || kg != 150) printf("selftest: mass\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    memset(&r0, 0, sizeof(r0));
                    r0.ride = 3, r0.old = 255;
                    strcpy(r0.name, "Client2");
                    net_make_ride(&e, &r0);
                    if (!net_read_ride(&e, &r1) || r1.ride != 3 || r1.old != 255 || strcmp(r1.name, "Client2") != 0) printf("selftest: ride\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    r0.ride = 200;
                    net_make_ride(&e, &r0);
                    if (net_read_ride(&e, &r1)) printf("selftest: a ride of slot 200 accepted\n"), g_fail++;
                    memset(&x0, 0, sizeof(x0));
                    x0.slot = 3, x0.at = 123.5f;
                    strcpy(x0.name, "Client2");
                    net_make_swap(&e, &x0);
                    if (!net_read_swap(&e, &x1) || x1.has_state || x1.at != 123.5f) printf("selftest: swap time\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    {
                        /* Protocol 5: the game's 120 bytes of the car's inner state, packed and read back. */
                        NetInner n0, n1;
                        int w;
                        memset(&n0, 0, sizeof(n0));
                        for (w = 0; w < 4; w++) {
                            n0.flat[w] = (uint8_t)(w == 2);
                            n0.bend[w] = w == 1 ? 0.5f : 0.0f;
                            n0.tread[w][0] = 350.0f, n0.tread[w][1] = 355.5f, n0.tread[w][2] = 360.25f;
                            n0.carcass[w] = 340.0f, n0.wear[w] = 0.875f, n0.brake_temp[w] = 700.0f;
                            n0.disc[w] = 0.032f, n0.disc_fail[w] = 0.0225f;
                        }
                        n0.fuel = 42.5f, n0.aero[1] = 0.1f, n0.aero[4] = 0.2f, n0.life = 3.4028235e38f;
                        net_inner_pack(&n0, x0.inner);
                        if (!net_inner_unpack(x0.inner, &n1) || n1.flat[2] != 1 || n1.bend[0] != -1.0f || fabsf(n1.bend[1] - 0.5f) > 1e-4f ||
                            fabsf(n1.tread[3][2] - 360.25f) > 0.02f || fabsf(n1.wear[0] - 0.875f) > 1e-4f || fabsf(n1.brake_temp[1] - 700.0f) > 0.1f ||
                            fabsf(n1.disc[0] - 0.032f) > 2e-6f || n1.fuel != 42.5f || n1.life != 3.4028235e38f)
                            printf("selftest: swap inner\n"), g_fail++;
                    }
                    x0.has_state = 1, x0.laps = 7, x0.setups = 1, x0.pit = 1;
                    x0.lap_open = 1, x0.s1 = 3, x0.lap_start = 151.25f, x0.split[0] = 21.5f, x0.best = 61.574f, x0.last = 63.0f;
                    net_make_swap(&e, &x0);
                    if (!net_read_swap(&e, &x1) || !x1.has_state || x1.laps != 7 || !x1.pit || memcmp(x1.inner, x0.inner, NET_INNER_BYTES) != 0 ||
                        x1.lap_start != 151.25f || x1.split[0] != 21.5f || x1.best != 61.574f || x1.last != 63.0f || x1.s1 != 3)
                        printf("selftest: swap\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    x0.inner[21] = 2;
                    net_make_swap(&e, &x0);
                    if (net_read_swap(&e, &x1)) printf("selftest: a swap with a wheel's flag 2 accepted\n"), g_fail++;
                    x0.inner[21] = 0;
                    memset(x0.inner + 84, 0xFF, 4);
                    net_make_swap(&e, &x0);
                    if (net_read_swap(&e, &x1)) printf("selftest: a swap with a fuel not a number accepted\n"), g_fail++;
                    memset(x0.inner + 84, 0, 4);
                    x0.lap_start = -2.0f;
                    net_make_swap(&e, &x0);
                    if (net_read_swap(&e, &x1)) printf("selftest: a swap with a lap started at -2 s accepted\n"), g_fail++;
                    x0.lap_start = 151.25f;
                    memset(&u0, 0, sizeof(u0));
                    u0.first = 80, u0.total = 120, u0.count = 40;
                    for (k = 0; k < 40; k++) u0.v[k] = (uint16_t)(k * 3);
                    net_make_setup(&e, &u0);
                    if (!net_read_setup(&e, &u1) || u1.first != 80 || u1.count != 40 || u1.v[39] != 117) printf("selftest: setup\n"), g_fail++;
                    seed_add(T_EVENTS, e.data, e.size);
                    u0.first = 100;
                    net_make_setup(&e, &u0);
                    if (net_read_setup(&e, &u1)) printf("selftest: a setup's part past its total accepted\n"), g_fail++;
                }
            }
            {
                /* The favourites' file as the game writes it, an entity and a cut name in it. */
                static const char xml[] = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<bookmarklist>\n  <bookmark>\n"
                                          "    <name>Loop &amp; back</name>\n    <ip>127.0.0.1</ip>\n    <port>34397</port>\n"
                                          "    <password></password>\n    <comment>a test</comment>\n  </bookmark>\n  <bookmark>\n"
                                          "    <name>no port</name>\n    <ip>10.0.0.1</ip>\n  </bookmark>\n</bookmarklist>\n";
                static NetBookmark bk[4];
                int m = net_read_bookmarks(xml, (int)sizeof(xml) - 1, bk, 4);
                if (m != 1 || strcmp(bk[0].name, "Loop & back") != 0 || bk[0].port != 34397) printf("selftest: bookmarks.xml (%d)\n", m), g_fail++;
                seed_add(T_BOOK, (const uint8_t *)xml, (int)sizeof(xml) - 1);
            }
        }
        {
            /* A datagram: header and payload. */
            NetConn cn;
            uint8_t dg[NET_MTU], pl[NET_MTU];
            int n2;
            NetHeader hh;
            netrel_init(&cn, 0);
            n2 = net_write_chat(pl, NET_PAYLOAD, &cht);
            n2 = netrel_pack(&cn, 0, 7, NET_CHAT, pl, n2, dg);
            if (net_header_read(dg, n2, &hh) != NET_HEADER || hh.type != NET_CHAT || hh.token != 7) printf("selftest: header\n"), g_fail++;
            seed_add(T_HEADER, dg, n2);
            dg[4] = NET_PROTOCOL + 1;
            if (net_header_read(dg, n2, &hh) != -2) printf("selftest: another version not told apart\n"), g_fail++;
        }
    }
    {
        /* The reliable layer on a lossy line: 200 messages, every third datagram lost both ways, all given in order. */
        static NetConn a, b;
        uint8_t dg[NET_MTU], out[NET_PAYLOAD];
        double now = 0;
        int sent = 0, got = 0, type, len, drop = 0, ok = 1;
        netrel_init(&a, 0);
        netrel_init(&b, 0);
        while (got < 200 && now < 120) {
            NetHeader hh;
            int n2;
            while (sent < 200 && netrel_queue(&a, NET_CHAT, (const uint8_t *)&sent, 4)) sent++;
            while ((n2 = netrel_due(&a, now, 1, dg)) > 0) {
                if (++drop % 3 == 0) continue;
                if (net_header_read(dg, n2, &hh) == NET_HEADER) netrel_receive(&b, &hh, dg + NET_HEADER, now);
            }
            while (netrel_take(&b, &type, out, &len)) {
                int v;
                memcpy(&v, out, 4);
                if (v != got) ok = 0;
                got++;
            }
            n2 = netrel_pack(&b, now, 1, NET_NONE, 0, 0, dg);
            if (++drop % 3 != 0 && net_header_read(dg, n2, &hh) == NET_HEADER) netrel_receive(&a, &hh, 0, now);
            now += 0.05;
        }
        if (!ok || got != 200) printf("selftest: reliable layer gave %d of 200 in order %d\n", got, ok), g_fail++;
        else printf("selftest: reliable layer: 200 messages in order through a third lost, %.1f s, %u sent again, rtt %.3f s\n", now, a.resent, (double)a.rtt);
    }
    printf("selftest: %s (%d seeds)\n", g_fail ? "FAILED" : "passed", g_seeds);
    return g_fail == 0;
}

static int mutate(const Seed *s, uint8_t *out) {
    int n = s->n, k, m = 1 + (int)(rnd() % 6);
    memcpy(out, s->d, (size_t)n);
    for (k = 0; k < m; k++) {
        switch (rnd() % 8) {
        case 0: if (n) out[rnd() % n] ^= (uint8_t)(1u << (rnd() % 8)); break;
        case 1: if (n) out[rnd() % n] = (uint8_t)rnd(); break;
        case 2: if (n) n = (int)(rnd() % (unsigned)n); break; /* cut short */
        case 3: { int e = (int)(rnd() % 64); while (e-- > 0 && n < 4096) out[n++] = (uint8_t)rnd(); break; } /* lengthened */
        case 4: if (n) out[rnd() % n] = 0xFF; break; /* a length or a count at its limit */
        case 5: if (n) out[rnd() % n] = 0; break;
        case 6: if (n > 1) { int a = (int)(rnd() % n), b = (int)(rnd() % n); uint8_t t = out[a]; out[a] = out[b]; out[b] = t; } break;
        default: if (n) { int a = (int)(rnd() % n); out[a] = (uint8_t)(out[a] + 1); } break;
        }
    }
    return n;
}

int main(int argc, char **argv) {
    uint8_t buf[4096 + 64];
    double secs = 10;
    unsigned long iters = 0;
    clock_t t0;
    int k;
    guard_init();
    if (argc >= 2 && strcmp(argv[1], "selftest") == 0) return selftest() ? 0 : 1;
    if (argc < 2 || strcmp(argv[1], "run") != 0) {
        fprintf(stderr, "usage: netfuzz selftest | netfuzz run SECONDS [SEED]\n");
        return 2;
    }
    if (argc >= 3) secs = atof(argv[2]);
    g_rng = argc >= 4 ? strtoull(argv[3], 0, 10) : (uint64_t)time(0);
    printf("netfuzz: seed %llu, %.0f s\n", (unsigned long long)g_rng, secs);
    if (!selftest()) return 1;
    t0 = clock();
    while ((double)(clock() - t0) / CLOCKS_PER_SEC < secs) {
        int t, n;
        unsigned r = rnd() % 10;
        if (r < 6 && g_seeds) {
            const Seed *s = &g_seed[rnd() % g_seeds];
            n = mutate(s, buf);
            t = (rnd() % 8) ? s->target : (int)(rnd() % T_COUNT);
        } else {
            n = (int)(rnd() % (NET_MTU + 40));
            for (k = 0; k < n; k++) buf[k] = (uint8_t)rnd();
            t = (int)(rnd() % T_COUNT);
        }
        fuzz_target(t, guarded(buf, (size_t)n), (size_t)n);
        iters++;
    }
    printf("netfuzz: %lu inputs in %.1f s, no fault\n", iters, secs);
    for (k = 0; k < T_COUNT; k++) printf("  %-15s %9lu inputs, %8lu accepted\n", k_names[k], g_runs[k], g_ok[k]);
    return 0;
}

#endif
