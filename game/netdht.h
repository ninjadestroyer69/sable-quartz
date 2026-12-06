/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "plat.h"

#include <stddef.h>
#include <stdint.h>

/* BitTorrent's mainline DHT (BEP 5: Kademlia over UDP, its KRPC messages in bencoding; BEP 32: IPv6), written for the port
   (docs/MULTIPLAYER.md, step 4; manual, "The Internet list (step 4)"): the network every BitTorrent program shares,
   used by the port to find its servers without any service of its own. A node keeps a routing table of the nodes it
   met, answers the four queries (ping, find_node, get_peers, announce_peer) as every node does, keeps the addresses
   announced to it for a while, and runs lookups: a key's closest nodes asked in turn, the addresses stored under the
   key reported as they come, and, for a server, its own address announced to the closest nodes.  No socket here: the
   caller gives each datagram that came (dht_input) and sends what the node gives it (DhtIo.send), on the socket it
   chooses; the time is the caller's. Every reader is bounded: a message is at most one datagram, its bencoding is read
   into a fixed table of at most DHT_TOKENS values, nothing is allocated from what a message says, and a message out of
   the rules is dropped and counted. Only addresses pass between the DHT and the rest of the port, never information: a
   server's information comes from the server, asked directly (spec_multijoueur 3.2). */

#define DHT_ID 20          /* a node's identifier and a key: 160 bits */
#define DHT_K 8            /* nodes per bucket, the closest nodes a lookup ends on */
#define DHT_SEARCHES 64    /* lookups under way at once */
#define DHT_SEARCH_NODES 48 /* the candidates a lookup keeps, nearest first (the ones that failed make room first) */
#define DHT_TOKENS 200     /* the values a message may hold (its bencoding read into a fixed table) */
#define DHT_DEPTH 6        /* how deep lists and dictionaries may nest */
#define DHT_DATAGRAM 1400  /* the largest datagram read (plat.h's) */
#define DHT_ITEM_V 1000    /* BEP 44: a signed item's value, bencoded, at most */

typedef struct Dht Dht;

typedef struct DhtIo {
    void *ctx;
    /* A datagram to send (at most 1400 bytes). */
    void (*send)(void *ctx, const PlatAddr *to, const uint8_t *data, int n);
    /* A peer stored under the key of lookup s (each address once per lookup). */
    void (*found)(void *ctx, int s, const uint8_t key[DHT_ID], const PlatAddr *peer);
    /* Lookup s ended: the closest nodes answered (or none is left to ask), its peers' count; announced: the nodes that
       took the announce; held: a store's (dht_store) nodes found holding this node's address when the key was read back,
       -2 a store whose need was not proven (nothing announced), -1 for another lookup. A watch (dht_watch) says so at the end of each of its lookups. Optional. */
    void (*done)(void *ctx, int s, int peers, int announced, int held);
    /* A line for the log. Optional. */
    void (*log)(void *ctx, const char *line);
    /* BEP 44: a signed item found by lookup s (dht_get): its public key (the one asked), its sequence (each one newer
       than the last reported), its value as it is bencoded; the signature checked, never anything unsigned. Optional. */
    void (*item)(void *ctx, int s, const uint8_t k[32], long long seq, const uint8_t *v, int v_len);
    /* n bytes from the system's cryptographic generator (identifier, transaction numbers, tokens' secret). */
    int (*random)(void *out, size_t n);
    /* 1: only the loopback (127.0.0.0/8, ::1) is ever sent to or kept (a test run: nothing leaves the machine); 0: the
       Internet's addresses (netaddr.h's na_public: IPv4 but 0.0.0.0/8, 127.0.0.0/8, 224.0.0.0/3; IPv6's 2000::/3 but the
       documentation's; port 0 refused). */
    int loopback_only;
    /* The node's family (BEP 32: one node, one routing table, one identifier per family): 0 IPv4 (compact addresses of
       6 bytes, "nodes"), 1 IPv6 (18 bytes, "nodes6"); an address of the other family is never sent to nor kept. */
    int v6;
} DhtIo;

/* A node made with this identifier (0: a random one), or 0 without memory. */
Dht *dht_new(const DhtIo *io, const uint8_t id[DHT_ID]);
void dht_free(Dht *d);
/* The IPv4 and the IPv6 node of one socket made siblings (BEP 32): each asks with "want" for both families' nodes and
   answers a "want" of the other family with its sibling's nodes, so that one family's table fills the other's. */
void dht_set_sibling(Dht *a, Dht *b);
/* BEP 43: a read-only node's queries say so ("ro": 1), and the nodes asked keep it out of their tables (a node that
   cannot be reached unasked, or that lives only while a list is open, has no place there). */
void dht_set_read_only(Dht *d, int on);
const uint8_t *dht_id(const Dht *d);

/* A datagram that came on the DHT's socket: 1 when it was the DHT's (a bencoded dictionary, read or refused), 0 when
   it is not (another protocol's datagram: its first byte is not 'd'). */
int dht_input(Dht *d, const PlatAddr *from, const uint8_t *data, int n, double now);
/* Time passes (each frame): the queries without an answer, the lookups' next steps, the table's upkeep. */
void dht_tick(Dht *d, double now);
/* A node to ask for its neighbours (the cache, a bootstrap node, a port node met): a find_node of this node's own
   identifier, so that it enters the table when it answers. dht_contacts_waiting: the contacts not asked yet (256 at
   most are kept). */
void dht_add_contact(Dht *d, const PlatAddr *a, double now);
int dht_contacts_waiting(const Dht *d);
/* A lookup of a key: get_peers to its closest nodes (the peers reported through found), until the DHT_K closest that
   still answer have answered (a node silent for 2 s is passed over, its later answer still taken until 10 s); with
   announce, then announce_peer to the DHT_K closest that answered with a token, the port given (implied 1: the port the
   datagram leaves from, as the other side sees it, BEP 5's implied_port), and as many of the next ones as did not take
   it within 2 s. The lookup's number, or -1 when DHT_SEARCHES are under way. */
int dht_search(Dht *d, const uint8_t key[DHT_ID], int announce, int port, int implied, double now);
/* 1 while lookup s runs. */
int dht_search_running(const Dht *d, int s);
/* A store (docs/MULTIPLAYER.md, "The DHT made reliable"): dht_search's lookup and announces, then the key read back by a
   new lookup from the table, each node whose values hold this node's address counted (done's held: a node that answers
   an announce has not always kept it). With need: the announces only once need was among the lookup's values, given
   by a node that does not give it for another key too (asked once for a random key: a node that lies gives the same
   addresses for every key); else none (announced 0, held 0). The lookup's number, or -1. */
int dht_store(Dht *d, const uint8_t key[DHT_ID], int port, int implied, const PlatAddr *need, double now);
/* A watch: a key looked up, then read again at its 16 closest nodes that answered every 1.5 s (their new values through
   found), its lookup made again every 30 s or when fewer than 4 of them answer; it runs until dht_search_stop. */
int dht_watch(Dht *d, const uint8_t key[DHT_ID], double now);
/* A proof alone: the key looked up, need among its values given by a node that does not give it for a random key too
   (as dht_store's need), nothing announced; done's held 0 proven, -2 not. */
int dht_prove(Dht *d, const uint8_t key[DHT_ID], const PlatAddr *need, double now);
void dht_search_stop(Dht *d, int s);
/* BEP 44's signed (mutable) items (docs/MULTIPLAYER.md, "The DHT made reliable"): a value of DHT_ITEM_V bytes at most,
   bencoded, under the target SHA-1(k + salt), signed with ed25519 by k's private key over its salt, sequence and value.
   This node keeps the items others put (64, 2 hours, the signature checked first, BEP 44's refusals). dht_get: the item
   of public key k and salt looked up, each newer one found reported through io.item (signature, key and salt checked);
   done's peers: how many were reported. dht_put: the item signed with sk (Monocypher's ed25519 secret key: seed and
   public key) put at the 8 closest nodes that answer BEP 44's get with a token, then read back (done's announced and
   held, as dht_store's: the nodes that give the item at this sequence or a newer one). v must be one well-formed
   bencoded value. The lookup's number, or -1. */
int dht_get(Dht *d, const uint8_t k[32], const uint8_t *salt, int salt_len, double now);
int dht_put(Dht *d, const uint8_t sk[64], const uint8_t pk[32], const uint8_t *salt, int salt_len, long long seq, const uint8_t *v, int v_len,
            double now);

typedef struct DhtNodeAddr {
    uint8_t id[DHT_ID];
    PlatAddr addr;
} DhtNodeAddr;
/* The good nodes of the table (they answered within 15 minutes), freshest first, at most max: the cache's. */
int dht_nodes(const Dht *d, DhtNodeAddr *out, int max);
/* The node's datagrams now leave from another socket (a list's node that becomes a server's: the nodes see it under
   another address, and a token is the address it was given to): what the nodes said of its address forgotten, the
   lookups under way begun again from the new socket. */
void dht_moved(Dht *d, double now);

typedef struct DhtStats {
    int good, known, searches, stored_keys, stored_peers, stored_items;
    int bep42;     /* the table's nodes whose identifier BEP 42 takes (made from their address, or a local one's) */
    int bep42_own; /* this node's own: 1 made from its public address, 0 not, -1 that address not known yet */
    unsigned in, out, refused, answered, limited;
    unsigned ann_refused; /* the announces this node made that a node refused (an error: a bad token...) */
    int me_known;  /* this node's address as the others see it (BEP 42's "ip" of their answers, two agreeing) */
    PlatAddr me;
    int me_varies; /* three of the last answers or more, no two of them agreeing on this node's port: its router gives
                      another port to each address it sends to (a symmetric NAT), which no hole punching gets through (a
                      router of two public addresses that keeps the port on both is not one) */
} DhtStats;
void dht_stats(const Dht *d, DhtStats *out);
/* The addresses the nodes see this node under (BEP 42's "ip" of their answers, one per node), each once, most told
   first, at most max: a router of two public addresses shows two. */
int dht_seen_addrs(const Dht *d, PlatAddr *out, int max);

/* BEP 42 (secure node identifiers): an identifier whose first 21 bits are the CRC-32C of the node's address masked with
   the identifier's last byte (0..7 in its top bits), so that a node cannot choose where it sits in the DHT. This node
   makes its own so once the nodes agree on its public address (their answers' "ip", one vote per node: three nodes at
   least, two thirds of those that told), at most once in a run, its table made again around it; the others' are
   counted (DhtStats.bep42), not refused (few BitTorrent programs make theirs so). dht_bep42_ok: 1 when id is
   one made from ip, or ip is a local network's (10/8, 172.16/12, 192.168/16, 169.254/16, the loopback), which BEP 42
   leaves free; dht_bep42_id: the identifier made from ip and rnd (its last byte), the other bits rest's. */
int dht_bep42_ok(const uint8_t id[DHT_ID], const uint8_t ip[4]);
/* IPv6's (BEP 42: the address's first 8 bytes masked with 0x0103070f1f3f7fff; fe80::/10, fc00::/7 and ::1 left free). */
int dht_bep42_ok6(const uint8_t id[DHT_ID], const uint8_t ip[16]);
void dht_bep42_id(const uint8_t ip[4], uint8_t rnd, const uint8_t rest[DHT_ID], uint8_t out[DHT_ID]);

/* The bencoding reader alone (tools/netfuzz): 1 when data is one well-formed value within the bounds above. */
int dht_bencode_check(const uint8_t *data, int n);
/* A field of an item's value (a bencoded dictionary, read by the same bounded reader): 1 a string (s, len), 2 an
   integer (i), 0 none or the value not a dictionary. */
int dht_item_field(const uint8_t *v, int n, const char *key, const uint8_t **s, int *len, long long *i);

/* The reflection of another socket (docs/MULTIPLAYER.md, "Step 4: the rendezvous"): the address the Internet sees a
   socket of this machine under (its router's mapping for it) is what a DHT node answers a ping from it with (BEP 42's
   "ip"). dht_reflect_query writes such a ping (transaction number tid, this node's identifier, read-only: BEP 43's "ro",
   so that the node asked does not put that socket in its table) into out; its size, 0 when cap is short.
   dht_reflect_answer reads an answer: 1 when data is a well-formed answer ("y" "r") whose transaction number has 4 bytes
   and whose "ip" is a compact address (6 bytes: IPv4; 18: IPv6), with that number and that address; the reader is the
   node's own, bounded. */
int dht_reflect_query(const Dht *d, uint32_t tid, uint8_t *out, int cap);
int dht_reflect_answer(const uint8_t *data, int n, uint32_t *tid, PlatAddr *seen);
