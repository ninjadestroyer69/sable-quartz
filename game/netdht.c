/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netdht.h"

#include "netaddr.h"
#include "nethash.h"
#include "third_party/monocypher/monocypher-ed25519.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* BitTorrent's mainline DHT (netdht.h; BEP 5, and BEP 32 for IPv6). The rules a node follows, from BEP 5 and the practice of its common
   implementations: a node is good once it answered one of our queries within the last 15 minutes, questionable after,
   bad after its queries go unanswered three times; a bucket keeps 8 nodes, a full one replaces a bad node, else pings
   its oldest questionable one and drops the newcomer; a token proves an address for an announce, made from a secret
   changed every 5 minutes and taken for 10; an announced address is kept 30 minutes; a lookup asks the closest nodes
   it knows, at most 4 at a time, each query given up after 2 s, until the 8 closest have answered. The port adds the
   bounds of its protocol (docs/MULTIPLAYER.md, "The protocol's shape"): every message read into a fixed table, every
   field checked, the answers a node gives rate-limited per address and in all. */

#define BUCKETS 160
#define PENDING 256
#define STORE_KEYS 256
#define STORE_PEERS 32
#define VALUES_MAX 50     /* the addresses an answer carries (a datagram stays under 1,000 bytes) */
#define TOKEN_LEN 8
#define RATE_SLOTS 256
#define CONTACTS 256
#define SEEN_MAX 128
#define ALPHA 4
#define QUERY_TIMEOUT 2.0 /* a lookup goes on without the node's answer (it is slow), still taken if it comes */
#define QUERY_LATE 10.0   /* the query given up (libtorrent's practice: a short timeout, then a long one) */
#define ANNOUNCE_WAIT 2.0 /* the announces' answers waited for, then the spares asked, as long again */
#define GOOD_AGE 900.0
#define PEER_AGE 1800.0
#define SECRET_AGE 300.0
#define SEARCH_MAX_TIME 30.0
#define VOTES 16          /* the nodes whose BEP 42 "ip" is kept (one vote per node) */
#define ITEMS 64          /* BEP 44's items kept by this node */
#define ITEM_V DHT_ITEM_V /* an item's value: 1000 bytes at most (BEP 44) */
#define ITEM_SALT 64      /* its salt: 64 bytes at most (BEP 44) */
#define ITEM_AGE 7200.0   /* an item kept 2 hours after its last put (its publisher puts it again sooner) */

enum { Q_PING = 1, Q_FIND = 2, Q_PEERS = 3, Q_ANNOUNCE = 4, Q_GET = 5, Q_PUT = 6, Q_CONTROL = 7 };
/* A lookup's node: asked, slow (no answer within QUERY_TIMEOUT: the lookup goes on without it, its late answer still
   taken), answered, failed (an error, or no answer within QUERY_LATE). */
enum { SN_NEW = 0, SN_ASKED = 1, SN_ANSWERED = 2, SN_FAILED = 3, SN_SLOW = 4 };
/* Its announce: sent, taken (answered), refused (an error), none. */
enum { AN_NONE = 0, AN_SENT = 1, AN_OK = 2, AN_REFUSED = 3 };
/* A lookup's phases: the lookup itself, the announces, the read back (a store's), the watch (a key read at its
   closest nodes again and again). */
enum { PH_LOOKUP = 0, PH_ANNOUNCE = 1, PH_VERIFY = 2, PH_WATCH = 3, PH_PROOF = 4 };
#define WATCH_GAP 1.5      /* a watched key read again at its closest nodes */
#define WATCH_NODES 16     /* how many of them */
#define WATCH_RELOOK 30.0  /* its lookup made again (nodes come and go), sooner when fewer than 4 answer */

typedef struct Node {
    uint8_t id[DHT_ID];
    PlatAddr addr;
    double replied; /* its last answer to one of our queries (0: never) */
    double heard;   /* its last query to us */
    double pinged;  /* our last ping to it */
    uint8_t fails;  /* our queries unanswered in a row */
    uint8_t used;
} Node;

typedef struct Pending {
    uint32_t tid;
    uint8_t kind, used;
    int8_t search;
    uint16_t gen; /* the lookup's generation (a slot used again by another lookup takes no late answer of the last) */
    PlatAddr to;
    double sent;
} Pending;

typedef struct SNode {
    uint8_t id[DHT_ID];
    PlatAddr addr;
    uint8_t state, token_len, ann, held, witness;
    uint8_t token[20];
    double sent;
} SNode;

typedef struct Search {
    int on, kind, announce, port, implied, count, peers, phase, spares, ann_err;
    int verify, held, ann_n; /* a store: read back, the nodes found holding this node's address, the announces taken */
    int watch;               /* a watch (dht_watch): never over until stopped */
    int need_on, need_seen;  /* a store that announces only once need was among the values (dht_store) */
    int need_ok, need_liars; /* a node that gave need did not give it for a random key (control), the ones that did */
    int prove_only;          /* dht_prove: the proof alone, nothing announced */
    PlatAddr need;
    uint8_t control[DHT_ID];
    uint16_t gen;
    uint8_t key[DHT_ID];
    double started, phase_t, relook_t;
    /* BEP 44: a get's (dht_get) or a put's (dht_put) item: its public key and salt (its target is the key), the put's
       sequence, signature and value; best: the highest sequence a get reported */
    int item, put, salt_len, v_len;
    long long seq, best;
    uint8_t k[32], salt[ITEM_SALT], sig[64], v[ITEM_V];
    SNode n[DHT_SEARCH_NODES];
    PlatAddr seen[SEEN_MAX];
    int seen_n;
} Search;

typedef struct Item {
    int used, salt_len, v_len;
    uint8_t target[DHT_ID], k[32], salt[ITEM_SALT], sig[64], v[ITEM_V];
    long long seq;
    double t;
} Item;

typedef struct Stored {
    int used, n;
    uint8_t key[DHT_ID];
    double t;
    PlatAddr a[STORE_PEERS];
    double at[STORE_PEERS];
} Stored;

struct Dht {
    DhtIo io;
    uint8_t id[DHT_ID];
    Node table[BUCKETS][DHT_K];
    Pending pend[PENDING];
    Search s[DHT_SEARCHES];
    Stored store[STORE_KEYS];
    Item items[ITEMS];
    uint8_t secret[2][16];
    double secret_t;
    PlatAddr contact[CONTACTS];
    int contact_n;
    /* BEP 42's "ip" of the answers: one vote per node (its address in voter), the last VOTES nodes */
    PlatAddr votes[VOTES], voter[VOTES];
    int vote_n, vote_at;
    int id_made;           /* the identifier made from a public address in this run (once at most) */
    int said_other_ip;
    uint16_t gen;          /* the lookups begun (Search.gen) */
    int refusals_said;     /* the announces refused, the first ones named in the log */
    PlatAddr me_ip;        /* the public address the identifier was last made from (BEP 42), port 0 none */
    Dht *sibling;          /* the node of the other family on the same socket (BEP 32: "want", nodes6) */
    int read_only;         /* BEP 43: its queries say "ro" (dht_set_read_only) */
    struct {
        uint8_t ip[16];
        unsigned port;
        float tokens;
        double t;
    } rate[RATE_SLOTS];
    float global_tokens;
    double global_t;
    double tick_t, refresh_t, self_t;
    uint64_t rnd;
    DhtStats st;
};

/* ---- small helpers ---- */

static void say(Dht *d, const char *fmt, ...) {
    char line[256];
    va_list ap;
    if (!d->io.log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    d->io.log(d->io.ctx, line);
}

static uint32_t rnd32(Dht *d) {
    /* xorshift64*, seeded from the system's generator: transaction numbers, not secrets */
    d->rnd ^= d->rnd >> 12;
    d->rnd ^= d->rnd << 25;
    d->rnd ^= d->rnd >> 27;
    return (uint32_t)((d->rnd * 2685821657736338717ull) >> 32);
}

static int addr_eq(const PlatAddr *a, const PlatAddr *b) {
    return na_eq(a, b);
}

/* An address this node sends to and keeps: its own family's only (BEP 32: one table per family); on the loopback alone
   in a test (127.0.0.0/8, ::1), else the Internet's (netaddr.h's na_public). */
static int addr_ok(const Dht *d, const PlatAddr *a) {
    if (a->port == 0 || (a->v6 != 0) != (d->io.v6 != 0)) return 0;
    if (d->io.loopback_only) return na_loopback(a);
    return na_public(a);
}

/* The compact address of BEP 5 (6 bytes) and BEP 32 (18 bytes), and a node's entry (its identifier first). */
static int ca_len(const Dht *d) {
    return d->io.v6 ? 18 : 6;
}

static int ne_len(const Dht *d) {
    return DHT_ID + ca_len(d);
}

static const char *nodes_key(const Dht *d) {
    return d->io.v6 ? "nodes6" : "nodes";
}

static int cpl(const uint8_t *a, const uint8_t *b) {
    int i, k;
    for (i = 0; i < DHT_ID; i++) {
        uint8_t x = (uint8_t)(a[i] ^ b[i]);
        if (!x) continue;
        for (k = 0; k < 8 && !(x & (0x80 >> k)); k++) {
        }
        return i * 8 + k;
    }
    return 160;
}

/* -1 when a is nearer the key than b, 1 farther, 0 the same. */
static int dist_cmp(const uint8_t *key, const uint8_t *a, const uint8_t *b) {
    int i;
    for (i = 0; i < DHT_ID; i++) {
        uint8_t x = (uint8_t)(key[i] ^ a[i]), y = (uint8_t)(key[i] ^ b[i]);
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

static void compact_put(uint8_t *o, const PlatAddr *a) {
    int l = na_len(a);
    memcpy(o, a->ip, (size_t)l);
    o[l] = (uint8_t)(a->port >> 8);
    o[l + 1] = (uint8_t)a->port;
}

/* A compact address of 6 bytes (IPv4) or 18 (IPv6). */
static void compact_get_n(const uint8_t *o, int n, PlatAddr *a) {
    int l = n == 18 ? 16 : 4;
    memset(a, 0, sizeof(*a));
    a->v6 = (unsigned char)(n == 18);
    memcpy(a->ip, o, (size_t)l);
    a->port = (unsigned short)((o[l] << 8) | o[l + 1]);
}


/* ---- the bencoding reader: one value, read into a fixed table of tokens ---- */

enum { B_INT = 1, B_STR, B_LIST, B_DICT };

typedef struct BTok {
    uint8_t type;
    int start, len; /* a string's bytes; a list's or a dictionary's count of items (a dictionary: of pairs) */
    int end;        /* the token after the whole value */
    int from, to;   /* the value's bytes in the message (BEP 44's v, signed as it is written) */
    long long v;    /* an integer's value */
} BTok;

typedef struct BDoc {
    const uint8_t *p;
    int n, nt;
    BTok t[DHT_TOKENS];
} BDoc;

static int bvalue(BDoc *b, int *pos, int depth) {
    int me, c;
    BTok *t;
    if (b->nt >= DHT_TOKENS || *pos >= b->n || depth > DHT_DEPTH) return -1;
    me = b->nt++;
    t = &b->t[me];
    memset(t, 0, sizeof(*t));
    t->from = *pos;
    c = b->p[*pos];
    if (c == 'i') {
        int neg = 0, digits = 0;
        long long v = 0;
        (*pos)++;
        if (*pos < b->n && b->p[*pos] == '-') neg = 1, (*pos)++;
        while (*pos < b->n && b->p[*pos] >= '0' && b->p[*pos] <= '9') {
            if (++digits > 18) return -1;
            if (digits == 2 && v == 0) return -1; /* a leading zero */
            v = v * 10 + (b->p[*pos] - '0');
            (*pos)++;
        }
        if (!digits || *pos >= b->n || b->p[*pos] != 'e' || (neg && v == 0)) return -1;
        (*pos)++;
        t->type = B_INT;
        t->v = neg ? -v : v;
    } else if (c >= '0' && c <= '9') {
        int len = 0, digits = 0;
        while (*pos < b->n && b->p[*pos] >= '0' && b->p[*pos] <= '9') {
            if (++digits > 5) return -1;
            if (digits == 2 && len == 0) return -1;
            len = len * 10 + (b->p[*pos] - '0');
            (*pos)++;
        }
        if (*pos >= b->n || b->p[*pos] != ':') return -1;
        (*pos)++;
        if (len > b->n - *pos) return -1;
        t->type = B_STR;
        t->start = *pos;
        t->len = len;
        *pos += len;
    } else if (c == 'l' || c == 'd') {
        int count = 0;
        (*pos)++;
        while (*pos < b->n && b->p[*pos] != 'e') {
            if (c == 'd') {
                int k = bvalue(b, pos, depth + 1);
                if (k < 0 || b->t[k].type != B_STR) return -1;
            }
            if (bvalue(b, pos, depth + 1) < 0) return -1;
            count++;
        }
        if (*pos >= b->n) return -1;
        (*pos)++;
        t = &b->t[me];
        t->type = c == 'd' ? B_DICT : B_LIST;
        t->len = count;
    } else {
        return -1;
    }
    b->t[me].end = b->nt;
    b->t[me].to = *pos;
    return me;
}

static int bparse(BDoc *b, const uint8_t *p, int n) {
    int pos = 0;
    b->p = p;
    b->n = n;
    b->nt = 0;
    return bvalue(b, &pos, 0) == 0 && pos == n;
}

int dht_bencode_check(const uint8_t *data, int n) {
    static BDoc b;
    if (!data || n <= 0 || n > DHT_DATAGRAM) return 0;
    return bparse(&b, data, n);
}

static int bget(const BDoc *b, int dict, const char *key);

int dht_item_field(const uint8_t *v, int n, const char *key, const uint8_t **s, int *len, long long *i) {
    static BDoc b; /* the main thread's only */
    int k;
    if (!v || n <= 0 || n > DHT_ITEM_V || !bparse(&b, v, n) || b.t[0].type != B_DICT) return 0;
    k = bget(&b, 0, key);
    if (k < 0) return 0;
    if (b.t[k].type == B_STR) {
        if (s) *s = v + b.t[k].start;
        if (len) *len = b.t[k].len;
        return 1;
    }
    if (b.t[k].type == B_INT) {
        if (i) *i = b.t[k].v;
        return 2;
    }
    return 0;
}

/* A dictionary's value for a key (-1 none or not a dictionary). */
static int bget(const BDoc *b, int dict, const char *key) {
    int i, k;
    size_t kl = strlen(key);
    if (dict < 0 || b->t[dict].type != B_DICT) return -1;
    for (i = 0, k = dict + 1; i < b->t[dict].len; i++) {
        if ((size_t)b->t[k].len == kl && memcmp(b->p + b->t[k].start, key, kl) == 0) return k + 1;
        k = b->t[k + 1].end;
    }
    return -1;
}

static int bstr(const BDoc *b, int i, const uint8_t **s, int *len) {
    if (i < 0 || b->t[i].type != B_STR) return 0;
    *s = b->p + b->t[i].start;
    *len = b->t[i].len;
    return 1;
}

/* A string of exactly n bytes. */
static const uint8_t *bstr_n(const BDoc *b, int i, int n) {
    const uint8_t *s;
    int len;
    return bstr(b, i, &s, &len) && len == n ? s : 0;
}

/* ---- the bencoding writer ---- */

typedef struct BW {
    uint8_t *p;
    int n, cap, bad;
} BW;

static void bw_raw(BW *w, const void *d, int n) {
    if (w->bad || n < 0 || w->n + n > w->cap) {
        w->bad = 1;
        return;
    }
    memcpy(w->p + w->n, d, (size_t)n);
    w->n += n;
}

static void bw_c(BW *w, const char *s) {
    bw_raw(w, s, (int)strlen(s));
}

static void bw_str(BW *w, const void *d, int n) {
    char h[16];
    snprintf(h, sizeof(h), "%d:", n);
    bw_c(w, h);
    bw_raw(w, d, n);
}

static void bw_key(BW *w, const char *k) {
    bw_str(w, k, (int)strlen(k));
}

static void bw_int(BW *w, long long v) {
    char h[32];
    snprintf(h, sizeof(h), "i%llde", v);
    bw_c(w, h);
}

/* The client's version (BEP 5's "v"): "OR" and the port's DHT version. */
static void bw_tail(BW *w, const uint8_t *tid, int tlen, char y) {
    static const uint8_t v[4] = {'O', 'R', 0, 1};
    char ys[2] = {y, 0};
    bw_key(w, "t");
    bw_str(w, tid, tlen);
    bw_key(w, "v");
    bw_str(w, v, 4);
    bw_key(w, "y");
    bw_str(w, ys, 1);
    bw_c(w, "e");
}

static void send_dg(Dht *d, const PlatAddr *to, const BW *w) {
    if (w->bad || !addr_ok(d, to)) return;
    d->st.out++;
    d->io.send(d->io.ctx, to, w->p, w->n);
}

/* ---- the routing table ---- */

static Node *node_find(Dht *d, const uint8_t *id) {
    int b = cpl(d->id, id), k;
    if (b >= BUCKETS) return 0;
    for (k = 0; k < DHT_K; k++) {
        if (d->table[b][k].used && memcmp(d->table[b][k].id, id, DHT_ID) == 0) return &d->table[b][k];
    }
    return 0;
}

static int node_good(const Node *n, double now) {
    return n->used && n->replied > 0 && now - n->replied < GOOD_AGE && n->fails < 3;
}

static int node_bad(const Node *n, double now) {
    return n->fails >= 3 || (n->replied <= 0 && n->heard <= 0) || (now - n->replied > GOOD_AGE && now - n->heard > GOOD_AGE && n->fails >= 1);
}

static int query(Dht *d, const PlatAddr *to, int kind, int search, const uint8_t *target, const SNode *sn, double now);

/* A node heard from: replied 1 when it answered one of our queries (it is good), 0 when it queried us. */
static void node_seen(Dht *d, const uint8_t *id, const PlatAddr *a, int replied, double now) {
    int b = cpl(d->id, id), k, free_k = -1, bad_k = -1, old_k = -1;
    Node *n;
    if (b >= BUCKETS || !addr_ok(d, a)) return;
    n = node_find(d, id);
    if (n) {
        if (!addr_eq(&n->addr, a)) {
            /* Another address for a known identifier: kept only once the known one went bad (no takeover of a node
               that still answers). */
            if (!node_bad(n, now)) return;
            n->addr = *a;
            n->replied = 0;
        }
        if (replied) n->replied = now, n->fails = 0;
        else n->heard = now;
        return;
    }
    for (k = 0; k < DHT_K; k++) {
        Node *m = &d->table[b][k];
        if (!m->used) {
            if (free_k < 0) free_k = k;
        } else if (addr_eq(&m->addr, a)) {
            /* The same address under another identifier: the newer replaces it only when it answered. */
            if (!replied) return;
            free_k = k;
            break;
        } else if (node_bad(m, now)) {
            if (bad_k < 0) bad_k = k;
        } else if (now - m->replied > GOOD_AGE && (old_k < 0 || m->replied < d->table[b][old_k].replied)) {
            old_k = k;
        }
    }
    if (free_k < 0) free_k = bad_k;
    if (free_k < 0) {
        /* Full of good or questionable nodes: the oldest questionable one is asked whether it still lives; the newcomer
           is dropped (Kademlia keeps the nodes that stay). */
        if (old_k >= 0 && now - d->table[b][old_k].pinged > QUERY_TIMEOUT * 5) {
            d->table[b][old_k].pinged = now;
            query(d, &d->table[b][old_k].addr, Q_PING, -1, 0, 0, now);
        }
        return;
    }
    n = &d->table[b][free_k];
    memset(n, 0, sizeof(*n));
    n->used = 1;
    memcpy(n->id, id, DHT_ID);
    n->addr = *a;
    if (replied) {
        n->replied = now;
    } else {
        /* a node new to the table that queried us: asked at once whether it answers (it becomes good then) */
        n->heard = now;
        n->pinged = now;
        query(d, a, Q_PING, -1, 0, 0, now);
    }
}

static void node_failed(Dht *d, const PlatAddr *a) {
    int b, k;
    for (b = 0; b < BUCKETS; b++) {
        for (k = 0; k < DHT_K; k++) {
            Node *n = &d->table[b][k];
            if (n->used && addr_eq(&n->addr, a) && n->fails < 255) n->fails++;
        }
    }
}

/* The table's nodes closest to a key, at most max, nearest first (the good and the questionable ones): only nodes that
   answered one of this node's queries at least once, and not twice unanswered since. A node that only queried this one
   (pinged at once, not answered yet) is no lookup's start nor any answer's node: many such nodes sit behind a router
   that lets nobody in, and a lookup that starts from them loses its time (2 December 2026's trial). */
static int closest(const Dht *d, const uint8_t *key, Node *out, int max, double now) {
    int b, k, n = 0, i;
    (void)now;
    for (b = 0; b < BUCKETS; b++) {
        for (k = 0; k < DHT_K; k++) {
            const Node *m = &d->table[b][k];
            if (!m->used || m->fails >= 2 || m->replied <= 0) continue;
            for (i = n; i > 0 && dist_cmp(key, m->id, out[i - 1].id) < 0; i--) {
                if (i < max) out[i] = out[i - 1];
            }
            if (i < max) {
                out[i] = *m;
                if (n < max) n++;
            }
        }
    }
    return n;
}

/* ---- tokens (BEP 5: proving an address before it is stored) ---- */

static void token_of(const Dht *d, int which, const PlatAddr *a, uint8_t out[TOKEN_LEN]) {
    uint64_t h = net_siphash(d->secret[which], a->ip, (size_t)na_len(a));
    int i;
    for (i = 0; i < TOKEN_LEN; i++) out[i] = (uint8_t)(h >> (8 * i));
}

static int token_ok(const Dht *d, const PlatAddr *a, const uint8_t *t, int len) {
    uint8_t x[TOKEN_LEN];
    int w;
    if (len != TOKEN_LEN) return 0;
    for (w = 0; w < 2; w++) {
        token_of(d, w, a, x);
        if (memcmp(x, t, TOKEN_LEN) == 0) return 1;
    }
    return 0;
}

/* ---- the addresses announced to this node ---- */

static Stored *store_find(Dht *d, const uint8_t *key, int make, double now) {
    int i, oldest = -1;
    for (i = 0; i < STORE_KEYS; i++) {
        if (d->store[i].used && memcmp(d->store[i].key, key, DHT_ID) == 0) return &d->store[i];
    }
    if (!make) return 0;
    for (i = 0; i < STORE_KEYS; i++) {
        if (!d->store[i].used) break;
        if (oldest < 0 || d->store[i].t < d->store[oldest].t) oldest = i;
    }
    if (i == STORE_KEYS) i = oldest;
    memset(&d->store[i], 0, sizeof(d->store[i]));
    d->store[i].used = 1;
    memcpy(d->store[i].key, key, DHT_ID);
    d->store[i].t = now;
    return &d->store[i];
}

static void store_add(Dht *d, const uint8_t *key, const PlatAddr *a, double now) {
    Stored *s = store_find(d, key, 1, now);
    int i, oldest = 0;
    s->t = now;
    for (i = 0; i < s->n; i++) {
        if (addr_eq(&s->a[i], a)) {
            s->at[i] = now;
            return;
        }
        if (s->at[i] < s->at[oldest]) oldest = i;
    }
    if (s->n < STORE_PEERS) i = s->n++;
    else i = oldest;
    s->a[i] = *a;
    s->at[i] = now;
}

static void store_expire(Dht *d, double now) {
    int i, k;
    for (i = 0; i < STORE_KEYS; i++) {
        Stored *s = &d->store[i];
        if (!s->used) continue;
        for (k = 0; k < s->n;) {
            if (now - s->at[k] > PEER_AGE) {
                s->a[k] = s->a[s->n - 1];
                s->at[k] = s->at[s->n - 1];
                s->n--;
            } else {
                k++;
            }
        }
        if (!s->n) s->used = 0;
    }
}

/* ---- BEP 44: signed items (docs/MULTIPLAYER.md, "The DHT made reliable") ----
   A mutable item: a bencoded value v (1000 bytes at most) under the target SHA-1(k + salt), signed with ed25519 by the
   private key of k over "4:salt<salt>3:seqi<seq>e1:v<v>" (the salt's part only with a salt); a node keeps the item of
   the highest seq whose signature holds, for ITEM_AGE. Only mutable items are kept here (an immutable one is refused). */

/* The text an item's signature covers. Its size, 0 when cap is short. */
static int item_text(uint8_t *out, int cap, const uint8_t *salt, int salt_len, long long seq, const uint8_t *v, int v_len) {
    BW w = {out, 0, cap, 0};
    char h[40];
    if (salt_len > 0) {
        bw_key(&w, "salt");
        bw_str(&w, salt, salt_len);
    }
    bw_key(&w, "seq");
    snprintf(h, sizeof(h), "i%llde", seq);
    bw_c(&w, h);
    bw_key(&w, "v");
    bw_raw(&w, v, v_len);
    return w.bad ? 0 : w.n;
}

static void item_target(const uint8_t k[32], const uint8_t *salt, int salt_len, uint8_t out[DHT_ID]) {
    uint8_t buf[32 + ITEM_SALT];
    memcpy(buf, k, 32);
    if (salt_len > 0) memcpy(buf + 32, salt, (size_t)salt_len);
    net_sha1(buf, (size_t)(32 + (salt_len > 0 ? salt_len : 0)), out);
}

static int item_sig_ok(const uint8_t k[32], const uint8_t sig[64], const uint8_t *salt, int salt_len, long long seq, const uint8_t *v,
                       int v_len) {
    uint8_t text[ITEM_V + ITEM_SALT + 64];
    int n = item_text(text, (int)sizeof(text), salt, salt_len, seq, v, v_len);
    return n > 0 && crypto_ed25519_check(sig, k, text, (size_t)n) == 0;
}

static Item *item_find(Dht *d, const uint8_t *target) {
    int i;
    for (i = 0; i < ITEMS; i++) {
        if (d->items[i].used && memcmp(d->items[i].target, target, DHT_ID) == 0) return &d->items[i];
    }
    return 0;
}

static void items_expire(Dht *d, double now) {
    int i;
    for (i = 0; i < ITEMS; i++) {
        if (d->items[i].used && now - d->items[i].t > ITEM_AGE) d->items[i].used = 0;
    }
}

/* ---- the answers' limits: per address and in all (a forged sender gains little) ---- */

static int rate_ok(Dht *d, const PlatAddr *a, double now) {
    /* per address (on the loopback of a test, where every node has the same one, per address and port) */
    /* (IPv6: per /64, a machine's own prefix, which it may fill with addresses) */
    unsigned port = d->io.loopback_only ? a->port : 0, h = 0;
    int l = a->v6 ? 8 : 4, i;
    float *tk;
    for (i = 0; i < l; i++) h = h * 131u + a->ip[i];
    h = (h + port * 17u) % RATE_SLOTS;
    tk = &d->rate[h].tokens;
    if (memcmp(d->rate[h].ip, a->ip, (size_t)l) != 0 || d->rate[h].port != port || now - d->rate[h].t > 10.0) {
        memset(d->rate[h].ip, 0, sizeof(d->rate[h].ip));
        memcpy(d->rate[h].ip, a->ip, (size_t)l);
        d->rate[h].port = port;
        d->rate[h].tokens = 20.0f;
        d->rate[h].t = now;
    }
    /* 10 a second per address (20 at once), 400 a second in all */
    *tk += (float)(now - d->rate[h].t) * 10.0f;
    if (*tk > 20.0f) *tk = 20.0f;
    d->rate[h].t = now;
    d->global_tokens += (float)(now - d->global_t) * 400.0f;
    if (d->global_tokens > 400.0f) d->global_tokens = 400.0f;
    d->global_t = now;
    if (*tk < 1.0f || d->global_tokens < 1.0f) {
        d->st.limited++;
        return 0;
    }
    *tk -= 1.0f;
    d->global_tokens -= 1.0f;
    return 1;
}

/* ---- queries ---- */

static int query(Dht *d, const PlatAddr *to, int kind, int search, const uint8_t *target, const SNode *sn, double now) {
    uint8_t buf[DHT_DATAGRAM], tid[4];
    BW w = {buf, 0, (int)sizeof(buf), 0};
    int i, slot = -1;
    if (!addr_ok(d, to)) return 0;
    for (i = 0; i < PENDING; i++) {
        if (!d->pend[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return 0;
    d->pend[slot].used = 1;
    d->pend[slot].tid = rnd32(d);
    d->pend[slot].kind = (uint8_t)kind;
    d->pend[slot].search = (int8_t)search;
    d->pend[slot].gen = search >= 0 ? d->s[search].gen : 0;
    d->pend[slot].to = *to;
    d->pend[slot].sent = now;
    for (i = 0; i < 4; i++) tid[i] = (uint8_t)(d->pend[slot].tid >> (8 * i));
    bw_c(&w, "d");
    bw_key(&w, "a");
    bw_c(&w, "d");
    bw_key(&w, "id");
    bw_str(&w, d->id, DHT_ID);
    if (kind == Q_ANNOUNCE) {
        Search *s = &d->s[search];
        bw_key(&w, "implied_port");
        bw_int(&w, s->implied ? 1 : 0);
        bw_key(&w, "info_hash");
        bw_str(&w, s->key, DHT_ID);
        bw_key(&w, "port");
        bw_int(&w, s->port);
        bw_key(&w, "token");
        bw_str(&w, sn->token, sn->token_len);
    } else if (kind == Q_PEERS || kind == Q_CONTROL) {
        bw_key(&w, "info_hash");
        bw_str(&w, target, DHT_ID);
    } else if (kind == Q_FIND || kind == Q_GET) {
        bw_key(&w, "target");
        bw_str(&w, target, DHT_ID);
    } else if (kind == Q_PUT) {
        /* BEP 44's put: the keys in bencoding's order (id, k, salt, seq, sig, token, v) */
        Search *s = &d->s[search];
        bw_key(&w, "k");
        bw_str(&w, s->k, 32);
        if (s->salt_len > 0) {
            bw_key(&w, "salt");
            bw_str(&w, s->salt, s->salt_len);
        }
        bw_key(&w, "seq");
        bw_int(&w, s->seq);
        bw_key(&w, "sig");
        bw_str(&w, s->sig, 64);
        bw_key(&w, "token");
        bw_str(&w, sn->token, sn->token_len);
        bw_key(&w, "v");
        bw_raw(&w, s->v, s->v_len);
    }
    if ((kind == Q_FIND || kind == Q_PEERS || kind == Q_GET || kind == Q_CONTROL) && d->sibling) {
        /* BEP 32: the nodes of both families wanted (the other family's table fills from this one's answers) */
        bw_key(&w, "want");
        bw_c(&w, "l2:n42:n6e");
    }
    bw_c(&w, "e");
    bw_key(&w, "q");
    bw_c(&w, kind == Q_PING        ? "4:ping"
             : kind == Q_FIND      ? "9:find_node"
             : kind == Q_PEERS     ? "9:get_peers"
             : kind == Q_CONTROL   ? "9:get_peers"
             : kind == Q_GET       ? "3:get"
             : kind == Q_PUT       ? "3:put"
                                   : "13:announce_peer");
    if (d->read_only) {
        /* BEP 43: a read-only node, kept out of the others' tables */
        bw_key(&w, "ro");
        bw_int(&w, 1);
    }
    bw_tail(&w, tid, 4, 'q');
    if (w.bad) {
        d->pend[slot].used = 0;
        return 0;
    }
    send_dg(d, to, &w);
    return 1;
}

/* ---- lookups ---- */

/* A node met by a lookup, in its place by distance. The list full (DHT_SEARCH_NODES), a node that failed makes room
   first, else the farthest one not asked yet, never one that answered (its token is the announce's): a key's
   neighbourhood on the real DHT is full of nodes that do not answer (behind routers, gone), and with a short list they
   pushed out the nodes that had answered, so that an announce reached one node or none (2 December 2026's trial). */
static void search_add(Search *s, const uint8_t *id, const PlatAddr *a) {
    int i, k;
    for (i = 0; i < s->count; i++) {
        if (memcmp(s->n[i].id, id, DHT_ID) == 0 || addr_eq(&s->n[i].addr, a)) return;
    }
    for (i = 0; i < s->count && dist_cmp(s->key, s->n[i].id, id) < 0; i++) {
    }
    if (s->count >= DHT_SEARCH_NODES) {
        int v = -1;
        for (k = s->count - 1; k >= 0 && v < 0; k--) {
            if (s->n[k].state == SN_FAILED) v = k;
        }
        for (k = s->count - 1; k >= i && v < 0; k--) {
            if (s->n[k].state == SN_NEW) v = k;
        }
        if (v < 0) return;
        memmove(&s->n[v], &s->n[v + 1], sizeof(SNode) * (size_t)(s->count - 1 - v));
        s->count--;
        if (v < i) i--;
    }
    memmove(&s->n[i + 1], &s->n[i], sizeof(SNode) * (size_t)(s->count - i));
    memset(&s->n[i], 0, sizeof(SNode));
    memcpy(s->n[i].id, id, DHT_ID);
    s->n[i].addr = *a;
    s->count++;
}

static void search_seed(Dht *d, Search *s, double now) {
    Node near[DHT_SEARCH_NODES];
    int n = closest(d, s->key, near, DHT_SEARCH_NODES, now), i;
    for (i = 0; i < n; i++) search_add(s, near[i].id, &near[i].addr);
}

int dht_search(Dht *d, const uint8_t key[DHT_ID], int announce, int port, int implied, double now) {
    int i;
    if (!d) return -1;
    for (i = 0; i < DHT_SEARCHES && d->s[i].on; i++) {
    }
    if (i == DHT_SEARCHES) return -1;
    memset(&d->s[i], 0, sizeof(Search));
    d->s[i].on = 1;
    d->s[i].gen = ++d->gen;
    d->s[i].kind = Q_PEERS;
    memcpy(d->s[i].key, key, DHT_ID);
    d->s[i].announce = announce;
    d->s[i].port = port;
    d->s[i].implied = implied;
    d->s[i].started = now;
    search_seed(d, &d->s[i], now);
    return i;
}

static int search_find(Dht *d, const uint8_t *target, double now) {
    int s = dht_search(d, target, 0, 0, 0, now);
    if (s >= 0) d->s[s].kind = Q_FIND;
    return s;
}

int dht_search_running(const Dht *d, int s) {
    return d && s >= 0 && s < DHT_SEARCHES && d->s[s].on;
}

int dht_store(Dht *d, const uint8_t key[DHT_ID], int port, int implied, const PlatAddr *need, double now) {
    int s = dht_search(d, key, 1, port, implied, now);
    if (s < 0) return s;
    d->s[s].verify = 1;
    if (need) {
        int k;
        d->s[s].need_on = 1;
        d->s[s].need = *need;
        for (k = 0; k < DHT_ID; k++) d->s[s].control[k] = (uint8_t)rnd32(d);
    }
    return s;
}

int dht_prove(Dht *d, const uint8_t key[DHT_ID], const PlatAddr *need, double now) {
    int s;
    if (!need) return -1;
    s = dht_store(d, key, 0, 1, need, now);
    if (s >= 0) d->s[s].prove_only = 1;
    return s;
}

int dht_watch(Dht *d, const uint8_t key[DHT_ID], double now) {
    int s = dht_search(d, key, 0, 0, 0, now);
    if (s < 0) return s;
    d->s[s].watch = 1;
    d->s[s].relook_t = now;
    return s;
}

void dht_search_stop(Dht *d, int s) {
    if (dht_search_running(d, s)) d->s[s].on = 0;
}

int dht_get(Dht *d, const uint8_t k[32], const uint8_t *salt, int salt_len, double now) {
    uint8_t target[DHT_ID];
    int s;
    if (!d || salt_len < 0 || salt_len > ITEM_SALT) return -1;
    item_target(k, salt, salt_len, target);
    s = dht_search(d, target, 0, 0, 0, now);
    if (s < 0) return s;
    d->s[s].kind = Q_GET;
    d->s[s].item = 1;
    memcpy(d->s[s].k, k, 32);
    d->s[s].salt_len = salt_len;
    if (salt_len) memcpy(d->s[s].salt, salt, (size_t)salt_len);
    d->s[s].best = -1;
    return s;
}

int dht_put(Dht *d, const uint8_t sk[64], const uint8_t pk[32], const uint8_t *salt, int salt_len, long long seq, const uint8_t *v, int v_len,
            double now) {
    static BDoc chk;
    uint8_t text[ITEM_V + ITEM_SALT + 64];
    int s, n;
    if (!d || v_len <= 0 || v_len > ITEM_V || salt_len < 0 || salt_len > ITEM_SALT || seq < 0 || !bparse(&chk, v, v_len)) return -1;
    n = item_text(text, (int)sizeof(text), salt, salt_len, seq, v, v_len);
    if (!n) return -1;
    s = dht_get(d, pk, salt, salt_len, now);
    if (s < 0) return s;
    d->s[s].announce = 1;
    d->s[s].verify = 1;
    d->s[s].put = 1;
    d->s[s].seq = seq;
    d->s[s].v_len = v_len;
    memcpy(d->s[s].v, v, (size_t)v_len);
    crypto_ed25519_sign(d->s[s].sig, sk, text, (size_t)n);
    return s;
}

static int search_announced(const Search *s) {
    int i, n = 0;
    for (i = 0; i < s->count; i++) n += s->n[i].ann == AN_OK;
    return n;
}

static void search_end(Dht *d, int si) {
    Search *s = &d->s[si];
    int announced = s->phase == PH_VERIFY ? s->ann_n : search_announced(s);
    int held = !s->verify ? -1 : s->need_on && !s->need_ok ? -2 : s->held;
    s->on = 0;
    if ((s->kind == Q_PEERS || s->kind == Q_GET) && d->io.done) d->io.done(d->io.ctx, si, s->peers, announced, held);
}

/* An address this node is seen under (a vote of BEP 42's "ip"): with the port announced (implied: the one each node saw;
   else the port given). */
static int is_self(const Dht *d, const Search *s, const PlatAddr *a) {
    int i;
    for (i = 0; i < d->vote_n; i++) {
        if (s->implied ? addr_eq(&d->votes[i], a) : na_host_eq(&d->votes[i], a) && a->port == s->port) return 1;
    }
    return 0;
}

/* A lookup's list begun again (a read back, a watch's lookup made again): the nodes that did not fail asked anew, from
   the table's closest too, the values reported again. */
static void search_again(Dht *d, Search *s, int keep, double now) {
    int k;
    s->gen = ++d->gen;
    s->started = now;
    s->seen_n = 0;
    s->spares = 0;
    if (!keep) s->count = 0;
    for (k = 0; k < s->count; k++) {
        if (s->n[k].state != SN_FAILED) s->n[k].state = SN_NEW;
        s->n[k].ann = AN_NONE;
        s->n[k].held = 0;
    }
    search_seed(d, s, now);
}

/* A store's read back (BEP 5's announce taken is not an address kept: libtorrent drops an announce in silence when its
   tables are full, jech's dht says it took what it did not, on purpose): a lookup of the key again, from the table,
   each node whose values hold this node's address counted (Search.held). */
static void verify_begin(Dht *d, int si, double now) {
    Search *s = &d->s[si];
    s->ann_n = search_announced(s);
    s->phase = PH_VERIFY;
    s->held = 0;
    search_again(d, s, 0, now);
}

/* The announces (BEP 5's announce_peer) to the DHT_K closest nodes that answered with a token, nearest first; those
   that do not take it within ANNOUNCE_WAIT (no answer, or a refusal) are replaced by the next ones that answered, as
   many, and their answers waited for as long again. n: how many to send now; 0 none left. */
static int announce_more(Dht *d, int si, int n, double now) {
    Search *s = &d->s[si];
    int k, sent = 0;
    for (k = 0; k < s->count && sent < n; k++) {
        SNode *x = &s->n[k];
        if (x->state != SN_ANSWERED || !x->token_len || x->ann != AN_NONE) continue;
        if (query(d, &x->addr, s->put ? Q_PUT : Q_ANNOUNCE, si, s->key, x, now)) {
            x->ann = AN_SENT;
            sent++;
        }
    }
    return sent;
}

/* The address a node said it sees this one under (its last BEP 42 "ip"), 0 none. */
static const PlatAddr *seen_by(const Dht *d, const PlatAddr *node) {
    int i;
    for (i = 0; i < d->vote_n; i++) {
        if (addr_eq(&d->voter[i], node)) return &d->votes[i];
    }
    return 0;
}

/* A line of two public addresses (the friend's of 2 December 2026: its router chooses one by the destination): the
   announces of the DHT_K closest may all go out through one of them, and a server that reads the key learns only that
   one, maybe not the one this machine's router uses towards it. So every node among the 16 closest that answered with a
   token and sees this machine under another address than most nodes do takes the announce too: each address of this
   machine lies under the key, where the server's watch (its 16 closest) reads it. */
static void announce_minority(Dht *d, int si, double now) {
    Search *s = &d->s[si];
    PlatAddr most;
    int i, j, best = 0, considered = 0;
    if (s->put) return;
    memset(&most, 0, sizeof(most));
    for (i = 0; i < d->vote_n; i++) {
        int same = 0;
        for (j = 0; j < d->vote_n; j++) same += addr_eq(&d->votes[i], &d->votes[j]);
        if (same > best) best = same, most = d->votes[i];
    }
    if (!best) return;
    for (i = 0; i < s->count && considered < 16; i++) {
        SNode *x = &s->n[i];
        const PlatAddr *seen;
        if (x->state != SN_ANSWERED) continue;
        considered++;
        if (!x->token_len || x->ann != AN_NONE || !(seen = seen_by(d, &x->addr)) || addr_eq(seen, &most)) continue;
        if (query(d, &x->addr, Q_ANNOUNCE, si, s->key, x, now)) x->ann = AN_SENT;
    }
}

static void announce_step(Dht *d, int si, double now) {
    Search *s = &d->s[si];
    int k, waiting = 0, ok = 0;
    for (k = 0; k < s->count; k++) {
        waiting += s->n[k].ann == AN_SENT;
        ok += s->n[k].ann == AN_OK;
    }
    if (waiting && now - s->phase_t <= ANNOUNCE_WAIT) return;
    if (!s->spares && ok < DHT_K) {
        s->spares = 1;
        if (announce_more(d, si, DHT_K - ok, now)) {
            s->phase_t = now;
            return;
        }
    }
    if (s->verify && ok) verify_begin(d, si, now);
    else search_end(d, si);
}

/* A watch's rounds: its closest nodes that answered asked again every WATCH_GAP; its lookup made again every
   WATCH_RELOOK, or as soon as fewer than 4 of them still answer. */
static void watch_step(Dht *d, int si, double now) {
    Search *s = &d->s[si];
    int k, live = 0, asked = 0;
    for (k = 0; k < s->count; k++) {
        if (s->n[k].state == SN_ASKED && now - s->n[k].sent > QUERY_TIMEOUT) s->n[k].state = SN_SLOW;
        live += s->n[k].state == SN_ANSWERED || s->n[k].state == SN_ASKED;
    }
    if (now - s->relook_t > WATCH_RELOOK || (live < 4 && now - s->phase_t > QUERY_TIMEOUT)) {
        s->phase = PH_LOOKUP;
        s->relook_t = now;
        search_again(d, s, 1, now);
        return;
    }
    if (now - s->phase_t < WATCH_GAP) return;
    s->phase_t = now;
    for (k = 0; k < s->count && asked < WATCH_NODES; k++) {
        if (s->n[k].state != SN_ANSWERED) continue;
        if (!query(d, &s->n[k].addr, Q_PEERS, si, s->key, 0, now)) continue;
        s->n[k].state = SN_ASKED;
        s->n[k].sent = now;
        asked++;
    }
}

static void search_step(Dht *d, int si, double now) {
    Search *s = &d->s[si];
    int i, asked = 0, closest_done = 1, considered = 0, open = 0;
    if (s->phase == PH_ANNOUNCE) {
        announce_step(d, si, now);
        return;
    }
    if (s->phase == PH_WATCH) {
        watch_step(d, si, now);
        return;
    }
    if (s->phase == PH_PROOF) {
        /* the witnesses' answers for a random key (QUERY_TIMEOUT at most): one that does not give need, the proof */
        if (s->need_ok && s->prove_only) {
            search_end(d, si);
        } else if (s->need_ok) {
            s->phase = PH_ANNOUNCE;
            s->phase_t = now;
            if (announce_more(d, si, DHT_K, now)) {
                announce_minority(d, si, now);
                return;
            }
            search_end(d, si);
        } else if (now - s->phase_t > QUERY_TIMEOUT) {
            if (s->need_liars) say(d, "a store's proof refused: %d node(s) gave the same address for a random key too (nodes that lie)", s->need_liars);
            search_end(d, si);
        }
        return;
    }
    if (!s->count) {
        search_seed(d, s, now);
        if (!s->count) {
            if (now - s->started > SEARCH_MAX_TIME) search_end(d, si);
            return;
        }
    }
    for (i = 0; i < s->count; i++) {
        if (s->n[i].state == SN_ASKED && now - s->n[i].sent > QUERY_TIMEOUT) s->n[i].state = SN_SLOW;
        if (s->n[i].state == SN_ASKED) asked++;
    }
    /* the DHT_K closest nodes that may still answer (neither failed nor slow): the lookup is over once they all did */
    for (i = 0; i < s->count && considered < DHT_K; i++) {
        if (s->n[i].state == SN_FAILED || s->n[i].state == SN_SLOW) continue;
        considered++;
        if (s->n[i].state != SN_ANSWERED) closest_done = 0;
        if (s->n[i].state == SN_NEW) open++;
    }
    for (i = 0; i < s->count && asked < ALPHA; i++) {
        if (s->n[i].state != SN_NEW) continue;
        if (!query(d, &s->n[i].addr, s->kind, si, s->key, 0, now)) {
            s->n[i].state = SN_FAILED;
            continue;
        }
        s->n[i].state = SN_ASKED;
        s->n[i].sent = now;
        asked++;
    }
    if ((closest_done && considered > 0) || (!asked && !open) || now - s->started > SEARCH_MAX_TIME) {
        if (s->watch) {
            /* the lookup of a watch: its peers so far said, then its rounds */
            if (d->io.done) d->io.done(d->io.ctx, si, s->peers, 0, -1);
            s->phase = PH_WATCH;
            s->phase_t = now - WATCH_GAP;
            return;
        }
        if (s->phase == PH_LOOKUP && s->announce && (s->kind == Q_PEERS || s->kind == Q_GET) && s->need_on && !s->need_ok) {
            /* need among the values: each node that gave it (4 at most) asked for a random key */
            int k, sent = 0;
            for (k = 0; k < s->count && sent < 4; k++) {
                if (s->n[k].witness && query(d, &s->n[k].addr, Q_CONTROL, si, s->control, 0, now)) sent++;
            }
            if (sent) {
                s->phase = PH_PROOF;
                s->phase_t = now;
                return;
            }
        } else if (s->phase == PH_LOOKUP && s->announce && (s->kind == Q_PEERS || s->kind == Q_GET)) {
            s->phase = PH_ANNOUNCE;
            s->phase_t = now;
            if (announce_more(d, si, DHT_K, now)) {
                announce_minority(d, si, now);
                return;
            }
        }
        search_end(d, si);
    }
}

/* ---- answers to the queries of others ---- */

static void reply_start(BW *w, const PlatAddr *from) {
    uint8_t c[18];
    compact_put(c, from);
    bw_c(w, "d");
    /* BEP 42: the asker's address as seen from here */
    bw_key(w, "ip");
    bw_str(w, c, from->v6 ? 18 : 6);
    bw_key(w, "r");
    bw_c(w, "d");
}

static void put_nodes(Dht *d, BW *w, const uint8_t *target, double now) {
    Node near[DHT_K];
    uint8_t buf[DHT_K * 38];
    int n = closest(d, target, near, DHT_K, now), i, k = 0, e = ne_len(d);
    for (i = 0; i < n; i++) {
        if (near[i].replied <= 0) continue;
        memcpy(buf + e * k, near[i].id, DHT_ID);
        compact_put(buf + e * k + DHT_ID, &near[i].addr);
        k++;
    }
    bw_key(w, nodes_key(d));
    bw_str(w, buf, e * k);
}

/* The nodes of an answer (BEP 32): this node's family's, and the other's when the query's "want" asks them and the node
   of that family runs beside this one; the keys in bencoding's order ("nodes" before "nodes6"). */
static void put_nodes_want(Dht *d, BW *w, const BDoc *b, int a, const uint8_t *target, double now) {
    int want = bget(b, a, "want"), w4 = 0, w6 = 0;
    if (want >= 0 && b->t[want].type == B_LIST) {
        int k = want + 1, n;
        for (n = 0; n < b->t[want].len; n++, k = b->t[k].end) {
            const uint8_t *x = bstr_n(b, k, 2);
            if (x && x[0] == 'n' && x[1] == '4') w4 = 1;
            if (x && x[0] == 'n' && x[1] == '6') w6 = 1;
        }
    }
    if (!w4 && !w6) {
        /* no "want": this family's nodes (BEP 5) */
        put_nodes(d, w, target, now);
        return;
    }
    if (w4) {
        if (!d->io.v6) put_nodes(d, w, target, now);
        else if (d->sibling) put_nodes(d->sibling, w, target, now);
    }
    if (w6) {
        if (d->io.v6) put_nodes(d, w, target, now);
        else if (d->sibling) put_nodes(d->sibling, w, target, now);
    }
}

static void send_error(Dht *d, const PlatAddr *to, const uint8_t *tid, int tlen, int code, const char *text) {
    uint8_t buf[160];
    BW w = {buf, 0, (int)sizeof(buf), 0};
    bw_c(&w, "d");
    bw_key(&w, "e");
    bw_c(&w, "l");
    bw_int(&w, code);
    bw_key(&w, text);
    bw_c(&w, "e");
    bw_tail(&w, tid, tlen, 'e');
    send_dg(d, to, &w);
}

static void on_query(Dht *d, const BDoc *b, const PlatAddr *from, const uint8_t *tid, int tlen, double now) {
    int a = bget(b, 0, "a"), ro = bget(b, 0, "ro"), ml;
    const uint8_t *id = bstr_n(b, bget(b, a, "id"), DHT_ID), *m;
    uint8_t buf[DHT_DATAGRAM];
    BW w = {buf, 0, (int)sizeof(buf), 0};
    if (!rate_ok(d, from, now)) return;
    if (!bstr(b, bget(b, 0, "q"), &m, &ml) || !id) {
        d->st.refused++;
        send_error(d, from, tid, tlen, 203, "Protocol Error");
        return;
    }
    if (memcmp(id, d->id, DHT_ID) == 0) return;
    /* BEP 43: a read-only node is not put in the table */
    if (!(ro >= 0 && b->t[ro].type == B_INT && b->t[ro].v == 1)) node_seen(d, id, from, 0, now);
    if (ml == 4 && memcmp(m, "ping", 4) == 0) {
        reply_start(&w, from);
        bw_key(&w, "id");
        bw_str(&w, d->id, DHT_ID);
    } else if (ml == 9 && memcmp(m, "find_node", 9) == 0) {
        const uint8_t *target = bstr_n(b, bget(b, a, "target"), DHT_ID);
        if (!target) {
            d->st.refused++;
            send_error(d, from, tid, tlen, 203, "Protocol Error");
            return;
        }
        reply_start(&w, from);
        bw_key(&w, "id");
        bw_str(&w, d->id, DHT_ID);
        put_nodes_want(d, &w, b, a, target, now);
    } else if (ml == 9 && memcmp(m, "get_peers", 9) == 0) {
        const uint8_t *key = bstr_n(b, bget(b, a, "info_hash"), DHT_ID);
        uint8_t tok[TOKEN_LEN];
        Stored *s;
        if (!key) {
            d->st.refused++;
            send_error(d, from, tid, tlen, 203, "Protocol Error");
            return;
        }
        s = store_find(d, key, 0, now);
        token_of(d, 0, from, tok);
        reply_start(&w, from);
        bw_key(&w, "id");
        bw_str(&w, d->id, DHT_ID);
        put_nodes_want(d, &w, b, a, key, now);
        bw_key(&w, "token");
        bw_str(&w, tok, TOKEN_LEN);
        if (s && s->n) {
            int i, k = 0, first = (int)(rnd32(d) % (unsigned)s->n);
            bw_key(&w, "values");
            bw_c(&w, "l");
            for (i = 0; i < s->n && k < (d->io.v6 ? 20 : VALUES_MAX); i++, k++) {
                uint8_t c[18];
                compact_put(c, &s->a[(first + i) % s->n]);
                bw_str(&w, c, ca_len(d));
            }
            bw_c(&w, "e");
        }
    } else if (ml == 13 && memcmp(m, "announce_peer", 13) == 0) {
        const uint8_t *key = bstr_n(b, bget(b, a, "info_hash"), DHT_ID), *tok;
        int pt = bget(b, a, "port"), ip = bget(b, a, "implied_port"), tl;
        PlatAddr peer = *from;
        if (!key || !bstr(b, bget(b, a, "token"), &tok, &tl) || (pt < 0 && ip < 0)) {
            d->st.refused++;
            send_error(d, from, tid, tlen, 203, "Protocol Error");
            return;
        }
        if (!token_ok(d, from, tok, tl)) {
            d->st.refused++;
            send_error(d, from, tid, tlen, 203, "Bad token");
            return;
        }
        if (!(ip >= 0 && b->t[ip].type == B_INT && b->t[ip].v == 1)) {
            if (pt < 0 || b->t[pt].type != B_INT || b->t[pt].v < 1 || b->t[pt].v > 65535) {
                d->st.refused++;
                send_error(d, from, tid, tlen, 203, "Protocol Error");
                return;
            }
            peer.port = (unsigned short)b->t[pt].v;
        }
        if (addr_ok(d, &peer)) store_add(d, key, &peer, now);
        reply_start(&w, from);
        bw_key(&w, "id");
        bw_str(&w, d->id, DHT_ID);
    } else if (ml == 3 && memcmp(m, "get", 3) == 0) {
        /* BEP 44's get: the nodes near the target and a token, the item when this node keeps it (newer than the asker's
           seq when it gives one); the keys in bencoding's order (id, k, nodes, nodes6, seq, sig, token, v) */
        const uint8_t *target = bstr_n(b, bget(b, a, "target"), DHT_ID);
        int sq = bget(b, a, "seq");
        uint8_t tok[TOKEN_LEN];
        Item *it;
        if (!target) {
            d->st.refused++;
            send_error(d, from, tid, tlen, 203, "Protocol Error");
            return;
        }
        it = item_find(d, target);
        if (it && sq >= 0 && b->t[sq].type == B_INT && it->seq <= b->t[sq].v) it = 0;
        token_of(d, 0, from, tok);
        reply_start(&w, from);
        bw_key(&w, "id");
        bw_str(&w, d->id, DHT_ID);
        if (it) {
            bw_key(&w, "k");
            bw_str(&w, it->k, 32);
        }
        put_nodes_want(d, &w, b, a, target, now);
        if (it) {
            bw_key(&w, "seq");
            bw_int(&w, it->seq);
            bw_key(&w, "sig");
            bw_str(&w, it->sig, 64);
        }
        bw_key(&w, "token");
        bw_str(&w, tok, TOKEN_LEN);
        if (it) {
            bw_key(&w, "v");
            bw_raw(&w, it->v, it->v_len);
        }
    } else if (ml == 3 && memcmp(m, "put", 3) == 0) {
        /* BEP 44's put of a mutable item: the token, the sizes, the signature, the sequence (and its cas) checked, in
           that order, each refusal with BEP 44's code */
        const uint8_t *k = bstr_n(b, bget(b, a, "k"), 32), *sig = bstr_n(b, bget(b, a, "sig"), 64), *tok, *salt = 0;
        int tl, sl = 0, sq = bget(b, a, "seq"), vi = bget(b, a, "v"), cas = bget(b, a, "cas"), si = bget(b, a, "salt");
        uint8_t target[DHT_ID];
        Item *it;
        if (!bstr(b, bget(b, a, "token"), &tok, &tl) || vi < 0) {
            d->st.refused++;
            send_error(d, from, tid, tlen, 203, "Protocol Error");
            return;
        }
        if (!token_ok(d, from, tok, tl)) {
            d->st.refused++;
            send_error(d, from, tid, tlen, 203, "Bad token");
            return;
        }
        if (!k || !sig || sq < 0 || b->t[sq].type != B_INT || b->t[sq].v < 0) {
            /* (an immutable item, or a mutable one without its key, signature or sequence: not kept here) */
            d->st.refused++;
            send_error(d, from, tid, tlen, 203, "Protocol Error");
            return;
        }
        if (b->t[vi].to - b->t[vi].from > ITEM_V) {
            send_error(d, from, tid, tlen, 205, "Message (v field) too big.");
            return;
        }
        if (si >= 0 && (!bstr(b, si, &salt, &sl) || sl > ITEM_SALT)) {
            send_error(d, from, tid, tlen, 207, "salt (salt field) too big.");
            return;
        }
        if (!item_sig_ok(k, sig, salt, sl, b->t[sq].v, b->p + b->t[vi].from, b->t[vi].to - b->t[vi].from)) {
            d->st.refused++;
            send_error(d, from, tid, tlen, 206, "Invalid signature");
            return;
        }
        item_target(k, salt, sl, target);
        it = item_find(d, target);
        if (it && cas >= 0 && (b->t[cas].type != B_INT || b->t[cas].v != it->seq)) {
            send_error(d, from, tid, tlen, 301, "CAS mismatch.");
            return;
        }
        if (it && b->t[sq].v < it->seq) {
            send_error(d, from, tid, tlen, 302, "Sequence number less than current.");
            return;
        }
        if (!it) {
            int i, oldest = 0;
            for (i = 0; i < ITEMS && d->items[i].used; i++) {
                if (d->items[i].t < d->items[oldest].t) oldest = i;
            }
            it = &d->items[i < ITEMS ? i : oldest];
            memset(it, 0, sizeof(*it));
            it->used = 1;
            memcpy(it->target, target, DHT_ID);
            memcpy(it->k, k, 32);
        }
        it->seq = b->t[sq].v;
        memcpy(it->sig, sig, 64);
        it->salt_len = sl;
        if (sl) memcpy(it->salt, salt, (size_t)sl);
        it->v_len = b->t[vi].to - b->t[vi].from;
        memcpy(it->v, b->p + b->t[vi].from, (size_t)it->v_len);
        it->t = now;
        reply_start(&w, from);
        bw_key(&w, "id");
        bw_str(&w, d->id, DHT_ID);
    } else {
        send_error(d, from, tid, tlen, 204, "Method Unknown");
        return;
    }
    bw_c(&w, "e");
    bw_tail(&w, tid, tlen, 'r');
    d->st.answered++;
    send_dg(d, from, &w);
}

/* ---- BEP 42: a node identifier tied to its public address ---- */

/* CRC-32C (Castagnoli, the reflected 0x82F63B78), BEP 42's. */
static uint32_t crc32c(const uint8_t *p, int n) {
    uint32_t c = 0xFFFFFFFFu;
    int i, k;
    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++) c = (c >> 1) ^ (0x82F63B78u & (0u - (c & 1u)));
    }
    return ~c;
}

/* The addresses BEP 42 leaves free (a local network's, the loopback, the link's own): no identifier is tied to them. */
static int bep42_exempt(const uint8_t ip[4]) {
    return ip[0] == 10 || ip[0] == 127 || (ip[0] == 172 && (ip[1] & 0xF0) == 16) || (ip[0] == 192 && ip[1] == 168) ||
           (ip[0] == 169 && ip[1] == 254) || ip[0] == 0;
}

static int bep42_exempt_addr(const PlatAddr *a) {
    if (!a->v6) return bep42_exempt(a->ip);
    return na_loopback(a) || na_private(a) || na_zero(a);
}

/* The identifier's first 21 bits from the address masked (0x030F3FFF) with r (0..7) in its top 3 bits, its last byte r. */
static uint32_t bep42_prefix(const uint8_t ip[4], unsigned r) {
    uint8_t m[4];
    m[0] = (uint8_t)((ip[0] & 0x03) | (r << 5));
    m[1] = (uint8_t)(ip[1] & 0x0F);
    m[2] = (uint8_t)(ip[2] & 0x3F);
    m[3] = ip[3];
    return crc32c(m, 4);
}

/* IPv6's: the first 8 bytes masked (0x0103070f1f3f7fff), r in the top 3 bits. */
static uint32_t bep42_prefix6(const uint8_t ip[16], unsigned r) {
    static const uint8_t mask[8] = {0x01, 0x03, 0x07, 0x0f, 0x1f, 0x3f, 0x7f, 0xff};
    uint8_t m[8];
    int i;
    for (i = 0; i < 8; i++) m[i] = (uint8_t)(ip[i] & mask[i]);
    m[0] |= (uint8_t)(r << 5);
    return crc32c(m, 8);
}

static uint32_t bep42_prefix_addr(const PlatAddr *a, unsigned r) {
    return a->v6 ? bep42_prefix6(a->ip, r) : bep42_prefix(a->ip, r);
}

static int bep42_ok_addr(const uint8_t id[DHT_ID], const PlatAddr *a) {
    uint32_t c;
    if (bep42_exempt_addr(a)) return 1;
    c = bep42_prefix_addr(a, id[DHT_ID - 1] & 7u);
    return id[0] == (uint8_t)(c >> 24) && id[1] == (uint8_t)(c >> 16) && (id[2] & 0xF8) == (uint8_t)((c >> 8) & 0xF8);
}

int dht_bep42_ok(const uint8_t id[DHT_ID], const uint8_t ip[4]) {
    PlatAddr a;
    memset(&a, 0, sizeof(a));
    memcpy(a.ip, ip, 4);
    return bep42_ok_addr(id, &a);
}

int dht_bep42_ok6(const uint8_t id[DHT_ID], const uint8_t ip[16]) {
    PlatAddr a;
    memset(&a, 0, sizeof(a));
    memcpy(a.ip, ip, 16);
    a.v6 = 1;
    return bep42_ok_addr(id, &a);
}

static void bep42_id_addr(const PlatAddr *a, uint8_t rnd, const uint8_t rest[DHT_ID], uint8_t out[DHT_ID]) {
    uint32_t c = bep42_prefix_addr(a, rnd & 7u);
    memcpy(out, rest, DHT_ID);
    out[0] = (uint8_t)(c >> 24);
    out[1] = (uint8_t)(c >> 16);
    out[2] = (uint8_t)(((c >> 8) & 0xF8) | (rest[2] & 7));
    out[DHT_ID - 1] = rnd;
}

void dht_bep42_id(const uint8_t ip[4], uint8_t rnd, const uint8_t rest[DHT_ID], uint8_t out[DHT_ID]) {
    uint32_t c = bep42_prefix(ip, rnd & 7u);
    memcpy(out, rest, DHT_ID);
    out[0] = (uint8_t)(c >> 24);
    out[1] = (uint8_t)(c >> 16);
    out[2] = (uint8_t)(((c >> 8) & 0xF8) | (rest[2] & 7));
    out[DHT_ID - 1] = rnd;
}

/* This node's identifier changed: its table made again around it (each node in the bucket of its distance to the new
   one, as many as a bucket takes). */
static void id_change(Dht *d, const uint8_t id[DHT_ID]) {
    static Node all[BUCKETS * DHT_K];
    int b, k, n = 0, i, kept = 0;
    for (b = 0; b < BUCKETS; b++) {
        for (k = 0; k < DHT_K; k++) {
            if (d->table[b][k].used) all[n++] = d->table[b][k];
        }
    }
    memset(d->table, 0, sizeof(d->table));
    memcpy(d->id, id, DHT_ID);
    for (i = 0; i < n; i++) {
        b = cpl(d->id, all[i].id);
        if (b >= BUCKETS) continue;
        for (k = 0; k < DHT_K && d->table[b][k].used; k++) {
        }
        if (k < DHT_K) d->table[b][k] = all[i], kept++;
    }
    say(d, "BEP 42: the table made again around the new identifier: %d of %d node(s) kept", kept, n);
}

/* The public address the others agree on (BEP 42's "ip" of their answers, one vote per node): the identifier made from
   it when it is not already (BEP 42: nodes that enforce it keep in their tables, and answer, only the identifiers made
   from their asker's address; the port's then stays in theirs), its other bits kept; a local network's address changes
   nothing. Made at most once in a run, and only from a clear majority: three nodes at least, two thirds of those that
   told. A line whose router shows two public addresses (the friend's of 2 December 2026's trial: two nodes saw one, two
   others another) made its identifier twice in a second, each time its table made again and the nodes that knew it
   losing it; such a line keeps the identifier it has (its cache's), the disagreement said once. */
static void bep42_watch(Dht *d) {
    int i, j, best = -1, best_n = 0;
    for (i = 0; i < d->vote_n; i++) {
        int same = 0;
        for (j = 0; j < d->vote_n; j++) same += na_host_eq(&d->votes[i], &d->votes[j]);
        if (same > best_n) best_n = same, best = i;
    }
    if (best < 0 || best_n < 3 || best_n * 3 < d->vote_n * 2) {
        if (best >= 0 && d->vote_n >= 4 && best_n * 3 < d->vote_n * 2 && !d->said_other_ip) {
            char a[64];
            d->said_other_ip = 1;
            na_host_text(&d->votes[best], a, sizeof(a));
            say(d, "BEP 42: the nodes see this machine under several public addresses (%s for %d of %d): its identifier is kept", a, best_n,
                d->vote_n);
        }
        return;
    }
    if (d->me_ip.port && na_host_eq(&d->me_ip, &d->votes[best])) return;
    if (d->id_made) {
        if (!d->said_other_ip) {
            char a[64];
            d->said_other_ip = 1;
            na_host_text(&d->votes[best], a, sizeof(a));
            say(d, "BEP 42: this machine's public address is now %s: its identifier, made once in this run, is kept until the next start", a);
        }
        return;
    }
    d->me_ip = d->votes[best];
    if (!d->me_ip.port) d->me_ip.port = 1;
    if (bep42_exempt_addr(&d->me_ip) || bep42_ok_addr(d->id, &d->me_ip)) return;
    {
        uint8_t id[DHT_ID], r = 0;
        char a[64];
        if (d->io.random) d->io.random(&r, 1);
        else r = (uint8_t)rnd32(d);
        bep42_id_addr(&d->me_ip, r, d->id, id);
        na_host_text(&d->me_ip, a, sizeof(a));
        say(d, "BEP 42: this node's public address %s (%d of %d nodes agree): a secure identifier made from it (%02x%02x%02x...%02x)", a, best_n,
            d->vote_n, id[0], id[1], id[2], id[DHT_ID - 1]);
        d->id_made = 1;
        id_change(d, id);
    }
}

/* ---- answers to our queries ---- */

/* A node's answer told this one's address as it sees it (BEP 42's "ip"): that node's vote, its last one only. */
static void vote_me(Dht *d, const PlatAddr *from, const uint8_t *c) {
    int i;
    for (i = 0; i < d->vote_n && !addr_eq(&d->voter[i], from); i++) {
    }
    if (i == d->vote_n) {
        if (d->vote_n < VOTES) {
            d->vote_n++;
        } else {
            i = d->vote_at;
            d->vote_at = (d->vote_at + 1) % VOTES;
        }
    }
    d->voter[i] = *from;
    compact_get_n(c, ca_len(d), &d->votes[i]);
    bep42_watch(d);
}

/* An answer's nodes of the other family (BEP 32's "nodes6" to an IPv4 node, "nodes" to an IPv6 one): contacts of the node
   of that family beside this one, while its table is small. */
static void other_nodes(Dht *d, const BDoc *b, int r) {
    Dht *o = d->sibling;
    const uint8_t *nodes;
    int nl, i, good = 0, bb, k;
    if (!o) return;
    if (!bstr(b, bget(b, r, nodes_key(o)), &nodes, &nl) || nl % ne_len(o) != 0) return;
    for (bb = 0; bb < BUCKETS; bb++) {
        for (k = 0; k < DHT_K; k++) good += o->table[bb][k].used && o->table[bb][k].replied > 0;
    }
    if (good >= 32) return;
    for (i = 0; i + ne_len(o) <= nl; i += ne_len(o)) {
        PlatAddr a;
        compact_get_n(nodes + i + DHT_ID, ca_len(o), &a);
        if (memcmp(nodes + i, o->id, DHT_ID) != 0) dht_add_contact(o, &a, 0);
    }
}

/* An error's code and text (BEP 5: "e" is a list of an integer and a string), for the log. */
static void error_of(const BDoc *b, int *code, char *text, int cap) {
    int e = bget(b, 0, "e"), k;
    const uint8_t *m;
    int ml;
    *code = 0;
    text[0] = 0;
    if (e < 0 || b->t[e].type != B_LIST || b->t[e].len < 1) return;
    k = e + 1;
    if (b->t[k].type == B_INT) *code = (int)b->t[k].v;
    if (b->t[e].len >= 2 && bstr(b, b->t[k].end, &m, &ml)) {
        int i, n = 0;
        for (i = 0; i < ml && n + 1 < cap; i++) text[n++] = m[i] >= 32 && m[i] < 127 ? (char)m[i] : '?';
        text[n] = 0;
    }
}

static void on_answer(Dht *d, const BDoc *b, const PlatAddr *from, const uint8_t *tid, int tlen, int error, double now) {
    int i, r, pi = -1;
    uint32_t t;
    const uint8_t *id, *ipf;
    Pending p;
    Search *s = 0;
    if (tlen != 4) {
        d->st.refused++;
        return;
    }
    t = (uint32_t)tid[0] | ((uint32_t)tid[1] << 8) | ((uint32_t)tid[2] << 16) | ((uint32_t)tid[3] << 24);
    for (i = 0; i < PENDING; i++) {
        if (d->pend[i].used && d->pend[i].tid == t && addr_eq(&d->pend[i].to, from)) {
            pi = i;
            break;
        }
    }
    if (pi < 0) {
        /* not one of ours, or not from where it went: a forged answer, or one later than QUERY_LATE */
        d->st.refused++;
        return;
    }
    p = d->pend[pi];
    d->pend[pi].used = 0;
    /* its lookup, when it still runs (the same generation: a slot used again takes nothing of the last lookup) */
    if (p.search >= 0 && d->s[p.search].on && d->s[p.search].gen == p.gen) s = &d->s[p.search];
    if (error) {
        int code;
        char text[48];
        error_of(b, &code, text, sizeof(text));
        if (p.kind == Q_ANNOUNCE || p.kind == Q_PUT) {
            /* an announce (or a put) refused: named in the log (the first ones), so that a trial on the Internet says
               why */
            d->st.ann_refused++;
            if (d->refusals_said++ < 6) {
                char a[64];
                na_text(from, a, sizeof(a));
                say(d, "%s refused by %s: %d \"%s\"", p.kind == Q_PUT ? "put" : "announce_peer", a, code, text);
            }
        } else if (p.kind != Q_GET) {
            /* (a node that does not know BEP 44's get says so: it is not a node that failed) */
            node_failed(d, from);
        }
        if (s) {
            for (i = 0; i < s->count; i++) {
                if (!addr_eq(&s->n[i].addr, from)) continue;
                if (p.kind == Q_ANNOUNCE || p.kind == Q_PUT) {
                    if (s->n[i].ann == AN_SENT) s->n[i].ann = AN_REFUSED, s->ann_err++;
                } else if (s->n[i].state == SN_ASKED || s->n[i].state == SN_SLOW) {
                    s->n[i].state = SN_FAILED;
                }
            }
        }
        return;
    }
    r = bget(b, 0, "r");
    id = bstr_n(b, bget(b, r, "id"), DHT_ID);
    if (!id || memcmp(id, d->id, DHT_ID) == 0) {
        d->st.refused++;
        return;
    }
    node_seen(d, id, from, 1, now);
    ipf = bstr_n(b, bget(b, 0, "ip"), ca_len(d));
    if (ipf) vote_me(d, from, ipf);
    if (s && p.kind == Q_CONTROL) {
        /* a witness's answer for a random key: need among its values too, a node that lies */
        int v = bget(b, r, "values"), k, n, lie = 0;
        if (v >= 0 && b->t[v].type == B_LIST) {
            for (n = 0, k = v + 1; n < b->t[v].len; n++, k = b->t[k].end) {
                const uint8_t *c = bstr_n(b, k, ca_len(d));
                PlatAddr a;
                if (!c) continue;
                compact_get_n(c, ca_len(d), &a);
                lie |= addr_eq(&a, &s->need);
            }
        }
        if (lie) s->need_liars++;
        else s->need_ok = 1;
        return;
    }
    if (s) {
        const uint8_t *nodes, *tok;
        int nl, tl, v;
        for (i = 0; i < s->count; i++) {
            if (!addr_eq(&s->n[i].addr, from)) continue;
            if (p.kind == Q_ANNOUNCE || p.kind == Q_PUT) {
                if (s->n[i].ann == AN_SENT) s->n[i].ann = AN_OK;
            } else if (s->n[i].state == SN_ASKED || s->n[i].state == SN_SLOW || s->n[i].state == SN_FAILED) {
                /* (a slow node's late answer taken: it counts again among the closest) */
                s->n[i].state = SN_ANSWERED;
                if (bstr(b, bget(b, r, "token"), &tok, &tl) && tl > 0 && tl <= (int)sizeof(s->n[i].token)) {
                    memcpy(s->n[i].token, tok, (size_t)tl);
                    s->n[i].token_len = (uint8_t)tl;
                }
            }
            break;
        }
        if (p.kind == Q_ANNOUNCE || p.kind == Q_PUT) return;
        if (p.kind == Q_GET && s->item) {
            /* BEP 44: an item of this lookup's key (its public key the one asked, its signature holding over this
               lookup's salt): the newest reported, a store's read back counting the nodes that hold its sequence */
            const uint8_t *k = bstr_n(b, bget(b, r, "k"), 32), *sig = bstr_n(b, bget(b, r, "sig"), 64);
            int sq = bget(b, r, "seq"), vi = bget(b, r, "v");
            if (k && sig && sq >= 0 && b->t[sq].type == B_INT && b->t[sq].v >= 0 && vi >= 0 && memcmp(k, s->k, 32) == 0 &&
                b->t[vi].to - b->t[vi].from <= ITEM_V &&
                item_sig_ok(k, sig, s->salt, s->salt_len, b->t[sq].v, b->p + b->t[vi].from, b->t[vi].to - b->t[vi].from)) {
                if (s->phase == PH_VERIFY) {
                    for (i = 0; i < s->count && !addr_eq(&s->n[i].addr, from); i++) {
                    }
                    if (b->t[sq].v >= s->seq && i < s->count && !s->n[i].held) s->n[i].held = 1, s->held++;
                } else if (b->t[sq].v > s->best) {
                    s->best = b->t[sq].v;
                    s->peers++;
                    if (d->io.item) d->io.item(d->io.ctx, p.search, k, b->t[sq].v, b->p + b->t[vi].from, b->t[vi].to - b->t[vi].from);
                }
            }
        }
        if (bstr(b, bget(b, r, nodes_key(d)), &nodes, &nl) && nl % ne_len(d) == 0) {
            for (i = 0; i + ne_len(d) <= nl; i += ne_len(d)) {
                PlatAddr a;
                compact_get_n(nodes + i + DHT_ID, ca_len(d), &a);
                if (addr_ok(d, &a) && memcmp(nodes + i, d->id, DHT_ID) != 0) search_add(s, nodes + i, &a);
            }
        }
        other_nodes(d, b, r);
        v = bget(b, r, "values");
        if (p.kind == Q_PEERS && v >= 0 && b->t[v].type == B_LIST) {
            int k = v + 1, n;
            for (n = 0; n < b->t[v].len; n++, k = b->t[k].end) {
                const uint8_t *c = bstr_n(b, k, ca_len(d));
                PlatAddr a;
                int j;
                if (!c) continue;
                compact_get_n(c, ca_len(d), &a);
                if (!addr_ok(d, &a)) continue;
                if (s->phase == PH_VERIFY) {
                    /* a store's read back: this node counted once when it holds this machine's address */
                    if (is_self(d, s, &a)) {
                        for (j = 0; j < s->count && !addr_eq(&s->n[j].addr, from); j++) {
                        }
                        if (j < s->count && !s->n[j].held) s->n[j].held = 1, s->held++;
                    }
                    continue;
                }
                if (s->need_on && addr_eq(&a, &s->need)) {
                    s->need_seen = 1;
                    for (j = 0; j < s->count && !addr_eq(&s->n[j].addr, from); j++) {
                    }
                    if (j < s->count) s->n[j].witness = 1;
                }
                for (j = 0; j < s->seen_n && !addr_eq(&s->seen[j], &a); j++) {
                }
                if (j < s->seen_n || s->seen_n >= SEEN_MAX) continue;
                s->seen[s->seen_n++] = a;
                s->peers++;
                if (d->io.found) d->io.found(d->io.ctx, p.search, s->key, &a);
            }
        }
    } else if (p.kind == Q_FIND) {
        /* a contact's or the upkeep's find_node outside a lookup: its nodes asked in turn while the table is small */
        const uint8_t *nodes;
        int nl, good = 0, bb, k;
        for (bb = 0; bb < BUCKETS; bb++) {
            for (k = 0; k < DHT_K; k++) good += node_good(&d->table[bb][k], now);
        }
        if (good < 32 && bstr(b, bget(b, r, nodes_key(d)), &nodes, &nl) && nl % ne_len(d) == 0) {
            for (i = 0; i + ne_len(d) <= nl && d->contact_n < CONTACTS; i += ne_len(d)) {
                PlatAddr a;
                compact_get_n(nodes + i + DHT_ID, ca_len(d), &a);
                if (addr_ok(d, &a) && !node_find(d, nodes + i) && memcmp(nodes + i, d->id, DHT_ID) != 0) d->contact[d->contact_n++] = a;
            }
        }
        other_nodes(d, b, r);
    }
}

int dht_input(Dht *d, const PlatAddr *from, const uint8_t *data, int n, double now) {
    static BDoc b; /* the main thread's only (one datagram at a time) */
    const uint8_t *tid, *y;
    int tlen, ylen;
    if (!d || !data || n <= 0 || data[0] != 'd') return 0;
    if (!addr_ok(d, from)) return 1;
    d->st.in++;
    if (n > DHT_DATAGRAM || !bparse(&b, data, n) || b.t[0].type != B_DICT) {
        /* the first few named in the log, the rest counted */
        if (d->st.refused++ < 5)
        {
            char a[64];
            na_text(from, a, sizeof(a));
            say(d, "a malformed message of %d bytes from %s refused", n, a);
        }
        return 1;
    }
    if (!bstr(&b, bget(&b, 0, "t"), &tid, &tlen) || tlen < 1 || tlen > 16 || !bstr(&b, bget(&b, 0, "y"), &y, &ylen) || ylen != 1) {
        d->st.refused++;
        return 1;
    }
    if (y[0] == 'q') on_query(d, &b, from, tid, tlen, now);
    else if (y[0] == 'r') on_answer(d, &b, from, tid, tlen, 0, now);
    else if (y[0] == 'e') on_answer(d, &b, from, tid, tlen, 1, now);
    else d->st.refused++;
    return 1;
}

/* ---- the upkeep ---- */

int dht_contacts_waiting(const Dht *d) {
    return d ? d->contact_n : 0;
}

void dht_add_contact(Dht *d, const PlatAddr *a, double now) {
    int i;
    (void)now;
    if (!d || !addr_ok(d, a)) return;
    for (i = 0; i < d->contact_n; i++) {
        if (addr_eq(&d->contact[i], a)) return;
    }
    if (d->contact_n < CONTACTS) d->contact[d->contact_n++] = *a;
}

void dht_tick(Dht *d, double now) {
    int i, b, k, good = 0;
    if (!d) return;
    /* queries unanswered: given up after QUERY_LATE (a lookup went on without them after QUERY_TIMEOUT), the node failed
       in its lookup */
    for (i = 0; i < PENDING; i++) {
        Pending *p = &d->pend[i];
        if (!p->used || now - p->sent < QUERY_LATE) continue;
        p->used = 0;
        node_failed(d, &p->to);
        if (p->search >= 0 && d->s[p->search].on && d->s[p->search].gen == p->gen) {
            Search *s = &d->s[p->search];
            for (b = 0; b < s->count; b++) {
                if (!addr_eq(&s->n[b].addr, &p->to)) continue;
                if (p->kind == Q_ANNOUNCE || p->kind == Q_PUT) {
                    if (s->n[b].ann == AN_SENT) s->n[b].ann = AN_REFUSED;
                } else if (s->n[b].state == SN_ASKED || s->n[b].state == SN_SLOW) {
                    s->n[b].state = SN_FAILED;
                }
            }
        }
    }
    for (i = 0; i < DHT_SEARCHES; i++) {
        if (d->s[i].on) search_step(d, i, now);
    }
    if (now - d->tick_t < 0.25) return;
    d->tick_t = now;
    if (now - d->secret_t > SECRET_AGE) {
        memcpy(d->secret[1], d->secret[0], 16);
        if (d->io.random) d->io.random(d->secret[0], 16);
        d->secret_t = now;
    }
    for (b = 0; b < BUCKETS; b++) {
        for (k = 0; k < DHT_K; k++) good += node_good(&d->table[b][k], now);
    }
    /* the contacts: a few each quarter of a second (16 while the table is small: a start from the cache's hundreds of
       nodes takes a few seconds, not half a minute), each asked for the nodes near this one */
    for (i = 0; i < (good < 32 ? 16 : 4) && d->contact_n > 0; i++) {
        PlatAddr a = d->contact[0];
        memmove(&d->contact[0], &d->contact[1], sizeof(PlatAddr) * (size_t)(d->contact_n - 1));
        d->contact_n--;
        query(d, &a, Q_FIND, -1, d->id, 0, now);
    }
    /* the table filled near this node's identifier: often while it is small; every 5 minutes, a random part of it */
    if (good > 0 && ((good < 32 && now - d->self_t > 15.0) || now - d->self_t > 300.0)) {
        d->self_t = now;
        search_find(d, d->id, now);
    }
    if (good > 0 && now - d->refresh_t > 300.0) {
        uint8_t t[DHT_ID];
        d->refresh_t = now;
        for (i = 0; i < DHT_ID; i++) t[i] = (uint8_t)rnd32(d);
        search_find(d, t, now);
    }
    /* the questionable nodes pinged, two at each quarter of a second at most */
    {
        int pinged = 0;
        for (b = 0; b < BUCKETS && pinged < 2; b++) {
            for (k = 0; k < DHT_K && pinged < 2; k++) {
                Node *n = &d->table[b][k];
                if (n->used && !node_good(n, now) && !node_bad(n, now) && now - n->pinged > 60.0) {
                    n->pinged = now;
                    query(d, &n->addr, Q_PING, -1, 0, 0, now);
                    pinged++;
                }
            }
        }
    }
    store_expire(d, now);
    items_expire(d, now);
}

/* ---- life ---- */

Dht *dht_new(const DhtIo *io, const uint8_t id[DHT_ID]) {
    Dht *d;
    if (!io || !io->send) return 0;
    d = calloc(1, sizeof(Dht));
    if (!d) return 0;
    d->io = *io;
    if (id) memcpy(d->id, id, DHT_ID);
    else if (io->random) io->random(d->id, DHT_ID);
    if (io->random) {
        io->random(&d->rnd, sizeof(d->rnd));
        io->random(d->secret[0], 16);
        io->random(d->secret[1], 16);
    }
    if (!d->rnd) d->rnd = 0x9E3779B97F4A7C15ull;
    d->global_tokens = 400.0f;
    /* the first lookup of this node's own neighbourhood as soon as one node answered */
    d->self_t = -1.0e9;
    return d;
}

void dht_free(Dht *d) {
    if (d && d->sibling) d->sibling->sibling = 0;
    free(d);
}

void dht_set_read_only(Dht *d, int on) {
    if (d) d->read_only = on != 0;
}

void dht_moved(Dht *d, double now) {
    int i, k;
    if (!d) return;
    /* the nodes' votes were for the old socket's address */
    d->vote_n = d->vote_at = 0;
    for (i = 0; i < DHT_SEARCHES; i++) {
        Search *s = &d->s[i];
        if (!s->on) continue;
        /* begun again: its nodes asked anew from the new socket, the tokens of the old one forgotten (a node takes a
           token only from the address it gave it to: libtorrent's is made of the asker's address, jech's dht's of its
           address and port), the answers still on their way to the old socket no more this lookup's */
        s->gen = ++d->gen;
        s->phase = PH_LOOKUP;
        s->spares = 0;
        s->started = now;
        for (k = 0; k < s->count; k++) {
            s->n[k].state = SN_NEW;
            s->n[k].token_len = 0;
            s->n[k].ann = AN_NONE;
        }
    }
}

void dht_set_sibling(Dht *a, Dht *b) {
    if (!a || !b || (a->io.v6 != 0) == (b->io.v6 != 0)) return;
    a->sibling = b;
    b->sibling = a;
}

const uint8_t *dht_id(const Dht *d) {
    return d ? d->id : 0;
}

int dht_nodes(const Dht *d, DhtNodeAddr *out, int max) {
    int b, k, n = 0, i;
    double best[512];
    double now = 0;
    if (!d || max <= 0) return 0;
    if (max > 512) max = 512;
    for (b = 0; b < BUCKETS; b++) {
        for (k = 0; k < DHT_K; k++) {
            if (d->table[b][k].replied > now) now = d->table[b][k].replied;
        }
    }
    for (b = 0; b < BUCKETS; b++) {
        for (k = 0; k < DHT_K; k++) {
            const Node *m = &d->table[b][k];
            if (!node_good(m, now)) continue;
            for (i = n; i > 0 && m->replied > best[i - 1]; i--) {
                if (i < max) best[i] = best[i - 1], out[i] = out[i - 1];
            }
            if (i < max) {
                best[i] = m->replied;
                memcpy(out[i].id, m->id, DHT_ID);
                out[i].addr = m->addr;
                if (n < max) n++;
            }
        }
    }
    return n;
}

int dht_seen_addrs(const Dht *d, PlatAddr *out, int max) {
    int i, j, n = 0, cnt[VOTES];
    if (!d) return 0;
    for (i = 0; i < d->vote_n; i++) {
        for (j = 0; j < n && !addr_eq(&out[j], &d->votes[i]); j++) {
        }
        if (j < n) {
            cnt[j]++;
        } else if (n < max) {
            out[n] = d->votes[i];
            cnt[n++] = 1;
        }
    }
    /* most told first */
    for (i = 1; i < n; i++) {
        for (j = i; j > 0 && cnt[j] > cnt[j - 1]; j--) {
            PlatAddr t = out[j];
            int c = cnt[j];
            out[j] = out[j - 1], cnt[j] = cnt[j - 1];
            out[j - 1] = t, cnt[j - 1] = c;
        }
    }
    return n;
}

void dht_stats(const Dht *d, DhtStats *out) {
    int b, k, i, j;
    double now = 0;
    memset(out, 0, sizeof(*out));
    if (!d) return;
    *out = d->st;
    out->good = out->known = out->searches = out->stored_keys = out->stored_peers = 0;
    out->me_known = 0;
    for (b = 0; b < BUCKETS; b++) {
        for (k = 0; k < DHT_K; k++) {
            if (d->table[b][k].replied > now) now = d->table[b][k].replied;
        }
    }
    for (b = 0; b < BUCKETS; b++) {
        for (k = 0; k < DHT_K; k++) {
            out->known += d->table[b][k].used;
            out->good += node_good(&d->table[b][k], now);
            out->bep42 += d->table[b][k].used && bep42_ok_addr(d->table[b][k].id, &d->table[b][k].addr);
        }
    }
    out->bep42_own = d->me_ip.port ? bep42_ok_addr(d->id, &d->me_ip) : -1;
    for (i = 0; i < DHT_SEARCHES; i++) out->searches += d->s[i].on;
    for (i = 0; i < STORE_KEYS; i++) {
        if (d->store[i].used) out->stored_keys++, out->stored_peers += d->store[i].n;
    }
    for (i = 0; i < ITEMS; i++) out->stored_items += d->items[i].used;
    /* this node's address as the others see it: the one most nodes told, two at least (one on a test's loopback) */
    {
        int best_n = 0;
        for (i = 0; i < d->vote_n; i++) {
            int same = 0;
            for (j = 0; j < d->vote_n; j++) same += addr_eq(&d->votes[i], &d->votes[j]);
            if (same > best_n && (same >= 2 || (d->vote_n == 1 && d->io.loopback_only))) {
                best_n = same;
                out->me_known = 1;
                out->me = d->votes[i];
            }
        }
    }
    /* a router that maps each destination apart: three answers or more, and no two of them see this node at the same
       port (one node's odd answer among agreeing ones changes nothing; a router of two public addresses that keeps the
       socket's port on both is no such router: the friend's line of 2 December 2026) */
    if (d->vote_n >= 3) {
        int agree = 0;
        for (i = 0; i < d->vote_n && !agree; i++) {
            for (j = i + 1; j < d->vote_n; j++) agree |= d->votes[i].port == d->votes[j].port;
        }
        out->me_varies = !agree;
    }
}

/* ---- the reflection of another socket (netdht.h) ---- */

int dht_reflect_query(const Dht *d, uint32_t tid, uint8_t *out, int cap) {
    uint8_t t[4];
    BW w = {out, 0, cap, 0};
    int i;
    if (!d || !out || cap <= 0) return 0;
    for (i = 0; i < 4; i++) t[i] = (uint8_t)(tid >> (8 * i));
    bw_c(&w, "d");
    bw_key(&w, "a");
    bw_c(&w, "d");
    bw_key(&w, "id");
    bw_str(&w, d->id, DHT_ID);
    bw_c(&w, "e");
    bw_key(&w, "q");
    bw_c(&w, "4:ping");
    /* BEP 43: a read-only asker, kept out of the asked node's table (the socket asking is not this node's) */
    bw_key(&w, "ro");
    bw_int(&w, 1);
    bw_tail(&w, t, 4, 'q');
    return w.bad ? 0 : w.n;
}

int dht_reflect_answer(const uint8_t *data, int n, uint32_t *tid, PlatAddr *seen) {
    static BDoc b; /* the main thread's only, as dht_input's */
    const uint8_t *t, *y, *ip;
    int tl, yl, il;
    if (!data || n <= 0 || n > DHT_DATAGRAM || data[0] != 'd' || !bparse(&b, data, n) || b.t[0].type != B_DICT) return 0;
    if (!bstr(&b, bget(&b, 0, "t"), &t, &tl) || tl != 4 || !bstr(&b, bget(&b, 0, "y"), &y, &yl) || yl != 1 || y[0] != 'r') return 0;
    ip = bstr_n(&b, bget(&b, 0, "ip"), 6);
    il = 6;
    if (!ip) ip = bstr_n(&b, bget(&b, 0, "ip"), 18), il = 18;
    if (!ip || !bstr_n(&b, bget(&b, bget(&b, 0, "r"), "id"), DHT_ID)) return 0;
    if (tid) *tid = (uint32_t)t[0] | ((uint32_t)t[1] << 8) | ((uint32_t)t[2] << 16) | ((uint32_t)t[3] << 24);
    if (seen) compact_get_n(ip, il, seen);
    return 1;
}
