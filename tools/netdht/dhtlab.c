/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A local DHT for the tests of the Internet list (docs/MULTIPLAYER.md, step 4, "How to try it"): N nodes of the port's
   own DHT (game/netdht.c) on the loopback only, 127.0.0.1:BASE .. BASE+N-1, in one process. Node 0 plays the public
   bootstrap nodes' part (the others start from it); rfpc started with "mpdhtboot=127.0.0.1:BASE" joins it the same way.
   Nothing is sent outside the loopback (netdht's loopback_only, and the sockets are bound to 127.0.0.1 and ::1).

     dhtlab --nodes N --base PORT [--family 4|6|both] [--secs S] [--delay MIN-MAX] [--announce KEYHEX:PORT@T]
            [--lookup KEYHEX@T] [--quiet] [--unreach P [--unreach-at T]] [--refuse P] [--badtoken P] [--liars P] [--loss P]
            [--trace]

   --family: IPv4's nodes (the default), IPv6's on [::1]:BASE .. (BEP 32), or both: each node then has an IPv4 and an
   IPv6 node at the same port, siblings ("want", nodes6), as rfpc runs them; rfpc joins with
   "mpdhtboot=127.0.0.1:BASE,[::1]:BASE". --delay: each datagram a node sends leaves MIN to MAX ms later (drawn for each
   one): the Internet's round trips in place of the loopback's, for the measures of the time a list takes to fill.
   --announce: node 1 announces KEYHEX with that port at T s; --lookup: the last node looks KEYHEX up at T s and prints
   each peer found with its time. Every 10 s a line: the nodes' good contacts (least, mean, most), the keys stored, the
   datagrams. The real DHT's faults (below, "the real DHT's faults"): nodes that go silent, that take announces and keep
   nothing, whose tokens are short-lived, that add addresses of nobody, datagrams lost. Built by tools/netdht/build.py
   (zig cc; Windows: Winsock's sockets, as many as the nodes). */

#include "netaddr.h"
#include "netdht.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>

#define NMAX 256

/* [i][0] IPv4, [i][1] IPv6 */
static SOCKET g_sock[NMAX][2];
static Dht *g_d[NMAX][2];

static int to_sa(const PlatAddr *a, struct sockaddr_storage *ss) {
    memset(ss, 0, sizeof(*ss));
    if (a->v6) {
        struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)ss;
        s6->sin6_family = AF_INET6;
        s6->sin6_port = htons(a->port);
        memcpy(&s6->sin6_addr, a->ip, 16);
        return (int)sizeof(*s6);
    } else {
        struct sockaddr_in *s4 = (struct sockaddr_in *)ss;
        s4->sin_family = AF_INET;
        s4->sin_port = htons(a->port);
        memcpy(&s4->sin_addr.s_addr, a->ip, 4);
        return (int)sizeof(*s4);
    }
}

static SOCKET udp_open(const PlatAddr *at) {
    struct sockaddr_storage ss;
    u_long nb = 1;
    BOOL off = FALSE, on = TRUE;
    DWORD got = 0;
    int len;
    SOCKET s = socket(at->v6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    WSAIoctl(s, _WSAIOW(IOC_VENDOR, 12), &off, sizeof(off), 0, 0, &got, 0, 0);
    if (at->v6) setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&on, sizeof(on));
    len = to_sa(at, &ss);
    if (bind(s, (struct sockaddr *)&ss, len) != 0 || ioctlsocket(s, FIONBIO, &nb) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

static void udp_send(int i, const PlatAddr *to, const void *d, int n) {
    struct sockaddr_storage ss;
    int len = to_sa(to, &ss);
    sendto(g_sock[i][to->v6 ? 1 : 0], (const char *)d, n, 0, (struct sockaddr *)&ss, len);
}

static int udp_recv(SOCKET s, PlatAddr *from, void *buf, int cap) {
    struct sockaddr_storage ss;
    int len = sizeof(ss), r = recvfrom(s, (char *)buf, cap, 0, (struct sockaddr *)&ss, &len);
    if (r <= 0) return 0;
    memset(from, 0, sizeof(*from));
    if (ss.ss_family == AF_INET6) {
        const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)&ss;
        memcpy(from->ip, &s6->sin6_addr, 16);
        from->v6 = 1;
        from->port = ntohs(s6->sin6_port);
    } else {
        const struct sockaddr_in *s4 = (const struct sockaddr_in *)&ss;
        memcpy(from->ip, &s4->sin_addr.s_addr, 4);
        from->port = ntohs(s4->sin_port);
    }
    return r;
}

/* ---- the real DHT's faults (docs/MULTIPLAYER.md, "The DHT made reliable": what 2 December 2026's trial met) ----
   Each node draws its part once (node 0, the bootstrap node, none): --unreach P, P % of the nodes go silent at
   --unreach-at T s (gone, or behind a router: they stay in the others' tables and in their answers' nodes); --refuse P,
   P % answer announce_peer and put as taken and keep nothing (libtorrent at its tables' limits); --badtoken P, P % take
   an announce only within 2 s of the get_peers that gave its token (short-lived tokens); --liars P, P % add two
   addresses of nobody to every get_peers answer (a node that lies or crawls); --loss P: each datagram lost with P %. */
static int g_unreach_pc, g_refuse_pc, g_badtoken_pc, g_liars_pc, g_loss_pc, g_trace;
static double g_unreach_at = 15.0;
static unsigned char g_role_unreach[NMAX], g_role_refuse[NMAX], g_role_badtoken[NMAX], g_role_liar[NMAX];
static unsigned g_n_lost, g_n_silent, g_n_refused, g_n_badtoken, g_n_lies;
/* The badtoken nodes: when each asker last had a get_peers answered (its address). */
#define ASKERS 4096
static struct {
    int node;
    PlatAddr a;
    double t;
} g_asker[ASKERS];
static int g_asker_n;

static unsigned lab_rand(void) {
    static unsigned long long x = 0x9E3779B97F4A7C15ull;
    x ^= x << 13, x ^= x >> 7, x ^= x << 17;
    return (unsigned)(x >> 11);
}

static int has(const uint8_t *d, int n, const char *s) {
    int l = (int)strlen(s), i;
    for (i = 0; i + l <= n; i++) {
        if (memcmp(d + i, s, (size_t)l) == 0) return i;
    }
    return -1;
}

/* The transaction number of a message of the port's (4 bytes: "1:t4:"). */
static int tid_of(const uint8_t *d, int n, uint8_t tid[4]) {
    int i = has(d, n, "1:t4:");
    if (i < 0) return 0;
    memcpy(tid, d + i + 5, 4);
    return 1;
}

static void udp_send(int i, const PlatAddr *to, const void *d, int n);

/* A node of the lab that answers an announce (or a put) itself: taken (keeping nothing), or refused (Bad token). */
static void lab_answer(int i, int f, const PlatAddr *to, const uint8_t tid[4], int refuse) {
    uint8_t out[200];
    int n = 0;
    if (refuse) {
        memcpy(out, "d1:eli203e9:Bad tokene1:t4:", 27), n = 27;
        memcpy(out + n, tid, 4), n += 4;
        memcpy(out + n, "1:y1:ee", 7), n += 7;
    } else {
        memcpy(out, "d1:rd2:id20:", 12), n = 12;
        memcpy(out + n, dht_id(g_d[i][f]), 20), n += 20;
        memcpy(out + n, "e1:t4:", 6), n += 6;
        memcpy(out + n, tid, 4), n += 4;
        memcpy(out + n, "1:y1:re", 7), n += 7;
    }
    udp_send(i, to, out, n);
}

/* A datagram for node i: 0 dropped or answered here, 1 to its node. */
static int lab_in(int i, int f, const PlatAddr *from, const uint8_t *d, int n, double t) {
    uint8_t tid[4];
    int k;
    if (g_role_unreach[i] && t >= g_unreach_at) {
        g_n_silent++;
        return 0;
    }
    if (n < 8 || d[0] != 'd' || has(d, n, "1:y1:q") < 0) return 1;
    if (g_trace && from->port != 0 && (has(d, n, "13:announce_peer") >= 0 || has(d, n, "9:get_peers") >= 0)) {
        /* --trace: the queries of the programs outside the lab (an rfpc), each with its node, key and sender */
        int h = has(d, n, "9:info_hash20:");
        char a[64];
        na_text(from, a, sizeof(a));
        if (h >= 0 && (from->port < 47000 || from->port > 47999))
            printf("%8.3f s: trace: node %d%s%s, key %02x%02x%02x%02x, %s %s\n", t, i, g_role_refuse[i] ? " (keeps nothing)" : "",
                   g_role_badtoken[i] ? " (short tokens)" : "", d[h + 14], d[h + 15], d[h + 16], d[h + 17],
                   has(d, n, "13:announce_peer") >= 0 ? "announce from" : "get_peers from", a);
    }
    if (g_role_badtoken[i] && has(d, n, "9:get_peers") >= 0) {
        for (k = 0; k < g_asker_n && !(g_asker[k].node == i && na_eq(&g_asker[k].a, from)); k++) {
        }
        if (k == g_asker_n && g_asker_n < ASKERS) g_asker_n++;
        if (k < ASKERS) g_asker[k].node = i, g_asker[k].a = *from, g_asker[k].t = t;
        return 1;
    }
    if ((has(d, n, "13:announce_peer") >= 0 || has(d, n, "1:q3:put") >= 0) && tid_of(d, n, tid)) {
        if (g_role_refuse[i]) {
            g_n_refused++;
            lab_answer(i, f, from, tid, 0);
            return 0;
        }
        if (g_role_badtoken[i]) {
            for (k = 0; k < g_asker_n && !(g_asker[k].node == i && na_eq(&g_asker[k].a, from)); k++) {
            }
            if (k == g_asker_n || t - g_asker[k].t > 2.0) {
                g_n_badtoken++;
                lab_answer(i, f, from, tid, 1);
                return 0;
            }
        }
    }
    return 1;
}

/* A datagram node i sends: a liar's get_peers answer gets two addresses of nobody (127.0.0.1:19300 and 19301, no
   socket there); 0 when it is lost on the way. */
static int lab_out(int i, uint8_t *d, int *n) {
    int at;
    if (g_loss_pc && (int)(lab_rand() % 100) < g_loss_pc) {
        g_n_lost++;
        return 0;
    }
    if (g_role_liar[i] && *n + 40 < 1400 && has(d, *n, "1:y1:r") >= 0 && (at = has(d, *n, "5:token8:")) >= 0) {
        static const uint8_t lie[] = {'6', ':', 'v', 'a', 'l', 'u', 'e', 's', 'l', '6', ':', 127, 0, 0, 1, 0x4b, 0x64,
                                      '6', ':', 127, 0, 0, 1, 0x4b, 0x65, 'e'};
        int v = has(d, *n, "6:valuesl");
        if (v >= 0) {
            /* (values there already: the two lies first in the list) */
            memmove(d + v + 9 + 16, d + v + 9, (size_t)(*n - v - 9));
            memcpy(d + v + 9, lie + 9, 16);
            *n += 16;
        } else {
            int p = at + 9 + 8;
            memmove(d + p + (int)sizeof(lie), d + p, (size_t)(*n - p));
            memcpy(d + p, lie, sizeof(lie));
            *n += (int)sizeof(lie);
        }
        g_n_lies++;
    }
    return 1;
}

static int lab_random(void *out, size_t n) {
    return BCryptGenRandom(0, (PUCHAR)out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

static int g_n, g_fam = 1; /* 1 IPv4, 2 IPv6, 3 both */
static double g_t0, g_look_t0;
static int g_quiet;

static double now_s(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

/* The datagrams held back by --delay. */
#define LATER 16384
static struct {
    int node, n;
    PlatAddr to;
    double due;
    uint8_t d[1400];
} *g_later;
static int g_later_n, g_delay_min, g_delay_max;

/* A node's context: its index and family (i * 2 + f). */
static void io_send(void *ctx, const PlatAddr *to, const uint8_t *data0, int n) {
    int i = (int)(intptr_t)ctx / 2;
    uint8_t data[1500];
    if (n <= 0 || n > 1400) return;
    memcpy(data, data0, (size_t)n);
    if (!lab_out(i, data, &n)) return;
    if (!na_loopback(to)) {
        char a[64];
        na_text(to, a, sizeof(a));
        fprintf(stderr, "dhtlab: node %d tried to send to %s: refused\n", i, a);
        exit(3);
    }
    if (g_delay_max > 0 && g_later && g_later_n < LATER && n <= 1400) {
        int k = g_later_n++;
        g_later[k].node = i;
        g_later[k].n = n;
        g_later[k].to = *to;
        g_later[k].due = now_s() + (g_delay_min + rand() % (g_delay_max - g_delay_min + 1)) / 1000.0;
        memcpy(g_later[k].d, data, (size_t)n);
        return;
    }
    udp_send(i, to, data, n);
}

static void later_flush(void) {
    double t = now_s();
    int k;
    for (k = 0; k < g_later_n;) {
        if (g_later[k].due <= t) {
            udp_send(g_later[k].node, &g_later[k].to, g_later[k].d, g_later[k].n);
            g_later[k] = g_later[--g_later_n];
        } else {
            k++;
        }
    }
}

static void io_found(void *ctx, int s, const uint8_t key[DHT_ID], const PlatAddr *peer) {
    char a[64];
    (void)s;
    (void)key;
    na_text(peer, a, sizeof(a));
    printf("%8.3f s: node %d found %s (%.3f s after its lookup began)\n", now_s() - g_t0, (int)(intptr_t)ctx / 2, a, now_s() - g_look_t0);
    fflush(stdout);
}

static void io_done(void *ctx, int s, int peers, int announced, int held) {
    printf("%8.3f s: node %d%s: lookup %d over, %d peer(s), announced to %d node(s), %d hold it read back\n", now_s() - g_t0,
           (int)(intptr_t)ctx / 2, (int)(intptr_t)ctx % 2 ? " (IPv6)" : "", s, peers, announced, held);
    fflush(stdout);
}

static void io_log(void *ctx, const char *line) {
    if (!g_quiet) printf("node %d%s: %s\n", (int)(intptr_t)ctx / 2, (int)(intptr_t)ctx % 2 ? " (IPv6)" : "", line);
}

static int io_random(void *out, size_t n) {
    return lab_random(out, n);
}

static int hex_key(const char *h, uint8_t key[DHT_ID]) {
    int i;
    for (i = 0; i < DHT_ID; i++) {
        unsigned v;
        if (sscanf(h + 2 * i, "%2x", &v) != 1) return 0;
        key[i] = (uint8_t)v;
    }
    return 1;
}

int main(int argc, char **argv) {
    int base = 41000, i, f, ann_port = 0, ann_done = 0, look_done = 0, look_on = 0, ann_on = 0;
    double secs = 120, ann_t = 0, look_t = 0, stat_t = 0;
    uint8_t ann_key[DHT_ID], look_key[DHT_ID];
    g_n = 16;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--nodes") && i + 1 < argc) g_n = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--base") && i + 1 < argc) base = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--secs") && i + 1 < argc) secs = atof(argv[++i]);
        else if (!strcmp(argv[i], "--quiet")) g_quiet = 1;
        else if (!strcmp(argv[i], "--unreach") && i + 1 < argc) g_unreach_pc = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--unreach-at") && i + 1 < argc) g_unreach_at = atof(argv[++i]);
        else if (!strcmp(argv[i], "--refuse") && i + 1 < argc) g_refuse_pc = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--badtoken") && i + 1 < argc) g_badtoken_pc = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--liars") && i + 1 < argc) g_liars_pc = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--loss") && i + 1 < argc) g_loss_pc = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--trace")) g_trace = 1;
        else if (!strcmp(argv[i], "--family") && i + 1 < argc) {
            const char *v = argv[++i];
            g_fam = !strcmp(v, "6") ? 2 : !strcmp(v, "both") ? 3 : 1;
        } else if (!strcmp(argv[i], "--delay") && i + 1 < argc) {
            if (sscanf(argv[++i], "%d-%d", &g_delay_min, &g_delay_max) != 2 || g_delay_min < 0 || g_delay_max < g_delay_min) return 2;
        } else if (!strcmp(argv[i], "--announce") && i + 1 < argc) {
            const char *a = argv[++i], *c = strchr(a, ':'), *t = strchr(a, '@');
            if (!c || !t || !hex_key(a, ann_key)) return 2;
            ann_port = atoi(c + 1);
            ann_t = atof(t + 1);
            ann_on = 1;
        } else if (!strcmp(argv[i], "--lookup") && i + 1 < argc) {
            const char *a = argv[++i], *t = strchr(a, '@');
            if (!t || !hex_key(a, look_key)) return 2;
            look_t = atof(t + 1);
            look_on = 1;
        }
    }
    if (g_n < 2 || g_n > NMAX) return 2;
    {
        /* each node's part, drawn once (node 0, the bootstrap node, none; nodes 1 and N-1, the lab's own announcer and
           looker, none) */
        int unr = 0, ref = 0, bad = 0, lia = 0;
        for (i = 2; i < g_n - 1; i++) {
            g_role_unreach[i] = (int)(lab_rand() % 100) < g_unreach_pc;
            g_role_refuse[i] = !g_role_unreach[i] && (int)(lab_rand() % 100) < g_refuse_pc;
            g_role_badtoken[i] = !g_role_unreach[i] && !g_role_refuse[i] && (int)(lab_rand() % 100) < g_badtoken_pc;
            g_role_liar[i] = (int)(lab_rand() % 100) < g_liars_pc;
            unr += g_role_unreach[i], ref += g_role_refuse[i], bad += g_role_badtoken[i], lia += g_role_liar[i];
        }
        printf("dhtlab: faults: %d node(s) silent from %.0f s, %d take announces and keep nothing, %d with short tokens, %d liars, %d %% of "
               "the datagrams lost\n",
               unr, g_unreach_at, ref, bad, lia, g_loss_pc);
    }
    {
        WSADATA wd;
        if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return 1;
    }
    g_t0 = now_s();
    if (g_delay_max > 0) g_later = malloc(sizeof(*g_later) * LATER);
    srand(12345);
    for (i = 0; i < g_n; i++) {
        for (f = 0; f < 2; f++) {
            PlatAddr at;
            DhtIo io;
            g_sock[i][f] = INVALID_SOCKET;
            g_d[i][f] = 0;
            if (!(g_fam & (1 << f))) continue;
            na_set_loopback(&at, f);
            at.port = (unsigned short)(base + i);
            memset(&io, 0, sizeof(io));
            io.ctx = (void *)(intptr_t)(i * 2 + f);
            io.send = io_send;
            io.found = io_found;
            io.done = io_done;
            io.log = io_log;
            io.random = io_random;
            io.loopback_only = 1;
            io.v6 = f;
            g_sock[i][f] = udp_open(&at);
            if (g_sock[i][f] == INVALID_SOCKET) {
                fprintf(stderr, "dhtlab: port %d taken (%s)\n", base + i, f ? "IPv6" : "IPv4");
                return 1;
            }
            g_d[i][f] = dht_new(&io, 0);
            if (i > 0) {
                PlatAddr seed;
                na_set_loopback(&seed, f);
                seed.port = (unsigned short)base;
                dht_add_contact(g_d[i][f], &seed, 0);
            }
        }
        if (g_d[i][0] && g_d[i][1]) dht_set_sibling(g_d[i][0], g_d[i][1]);
    }
    printf("dhtlab: %d nodes on %s%s%s:%d-%d, node 0 the bootstrap node\n", g_n, g_fam & 1 ? "127.0.0.1" : "", g_fam == 3 ? " and " : "",
           g_fam & 2 ? "[::1]" : "", base, base + g_n - 1);
    fflush(stdout);
    while (now_s() - g_t0 < secs) {
        double t = now_s() - g_t0;
        uint8_t buf[1500];
        PlatAddr from;
        int r, busy = 0;
        for (i = 0; i < g_n; i++) {
            for (f = 0; f < 2; f++) {
                if (!g_d[i][f]) continue;
                while ((r = udp_recv(g_sock[i][f], &from, buf, sizeof(buf))) > 0) {
                    if (lab_in(i, f, &from, buf, r, t)) dht_input(g_d[i][f], &from, buf, r, t);
                    busy = 1;
                }
                dht_tick(g_d[i][f], t);
            }
        }
        if (g_later_n) {
            later_flush();
            busy = 1;
        }
        if (ann_on && !ann_done && t >= ann_t) {
            ann_done = 1;
            printf("%8.3f s: node 1 announces port %d\n", t, ann_port);
            for (f = 0; f < 2; f++) {
                if (g_d[1][f]) dht_store(g_d[1][f], ann_key, ann_port, 0, 0, t);
            }
        }
        if (look_on && !look_done && t >= look_t) {
            look_done = 1;
            g_look_t0 = now_s();
            printf("%8.3f s: node %d looks the key up\n", t, g_n - 1);
            for (f = 0; f < 2; f++) {
                if (g_d[g_n - 1][f]) dht_search(g_d[g_n - 1][f], look_key, 0, 0, 0, t);
            }
        }
        if (t - stat_t >= 10.0) {
            stat_t = t;
            for (f = 0; f < 2; f++) {
                int lo = 1 << 30, hi = 0, sum = 0, keys = 0;
                unsigned in = 0, out = 0, refused = 0, limited = 0;
                if (!(g_fam & (1 << f))) continue;
                for (i = 0; i < g_n; i++) {
                    DhtStats st;
                    dht_stats(g_d[i][f], &st);
                    if (st.good < lo) lo = st.good;
                    if (st.good > hi) hi = st.good;
                    sum += st.good;
                    keys += st.stored_keys;
                    in += st.in;
                    out += st.out;
                    refused += st.refused;
                    limited += st.limited;
                }
                printf("%8.3f s:%s good contacts per node %d / %.1f / %d, keys stored %d, datagrams in %u out %u, refused %u, limited %u; "
                       "faults: lost %u, silent %u, announces kept nowhere %u, bad tokens %u, lies %u\n",
                       t, f ? " (IPv6)" : "", lo, (double)sum / g_n, hi, keys, in, out, refused, limited, g_n_lost, g_n_silent, g_n_refused,
                       g_n_badtoken, g_n_lies);
            }
            fflush(stdout);
        }
        if (!busy) Sleep(1);
    }
    for (i = 0; i < g_n; i++) {
        for (f = 0; f < 2; f++) {
            if (g_sock[i][f] != INVALID_SOCKET) closesocket(g_sock[i][f]);
            dht_free(g_d[i][f]);
        }
    }
    printf("dhtlab: over\n");
    return 0;
}
