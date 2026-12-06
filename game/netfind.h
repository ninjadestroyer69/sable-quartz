/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "plat.h"

#include <stdint.h>

/* The Internet list without any service (docs/MULTIPLAYER.md, step 4; manual, "The Internet list (step 4)"): the port's
   node of BitTorrent's DHT (netdht.h) and what the port keeps beside it, in its own folder (plat_port_dir):
   - dht_nodes.txt, the cache of the DHT's nodes this machine met (500, the good ones: a node that did not answer is not
     written; every 30 s): the next start begins from it, every node of it asked again at once (16 every quarter of a
     second while the table is small); only a first start, with an empty cache, asks the public bootstrap nodes of the
     BitTorrent programs (the author's decision of 1 December 2026); the port's servers already seen are asked too
     (each one is a node);
   - servers_seen.txt, the servers already seen (their query addresses): asked at once when the list opens;
   - the keys: a server announces its query port under one shard of its version's key (the port's name, its network
     identity, its protocol's version) and under the key of every version; a list looks every shard and that key up
     at once; a reachable server also under the introducers' key (the hole punching, net.c).
   The node runs on the socket net.c gives it (a server's query socket, a client's list socket), from the multiplayer's
   first page until the program ends: one node per family when that socket has IPv6 too (BEP 32; docs/MULTIPLAYER.md,
   "Step 4: IPv6"). Only addresses come from the DHT: a server's information comes from the server, asked directly
   (spec_multijoueur 3.2). */

#define NETFIND_SHARDS 4

enum { NETFIND_DHT = 1, NETFIND_CACHE = 2, NETFIND_ANY = 3, NETFIND_INTRO = 4, NETFIND_MET = 8 };

/* A server's signed record (BEP 44): what a list shows of it before it answers (docs/MULTIPLAYER.md, "The DHT made
   reliable"). Texts of 31 characters at most. */
typedef struct NetFindRec {
    char name[32], track[32], rfm[32];
    int players, max, gport, protocol, way;
    uint8_t sid[8], key[32];
} NetFindRec;

typedef struct NetFindIo {
    /* A datagram of the DHT to send on the query or list socket. */
    void (*send)(const PlatAddr *to, const uint8_t *data, int n);
    /* An address to ask for its information: a server's query port, from the DHT (NETFIND_DHT, NETFIND_ANY), the cache
       of the servers seen (NETFIND_CACHE). */
    void (*server)(const PlatAddr *query, int source);
    /* A reachable port node found under the introducers' key (NETFIND_INTRO). */
    void (*introducer)(const PlatAddr *query);
    void (*log)(const char *line);
    /* A server's rendezvous: a client's address found under one of its rendezvous keys (netfind_rdv_serve). */
    void (*rendezvous)(const PlatAddr *peer);
    /* A server: a datagram towards a player met (its router's way opened towards it: netfind_met). */
    void (*punch)(const PlatAddr *to);
    /* A list: a server's signed record found and tied to its query address (netfind_server_probe): shown at once. */
    void (*record)(const PlatAddr *query, const NetFindRec *r);
} NetFindIo;

/* The node started (once; its caches read): identity is the network identity (32 bytes), protocol the port's version;
   loopback_only in a test run (nothing sent outside the loopback, 127.0.0.0/8 and ::1, the public nodes never named nor
   asked); boot: a test's stand-ins for the public nodes ("127.0.0.1:41000,[::1]:41100", 0 the real ones outside a
   test); families: the socket's (plat_udp_families: 1 IPv4, 2 IPv6), an IPv6 node beside the IPv4 one with 2. */
void netfind_start(const NetFindIo *io, const uint8_t identity[32], int protocol, int loopback_only, const char *boot, int families, double now);
int netfind_running(void);
/* How the node started: 0 not yet, 1 from its cache, 2 from the public bootstrap nodes (the first start), 3 a test's
   stand-ins; the nodes the cache had, the good nodes now. */
int netfind_start_kind(int *cached, int *good);
/* A datagram that came on the DHT's socket: 1 it was the DHT's. */
int netfind_input(const PlatAddr *from, const uint8_t *data, int n, double now);
/* Each frame: the DHT's upkeep, the bootstrap names resolved, the announces renewed, the caches written. */
void netfind_frame(double now);
/* The list opens or is refreshed: the servers seen asked (through io.server), every shard and the key of every version
   looked up at once. */
void netfind_lookup(double now);
/* The server: its query port announced (port, or implied 1: the port its datagrams leave from as the others see it)
   under its shard and the key of every version, each stored and read back (netdht.h's dht_store), again in 90 s while
   fewer than 4 nodes hold it, then every 10 minutes; introducer 1: also under the introducers' key.
   on 0: no more announces. */
void netfind_announce(int on, int port, int implied, int introducer, double now);
/* 1 while the list's lookups run; and stopped (the list's Stop: their answers no more listed). */
int netfind_looking(void);
void netfind_stop_lookups(void);
/* The introducers looked up (a server that cannot be reached; a client whose server does not answer). */
void netfind_find_introducers(double now);
/* A server answered: its query address into the cache of the servers seen. */
void netfind_seen(const PlatAddr *query, double now);
/* A port node met (a favourite, an address typed, a LAN server): a contact of the DHT. */
void netfind_contact(const PlatAddr *query, double now);
/* This machine's address as the DHT's nodes see it (1 known): IPv4's (netfind_public), or either family's. */
int netfind_public(PlatAddr *out);
int netfind_public_family(int v6, PlatAddr *out);
/* 1 when the IPv6 node runs. */
int netfind_has_v6(void);
/* An address the node takes: the loopback's in a test run, else the Internet's. */
int netfind_usable(const PlatAddr *a);
/* The "net:" line's part: the DHT's nodes, its datagrams, the lookups. */
int netfind_stats(char *out, int cap);
/* The caches written now (and at the end). */
void netfind_save(void);
/* The node's datagrams leave from another socket now (a list's socket, a server's query socket): dht_moved. */
void netfind_moved(double now);

/* The rendezvous through the DHT (docs/MULTIPLAYER.md, "Step 4: the rendezvous"; the author's decision of 1 December
   2026: the DHT alone, no rendezvous service, no relay, no third player): a server behind a router that lets nobody in
   and a client behind another meet in the DHT itself, then send at the same time (hole punching).
   - Its key (netfind_rdv_key): the port's name, the network identity and the server's identifier, its query address as
     the DHT gives it to the clients (the address the DHT's nodes see its query socket under), "a.b.c.d:port" or
     "[IPv6]:port" (netaddr.h's na_text): an IPv6 server meets its clients in the IPv6 DHT, an IPv4 one in IPv4's.
   - A client (netfind_rdv_ask): its own address announced under that key from the DHT's socket (its list socket: BEP
     5's implied port, the address its router shows the others), stored and read back (dht_store), again 10 s after the
     last store ended while the rendezvous runs (a server's read may come between two), 16 servers
     at once at most; port is that socket's own (sent beside the implied port). netfind_rdv_stop ends it.
   - A server (netfind_rdv_serve): its keys (own: its query addresses as the others see them, at most 4) watched while
     it serves (dht_watch: read at their 12 closest nodes every 2 s); every address found goes to io.rendezvous. Its own
     address stored under each (dht_store, the port given: the proof a client looks for), again in 90 s while fewer
     than 4 nodes hold it, then every 10 minutes.
     n 0: stopped.
   Only addresses pass, never traffic; the server then opens its router's way towards each (net.c). */
void netfind_rdv_key(const PlatAddr *server_query, uint8_t key[20]);
int netfind_rdv_ask(const PlatAddr *server_query, int port, int need_proof, double now);
/* An address of the DHT is used for a rendezvous only once it is proven a server of the port (docs/MULTIPLAYER.md, "The
   DHT made reliable": the DHT also gives the addresses of strangers, and of anyone a lying node names): need_proof 1 (an
   address from the DHT, never answered): the client stores its own address under the server's key only once the
   server's own address is found there (the server stores it under its own keys: a BEP 5 announce, which a node takes
   only from that address, with the token it gave it; nobody else can put that address there). 1 proven (or no proof
   needed), 0 not yet, -1 no such rendezvous. */
int netfind_rdv_proven(const PlatAddr *server_query);
void netfind_rdv_stop(const PlatAddr *server_query);
void netfind_rdv_serve(const PlatAddr *own, int n, double now);
/* The reflection of another socket (dht_reflect_query): up to max good nodes of that family's table into to[], the
   freshest first, past the skip freshest (a reflection asked again goes to others), the ping's bytes into out; the nodes'
   count (0: no good node yet, none past skip, or no room). */
int netfind_reflect_query(uint32_t tid, int v6, int skip, PlatAddr *to, int max, uint8_t *out, int cap, int *len);
/* This machine's DHT socket seen under two ports by the nodes (its router maps each destination apart). */
int netfind_ports_vary(void);
/* The addresses the DHT's nodes see this machine's DHT socket under in a family (dht_seen_addrs), at most max. */
int netfind_seen_addrs(int v6, PlatAddr *out, int max);

/* The players who met (docs/MULTIPLAYER.md, "The DHT made reliable"; protocol 12). Each machine has a key (ed25519, made
   once and kept in the port's folder, player_key.txt: netfind_player_key gives its public half) and puts in the DHT a
   record signed with it (BEP 44: its DHT socket as the IPv4 and IPv6 nodes see it, whether it hosts), again when that
   changes and every 20 minutes. After a game together each side remembers the other (netfind_met: its key, its name, its
   last addresses: a host's query socket, a client's list socket; players_met.txt, 16 players): a list asks the ones met
   within 30 days who hosted at their last addresses at once and looks their records up (a record that says it hosts:
   its address asked too, NETFIND_MET: a player's own, no proof needed); a server reads their records every minute and
   sends a datagram towards each one's list socket every 15 s (its router then lets that player's queries in), 8
   players at most. Only a record whose signature holds under the remembered key is believed. */
const uint8_t *netfind_player_key(void);
/* The player key's signature of msg (step 5: a driver who comes back proves his key at his join); 0 without a key. The
   private half never leaves this machine. */
int netfind_player_sign(const uint8_t *msg, size_t n, uint8_t sig[64]);
/* A server's signed record (the user's request of 2 December 2026: "the list within 10 s, without waiting for a
   rendezvous"): netfind_server_info, while it hosts (0: no more), its information, put under each of its query
   addresses A as a BEP 44 item whose key pair is made from the network identity and A (anybody can compute it, so that a
   list that found A can look it up: it vouches for nothing by itself), its value holding the information, this player's
   key K and K's signature over A and the information; again when it changes (15 s at the soonest) and every 2 minutes;
   and its address stored under the key of A and K (a BEP 5 announce, which a node takes only from A's address).
   netfind_server_probe (a list, for each address of the Internet it asks): that item looked up, K's signature checked,
   then the address looked for under the key of A and K, given by a node that does not give it for every key: only
   then io.record (the server shown at once, reached by a rendezvous meanwhile); a record put more than 10 minutes ago
   (its sequence is the time it was put) is a server gone. 1 begun or under way. */
void netfind_server_info(const NetFindRec *r, double now);
int netfind_server_probe(const PlatAddr *a, double now);
void netfind_met(const uint8_t key[32], const char *name, int host, const PlatAddr *addr, int n);
