/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netfind.h"

#include "common.h"
#include "fsutil.h"
#include "netaddr.h"
#include "netdht.h"
#include "nethash.h"

#include "third_party/monocypher/monocypher-ed25519.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The Internet list (netfind.h). Everything runs on the main thread (net_frame), but the names of the public bootstrap
   nodes, resolved once on a thread of their own (a name server may take seconds: the frame never waits for it).

   IPv6 (docs/MULTIPLAYER.md, "Step 4: IPv6"; BEP 32): the DHT's socket carries both families when the machine has
   IPv6 (plat.h's PLAT_UDP_BOTH), and the port runs one node per family on it (one routing table and one identifier
   each, siblings: each asks for and gives the other's nodes with BEP 32's "want"); the announces, the lookups and the
   rendezvous run on both; the caches hold both families' addresses. */

#define CACHE_NODES 500      /* the DHT's nodes kept in dht_nodes.txt (the good ones: BEP 5's practice, a few hundred) */
#define SAVE_EVERY 30.0      /* the caches written again (the first time 15 s after the start) */
#define SEEN_MAX 128         /* the servers kept in servers_seen.txt */
#define SEEN_MISSES 10       /* a server that did not answer at so many list openings in a row is forgotten */
/* A key announced (stored: docs/MULTIPLAYER.md, "The DHT made reliable"), then read back: held by WELL_HELD nodes or
   more, announced again every 10 minutes (the DHT's nodes keep an announced address 30 minutes, BEP 5's practice; a
   node that leaves takes it with it); held by fewer, again in 90 s, until it is. */
#define ANNOUNCE_EVERY 600.0
#define ANNOUNCE_SOON 90.0
#define WELL_HELD 4
#define LINE_MAX 200

/* The public bootstrap nodes of the BitTorrent programs (those uTorrent, Transmission and libtorrent ship); asked only
   at a first start, when the cache has no node, and only outside a test. Several, none indispensable: any one that
   answers is enough. Their names are resolved in both families (IPv6's from their AAAA records). */
static const struct {
    const char *host;
    unsigned short port;
} k_boot[] = {
    {"router.bittorrent.com", 6881}, {"router.utorrent.com", 6881}, {"dht.transmissionbt.com", 6881},
    {"dht.libtorrent.org", 25401},   {"dht.aelitis.com", 6881},
};
#define BOOT_N ((int)(sizeof(k_boot) / sizeof(k_boot[0])))

/* The lookups of a family's node: the shards, the key of every version, the introducers. */
#define LOOKS (NETFIND_SHARDS + 2)

static NetFindIo g_io;
static int g_on, g_loop, g_protocol, g_start_kind, g_start_cached;
static uint8_t g_identity[32];
static uint8_t g_shard[NETFIND_SHARDS][DHT_ID], g_any[DHT_ID], g_intro[DHT_ID];
/* Each family's node (F[0] IPv4, F[1] IPv6: 0 without IPv6) and its searches. */
static struct {
    Dht *d;
    int look[LOOKS];
    double look_start[LOOKS];
    int ann_search[3], ann_held[3], ann_said[3];
    double ann_next[3];
} F[2];
/* The node cache read at the start, asked a few at a time (the DHT takes 64 contacts at once). */
static PlatAddr g_cached[CACHE_NODES];
static int g_cached_n, g_cached_at;
/* The servers seen. */
static struct {
    PlatAddr a;
    int misses;
    int answered; /* answered since the last list opening */
} g_seen[SEEN_MAX];
static int g_seen_n, g_seen_dirty;
/* The announces. */
static int g_ann_on, g_ann_port, g_ann_implied, g_ann_intro;
static double g_save_t, g_now, g_start_t;
/* The public nodes' names resolved on a thread (both families). */
static Thread g_res_thread;
static ThreadMutex g_res_lock;
static PlatAddr g_res_addr[2][BOOT_N];
static int g_res_ok[2][BOOT_N], g_res_done, g_res_taken, g_res_started;
/* A test's stand-ins for the public nodes. */
static PlatAddr g_test_boot[8];
static int g_test_boot_n;
/* The rendezvous (netfind.h): a client's asks, a server's keys and their reads. */
#define RDV_ASKS 16
#define RDV_ASK_EVERY 10.0 /* a client's store again, 10 s after the last one ended, while the rendezvous runs */
#define RDV_OWN 4          /* a server's keys: its query addresses, IPv4 and IPv6 */
static struct {
    int on, search, port, said, need, proven;
    PlatAddr server;
    uint8_t key[DHT_ID];
    double next, t0;
} g_rdv_ask[RDV_ASKS];
/* A server's keys, each watched (dht_watch: read at its closest nodes every 2 s) while it serves. */
static PlatAddr g_rdv_own[RDV_OWN];
static uint8_t g_rdv_key[RDV_OWN][DHT_ID];
static int g_rdv_own_n, g_rdv_poll[RDV_OWN] = {-1, -1, -1, -1}, g_rdv_reads[RDV_OWN], g_rdv_found, g_rdv_last[RDV_OWN];
/* Its own address stored under each of its keys (the proof a client of the DHT looks for). */
static int g_rdv_self[RDV_OWN] = {-1, -1, -1, -1}, g_rdv_self_said[RDV_OWN];
static double g_rdv_self_next[RDV_OWN];

/* The players who met (below). */
#define REC_EVERY 1200.0       /* this player's record put again (the nodes keep an item 2 hours) */
#define REC_SOON 120.0         /* sooner when fewer than 2 nodes gave it back */
static int g_rec_put[2] = {-1, -1}, g_rec_said;
static double g_rec_next;
static void met_load(void);
static void met_save(void);
static void met_lookup(double now);
static void met_host_frame(double now);
static void record_frame(double now);
static void io_item(void *ctx, int s, const uint8_t k[32], long long seq, const uint8_t *v, int v_len);
static void met_done(int f, int s);
static int srec_done(int f, int s, int announced, int held);
static int probe_done(int f, int s, int held);
static int probe_item(int f, int s, long long seq, const uint8_t *v, int v_len);
static void srec_frame(double now);

static void say(const char *fmt, ...) {
    char line[320];
    va_list ap;
    if (!g_io.log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_io.log(line);
}

static int addr_eq(const PlatAddr *a, const PlatAddr *b) {
    return na_eq(a, b);
}

/* An address usable here: the loopback in a test, else the Internet's. */
static int addr_usable(const PlatAddr *a) {
    return g_loop ? na_loopback(a) : na_public(a);
}

/* An address of the cache files and the test words: "a.b.c.d:port" or "[IPv6]:port", nothing else. */
static int addr_parse(const char *s, PlatAddr *a) {
    memset(a, 0, sizeof(*a));
    return na_parse(s, a) && addr_usable(a);
}

static int hex_get(const char *h, uint8_t *out, int n) {
    int i;
    for (i = 0; i < n; i++) {
        unsigned v;
        if (!h[2 * i] || !h[2 * i + 1] || sscanf(h + 2 * i, "%2x", &v) != 1) return 0;
        out[i] = (uint8_t)v;
    }
    return 1;
}

static void key_of(const char *text, uint8_t out[DHT_ID]) {
    uint8_t h[32];
    net_sha256(text, strlen(text), h);
    memcpy(out, h, DHT_ID);
}

/* The node of an address's family (0 none: IPv6 without its node). */
static Dht *dht_of(const PlatAddr *a) {
    return F[a->v6 ? 1 : 0].d;
}

/* ---- the files of the port's folder ---- */

static void path_of(const char *name, char *out, size_t cap) {
    snprintf(out, cap, "%s/%s", plat_port_dir(), name);
}

/* Each line of a small text file of the port's (at most 64 KiB, lines of LINE_MAX bytes, longer ones skipped). */
static int lines_read(const char *name, void (*fn)(const char *line)) {
    char path[PATH_CAP], line[LINE_MAX + 1];
    uint8_t *d = 0;
    size_t n = 0, i, k = 0;
    int skip = 0;
    path_of(name, path, sizeof(path));
    if (!read_file(path, &d, &n) || !d) return 0;
    if (n > 65536) n = 65536;
    for (i = 0; i <= n; i++) {
        int c = i < n ? d[i] : '\n';
        if (c == '\r') continue;
        if (c == '\n') {
            line[k] = 0;
            if (!skip && k) fn(line);
            k = 0;
            skip = 0;
        } else if (k < LINE_MAX && c >= 32 && c < 127) {
            line[k++] = (char)c;
        } else {
            skip = 1;
        }
    }
    free(d);
    return 1;
}

static uint8_t g_read_id[2][DHT_ID];
static int g_read_id_ok[2];

static void node_line(const char *l) {
    PlatAddr a;
    if (!strncmp(l, "id ", 3) && strlen(l + 3) == 2 * DHT_ID) {
        g_read_id_ok[0] = hex_get(l + 3, g_read_id[0], DHT_ID);
    } else if (!strncmp(l, "id6 ", 4) && strlen(l + 4) == 2 * DHT_ID) {
        g_read_id_ok[1] = hex_get(l + 4, g_read_id[1], DHT_ID);
    } else if (!strncmp(l, "node ", 5) && g_cached_n < CACHE_NODES && addr_parse(l + 5, &a)) {
        g_cached[g_cached_n++] = a;
    }
}

static void seen_line(const char *l) {
    PlatAddr a;
    int misses = 0, k;
    char addr[64];
    if (strncmp(l, "server ", 7) != 0 || g_seen_n >= SEEN_MAX) return;
    if (sscanf(l + 7, "%63s %d", addr, &misses) < 1 || !addr_parse(addr, &a)) return;
    if (misses < 0 || misses > SEEN_MISSES) return;
    for (k = 0; k < g_seen_n && !addr_eq(&g_seen[k].a, &a); k++) {
    }
    if (k < g_seen_n) return;
    g_seen[g_seen_n].a = a;
    g_seen[g_seen_n].misses = misses;
    g_seen[g_seen_n].answered = 0;
    g_seen_n++;
}

void netfind_save(void) {
    char path[PATH_CAP], *out, a[64];
    size_t cap = 96 + (size_t)(CACHE_NODES + SEEN_MAX) * 96, n = 0;
    DhtNodeAddr nodes[CACHE_NODES];
    int k, c = 0, f;
    if (!g_on || !F[0].d) return;
    out = xmalloc(cap);
    n += (size_t)snprintf(out + n, cap - n,
                          "# Open-rFactor: the BitTorrent DHT's nodes this machine met (the Internet list, docs/MULTIPLAYER.md, step 4).\n"
                          "# The next start begins from them; without any, it asks the public bootstrap nodes of the BitTorrent programs.\n");
    for (f = 0; f < 2; f++) {
        int m;
        if (!F[f].d) continue;
        n += (size_t)snprintf(out + n, cap - n, f ? "id6 " : "id ");
        for (k = 0; k < DHT_ID; k++) n += (size_t)snprintf(out + n, cap - n, "%02x", dht_id(F[f].d)[k]);
        n += (size_t)snprintf(out + n, cap - n, "\n");
        /* IPv4's nodes first, the rest of the cache's room for IPv6's */
        m = dht_nodes(F[f].d, nodes, f ? (CACHE_NODES - c > 0 ? CACHE_NODES - c : 0) : CACHE_NODES * 2 / 3);
        for (k = 0; k < m && n < cap; k++) {
            na_text(&nodes[k].addr, a, sizeof(a));
            n += (size_t)snprintf(out + n, cap - n, "node %s\n", a);
        }
        c += m;
    }
    path_of("dht_nodes.txt", path, sizeof(path));
    /* a node cache without any node is not written over one that has some (a run with no network) */
    if (c > 0 && n < cap) write_file(path, out, n);
    n = 0;
    n += (size_t)snprintf(out + n, cap - n, "# Open-rFactor: the servers already seen (their query ports), asked at once when the list opens.\n");
    for (k = 0; k < g_seen_n && n < cap; k++) {
        na_text(&g_seen[k].a, a, sizeof(a));
        n += (size_t)snprintf(out + n, cap - n, "server %s %d\n", a, g_seen[k].misses);
    }
    path_of("servers_seen.txt", path, sizeof(path));
    if (n < cap) write_file(path, out, n);
    free(out);
    g_seen_dirty = 0;
    met_save();
}

/* ---- the DHT's nodes ---- */

static void io_send(void *ctx, const PlatAddr *to, const uint8_t *data, int n) {
    (void)ctx;
    if (g_loop && !na_loopback(to)) return;
    if (g_io.send) g_io.send(to, data, n);
}

static void io_found(void *ctx, int s, const uint8_t key[DHT_ID], const PlatAddr *peer) {
    int f = (int)(intptr_t)ctx, k;
    (void)key;
    for (k = 0; k < g_rdv_own_n; k++) {
        if (g_rdv_poll[k] == s && (g_rdv_own[k].v6 ? 1 : 0) == f) {
            int j;
            /* (this server's own address, its proof, is no client) */
            for (j = 0; j < g_rdv_own_n; j++) {
                if (addr_eq(peer, &g_rdv_own[j])) return;
            }
            g_rdv_found++;
            if (g_io.rendezvous) g_io.rendezvous(peer);
            return;
        }
    }
    for (k = 0; k < RDV_ASKS; k++) {
        /* the server's own address under its key: the proof that it is a server of the port (other clients' addresses
           are not this client's business) */
        if (g_rdv_ask[k].on && g_rdv_ask[k].search == s && (g_rdv_ask[k].server.v6 ? 1 : 0) == f) return;
    }
    if (s == F[f].look[NETFIND_SHARDS + 1]) {
        if (g_io.introducer) g_io.introducer(peer);
        return;
    }
    for (k = 0; k < NETFIND_SHARDS + 1; k++) {
        if (F[f].look[k] == s && g_io.server) {
            g_io.server(peer, k == NETFIND_SHARDS ? NETFIND_ANY : NETFIND_DHT);
            return;
        }
    }
}

static void io_done(void *ctx, int s, int peers, int announced, int held) {
    static const char *const ann[3] = {"its shard", "the key of every version", "the introducers' key"};
    int f = (int)(intptr_t)ctx, k;
    const char *fam = f ? " (IPv6)" : "";
    met_done(f, s);
    if (srec_done(f, s, announced, held) || probe_done(f, s, held)) return;
    for (k = 0; k < g_rdv_own_n; k++) {
        if (g_rdv_poll[k] == s && (g_rdv_own[k].v6 ? 1 : 0) == f) {
            /* a watch's lookup over (every 30 s at most, its reads between): the first ones and a changed count said */
            if (g_rdv_reads[k]++ < 2 || peers != g_rdv_last[k])
                say("dht: rendezvous: this server's key looked up%s (%d address(es) under it), read at its closest nodes every 2 s", fam, peers);
            g_rdv_last[k] = peers;
            return;
        }
    }
    for (k = 0; k < RDV_ASKS; k++) {
        if (g_rdv_ask[k].on && g_rdv_ask[k].search == s && (g_rdv_ask[k].server.v6 ? 1 : 0) == f) {
            char a[64];
            g_rdv_ask[k].search = -1;
            g_rdv_ask[k].next = g_now + RDV_ASK_EVERY;
            na_text(&g_rdv_ask[k].server, a, sizeof(a));
            if (g_rdv_ask[k].need && !g_rdv_ask[k].proven && held != -2) {
                /* the proof (netdht.h's dht_store with need): the server's own address under its key, given by a node that
                   gives it for no other key */
                g_rdv_ask[k].proven = 1;
                say("dht: rendezvous with %s: its own address is under its key (a server of the port), %.1f s after the ask", a,
                    g_now - g_rdv_ask[k].t0);
            }
            if (g_rdv_ask[k].need && !g_rdv_ask[k].proven) {
                if (g_rdv_ask[k].said++ < 2)
                    say("dht: rendezvous with %s: its key read, the server's own address not under it (not proven a server of the port): "
                        "nothing stored; again in %.0f s",
                        a, RDV_ASK_EVERY);
            } else if (g_rdv_ask[k].said++ < 2 || held < WELL_HELD) {
                say("dht: rendezvous with %s: this machine's address announced under its key, %.1f s after the ask (%d node(s) took it, %d hold "
                    "it read back); again in %.0f s while the rendezvous runs",
                    a, g_now - g_rdv_ask[k].t0, announced, held, RDV_ASK_EVERY);
            }
            return;
        }
    }
    for (k = 0; k < LOOKS; k++) {
        if (F[f].look[k] == s) {
            say("dht: lookup of %s%s over in %.1f s: %d address(es)",
                k < NETFIND_SHARDS ? "a shard of the servers' key" : k == NETFIND_SHARDS ? "the key of every version" : "the introducers' key", fam,
                g_now - F[f].look_start[k], peers);
            F[f].look[k] = -1;
            return;
        }
    }
    if (s == g_rec_put[f]) {
        /* this player's record put: the first ones said, and one that few nodes hold (put again sooner) */
        g_rec_put[f] = -1;
        if (held < 2) g_rec_next = g_now + REC_SOON;
        if (g_rec_said++ < 2 || held < 2)
            say("dht: this player's signed record put%s (BEP 44): %d node(s) took it, %d give it back; again in %.0f s", fam, announced, held,
                held < 2 ? REC_SOON : REC_EVERY);
        return;
    }
    for (k = 0; k < g_rdv_own_n; k++) {
        if (g_rdv_self[k] == s && (g_rdv_own[k].v6 ? 1 : 0) == f) {
            int well = held >= WELL_HELD;
            char a[64];
            g_rdv_self[k] = -1;
            g_rdv_self_next[k] = g_now + (well ? ANNOUNCE_EVERY : ANNOUNCE_SOON);
            na_text(&g_rdv_own[k], a, sizeof(a));
            if (g_rdv_self_said[k]++ < 2 || !well)
                say("dht: rendezvous: this server's own address %s stored under its key (the proof its clients look for): %d node(s) took it, "
                    "%d hold it read back; again in %.0f s",
                    a, announced, held, well ? ANNOUNCE_EVERY : ANNOUNCE_SOON);
            return;
        }
    }
    for (k = 0; k < 3; k++) {
        if (F[f].ann_search[k] == s) {
            int well = held >= WELL_HELD;
            F[f].ann_search[k] = -1;
            F[f].ann_held[k] = held;
            F[f].ann_next[k] = g_now + (well ? ANNOUNCE_EVERY : ANNOUNCE_SOON);
            /* the first ones, and each one that is not well held, said */
            if (F[f].ann_said[k]++ < 2 || !well)
                say("dht: announce under %s%s: %d node(s) took this server's address, %d hold it read back (%d address(es) were under "
                    "the key); again in %.0f s",
                    ann[k], fam, announced, held, peers, well ? ANNOUNCE_EVERY : ANNOUNCE_SOON);
            return;
        }
    }
}

static void io_log(void *ctx, const char *line) {
    say("dht%s: %s", (int)(intptr_t)ctx ? " (IPv6)" : "", line);
}

static int io_random(void *out, size_t n) {
    return plat_random(out, n);
}

static void resolve_thread(void *arg) {
    int k, f, fams = (int)(intptr_t)arg;
    for (f = 0; f < 2; f++) {
        if (!(fams & (1 << f))) continue;
        for (k = 0; k < BOOT_N; k++) {
            PlatAddr a;
            int ok;
            memset(&a, 0, sizeof(a));
            ok = plat_net_resolve_family(k_boot[k].host, f, &a);
            a.port = k_boot[k].port;
            thread_mutex_lock(&g_res_lock);
            g_res_addr[f][k] = a;
            g_res_ok[f][k] = ok && (a.v6 ? 1 : 0) == f;
            thread_mutex_unlock(&g_res_lock);
        }
    }
    thread_mutex_lock(&g_res_lock);
    g_res_done = 1;
    thread_mutex_unlock(&g_res_lock);
}

static Dht *node_new(int f) {
    DhtIo dio;
    memset(&dio, 0, sizeof(dio));
    dio.ctx = (void *)(intptr_t)f;
    dio.send = io_send;
    dio.found = io_found;
    dio.done = io_done;
    dio.log = io_log;
    dio.item = io_item;
    dio.random = io_random;
    dio.loopback_only = g_loop;
    dio.v6 = f;
    return dht_new(&dio, g_read_id_ok[f] ? g_read_id[f] : 0);
}

void netfind_start(const NetFindIo *io, const uint8_t identity[32], int protocol, int loopback_only, const char *boot, int families,
                   double now) {
    char text[200], hex[65];
    int k, f;
    if (g_on) return;
    g_io = *io;
    g_loop = loopback_only;
    g_protocol = protocol;
    memcpy(g_identity, identity, 32);
    for (k = 0; k < 32; k++) snprintf(hex + 2 * k, 3, "%02x", identity[k]);
    for (k = 0; k < NETFIND_SHARDS; k++) {
        snprintf(text, sizeof(text), "Open-rFactor|servers|%s|protocol %d|shard %d", hex, protocol, k);
        key_of(text, g_shard[k]);
    }
    key_of("Open-rFactor|servers|every version", g_any);
    snprintf(text, sizeof(text), "Open-rFactor|introducers|protocol %d", protocol);
    key_of(text, g_intro);
    g_cached_n = g_cached_at = 0;
    g_read_id_ok[0] = g_read_id_ok[1] = 0;
    g_seen_n = 0;
    lines_read("dht_nodes.txt", node_line);
    lines_read("servers_seen.txt", seen_line);
    met_load();
    F[0].d = node_new(0);
    F[1].d = (families & 2) ? node_new(1) : 0;
    if (!F[0].d) {
        say("dht: no memory for the node: the Internet list is off");
        dht_free(F[1].d);
        F[1].d = 0;
        return;
    }
    dht_set_sibling(F[0].d, F[1].d);
    /* BEP 43: read-only until this machine is a server (netfind_announce): a list's node, which lives while the
       player browses and which its router keeps unreachable, stays out of the others' tables (they would keep a node
       that does not answer them; and on a test's small DHT the server's node would query the client's directly and
       open the way the rendezvous has to open) */
    dht_set_read_only(F[0].d, 1);
    dht_set_read_only(F[1].d, 1);
    g_on = 1;
    for (f = 0; f < 2; f++) {
        for (k = 0; k < LOOKS; k++) F[f].look[k] = -1;
        for (k = 0; k < 3; k++) F[f].ann_search[k] = -1;
    }
    g_save_t = now - SAVE_EVERY + 15.0;
    g_start_t = now;
    /* the port's servers already seen are DHT nodes too (each runs one on its query port) */
    for (k = 0; k < g_seen_n; k++) {
        if (dht_of(&g_seen[k].a)) dht_add_contact(dht_of(&g_seen[k].a), &g_seen[k].a, now);
    }
    g_start_cached = g_cached_n;
    if (g_cached_n > 0) {
        g_start_kind = 1;
        say("dht: started from the cache: %d node(s) of dht_nodes.txt and %d server(s) seen; the public bootstrap nodes are not used", g_cached_n,
            g_seen_n);
    } else if (loopback_only) {
        /* a test: the stand-ins of "mpdhtboot=" (the local DHT of tools/netdht), never the public nodes */
        const char *p = boot;
        g_test_boot_n = 0;
        while (p && *p && g_test_boot_n < 8) {
            char one[64];
            size_t l = strcspn(p, ",");
            if (l < sizeof(one)) {
                memcpy(one, p, l);
                one[l] = 0;
                if (addr_parse(one, &g_test_boot[g_test_boot_n])) g_test_boot_n++;
            }
            p += l;
            if (*p == ',') p++;
        }
        g_start_kind = 3;
        for (k = 0; k < g_test_boot_n; k++) {
            if (dht_of(&g_test_boot[k])) dht_add_contact(dht_of(&g_test_boot[k]), &g_test_boot[k], now);
        }
        say("dht: first start (no node in the cache), a test: %d stand-in(s) of the public bootstrap nodes on the loopback", g_test_boot_n);
    } else {
        g_start_kind = 2;
        say("dht: first start (no node in the cache): the public bootstrap nodes of the BitTorrent programs are asked, this once");
        if (thread_mutex_create(&g_res_lock, "dht names") == 0 &&
            thread_create(&g_res_thread, "dht names", resolve_thread, (void *)(intptr_t)(F[1].d ? 3 : 1), -1, 64 * 1024) == 0)
            g_res_started = 1;
    }
    for (f = 0; f < 2; f++) {
        char id[9];
        if (!F[f].d) continue;
        for (k = 0; k < 4; k++) snprintf(id + 2 * k, 3, "%02x", dht_id(F[f].d)[k]);
        say("dht: %s node %s... (%s), shards %d, protocol %d", f ? "IPv6" : "IPv4", id,
            g_read_id_ok[f] ? "its identifier kept from the cache" : "a new identifier", NETFIND_SHARDS, protocol);
    }
    if (!F[1].d) say("dht: no IPv6 node (%s)", families & 2 ? "no memory" : "this machine's socket has no IPv6, or ~IPv6 is off");
}

int netfind_running(void) {
    return g_on;
}

int netfind_start_kind(int *cached, int *good) {
    DhtStats st;
    int f, g = 0;
    if (!g_on) return 0;
    for (f = 0; f < 2; f++) {
        if (!F[f].d) continue;
        dht_stats(F[f].d, &st);
        g += st.good;
    }
    if (cached) *cached = g_start_cached;
    if (good) *good = g;
    return g_start_kind;
}

int netfind_input(const PlatAddr *from, const uint8_t *data, int n, double now) {
    Dht *d;
    if (!g_on || n <= 0 || data[0] != 'd') return 0;
    g_now = now;
    d = dht_of(from);
    if (!d) return 1; /* (an IPv6 datagram without IPv6's node: dropped) */
    return dht_input(d, from, data, n, now);
}

/* The server's announces begun at once (a new port, or a new start): each key stored, read back, and stored again at
   its own pace (netfind_frame). */
static void announce_now(double now) {
    int f, k;
    for (f = 0; f < 2; f++) {
        Dht *d = F[f].d;
        if (!d) continue;
        for (k = 0; k < 3; k++) {
            dht_search_stop(d, F[f].ann_search[k]);
            F[f].ann_search[k] = -1;
            F[f].ann_next[k] = now;
            F[f].ann_said[k] = 0;
        }
        say("dht: this server announced%s under shard %d of its version's key and the key of every version%s (port %d%s), each read back; "
            "again in 90 s until 4 nodes hold it, then every 10 minutes",
            f ? " (IPv6)" : "", dht_id(d)[DHT_ID - 1] % NETFIND_SHARDS, g_ann_intro ? " and the introducers' key" : "", g_ann_port,
            f || g_ann_implied ? ", as the others see it" : "");
    }
}

static void announce_frame(double now) {
    int f, k;
    if (!g_ann_on) return;
    for (f = 0; f < 2; f++) {
        Dht *d = F[f].d;
        /* IPv6 has no NAT: its own port, as the others see it (an IPv4 router's opened port is IPv4's alone) */
        int implied = f ? 1 : g_ann_implied;
        if (!d) continue;
        for (k = 0; k < 3; k++) {
            const uint8_t *key = k == 0 ? g_shard[dht_id(d)[DHT_ID - 1] % NETFIND_SHARDS] : k == 1 ? g_any : g_intro;
            if ((k == 2 && !g_ann_intro) || dht_search_running(d, F[f].ann_search[k]) || now < F[f].ann_next[k]) continue;
            F[f].ann_search[k] = dht_store(d, key, g_ann_port, implied, 0, now);
            if (F[f].ann_search[k] < 0) F[f].ann_next[k] = now + 1.0;
            else F[f].ann_next[k] = now + ANNOUNCE_EVERY;
        }
    }
}

void netfind_frame(double now) {
    int f, k;
    if (!g_on) return;
    g_now = now;
    /* the public nodes' names, once resolved */
    if (g_res_started && !g_res_taken) {
        int done;
        thread_mutex_lock(&g_res_lock);
        done = g_res_done;
        thread_mutex_unlock(&g_res_lock);
        if (done) {
            int got[2] = {0, 0};
            g_res_taken = 1;
            thread_join(&g_res_thread);
            for (f = 0; f < 2; f++) {
                for (k = 0; k < BOOT_N; k++) {
                    if (!g_res_ok[f][k] || !F[f].d) continue;
                    got[f]++;
                    dht_add_contact(F[f].d, &g_res_addr[f][k], now);
                }
            }
            say("dht: %d of the %d public bootstrap nodes' names resolved (%d with an IPv6 address)", got[0], BOOT_N, got[1]);
        }
    }
    /* a node that no node answered yet, with nothing left to ask: its start asked again every 5 s (the cache's nodes, the
       servers seen, the bootstrap nodes or a test's stand-ins), never left alone after one lost answer (a single
       stand-in rate-limited by its other askers left a test's client without any node for good) */
    {
        static double retry_t;
        int good = 0, waiting = 0;
        for (f = 0; f < 2; f++) {
            DhtStats st;
            if (!F[f].d) continue;
            dht_stats(F[f].d, &st);
            good += st.good;
            waiting += dht_contacts_waiting(F[f].d);
        }
        if (!good && !waiting && g_cached_at >= g_cached_n && now - g_start_t > 3.0 && now - retry_t > 5.0) {
            static int said;
            retry_t = now;
            if (!said++) say("dht: no node answered yet: its start asked again every 5 s");
            g_cached_at = 0;
            for (k = 0; k < g_seen_n; k++) {
                if (dht_of(&g_seen[k].a)) dht_add_contact(dht_of(&g_seen[k].a), &g_seen[k].a, now);
            }
            for (k = 0; k < g_test_boot_n; k++) {
                if (dht_of(&g_test_boot[k])) dht_add_contact(dht_of(&g_test_boot[k]), &g_test_boot[k], now);
            }
            if (g_res_taken) {
                for (f = 0; f < 2; f++) {
                    int b;
                    for (b = 0; b < BOOT_N; b++) {
                        if (g_res_ok[f][b] && F[f].d) dht_add_contact(F[f].d, &g_res_addr[f][b], now);
                    }
                }
            }
        }
    }
    /* the cache's nodes, every one asked again at the start (a node that does not answer is not written again: the cache
       refreshed), as fast as the node's contacts are asked */
    while (g_cached_at < g_cached_n) {
        const PlatAddr *a = &g_cached[g_cached_at];
        if (dht_of(a) && dht_contacts_waiting(dht_of(a)) >= 128) break;
        g_cached_at++;
        if (dht_of(a)) dht_add_contact(dht_of(a), a, now);
    }
    for (f = 0; f < 2; f++) {
        if (F[f].d) dht_tick(F[f].d, now);
    }
    announce_frame(now);
    record_frame(now);
    met_host_frame(now);
    srec_frame(now);
    /* the rendezvous: a client's stores (each one read back, again 10 s after the last ended), a server's watches */
    for (k = 0; k < RDV_ASKS; k++) {
        Dht *d = g_rdv_ask[k].on ? dht_of(&g_rdv_ask[k].server) : 0;
        if (!d || now < g_rdv_ask[k].next || dht_search_running(d, g_rdv_ask[k].search)) continue;
        g_rdv_ask[k].search =
            dht_store(d, g_rdv_ask[k].key, g_rdv_ask[k].port, 1, g_rdv_ask[k].need && !g_rdv_ask[k].proven ? &g_rdv_ask[k].server : 0, now);
        /* (its next one counted from its end: io_done) */
        g_rdv_ask[k].next = g_rdv_ask[k].search >= 0 ? now + 3600.0 : now + 1.0;
    }
    for (k = 0; k < g_rdv_own_n; k++) {
        Dht *d = dht_of(&g_rdv_own[k]);
        if (!d) continue;
        if (!dht_search_running(d, g_rdv_poll[k])) g_rdv_poll[k] = dht_watch(d, g_rdv_key[k], now);
        /* its own address under the key, the port given (the address the clients have from the DHT): the proof */
        if (!dht_search_running(d, g_rdv_self[k]) && now >= g_rdv_self_next[k]) {
            g_rdv_self[k] = dht_store(d, g_rdv_key[k], g_rdv_own[k].port, 0, 0, now);
            g_rdv_self_next[k] = g_rdv_self[k] >= 0 ? now + 3600.0 : now + 1.0;
        }
    }
    if (now - g_save_t > SAVE_EVERY) {
        g_save_t = now;
        netfind_save();
    }
}

void netfind_lookup(double now) {
    int k, f;
    if (!g_on) return;
    /* the servers seen: asked at once (net.c keeps Concurrent Server Updates at a time), a miss counted until they
       answer */
    for (k = 0; k < g_seen_n; k++) {
        if (g_seen[k].answered == 0 && g_seen[k].misses < SEEN_MISSES) g_seen[k].misses++;
        g_seen[k].answered = 0;
        if (g_io.server) g_io.server(&g_seen[k].a, NETFIND_CACHE);
    }
    for (k = 0; k < g_seen_n;) {
        if (g_seen[k].misses >= SEEN_MISSES) g_seen[k] = g_seen[--g_seen_n], g_seen_dirty = 1;
        else k++;
    }
    for (f = 0; f < 2; f++) {
        Dht *d = F[f].d;
        DhtStats st;
        if (!d) continue;
        for (k = 0; k < NETFIND_SHARDS; k++) {
            if (!dht_search_running(d, F[f].look[k])) F[f].look[k] = dht_search(d, g_shard[k], 0, 0, 0, now), F[f].look_start[k] = now;
        }
        if (!dht_search_running(d, F[f].look[NETFIND_SHARDS]))
            F[f].look[NETFIND_SHARDS] = dht_search(d, g_any, 0, 0, 0, now), F[f].look_start[NETFIND_SHARDS] = now;
        dht_stats(d, &st);
        say("dht: the list's lookups%s: %d shards and the key of every version, %d good node(s) known (%d of %d with an identifier BEP 42 "
            "takes; this node's own %s), the node running for %.1f s",
            f ? " (IPv6)" : "", NETFIND_SHARDS, st.good, st.bep42, st.known,
            st.bep42_own > 0 ? "made from its public address" : st.bep42_own == 0 ? "not yet" : "its public address not known yet",
            now - g_start_t);
    }
    say("dht: %d server(s) seen asked", g_seen_n);
    met_lookup(now);
}

int netfind_looking(void) {
    int k, f;
    if (!g_on) return 0;
    for (f = 0; f < 2; f++) {
        for (k = 0; F[f].d && k < NETFIND_SHARDS + 1; k++) {
            if (dht_search_running(F[f].d, F[f].look[k])) return 1;
        }
    }
    return 0;
}

void netfind_stop_lookups(void) {
    int k, f;
    /* the lookups' answers are no more listed (each one ends by itself within its 30 s) */
    for (f = 0; f < 2; f++) {
        for (k = 0; k < NETFIND_SHARDS + 1; k++) F[f].look[k] = -1;
    }
}

void netfind_find_introducers(double now) {
    int f;
    if (!g_on) return;
    for (f = 0; f < 2; f++) {
        Dht *d = F[f].d;
        if (!d || dht_search_running(d, F[f].look[NETFIND_SHARDS + 1])) continue;
        F[f].look[NETFIND_SHARDS + 1] = dht_search(d, g_intro, 0, 0, 0, now);
        F[f].look_start[NETFIND_SHARDS + 1] = now;
    }
}

void netfind_announce(int on, int port, int implied, int introducer, double now) {
    if (!g_on) return;
    /* a server's node answers and enters the others' tables (BEP 43's read-only no more), a list's does not */
    dht_set_read_only(F[0].d, !on);
    dht_set_read_only(F[1].d, !on);
    if (!on) {
        g_ann_on = 0;
        return;
    }
    if (g_ann_on && g_ann_port == port && g_ann_implied == implied && g_ann_intro == introducer) return;
    g_ann_on = 1;
    g_ann_port = port;
    g_ann_implied = implied;
    g_ann_intro = introducer;
    announce_now(now);
}

void netfind_seen(const PlatAddr *query, double now) {
    int k;
    if (!g_on) return;
    for (k = 0; k < g_seen_n && !addr_eq(&g_seen[k].a, query); k++) {
    }
    if (k == g_seen_n) {
        if (g_seen_n >= SEEN_MAX) {
            /* the one missed most often makes room */
            int worst = 0, i;
            for (i = 1; i < g_seen_n; i++) {
                if (g_seen[i].misses > g_seen[worst].misses) worst = i;
            }
            k = worst;
        } else {
            g_seen_n++;
        }
        g_seen[k].a = *query;
        g_seen_dirty = 1;
    }
    if (g_seen[k].misses) g_seen_dirty = 1;
    g_seen[k].misses = 0;
    g_seen[k].answered = 1;
    if (dht_of(query)) dht_add_contact(dht_of(query), query, now);
    if (g_seen_dirty && now - g_save_t > 5.0) {
        g_save_t = now;
        netfind_save();
    }
}

void netfind_contact(const PlatAddr *query, double now) {
    if (g_on && dht_of(query)) dht_add_contact(dht_of(query), query, now);
}

int netfind_public_family(int v6, PlatAddr *out) {
    DhtStats st;
    if (!g_on || !F[v6 ? 1 : 0].d) return 0;
    dht_stats(F[v6 ? 1 : 0].d, &st);
    if (st.me_known && out) *out = st.me;
    return st.me_known;
}

int netfind_public(PlatAddr *out) {
    return netfind_public_family(0, out);
}

int netfind_has_v6(void) {
    return g_on && F[1].d != 0;
}

int netfind_stats(char *out, int cap) {
    DhtStats a, b;
    if (!g_on || cap <= 0) return 0;
    dht_stats(F[0].d, &a);
    memset(&b, 0, sizeof(b));
    if (F[1].d) dht_stats(F[1].d, &b);
    return snprintf(out, (size_t)cap,
                    "dht: %d good node(s) of %d (IPv6 %d of %d), datagrams in %u out %u, refused %u, answered %u (limited %u), lookups %d, stored %d key(s)",
                    a.good, a.known, b.good, b.known, a.in + b.in, a.out + b.out, a.refused + b.refused, a.answered + b.answered, a.limited + b.limited,
                    a.searches + b.searches, a.stored_keys + b.stored_keys);
}

/* ---- the rendezvous (netfind.h) ---- */

void netfind_rdv_key(const PlatAddr *server_query, uint8_t key[DHT_ID]) {
    char text[240], hex[65], a[64];
    int k;
    for (k = 0; k < 32; k++) snprintf(hex + 2 * k, 3, "%02x", g_identity[k]);
    na_text(server_query, a, sizeof(a));
    snprintf(text, sizeof(text), "Open-rFactor|rendezvous|%s|%s", hex, a);
    key_of(text, key);
}

int netfind_rdv_proven(const PlatAddr *server_query) {
    int k;
    for (k = 0; k < RDV_ASKS; k++) {
        if (g_rdv_ask[k].on && addr_eq(&g_rdv_ask[k].server, server_query)) return !g_rdv_ask[k].need || g_rdv_ask[k].proven;
    }
    return -1;
}

int netfind_rdv_ask(const PlatAddr *server_query, int port, int need_proof, double now) {
    int k, free_k = -1;
    if (!g_on || !dht_of(server_query)) return 0;
    for (k = 0; k < RDV_ASKS; k++) {
        if (g_rdv_ask[k].on && addr_eq(&g_rdv_ask[k].server, server_query)) {
            /* (an ask begun before its proof, proven since: no proof needed any more) */
            if (!need_proof) g_rdv_ask[k].need = 0;
            return 1;
        }
        if (!g_rdv_ask[k].on && free_k < 0) free_k = k;
    }
    if (free_k < 0 && !need_proof) {
        /* all taken: a proven server (its record, the player's own address) takes the place of an address still unproven,
           else of the oldest one begun 20 s ago or more (a server gone of a record not yet out of date: the trials met
           eight such at once, and the live server got no place) */
        double oldest = now;
        for (k = 0; k < RDV_ASKS; k++) {
            if (g_rdv_ask[k].need && !g_rdv_ask[k].proven) {
                free_k = k;
                break;
            }
            if (now - g_rdv_ask[k].t0 >= 20.0 && g_rdv_ask[k].t0 < oldest) oldest = g_rdv_ask[k].t0, free_k = k;
        }
        if (free_k >= 0) dht_search_stop(dht_of(&g_rdv_ask[free_k].server), g_rdv_ask[free_k].search);
    }
    if (free_k < 0) return 0;
    memset(&g_rdv_ask[free_k], 0, sizeof(g_rdv_ask[free_k]));
    g_rdv_ask[free_k].on = 1;
    g_rdv_ask[free_k].server = *server_query;
    g_rdv_ask[free_k].port = port > 0 && port < 65536 ? port : 1;
    g_rdv_ask[free_k].search = -1;
    g_rdv_ask[free_k].need = need_proof != 0;
    g_rdv_ask[free_k].t0 = now;
    g_rdv_ask[free_k].next = now;
    netfind_rdv_key(server_query, g_rdv_ask[free_k].key);
    return 1;
}

void netfind_rdv_stop(const PlatAddr *server_query) {
    int k;
    for (k = 0; k < RDV_ASKS; k++) {
        if (g_rdv_ask[k].on && addr_eq(&g_rdv_ask[k].server, server_query)) {
            g_rdv_ask[k].on = 0;
            dht_search_stop(dht_of(server_query), g_rdv_ask[k].search);
        }
    }
}

void netfind_rdv_serve(const PlatAddr *own, int n, double now) {
    int k, same;
    (void)now;
    if (!g_on) return;
    if (n > RDV_OWN) n = RDV_OWN;
    same = n == g_rdv_own_n;
    for (k = 0; k < n && same; k++) same = addr_eq(&own[k], &g_rdv_own[k]);
    if (same) return;
    for (k = 0; k < g_rdv_own_n; k++) {
        if (dht_of(&g_rdv_own[k])) dht_search_stop(dht_of(&g_rdv_own[k]), g_rdv_poll[k]);
        g_rdv_poll[k] = -1;
        /* (its own address's store under the old key stopped; the new keys' own begin at once) */
        if (dht_of(&g_rdv_own[k])) dht_search_stop(dht_of(&g_rdv_own[k]), g_rdv_self[k]);
        g_rdv_self[k] = -1;
    }
    for (k = 0; k < RDV_OWN; k++) g_rdv_self_next[k] = 0, g_rdv_self_said[k] = 0;
    for (k = 0; k < n; k++) {
        char a[64];
        g_rdv_own[k] = own[k];
        netfind_rdv_key(&own[k], g_rdv_key[k]);
        g_rdv_reads[k] = 0;
        g_rdv_last[k] = -1;
        na_text(&own[k], a, sizeof(a));
        say("dht: rendezvous: this server watches the key of its address %s: read at its closest nodes every 2 s (a client behind a router "
            "announces itself there)",
            a);
    }
    if (!n && g_rdv_own_n) say("dht: rendezvous: this server's keys no longer read");
    g_rdv_own_n = n;
}

int netfind_reflect_query(uint32_t tid, int v6, int skip, PlatAddr *to, int max, uint8_t *out, int cap, int *len) {
    DhtNodeAddr nodes[32];
    Dht *d = g_on ? F[v6 ? 1 : 0].d : 0;
    int n, k;
    if (!d || max <= 0 || skip < 0) return 0;
    if (max > 8) max = 8;
    if (skip > 24) skip = 24;
    n = dht_nodes(d, nodes, skip + max) - skip;
    if (n <= 0) return 0;
    *len = dht_reflect_query(d, tid, out, cap);
    if (!*len) return 0;
    for (k = 0; k < n; k++) to[k] = nodes[skip + k].addr;
    return n;
}

int netfind_seen_addrs(int v6, PlatAddr *out, int max) {
    Dht *d = g_on ? F[v6 ? 1 : 0].d : 0;
    return d ? dht_seen_addrs(d, out, max) : 0;
}

int netfind_ports_vary(void) {
    DhtStats st;
    if (!g_on) return 0;
    dht_stats(F[0].d, &st);
    return st.me_varies;
}

void netfind_moved(double now) {
    int f;
    if (!g_on) return;
    for (f = 0; f < 2; f++) dht_moved(F[f].d, now);
    say("dht: the node's datagrams leave from another socket now: what the nodes saw of its address forgotten, its lookups begun again");
}

int netfind_usable(const PlatAddr *a) {
    return addr_usable(a);
}

/* ---- the players who met (docs/MULTIPLAYER.md, "The DHT made reliable"; netfind.h) ----
   This machine's key (ed25519, made once, kept in the port's folder: player_key.txt), its signed record in the DHT
   (BEP 44: where its DHT socket is as the nodes see it, whether it hosts), and the players it met (players_met.txt:
   their keys, names, last addresses). */

#define MET_MAX 16
#define MET_NAME 23             /* a driver's name (the game's 23 characters) */
#define MET_DAYS 30            /* a player met within so many days is remembered at a list's opening and a server's start */
#define MET_USED 8             /* the most recent ones asked */
#define MET_PUNCH_EVERY 15.0   /* a server's datagrams towards the players met (their routers forget a way after 30 s) */
#define MET_GET_EVERY 60.0     /* a server reads their records again */
static const char k_rec_salt[] = "Open-rFactor|where";

static uint8_t g_pk[32], g_sk[64];
static int g_key_ok;
static struct {
    uint8_t key[32];
    char name[MET_NAME + 1];
    long long t;               /* when last met (seconds since 1970) */
    int host;                  /* it hosted (its addresses its query socket's), else joined (its list socket's) */
    PlatAddr a[4];             /* its last addresses (as this machine reached it, or as it said) */
    int an;
    PlatAddr rec[2];           /* its record's (IPv4, IPv6; port 0 none) */
    int rec_host;
    long long rec_seq;
    int get[2];                /* its record's lookups (each family) */
} g_met[MET_MAX];
static int g_met_n, g_met_loaded, g_met_dirty, g_met_hosting;
static double g_met_punch_t, g_met_get_t;
/* This machine's record: what it said last, its lookups, when again. */
static uint8_t g_rec_v[160];
static int g_rec_n;
static long long g_rec_seq;

static void key_load(void) {
    char path[PATH_CAP], line[200];
    uint8_t *d = 0, seed[32];
    size_t n = 0;
    int ok = 0;
    if (g_key_ok) return;
    path_of("player_key.txt", path, sizeof(path));
    if (read_file(path, &d, &n) && d && n >= 69 && n < sizeof(line)) {
        memcpy(line, d, n);
        line[n] = 0;
        ok = !strncmp(line, "seed ", 5) && hex_get(line + 5, seed, 32);
    }
    free(d);
    if (!ok) {
        char text[200];
        int k, m;
        if (!plat_random(seed, sizeof(seed))) return;
        m = snprintf(text, sizeof(text), "seed ");
        for (k = 0; k < 32; k++) m += snprintf(text + m, sizeof(text) - (size_t)m, "%02x", seed[k]);
        m += snprintf(text + m, sizeof(text) - (size_t)m,
                      "\n# Open-rFactor: this player's key (its signed record in BitTorrent's DHT; the players it met know it "
                      "by its public half). Keep it private.\n");
        write_file(path, text, (size_t)m);
    }
    crypto_ed25519_key_pair(g_sk, g_pk, seed);
    g_key_ok = 1;
}

const uint8_t *netfind_player_key(void) {
    key_load();
    return g_key_ok ? g_pk : 0;
}

int netfind_player_sign(const uint8_t *msg, size_t n, uint8_t sig[64]) {
    key_load();
    if (!g_key_ok) return 0;
    crypto_ed25519_sign(sig, g_sk, msg, n);
    return 1;
}

static int key_zero(const uint8_t k[32]) {
    int i;
    for (i = 0; i < 32; i++) {
        if (k[i]) return 0;
    }
    return 1;
}

static int met_find(const uint8_t key[32]) {
    int k;
    for (k = 0; k < g_met_n; k++) {
        if (memcmp(g_met[k].key, key, 32) == 0) return k;
    }
    return -1;
}

static int g_met_cur = -1;
static void met_line(const char *l) {
    char hex[65], name[MET_NAME + 1], addr[64];
    long long t;
    int host, k, c;
    if (!strncmp(l, "player ", 7)) {
        uint8_t key[32];
        g_met_cur = -1;
        name[0] = 0;
        if (g_met_n >= MET_MAX || sscanf(l + 7, "%64s %lld %d %23s", hex, &t, &host, name) < 3 || strlen(hex) != 64 || !hex_get(hex, key, 32) ||
            key_zero(key) || met_find(key) >= 0)
            return;
        k = g_met_n++;
        memset(&g_met[k], 0, sizeof(g_met[k]));
        memcpy(g_met[k].key, key, 32);
        for (c = 0; name[c]; c++) {
            if (name[c] == '_') name[c] = ' ';
        }
        str_copy(g_met[k].name, sizeof(g_met[k].name), name);
        g_met[k].t = t;
        g_met[k].host = host != 0;
        g_met[k].get[0] = g_met[k].get[1] = -1;
        g_met_cur = k;
    } else if (!strncmp(l, "at ", 3) && g_met_cur >= 0 && g_met_cur < g_met_n && g_met[g_met_cur].an < 4 && sscanf(l + 3, "%63s", addr) == 1) {
        PlatAddr a;
        if (addr_parse(addr, &a)) g_met[g_met_cur].a[g_met[g_met_cur].an++] = a;
    }
}

static void met_load(void) {
    if (g_met_loaded) return;
    g_met_loaded = 1;
    g_met_n = 0;
    g_met_cur = -1;
    lines_read("players_met.txt", met_line);
}

static void met_save(void) {
    char path[PATH_CAP], *out, a[64];
    size_t cap = 256 + (size_t)MET_MAX * 400, n = 0;
    int k, j, c;
    if (!g_met_dirty) return;
    out = xmalloc(cap);
    n += (size_t)snprintf(out + n, cap - n, "# Open-rFactor: the players this machine met (their keys, last addresses), tried first.\n");
    for (k = 0; k < g_met_n && n < cap - 400; k++) {
        char name[MET_NAME + 1];
        str_copy(name, sizeof(name), g_met[k].name[0] ? g_met[k].name : "-");
        for (c = 0; name[c]; c++) {
            if (name[c] <= ' ' || name[c] >= 127) name[c] = '_';
        }
        n += (size_t)snprintf(out + n, cap - n, "player ");
        for (j = 0; j < 32; j++) n += (size_t)snprintf(out + n, cap - n, "%02x", g_met[k].key[j]);
        n += (size_t)snprintf(out + n, cap - n, " %lld %d %s\n", g_met[k].t, g_met[k].host, name);
        for (j = 0; j < g_met[k].an; j++) {
            na_text(&g_met[k].a[j], a, sizeof(a));
            n += (size_t)snprintf(out + n, cap - n, "at %s\n", a);
        }
    }
    path_of("players_met.txt", path, sizeof(path));
    if (n < cap) write_file(path, out, n);
    free(out);
    g_met_dirty = 0;
}

void netfind_met(const uint8_t key[32], const char *name, int host, const PlatAddr *addr, int n) {
    int k, j, i;
    if (!key || key_zero(key)) return;
    key_load();
    if (g_key_ok && memcmp(key, g_pk, 32) == 0) return;
    met_load();
    k = met_find(key);
    if (k < 0) {
        if (g_met_n < MET_MAX) {
            k = g_met_n++;
        } else {
            /* the one met longest ago makes room */
            for (k = 0, i = 1; i < g_met_n; i++) {
                if (g_met[i].t < g_met[k].t) k = i;
            }
        }
        memset(&g_met[k], 0, sizeof(g_met[k]));
        memcpy(g_met[k].key, key, 32);
        g_met[k].get[0] = g_met[k].get[1] = -1;
    }
    if (name && name[0]) str_copy(g_met[k].name, sizeof(g_met[k].name), name);
    g_met[k].t = (long long)time(0);
    g_met[k].host = host != 0;
    /* its addresses of this meeting first, the earlier ones after (4 at most) */
    {
        PlatAddr all[8];
        int m = 0;
        for (j = 0; j < n && m < 4; j++) {
            if (addr[j].port && addr_usable(&addr[j])) all[m++] = addr[j];
        }
        for (j = 0; j < g_met[k].an && m < 4; j++) {
            for (i = 0; i < m && !addr_eq(&all[i], &g_met[k].a[j]); i++) {
            }
            if (i == m) all[m++] = g_met[k].a[j];
        }
        memcpy(g_met[k].a, all, sizeof(PlatAddr) * (size_t)m);
        g_met[k].an = m;
    }
    g_met_dirty = 1;
    say("dht: a player met: \"%s\" (%s), remembered with %d address(es): tried first at the next list, the next server reaches out to it",
        g_met[k].name, host ? "its server" : "it joined this one", g_met[k].an);
    met_save();
}

/* The players met recently, most recent first (MET_USED at most, within MET_DAYS). */
static int met_recent(int *idx) {
    long long now = (long long)time(0);
    int k, n = 0, i;
    for (k = 0; k < g_met_n; k++) {
        if (now - g_met[k].t > (long long)MET_DAYS * 86400) continue;
        for (i = n; i > 0 && g_met[idx[i - 1]].t < g_met[k].t; i--) {
            if (i < MET_USED) idx[i] = idx[i - 1];
        }
        if (i < MET_USED) {
            idx[i] = k;
            if (n < MET_USED) n++;
        }
    }
    return n;
}

/* This machine's record (BEP 44's value, a bencoded dictionary in key order): its DHT socket as the IPv4 and IPv6 nodes
   see it (a4, a6: compact addresses), whether it hosts (h), the protocol (p). Its size; *addrs the addresses in it. */
static int record_make(uint8_t *out, int cap, int *addrs) {
    PlatAddr me;
    int n = 0;
    *addrs = 0;
    uint8_t c[18];
    char h[32];
#define PUT(s, l)                                                                                                                                  \
    do {                                                                                                                                       \
        if (n + (l) > cap) return 0;                                                                                                           \
        memcpy(out + n, (s), (size_t)(l));                                                                                                     \
        n += (l);                                                                                                                              \
    } while (0)
    PUT("d", 1);
    if (netfind_public_family(0, &me) && !me.v6) {
        memcpy(c, me.ip, 4);
        c[4] = (uint8_t)(me.port >> 8), c[5] = (uint8_t)me.port;
        PUT("2:a46:", 6);
        PUT(c, 6);
        (*addrs)++;
    }
    if (netfind_public_family(1, &me) && me.v6) {
        memcpy(c, me.ip, 16);
        c[16] = (uint8_t)(me.port >> 8), c[17] = (uint8_t)me.port;
        PUT("2:a618:", 7);
        PUT(c, 18);
        (*addrs)++;
    }
    snprintf(h, sizeof(h), "1:hi%de1:pi%de", g_ann_on ? 1 : 0, g_protocol);
    PUT(h, (int)strlen(h));
    PUT("e", 1);
#undef PUT
    return n;
}

static void record_frame(double now) {
    uint8_t v[160];
    int n, f, addrs;
    key_load();
    if (!g_key_ok) return;
    for (f = 0; f < 2; f++) {
        if (F[f].d && dht_search_running(F[f].d, g_rec_put[f])) return;
    }
    n = record_make(v, (int)sizeof(v), &addrs);
    /* nothing to say before the nodes told this machine its address */
    if (n <= 0 || !addrs) return;
    if (n == g_rec_n && memcmp(v, g_rec_v, (size_t)n) == 0 && now < g_rec_next) return;
    memcpy(g_rec_v, v, (size_t)n);
    g_rec_n = n;
    g_rec_seq = (long long)time(0) > g_rec_seq ? (long long)time(0) : g_rec_seq + 1;
    g_rec_next = now + REC_EVERY;
    for (f = 0; f < 2; f++) {
        if (F[f].d) g_rec_put[f] = dht_put(F[f].d, g_sk, g_pk, (const uint8_t *)k_rec_salt, (int)strlen(k_rec_salt), g_rec_seq, v, n, now);
    }
}

/* A lookup over: a player's record's lookup no more (its number free for another). */
static void met_done(int f, int s) {
    int k;
    for (k = 0; k < g_met_n; k++) {
        if (g_met[k].get[f] == s) g_met[k].get[f] = -1;
    }
}

/* The players met: their records looked up (both families). */
static void met_get(int k, double now) {
    int f;
    for (f = 0; f < 2; f++) {
        if (F[f].d && !dht_search_running(F[f].d, g_met[k].get[f]))
            g_met[k].get[f] = dht_get(F[f].d, g_met[k].key, (const uint8_t *)k_rec_salt, (int)strlen(k_rec_salt), now);
    }
}

/* A record found (dht_get, its signature checked): the player's DHT socket now; a host's is its query socket, asked at
   once by a list. */
static void io_item(void *ctx, int s, const uint8_t k[32], long long seq, const uint8_t *v, int v_len) {
    int f = (int)(intptr_t)ctx, m = met_find(k), j;
    const uint8_t *a4 = 0, *a6 = 0;
    int l4 = 0, l6 = 0;
    long long h = 0;
    if (probe_item(f, s, seq, v, v_len)) return;
    if (m < 0 || seq <= g_met[m].rec_seq) return;
    g_met[m].rec_seq = seq;
    memset(g_met[m].rec, 0, sizeof(g_met[m].rec));
    if (dht_item_field(v, v_len, "a4", &a4, &l4, 0) == 1 && l4 == 6) {
        PlatAddr a;
        memset(&a, 0, sizeof(a));
        memcpy(a.ip, a4, 4);
        a.port = (unsigned short)(a4[4] << 8 | a4[5]);
        if (a.port && addr_usable(&a)) g_met[m].rec[0] = a;
    }
    if (dht_item_field(v, v_len, "a6", &a6, &l6, 0) == 1 && l6 == 18) {
        PlatAddr a;
        memset(&a, 0, sizeof(a));
        a.v6 = 1;
        memcpy(a.ip, a6, 16);
        a.port = (unsigned short)(a6[16] << 8 | a6[17]);
        if (a.port && addr_usable(&a)) g_met[m].rec[1] = a;
    }
    g_met[m].rec_host = dht_item_field(v, v_len, "h", 0, 0, &h) == 2 && h == 1;
    say("dht: \"%s\"'s signed record found%s: %s, %d address(es)", g_met[m].name, f ? " (IPv6)" : "", g_met[m].rec_host ? "it hosts" : "it does not host",
        (g_met[m].rec[0].port != 0) + (g_met[m].rec[1].port != 0));
    if (g_met[m].rec_host && !g_met_hosting && g_io.server) {
        for (j = 0; j < 2; j++) {
            if (g_met[m].rec[j].port) g_io.server(&g_met[m].rec[j], NETFIND_MET);
        }
    }
}

/* A list opens: the players met who hosted, at their last addresses at once, their records looked up. */
static void met_lookup(double now) {
    int idx[MET_USED], n, i, j;
    met_load();
    n = met_recent(idx);
    for (i = 0; i < n; i++) {
        int k = idx[i];
        if (g_met[k].host && g_io.server) {
            for (j = 0; j < g_met[k].an; j++) g_io.server(&g_met[k].a[j], NETFIND_MET);
        }
        met_get(k, now);
    }
    if (n) say("dht: %d player(s) met asked at their last addresses, their signed records looked up", n);
}

/* A server: its router's way opened towards the players met (their list sockets, last seen and as their records say)
   every MET_PUNCH_EVERY, their records read again every MET_GET_EVERY. */
static void met_host_frame(double now) {
    int idx[MET_USED], n, i, j;
    if (!g_ann_on) {
        g_met_hosting = 0;
        return;
    }
    met_load();
    n = met_recent(idx);
    if (!g_met_hosting) {
        g_met_hosting = 1;
        g_met_punch_t = g_met_get_t = 0;
        if (n) say("dht: this server reaches out to the %d player(s) met: its router's way opened towards each every %.0f s", n, MET_PUNCH_EVERY);
    }
    if (now - g_met_get_t >= MET_GET_EVERY) {
        g_met_get_t = now;
        for (i = 0; i < n; i++) met_get(idx[i], now);
    }
    if (now - g_met_punch_t < MET_PUNCH_EVERY || !g_io.punch) return;
    g_met_punch_t = now;
    for (i = 0; i < n; i++) {
        int k = idx[i];
        if (!g_met[k].host) {
            for (j = 0; j < g_met[k].an; j++) g_io.punch(&g_met[k].a[j]);
        }
        for (j = 0; j < 2; j++) {
            if (g_met[k].rec[j].port && !g_met[k].rec_host) g_io.punch(&g_met[k].rec[j]);
        }
    }
}

/* ---- a server's signed record (docs/MULTIPLAYER.md, "The DHT made reliable": the list in seconds) ----
   A server puts, under each of its query addresses A, a BEP 44 item whose key pair is made from the network identity
   and A (so that a list that found A can look it up: anybody can compute it, so it vouches for nothing by itself): its
   value holds the server's information (name, track, series, players, version, its session's port, how it is reached,
   its identifier), its own key K and K's signature over A and that information. The server stores its address under
   the key of A and K (a BEP 5 announce, taken only from A's address): a list believes a record only once A is found
   there from a node that does not give A for every key, which ties K to A. Then the server is shown at once, with that
   information, "rendezvous, connecting", while the rendezvous opens the way. */

#define SREC_EVERY 120.0  /* the record put again (its players change; the nodes keep it 2 hours) */
#define SREC_OLD 600.0    /* a record put longer ago than this (its sequence is the time it was put) is a server gone */
#define SREC_SOON 15.0    /* at the soonest after a change */
#define PROBES 24
static const char k_srec_salt[] = "Open-rFactor|server";
static NetFindRec g_srec;
static int g_srec_on, g_srec_put[RDV_OWN] = {-1, -1, -1, -1}, g_srec_bind[RDV_OWN] = {-1, -1, -1, -1}, g_srec_said;
static double g_srec_next[RDV_OWN], g_srec_bind_next[RDV_OWN], g_srec_last[RDV_OWN];
static uint8_t g_srec_v[RDV_OWN][DHT_ITEM_V];
static int g_srec_vn[RDV_OWN];
static PlatAddr g_srec_at[RDV_OWN];
static struct {
    int on, state, get, prove, said; /* state 1 its record looked up, 2 its key's tie looked up, 3 shown, 4 none */
    PlatAddr a;
    uint8_t k[32];
    NetFindRec rec;
    double t0, end_t;
} g_probe[PROBES];

static void srec_keys(const PlatAddr *a, uint8_t sk[64], uint8_t pk[32]) {
    char text[240], hex[65], t[64];
    uint8_t seed[32];
    int k;
    for (k = 0; k < 32; k++) snprintf(hex + 2 * k, 3, "%02x", g_identity[k]);
    na_text(a, t, sizeof(t));
    snprintf(text, sizeof(text), "Open-rFactor|server record|%s|%s", hex, t);
    net_sha256(text, strlen(text), seed);
    crypto_ed25519_key_pair(sk, pk, seed);
}

static void srec_bind_key(const PlatAddr *a, const uint8_t k32[32], uint8_t key[DHT_ID]) {
    char text[320], hex[65], kh[65], t[64];
    int k;
    for (k = 0; k < 32; k++) snprintf(hex + 2 * k, 3, "%02x", g_identity[k]), snprintf(kh + 2 * k, 3, "%02x", k32[k]);
    na_text(a, t, sizeof(t));
    snprintf(text, sizeof(text), "Open-rFactor|server key|%s|%s|%s", hex, t, kh);
    key_of(text, key);
}

/* The information as a bencoded dictionary (its keys in order): d sid, g session port, m max players, n name, p
   protocol, q players, r series, t track, w way. Its size, 0 when cap is short. */
static int srec_info(const NetFindRec *r, uint8_t *out, int cap) {
    int n = 0, m;
    n += m = snprintf((char *)out + n, (size_t)(cap - n), "d1:d8:");
    if (n + 8 >= cap) return 0;
    memcpy(out + n, r->sid, 8), n += 8;
    m = snprintf((char *)out + n, (size_t)(cap - n), "1:gi%de1:mi%de1:n%d:%s1:pi%de1:qi%de1:r%d:%s1:t%d:%s1:wi%dee", r->gport, r->max,
                 (int)strlen(r->name), r->name, r->protocol, r->players, (int)strlen(r->rfm), r->rfm, (int)strlen(r->track), r->track, r->way);
    if (m < 0 || n + m >= cap) return 0;
    return n + m;
}

static int srec_sig_text(const PlatAddr *a, const uint8_t *info, int n, uint8_t *out, int cap) {
    char t[64];
    int m;
    na_text(a, t, sizeof(t));
    m = snprintf((char *)out, (size_t)cap, "Open-rFactor server|%s|", t);
    if (m < 0 || m + n > cap) return 0;
    memcpy(out + m, info, (size_t)n);
    return m + n;
}

/* The value put: d 1:i <info> 1:k <K> 1:s <K's signature> e. */
static int srec_value(const PlatAddr *a, uint8_t *out, int cap) {
    uint8_t info[400], text[500], sig[64];
    int n = srec_info(&g_srec, info, (int)sizeof(info)), tn, m;
    if (!n || !g_key_ok) return 0;
    tn = srec_sig_text(a, info, n, text, (int)sizeof(text));
    if (!tn) return 0;
    crypto_ed25519_sign(sig, g_sk, text, (size_t)tn);
    m = snprintf((char *)out, (size_t)cap, "d1:i%d:", n);
    if (m + n + 6 + 32 + 6 + 64 + 1 > cap) return 0;
    memcpy(out + m, info, (size_t)n), m += n;
    memcpy(out + m, "1:k32:", 6), m += 6;
    memcpy(out + m, g_pk, 32), m += 32;
    memcpy(out + m, "1:s64:", 6), m += 6;
    memcpy(out + m, sig, 64), m += 64;
    out[m++] = 'e';
    return m;
}

void netfind_server_info(const NetFindRec *r, double now) {
    if (!g_on) return;
    key_load();
    if (!r) {
        g_srec_on = 0;
        return;
    }
    if (g_srec_on && memcmp(r, &g_srec, sizeof(*r)) == 0) return;
    (void)now;
    g_srec = *r;
    if (!g_srec_on) g_srec_said = 0;
    g_srec_on = 1;
}

/* A server: its record put under each of its addresses (when it changed, SREC_SOON at the soonest; every SREC_EVERY),
   its address stored under the key of that address and its key (the tie a list looks for). */
static void srec_frame(double now) {
    int k;
    if (!g_srec_on || !g_key_ok) return;
    for (k = 0; k < g_rdv_own_n; k++) {
        Dht *d = dht_of(&g_rdv_own[k]);
        uint8_t v[DHT_ITEM_V];
        int n;
        if (!d) continue;
        if (!addr_eq(&g_srec_at[k], &g_rdv_own[k])) {
            /* a new address: put at once, its tie stored at once */
            g_srec_at[k] = g_rdv_own[k];
            g_srec_next[k] = g_srec_bind_next[k] = g_srec_last[k] = 0;
            g_srec_vn[k] = 0;
        }
        if (!dht_search_running(d, g_srec_bind[k]) && now >= g_srec_bind_next[k]) {
            uint8_t key[DHT_ID];
            srec_bind_key(&g_rdv_own[k], g_pk, key);
            g_srec_bind[k] = dht_store(d, key, g_rdv_own[k].port, 0, 0, now);
            g_srec_bind_next[k] = g_srec_bind[k] >= 0 ? now + 3600.0 : now + 1.0;
        }
        if (dht_search_running(d, g_srec_put[k])) continue;
        n = srec_value(&g_rdv_own[k], v, (int)sizeof(v));
        if (!n) continue;
        {
            int differs = n != g_srec_vn[k] || memcmp(v, g_srec_v[k], (size_t)n) != 0;
            if (now < g_srec_next[k] && !(differs && now - g_srec_last[k] >= SREC_SOON)) continue;
        }
        {
            uint8_t sk[64], pk[32];
            long long seq = (long long)time(0);
            srec_keys(&g_rdv_own[k], sk, pk);
            memcpy(g_srec_v[k], v, (size_t)n);
            g_srec_vn[k] = n;
            g_srec_next[k] = now + SREC_EVERY;
            g_srec_last[k] = now;
            g_srec_put[k] = dht_put(d, sk, pk, (const uint8_t *)k_srec_salt, (int)strlen(k_srec_salt), seq, v, n, now);
            if (g_srec_put[k] < 0) g_srec_next[k] = now + 1.0;
        }
    }
}

/* A server's own lookups over (its record's put, its tie's store), said the first times. */
static int srec_done(int f, int s, int announced, int held) {
    int k;
    for (k = 0; k < g_rdv_own_n; k++) {
        char a[64];
        if ((g_rdv_own[k].v6 ? 1 : 0) != f) continue;
        na_text(&g_rdv_own[k], a, sizeof(a));
        if (g_srec_put[k] == s) {
            g_srec_put[k] = -1;
            if (held < 2) g_srec_next[k] = g_now + SREC_SOON;
            if (g_srec_said++ < 3 || held < 2)
                say("dht: this server's signed record under %s (BEP 44: its information for the lists): %d node(s) took it, %d give it back", a,
                    announced, held);
            return 1;
        }
        if (g_srec_bind[k] == s) {
            g_srec_bind[k] = -1;
            g_srec_bind_next[k] = g_now + (held >= WELL_HELD ? ANNOUNCE_EVERY : ANNOUNCE_SOON);
            if (g_srec_said++ < 3 || held < WELL_HELD)
                say("dht: this server's address %s stored under the key of its address and its key (the tie of its record): %d node(s) took "
                    "it, %d hold it read back",
                    a, announced, held);
            return 1;
        }
    }
    return 0;
}

int netfind_server_probe(const PlatAddr *a, double now) {
    int k, free_k = -1;
    Dht *d;
    uint8_t sk[64], pk[32];
    if (!g_on || !(d = dht_of(a))) return 0;
    for (k = 0; k < PROBES; k++) {
        if (g_probe[k].on && addr_eq(&g_probe[k].a, a)) {
            /* (a probe over without a record tried again after 8 s: the server may put it since) */
            if (g_probe[k].state != 4 || now - g_probe[k].end_t < 8.0) return 1;
            free_k = k;
            break;
        }
        if (!g_probe[k].on && free_k < 0) free_k = k;
    }
    if (free_k < 0) {
        /* the oldest one over makes room */
        for (k = 0; k < PROBES; k++) {
            if (g_probe[k].state >= 3 && (free_k < 0 || g_probe[k].t0 < g_probe[free_k].t0)) free_k = k;
        }
        if (free_k < 0) return 0;
    }
    srec_keys(a, sk, pk);
    memset(&g_probe[free_k], 0, sizeof(g_probe[free_k]));
    g_probe[free_k].on = 1;
    g_probe[free_k].a = *a;
    g_probe[free_k].prove = -1;
    g_probe[free_k].t0 = now;
    g_probe[free_k].state = 1;
    g_probe[free_k].get = dht_get(d, pk, (const uint8_t *)k_srec_salt, (int)strlen(k_srec_salt), now);
    if (g_probe[free_k].get < 0) g_probe[free_k].state = 4, g_probe[free_k].end_t = now;
    return 1;
}

/* A field of the record's information (its own bounded dictionary). */
static void info_text(const uint8_t *info, int n, const char *key, char *out, int cap) {
    const uint8_t *s = 0;
    int l = 0, i, m = 0;
    out[0] = 0;
    if (dht_item_field(info, n, key, &s, &l, 0) != 1) return;
    for (i = 0; i < l && m + 1 < cap; i++) {
        if (s[i] >= 32 && s[i] != 127) out[m++] = (char)s[i];
    }
    out[m] = 0;
}

static int info_int(const uint8_t *info, int n, const char *key, int lo, int hi) {
    long long v = 0;
    if (dht_item_field(info, n, key, 0, 0, &v) != 2 || v < lo || v > hi) return lo;
    return (int)v;
}

/* A probe's record found (its item, the derived key's signature checked by the DHT): K's signature over A and the
   information checked here, then the tie looked up. 1 when it was a probe's. */
static int probe_item(int f, int s, long long seq, const uint8_t *v, int v_len) {
    int k;
    for (k = 0; k < PROBES; k++) {
        const uint8_t *info = 0, *kk = 0, *sig = 0;
        int il = 0, kl = 0, sl = 0, tn;
        uint8_t text[600], key[DHT_ID];
        if (!g_probe[k].on || g_probe[k].state != 1 || g_probe[k].get != s || (g_probe[k].a.v6 ? 1 : 0) != f) continue;
        /* a record not put again for SREC_OLD (its server puts it every SREC_EVERY): a server gone, not shown */
        if (seq < (long long)time(0) - (long long)SREC_OLD) return 1;
        if (dht_item_field(v, v_len, "i", &info, &il, 0) != 1 || dht_item_field(v, v_len, "k", &kk, &kl, 0) != 1 || kl != 32 ||
            dht_item_field(v, v_len, "s", &sig, &sl, 0) != 1 || sl != 64 || il <= 0 || il > 400)
            return 1;
        tn = srec_sig_text(&g_probe[k].a, info, il, text, (int)sizeof(text));
        if (!tn || crypto_ed25519_check(sig, kk, text, (size_t)tn) != 0) return 1;
        {
            NetFindRec *r = &g_probe[k].rec;
            const uint8_t *sid = 0;
            int sidl = 0;
            memset(r, 0, sizeof(*r));
            info_text(info, il, "n", r->name, (int)sizeof(r->name));
            info_text(info, il, "t", r->track, (int)sizeof(r->track));
            info_text(info, il, "r", r->rfm, (int)sizeof(r->rfm));
            r->gport = info_int(info, il, "g", 0, 65535);
            r->max = info_int(info, il, "m", 2, 104);
            r->players = info_int(info, il, "q", 0, r->max);
            r->protocol = info_int(info, il, "p", 0, 65535);
            r->way = info_int(info, il, "w", 0, 3);
            if (dht_item_field(info, il, "d", &sid, &sidl, 0) == 1 && sidl == 8) memcpy(r->sid, sid, 8);
            memcpy(r->key, kk, 32);
            if (!r->name[0]) return 1;
        }
        memcpy(g_probe[k].k, kk, 32);
        srec_bind_key(&g_probe[k].a, kk, key);
        g_probe[k].state = 2;
        g_probe[k].prove = dht_prove(F[f].d, key, &g_probe[k].a, g_now);
        if (g_probe[k].prove < 0) g_probe[k].state = 4, g_probe[k].end_t = g_now;
        return 1;
    }
    return 0;
}

/* A probe's lookups over: no record (state 4), or its tie proven (shown: io.record) or not. 1 when it was a probe's. */
static int probe_done(int f, int s, int held) {
    int k;
    for (k = 0; k < PROBES; k++) {
        char a[64];
        if (!g_probe[k].on || (g_probe[k].a.v6 ? 1 : 0) != f) continue;
        na_text(&g_probe[k].a, a, sizeof(a));
        if (g_probe[k].state == 1 && g_probe[k].get == s) {
            g_probe[k].state = 4;
            g_probe[k].end_t = g_now;
            return 1;
        }
        if (g_probe[k].state == 2 && g_probe[k].prove == s) {
            g_probe[k].end_t = g_now;
            if (held == 0) {
                g_probe[k].state = 3;
                say("dht: %s's signed record found and tied to its address, %.1f s after it was asked: \"%s\", %s, %s, %d/%d players", a,
                    g_now - g_probe[k].t0, g_probe[k].rec.name, g_probe[k].rec.track, g_probe[k].rec.rfm, g_probe[k].rec.players,
                    g_probe[k].rec.max);
                if (g_io.record) g_io.record(&g_probe[k].a, &g_probe[k].rec);
            } else {
                g_probe[k].state = 4;
                if (g_probe[k].said++ < 1)
                    say("dht: %s's record found but not tied to its address (its address not under the key of its address and its key): "
                        "not shown",
                        a);
            }
            return 1;
        }
    }
    return 0;
}
