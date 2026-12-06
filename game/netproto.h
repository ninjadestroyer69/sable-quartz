/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdint.h>

/* The port's network protocol (port choice, docs/MULTIPLAYER.md "The protocol's shape" and "Step 2"): the game's
   transport (HotPacket) and its messages are not reproduced (spec_multijoueur 16); the port speaks its own, versioned,
   every field bounded. One message per UDP datagram of at most NET_MTU bytes, little-endian, fixed-width integers.
   Every reader here takes the received bytes and their count and either fills its structure entirely or refuses the
   message (returns 0): nothing is partly applied, nothing is allocated, no length read from the network sizes a buffer.
   The same readers are shipped and fuzzed (tools/netfuzz). */

#define NET_MAGIC0 'O'
#define NET_MAGIC1 'R'
#define NET_MAGIC2 'F'
#define NET_MAGIC3 'N'
/* The protocol's version: a peer of another version is refused with a reason (REFUSE "Incompatible game versions."),
   never guessed. 2 (1 December 2026, step 2's second part): the weekend and the rules in the server's information, the
   race control's events. 3 (1 December 2026, step 2's end): each car's pit and garage in its vehicle record, the safety
   car's state in the race control, the server's weather (WEATHER). 4 (1 December 2026, the rest of step 2): the penalty
   mass (MASS), the passengers and the driver swaps. 5 (1 December 2026, step 2's last points): a hot swap's state is the
   game's inner state of the car (NetInner) and its scoring, taken by the co-driver where his machine shows the car. 6
   (1 December 2026, step 3): the password's channel (netauth.h): each side's X25519 public key in HELLO and CHALLENGE,
   the server's Argon2id salt and whether it asks a password, the client's proof sealed in JOIN. 7 (1 December 2026, step
   3): the files a client lacks (FILES: the server's offer, the manifests, the chunks; netdl.h). 8 (1 December 2026,
   step 4): the platforms a server takes and its port as the Internet sees it, the NAT message. 9 (1 December 2026, the
   rest of steps 3 and 4): a setup file (SVM: the vote page's Setup, the server's fixed setup; netsvm.h). 10 (1 December
   2026, the rendezvous through the DHT and IPv6): the NAT message's rendezvous of a join (RDV_JOIN, RDV_OK) and its
   addresses with their family (IPv4 or IPv6), how a server is reached and its identifier in its information (way,
   sid: the list shows a server that answers in both families once). 11 (2 December 2026, the downloads' speed): a
   file's bytes in the downloads' own flow (FDATA and FACK, outside the reliable layer: netflow.h), the files of an
   item asked as one list (GET), a stream stopped (STOP); each file of a manifest with the form its bytes travel in
   (its own, or its zip member's deflated bytes as the server's archive holds them: netwire.h), their count and the
   content's CRC-32; a mod archive of the server's sent whole and the same (ARCHIVE, its map, its pieces: netarc.h). 12 (2
   December 2026, the DHT made reliable): each player's public key (ed25519, its BEP 44 record's in the DHT) in the
   server's information and in JOIN, with the client's list socket as the DHT's nodes see it (the players who met
   remember each other: docs/MULTIPLAYER.md, "The DHT made reliable"). 13 (3 December 2026, step 5): host migration,
   reconnection, the administrators' keys, the sealed commands. 14 (3 December 2026, step 5's dedicated server): the
   server information's dedicated bit set by a dedicated server (the clients' /vote and /callvote go to it), BYE 7 (the
   dedicated server loads its next circuit: its clients join it again). 15 (3 December 2026, the remote cars in sync):
   the cars' effects (FX: their compact states, backfires and wall skids, as the game's class 1 events) and their pit
   stops (STOP: what the animated crew of a remote car follows). 16 (3 December 2026, step 5's rest): the two machines'
   return (PROBE and HOME: the server a lone backup took over asks the first server whether it is still open, which
   answers with the nonce signed by its session key; BYE 8 with the first server's address: that server's clients follow
   it). 17 (3 December 2026, the cheating step's re-simulation): the server's ask for a stretch of a client's driving
   (RPASK) and the client's window or refusal (RPWIN, in parts: netrpwin.h, netreplay.h). 18 (4 December 2026, the
   modern network): no declared connection; the server's information and a client's join carry their machine's rate
   (~MP Net Rate, Hz) in place of the declared rates, and so does a client's record for the backup. 19 (4 December 2026,
   the cars in use): a server with Unique Vehicle Check says which cars are in use and by whom (USED: on its query port
   to a list's query that asks for them, in the session at a client's acceptance and at each change), its information's
   bit NET_SI_USED_CARS, the query's ask (docs/MULTIPLAYER.md, "The cars in use"). 20 (4 December 2026, the damaged cars
   seen by the others): a car's damage as its own machine's physics leaves it (DAMAGE: the body's operations, the game's
   dents and repairs, class 1 sub-type 7 and its repairs; the port's hubs, ~Hub Damage, with its pieces hanging and its
   halves torn off), reliable, the server relaying a client's and giving a joiner every car's hubs
   (docs/MULTIPLAYER.md, "The damaged cars seen by the others"). 21 (5 December 2026, same name, other content): an
   archive not sent whole is announced with its size and its directory's SHA-256 too (ARCHIVE), so that a client knows
   whether it has it the same; the archives announced are those of every file of an item, not only of its key file; an
   item's credit says its files of a type the port reads that cannot be sent (CREDIT: held, held_text); the client reads
   the server's archives first for the session, and joins with them or not at all (docs/MULTIPLAYER.md, "Same name,
   other content"). 22 (5 December 2026, same name, other content: the difference): an archive not sent whole is
   announced with its directory's length too (ARCHIVE: dirlen), whose bytes a client that has another archive of that
   name asks (GET of mode NET_GET_DIR) and checks against the directory's SHA-256; the members of it that it lacks or has
   otherwise are asked by their places in that directory (MEMBERS), in parts that are items of their own (numbers
   NET_DL_CHUNK0 and on: CREDIT, MANIFEST, GET, STOP, NO and FDATA take them), kept apart under Mods/Servers; the
   player's members the server's archive does not have are hidden for the session (docs/MULTIPLAYER.md, "Same name,
   other content"). */
#define NET_PROTOCOL 22
/* Below every common MTU (IPv4 576 less nothing the port sends beyond it; IPv6 1280 less its 48 bytes of headers). */
#define NET_MTU 1200
#define NET_HEADER 24
#define NET_PAYLOAD (NET_MTU - NET_HEADER)

/* The message types. */
enum {
    NET_NONE = 0,      /* acknowledgements and keep-alive only */
    NET_QUERY = 1,     /* list -> server's query port: what are you (the LAN search, an added address) */
    NET_INFO = 2,      /* server -> list: the server's information (spec_multijoueur 9.3) */
    NET_HELLO = 3,     /* client -> server: version, network identity, nonce */
    NET_CHALLENGE = 4, /* server -> client: the client's nonce and a cookie (nothing kept by the server yet) */
    NET_REFUSE = 5,    /* server -> client: the game's reason (spec_multijoueur 3.5) */
    NET_JOIN = 6,      /* client -> server: the cookie answered, the driver */
    NET_SESSION = 7,   /* server -> client: accepted; the server's information and the client's token */
    NET_READY = 8,     /* client -> server: its vehicle record, the track loaded (NetComm::SetSelfAsReady) */
    NET_VERIFY = 9,    /* server -> client: its slot, the session's clock, each car's laps (spec_multijoueur 8.2) */
    NET_CHECK = 10,    /* client -> server: the SHA-256 of the files of spec_multijoueur 13.2 */
    NET_VEHICLE = 11,  /* server -> all: a slot's vehicle record (class 3 subtype 42) */
    NET_CARS = 12,     /* car states stamped with the common clock (class 0) */
    NET_EVENT = 13,    /* a car's events, race control (classes 1, 2, 3, 5) */
    NET_CHAT = 14,     /* chat (class 3 subtype 4) */
    NET_CLOCK = 15,    /* the clock's question and answer (spec_multijoueur 11.1) */
    NET_BYE = 16,      /* leaving, a kick (class 3 subtype 19) */
    NET_FILES = 17,    /* the files a client lacks (class 3 subtypes 40 and 41, the port's manifest): netdl.h */
    NET_NAT = 18,      /* the Internet's ways in (step 4): the hosting test and the introductions of hole punching (bare) */
    NET_SVM = 19,      /* a setup file in parts (class 5 subtypes 38 and 39: the vote page's Setup, the fixed setup) */
    NET_FDATA = 20,    /* server -> client: a segment of a downloaded file's bytes (the downloads' flow, netflow.h; bare) */
    NET_FACK = 21,     /* client -> server: the downloads' flow's acknowledgement (bare) */
    NET_MIGRATE = 22,  /* step 5: the server's backup, its state, the server that moves (NetMigrate; its kind says how) */
    NET_SEAL = 23,     /* step 5: a client's slash command sealed under its channel's key (NetSeal: /admin's password and the
                          administrators' commands never in clear) */
    NET_RPASK = 24,    /* server -> client: the re-simulation's ask, a span of the client's driving (NetRpAsk) */
    NET_RPWIN = 25,    /* client -> server: its window in parts, or its refusal (NetRpWin) */
    NET_USED = 26,     /* server -> list (bare, query port) or client (session): the cars in use, in parts (NetUsed) */
    NET_TYPES
};

enum { NET_F_RELIABLE = 1 };

/* The game's refusals (spec_multijoueur 3.5, 8.3, 13.6) and the port's (the network identity is the version's part). */
enum {
    NET_REFUSE_VERSION = 1, /* "Incompatible game versions." */
    NET_REFUSE_FULL = 2,    /* "The game is full." */
    NET_REFUSE_CLOSED = 3,  /* "Current session closed." */
    NET_REFUSE_PASSWORD = 4,/* "Bad password." */
    NET_REFUSE_BANNED = 5,  /* the ban's text */
    NET_REFUSE_TIMEOUT = 6, /* "Join timed out." */
    NET_REFUSE_PLATFORM = 7,/* the port's: the server does not take this machine's platform (~Accept Platforms) */
    NET_REFUSE_MAX = 7
};

/* Bounds of the fields (the game's where it has one). */
#define NET_NAME_MAX 23     /* a driver's name and second name: the game's 23 characters (spec_multijoueur 9.4) */
#define NET_VEH_MAX 31      /* a VEH's file name */
#define NET_GAME_MAX 31     /* the server's name */
#define NET_RFM_MAX 19      /* the rFm's file name: "too long for multiplayer transfer" past 19 (spec_multijoueur 3.4) */
#define NET_TRACK_MAX 31    /* the track's GDB file name, without its folder */
#define NET_TEXT_MAX 63     /* a refusal's or a leave's text */
#define NET_CHAT_MAX 125    /* the game's chat line */
#define NET_BUILD_MAX 31    /* "unofficial build", or the official release's version */
#define NET_NATIONS 165     /* the game's list of nationalities */
#define NET_SLOTS 105       /* GAME_SLOTS */
#define NET_CHECK_MAX 32    /* file sums in one CHECK */
#define NET_CAR_BYTES 50    /* the game's compact car state (spec_replay 3.1: the replay's record), replay_car_pack */
#define NET_CAR_SHORT 18    /* the port's short form of a far car (spec_multijoueur 9.2 "short form"): position, orientation, speed */
#define NET_CARS_MAX 20     /* car states in one CARS: 1 + 20 x (7 + 50) <= NET_PAYLOAD */
#define NET_EVENT_MAX 176   /* an event's own payload (the race control's, with its local yellows, is the largest: 161) */
#define NET_AIDS 13         /* the thirteen allowed aids (spec_multijoueur 2) */
#define NET_HZ_MIN 4        /* a machine's rate (~MP Net Rate), Hz: at least the game's slowest client (spec_multijoueur 10.2) */
#define NET_HZ_MAX 100      /* at most the server's sampling of its own cars, every 0.01 s (10.2, sub_52B900) */
#define NET_SESSIONS 8      /* the weekend's sessions in the server's information: practice 1-4, qualifying, warm-up, race */
#define NET_RULES 24        /* the server's current rules (net.c's table of the player file's keys) */
#define NET_ZONES 16        /* the local yellows in one race control event */

typedef struct NetHeader {
    uint16_t version;
    uint8_t type, flags;
    uint32_t token;      /* the session's token of the sender's connection; 0 before the server gave one */
    uint16_t seq;        /* this datagram's number */
    uint16_t ack;        /* the newest datagram received from the other side */
    uint32_t ack_bits;   /* bit i: datagram ack - 1 - i received too */
    uint16_t rseq;       /* the reliable message's number (NET_F_RELIABLE), else 0 */
    uint16_t len;        /* the payload's length: the datagram's less the header */
} NetHeader;

/* Reads a datagram's header: the payload's offset (NET_HEADER), or a negative code: -1 not the port's (magic, length,
   flags, type), -2 the port's of another protocol version (h->version set: the server refuses it with a reason). */
int net_header_read(const uint8_t *d, int n, NetHeader *h);
void net_header_write(uint8_t *d, const NetHeader *h);

/* The server's information (spec_multijoueur 9.3), in the list's answers and the session's acceptance. */
enum {
    NET_SI_DEDICATED = 1, NET_SI_MUST_STOP = 2, NET_SI_SPECTATORS = 4, NET_SI_PASSENGERS = 8, NET_SI_HOTSWAPS = 16,
    NET_SI_SPEC_CHAT = 32, NET_SI_PASS_CHAT = 64, NET_SI_AUTODOWNLOADS = 128, NET_SI_AI_TOGGLE = 256,
    NET_SI_PASSWORD = 512, NET_SI_CLOSED = 1024, NET_SI_SWAP_SETUPS = 2048,
    /* the platforms the server accepts (ticked at its creation, step 4; a filter of the list, not a security) */
    NET_SI_ACCEPT_PC = 4096, NET_SI_ACCEPT_VITA = 8192, NET_SI_ACCEPT_ANDROID = 16384,
    /* protocol 19: Unique Vehicle Check on, and the server says its cars in use (USED, ~MP Used Cars) */
    NET_SI_USED_CARS = 32768
};
#define NET_SI_BITS 65535
typedef struct NetServerInfo {
    char name[NET_GAME_MAX + 1];
    char rfm[NET_RFM_MAX + 1];
    char track[NET_TRACK_MAX + 1];
    char build[NET_BUILD_MAX + 1];
    uint8_t identity[32];
    uint16_t game_port;          /* the session's port (Port Start), 1025..65535 */
    uint8_t session;             /* 0 test day, 1-4 practice, 5 qualifying, 6 warm-up, 7 race */
    uint8_t phase;               /* the steward's phase, 0..8 */
    uint8_t players, max_players;/* 0..104, 2..104 */
    uint16_t race_laps;          /* 0..1500 */
    uint16_t race_minutes;       /* 0..1440 */
    uint8_t start_type;          /* 0 standing, 1 formation then standing, 2 rolling, 4 fast rolling (race.c's start) */
    uint8_t time_scale;          /* 0..60 */
    uint16_t start_minute;       /* 0..1439 */
    uint8_t flag_rules;          /* 0..2 */
    uint8_t damage;              /* 0..200 % */
    uint8_t fuel_mult, tyre_mult;/* 0..7 */
    uint8_t mech_fail;           /* 0..2 */
    uint8_t fixed_setups, fixed_upgrades, parc_ferme; /* 0..1 */
    uint8_t ai_strength;         /* 0..120 */
    uint8_t aids[NET_AIDS];      /* each 0..3 */
    uint8_t forced_view;         /* 0..4 */
    uint16_t fade_ms;            /* Collision Fade Thresh in ms, 0..65000 */
    uint16_t hz;                 /* the server's rate (~MP Net Rate), NET_HZ_MIN..NET_HZ_MAX */
    uint16_t bits;               /* NET_SI_* */
    uint32_t time_left_ms;       /* the session's time left, 0 none */
    uint16_t laps_left;
    /* The weekend as the server's race.c made it (the clients' sessions are the same, spec_multijoueur 8.1, 9.3): its
       sessions' kinds (0..7), lengths (ms, 0 none) and lap limits (0..1500, 0 none), in order. */
    uint8_t ses_n;               /* 1..NET_SESSIONS */
    uint8_t ses_kind[NET_SESSIONS];
    uint32_t ses_ms[NET_SESSIONS];
    uint16_t ses_laps[NET_SESSIONS];
    uint16_t serial;             /* the server's sessions begun (a restart is a new one) */
    /* The server's current rules, in net.c's order of keys (start type, flag rules, multipliers...): each finite within
       -1e6..1e6, held to its setting's bounds where it is applied. */
    uint8_t rule_n;              /* 0..NET_RULES */
    float rule[NET_RULES];
    /* The session's port as the Internet sees it (step 4: the router's mapping, or the port an introducer saw), 0 the same
       as game_port; a client that reached the server through the Internet list joins it there. */
    uint16_t public_port;        /* 0 or 1..65535 */
    /* Its session's port as the IPv6 Internet sees it (protocol 10; 0 the same as game_port: no NAT in IPv6, only a test's
       loopback changes it). */
    uint16_t public_port6;
    /* How the Internet reaches it (protocol 10, its hosting test's outcome): NET_WAY_*, 0..3; and over IPv6 (the same, 0
       without IPv6). */
    uint8_t way, way6;
    /* The server's identifier for this opening (protocol 10; random, 8 bytes, never all zero): the same server found in
       both families, or at two addresses, is one row of the list. */
    uint8_t sid[8];
    /* The host's public key (protocol 12; ed25519, its signed record in the DHT: netfind.h's netfind_player_key; all zero
       none): a player who joined it remembers it by this key. */
    uint8_t key[32];
} NetServerInfo;
enum {
    NET_WAY_UNKNOWN = 0, /* not tested yet (or no other node to test it) */
    NET_WAY_OPEN = 1,    /* reached as it is: a public address, or its ports forwarded by hand */
    NET_WAY_ROUTER = 2,  /* its router opened its ports (PCP, NAT-PMP or UPnP IGD) */
    NET_WAY_CLOSED = 3   /* behind a router that lets nobody in: reached by a rendezvous through the DHT or an introducer */
};

/* NET_NAT (step 4; docs/MULTIPLAYER.md, "Home routers"): outside any connection, on the query and session ports.
   - REACH_ASK (a server -> a reachable port node): "probe these two ports of the address you see me from"; REACH_ACK
     the node's answer; PROBE the probe itself, sent to that address only (never another), at most one test per address
     every 5 s;
   - REGISTER (a server that cannot be reached -> an introducer, from its query and its session socket, every 20 s):
     id ties the two; REGISTER_ACK the address the introducer saw (a);
   - INTRO_ASK (a client -> the introducer, from its list or its session socket, which 0 or 1): the server's query
     address (a); INTRO_PEER (the introducer -> the server's socket of that kind): the client's address as seen (a);
     INTRO_OK (the introducer -> the client): the server's query (a) and session (b) addresses as seen; INTRO_NO: unknown;
   - PUNCH: an empty datagram both sides send at once to open their routers' way (BEP 55's idea, no relay);
   - RDV_JOIN (protocol 10; a client -> the server's query socket, from its list socket, once the rendezvous through the
     DHT opened that way): the client's session socket as the Internet sees it (a, its own address: the server sends
     only there); RDV_OK (the server -> the client): the server's session socket as the Internet sees it (a; port 0 not
     known yet), the server sending at once towards the client's (docs/MULTIPLAYER.md, "Step 4: the rendezvous"). */
enum {
    NET_NAT_REACH_ASK = 1, NET_NAT_REACH_ACK = 2, NET_NAT_PROBE = 3, NET_NAT_REGISTER = 4, NET_NAT_REGISTER_ACK = 5,
    NET_NAT_INTRO_ASK = 6, NET_NAT_INTRO_PEER = 7, NET_NAT_INTRO_OK = 8, NET_NAT_INTRO_NO = 9, NET_NAT_PUNCH = 10,
    NET_NAT_RDV_JOIN = 11, NET_NAT_RDV_OK = 12,
    NET_NAT_KINDS = 12
};
typedef struct NetNat {
    uint8_t kind;     /* NET_NAT_*, 1..NET_NAT_KINDS */
    uint8_t which;    /* 0 a query or list socket, 1 a session socket */
    uint32_t nonce;   /* the asker's */
    uint32_t id;      /* a server's registration (random) */
    uint8_t a_ip[16], b_ip[16]; /* IPv4 in the first 4 bytes (the rest 0 on the wire's reading), or IPv6's 16 */
    uint8_t a_v6, b_v6;         /* protocol 10: each address's family, 0 IPv4, 1 IPv6 (on the wire: 4 or 16 bytes follow) */
    uint16_t a_port, b_port; /* 0 none, else 1..65535 */
    uint16_t port[2];        /* REACH_ASK: the two ports to probe, 1..65535 */
} NetNat;

/* A list's query: its nonce (the answers carry it), and protocol 19's ask (NET_ASK_USED: the cars in use too, from a
   server whose information has NET_SI_USED_CARS). */
#define NET_ASK_USED 1
typedef struct NetQuery {
    uint32_t nonce;
    uint8_t ask;        /* 0..NET_ASK_USED */
} NetQuery;
typedef struct NetInfo {
    uint32_t nonce;
    NetServerInfo si;
} NetInfo;
typedef struct NetHello {
    uint8_t identity[32];
    uint8_t platform;  /* 1 PC, 2 Vita, 3 Android */
    uint8_t spectator; /* 0..1 */
    uint8_t nonce[16];
    uint8_t pub[32];   /* the client's X25519 public key for this join (netauth.h) */
} NetHello;
enum { NET_CH_PASSWORD = 1 };
typedef struct NetChallenge {
    uint8_t nonce[16];  /* the client's, answered */
    uint8_t cookie[16]; /* the server's keyed hash of the client's address and nonce (also its nonce for the proof) */
    uint8_t pub[32];    /* the server's X25519 public key for this join, made from the cookie (nothing kept) */
    uint8_t salt[16];   /* the server's Argon2id salt for its password's key */
    uint8_t flags;      /* NET_CH_*: NET_CH_PASSWORD the server asks a password */
} NetChallenge;
typedef struct NetRefuse {
    uint8_t reason; /* NET_REFUSE_* */
    char text[NET_TEXT_MAX + 1];
} NetRefuse;
typedef struct NetJoin {
    uint8_t nonce[16], cookie[16];
    uint8_t pub[32];    /* the client's X25519 public key, again (the server keeps nothing before this message) */
    /* The password's proof (netauth.h: an HMAC keyed by its Argon2id key) sealed under the channel's key; zeros without a
       password: never the password itself. */
    uint8_t box_nonce[24], box_mac[16], box[32];
    char name[NET_NAME_MAX + 1];
    uint8_t nation;     /* 0..164 */
    uint16_t unique_id; /* the profile's Unique ID */
    uint16_t hz;        /* the client's rate (~MP Net Rate), NET_HZ_MIN..NET_HZ_MAX */
    uint8_t spectator;
    uint8_t platform;
    /* Protocol 12: the client's public key (its signed record in the DHT; zeros none) and its list socket as the DHT's
       nodes see it (IPv4: 4 bytes and the port; IPv6: 16 and the port; a port of 0 none): the server remembers the
       players who joined it, and opens its router's way towards them when it hosts again (a server keeps an address only
       on the same host as the join's own). */
    uint8_t key[32];
    uint8_t list4[6], list6[18];
    /* Protocol 13 (step 5): key's signature of the join (net_join_signed: the tag, the cookie, the client's nonce and
       its X25519 key; zeros none: the key is then not taken as proved); a driver coming back for his car: the slot he
       asks (255 none) and the proof of his reconnection secret (a keyed BLAKE2b of net_join_signed's bytes; zeros none). */
    uint8_t ksig[64];
    uint8_t rslot;
    uint8_t rproof[32];
} NetJoin;
typedef struct NetSession {
    uint32_t token;     /* the connection's token, never 0 */
    uint8_t node;       /* the client's node number, 1..104 */
    double clock;       /* the server's session clock, s */
    NetServerInfo si;
    /* Protocol 13 (step 5): the session's Ed25519 public key (the key that names the server's backup, NET_MG_NAME); the
       driver's reconnection secret (16 random bytes, then 16 zeros) sealed under the join's channel key (the additional
       data: the cookie and the client's nonce; zeros none); how long the server's AI holds a departed driver's car, s
       (0: removed at once, the game's). */
    uint8_t skey[32];
    uint8_t box_nonce[24], box_mac[16], box[32];
    uint16_t hold;
} NetSession;
typedef struct NetReady {
    char veh[NET_VEH_MAX + 1];
    char skin[NET_VEH_MAX + 1];
    uint8_t upgrade[8];
    uint8_t spectator;
} NetReady;
typedef struct NetVerify {
    uint8_t slot;       /* 0..104; 255 none (a spectator, or "Not Ready In Time For Race") */
    uint8_t why;        /* 0, or 1 "Not Ready In Time For Race" */
    double clock;
    uint8_t count;      /* 0..105 */
    uint8_t car_slot[NET_SLOTS];
    uint16_t laps[NET_SLOTS];
    uint32_t time_ms[NET_SLOTS];
} NetVerify;
typedef struct NetCheck {
    uint8_t count;      /* 0..NET_CHECK_MAX */
    uint8_t kind[NET_CHECK_MAX];
    uint8_t sha[NET_CHECK_MAX][32];
} NetCheck;
enum { NET_VR_PRESENT = 1, NET_VR_AI = 2, NET_VR_SPECTATOR = 4, NET_VR_ADMIN = 8, NET_VR_HOST = 16 };
typedef struct NetVehicle {
    uint8_t slot;       /* 0..104 */
    uint8_t role;       /* NET_VR_*; without NET_VR_PRESENT the slot is emptied */
    char name[NET_NAME_MAX + 1];
    char skin[NET_VEH_MAX + 1];
    char veh[NET_VEH_MAX + 1];
    uint8_t nation;
    uint16_t unique_id;
    uint8_t upgrade[8];
    uint16_t laps;
    uint32_t time_ms;
    /* The car's pit (0..51) and garage spot (0..2) as the server searched them (sub_480190; the server's own search,
       carried so that every machine has the same: spec_multijoueur 8.10), -1 none (not searched yet, or none left). */
    int8_t pit, spot;
    /* Its co-drivers: the passengers riding it (spec_multijoueur 6.2: the vehicle's drivers after its participant, four
       in all, sub_5278B0), their names and Unique IDs; 0..3. */
    uint8_t co_n;
    char co_name[3][NET_NAME_MAX + 1];
    uint16_t co_uid[3];
} NetVehicle;
typedef struct NetCar {
    uint8_t slot;       /* 0..104 */
    int8_t gear;        /* -1..40 */
    uint8_t short_form; /* 1: only the position, the orientation and the speed (NET_CAR_SHORT) */
    uint32_t stamp_ms;  /* the common clock of the state */
    uint8_t data[NET_CAR_BYTES];
} NetCar;
typedef struct NetCars {
    uint8_t count;      /* 1..NET_CARS_MAX */
    NetCar car[NET_CARS_MAX];
} NetCars;
/* The events (spec_multijoueur 9.1, spec_replay 10): each kind's payload checked by its own reader below. */
enum {
    NET_EV_CROSSING = 1, /* class 3 subtype 6: a timing line crossed by the slot's car */
    NET_EV_SESSION = 2,  /* class 3 subtype 0 / 44: the session changed (server): the next one, a restart */
    NET_EV_STANDINGS = 3,/* class 3 subtype 5: the order (server) */
    NET_EV_MESSAGE = 4,  /* class 5: a system message (server; the port sends them as chat lines) */
    NET_EV_GRID = 5,     /* the race's grid, the slots in their places (server, "Set slot %d to place %d") */
    NET_EV_CONTROL = 6,  /* race control (server): the phase, the start's times, the caution, the local yellows (class 3
                            subtypes 10 and 11, class 5 subtype 4's session fields) */
    NET_EV_STATUS = 7,   /* a car's finish status from its own machine (class 3 subtypes 16 to 18) */
    NET_EV_PENALTY = 8,  /* a penalty given or taken off the slot's car (class 2 subtypes 8 to 11; /addpenalty, /subpenalty) */
    NET_EV_LAPS = 9,     /* laps added to or taken from the slot's car (class 2 subtype 7, /changelaps) */
    NET_EV_WEATHER = 10, /* the server's weather (class 1 subtypes 4 and 5): its session's setup, then its state */
    NET_EV_MASS = 11,    /* a penalty mass on the slot's car (class 2 subtype 6, /setmass), applied on every machine */
    NET_EV_RIDE = 12,    /* a passenger rides a car or stops (class 3 subtype 39): to the server, then to the drivers */
    NET_EV_SWAPAT = 13,  /* a hot swap's time (class 3 subtype 38): the driver to the server, the server to the co-driver */
    NET_EV_SWAP = 14,    /* the hot swap (class 3 subtype 37): the car's state for the co-driver who takes it */
    NET_EV_SETUP = 15,   /* the setup passed with a swap (Driver Swap Setups, class 3 subtype 37's tail): a part of it */
    NET_EV_FX = 16,      /* the effects of cars (class 1, spec_multijoueur 9.1; spec_effets_restants 2.3): their compact
                            states, backfires and wall skids, sent unreliable as the car states are, the server relaying
                            them (slot 255: the records name their cars) */
    NET_EV_STOP = 17,    /* a car's pit stop as its machine serves it (the game applies its crew's event to a remote car,
                            sub_5A7520): the animated crew's call, approach, service and release */
    NET_EV_DAMAGE = 18,  /* a car's damage as its machine's physics leaves it (protocol 20): its body's operations (the
                            game's class 1 sub-type 7 dents, its repairs) or its hubs (~Hub Damage), reliable */
    NET_EV_KINDS
};
typedef struct NetEvent {
    uint8_t slot;
    uint8_t kind;       /* 1..NET_EV_KINDS-1 */
    uint32_t stamp_ms;
    uint8_t size;       /* 0..NET_EVENT_MAX */
    uint8_t data[NET_EVENT_MAX];
} NetEvent;
typedef struct NetCrossing {
    uint8_t line;       /* 0 the lap's line, 1 sector 1, 2 sector 2 */
    uint16_t lap;       /* 0..9999 */
    double crossing;    /* the common clock, s */
    float into_lap;     /* s, -1 unknown */
    uint8_t fuel;       /* the tank's fraction x 255 */
} NetCrossing;
typedef struct NetSessionEv {
    uint8_t session;    /* 0..7 */
    uint8_t how;        /* 0 the next session, 1 the race started again, 2 the weekend started again */
    uint16_t serial;    /* the server's sessions begun */
    double clock;       /* the server's session clock at the change */
} NetSessionEv;
/* The standings and the grid: the slots in their order (the leader, the pole first). */
typedef struct NetStandings {
    uint8_t count;      /* 0..NET_SLOTS */
    uint8_t slot[NET_SLOTS];
} NetStandings;
/* Race control (the server's steward, spec_multijoueur 8.5): times on the common clock, -1 none. */
typedef struct NetControl {
    uint16_t serial;    /* the session it belongs to */
    uint8_t session;    /* 0..7 */
    uint8_t phase;      /* 0..8 (spec_seances 1) */
    uint8_t started;    /* 0..1: the race's start procedure begun */
    uint8_t walk;       /* 0..1: the pre-race presentation (phase 2) under way */
    uint8_t green;      /* 0..1 */
    uint8_t yellow;     /* 0..6: the full-course caution's state */
    uint8_t pits_closed;/* 0..1 */
    uint8_t checkered;  /* 0..1: the race's first flag */
    uint16_t extra_laps;/* 0..1000: laps the cautions added */
    uint16_t race_laps; /* 0..1500: the race's laps (0 none; /racelength) */
    uint16_t race_minutes; /* 0..1440: the race's minutes (0 none) */
    float formation_t0, lights_t0, green_at, green_time; /* -1, or 0..1e7 s */
    uint8_t zones;      /* 0..NET_ZONES: the local yellows */
    float zone_dist[NET_ZONES];  /* the slow car's lap distance, 0..1e5 m */
    float zone_until[NET_ZONES]; /* the session clock it stays until, 0..1e7 s */
    /* The safety car (class 3 subtypes 24 to 27 on a client, sub_5B29F0): NET_SC_* bits, 0 none in the session. Its
       states travel as slot NET_SC_SLOT's. */
    uint8_t sc;
} NetControl;
enum { NET_SC_SHOWN = 1, NET_SC_ON = 2, NET_SC_WAIT = 4, NET_SC_IN = 8, NET_SC_PARKED = 16, NET_SC_BITS = 31 };
#define NET_SC_SLOT 104 /* the game's slot of the safety car (spec_multijoueur 8.9: slot 104 its crossings) */
/* The server's weather (spec_multijoueur 9.1: class 1 subtypes 4 and 5, applied on a client as a playback applies them,
   spec_replay 10.1, 10.6): what 0 the session's setup (the port's weather seed, mode, start and scale, the mode 4 file's
   seed, the clouds' maps drawn), what 1 the weather's state as the game packs it (weather_pack). */
typedef struct NetWeather {
    uint8_t what;       /* 0 the setup, 1 the state */
    uint16_t serial;    /* the server's session it belongs to */
    uint32_t seed;      /* the session's weather seed (0..2^32-1) */
    uint32_t m4_seed;   /* the seed of the mode 4 file, <LogDir>weather.txt (0 none) */
    uint8_t mode;       /* the Weather mode, 0..6 */
    double start;       /* the time of day of the session's start, 0..86400 s */
    float scale;        /* the weather's time scale, 0..60 */
    char cloud_s[32], cloud_r[32]; /* the clouds' maps (the track's LOGOMAP.MAS: CLOUDS*, CLOUDR*), at most 31 bytes */
    uint8_t state[14];  /* what 1: clouds, rain, wetnesses (x 65535), air and track (x 128), parc ferme and start, scale */
} NetWeather;
/* A passenger (spec_multijoueur 6.2): the slot ridden (255 none) and the one left (255 none), the passenger's name. */
typedef struct NetRide {
    uint8_t ride, old;
    char name[NET_NAME_MAX + 1];
} NetRide;
/* The car's inner state at a driver swap (spec_multijoueur 6.2: the game's 120 bytes, sub_56B270 packs them, sub_572CE0
   puts them back): per wheel its detached, corner-off and burst bytes, its bends' sum (the game's unit: rad x 18 / pi),
   its tread zones and carcass (K), its tread left, its disc's temperature (K), thickness and the thickness it breaks at
   (m), each on 16 bits over the game's range; then the fuel (l), the aero damage (the front wing's lift and drag, the
   body's two, the diffuser's, the rear wing's lift and drag) and the engine's life (s), floats. The position and the
   speeds are not in it: the co-driver takes the car where his machine shows it (sub_59F670). */
#define NET_INNER_BYTES 120
typedef struct NetInner {
    uint8_t off[4], corner[4], flat[4]; /* 0..1 */
    float bend[4];       /* -1 none, else 0..1 (the game's restore turns it into 5 degrees x bend, sub_5728A0) */
    float tread[4][3];   /* K, -100..1000 */
    float carcass[4];    /* K, -100..1000 */
    float wear[4];       /* 0..1 */
    float brake_temp[4]; /* K, -100..5000 */
    float disc[4], disc_fail[4]; /* m, 0..0.1 */
    float fuel;          /* l, 0..10000 */
    float aero[7];       /* -1e6..1e6 */
    float life;          /* s, 0..3.4e38 (the game holds an endless life to the float's largest) */
} NetInner;
/* The game's packing (its quantisation: 16 bits over each range, out of range held to its end) and its reading back;
   the reading refuses a flag byte above 1 or a float out of its bounds (1 valid). */
void net_inner_pack(const NetInner *in, uint8_t out[NET_INNER_BYTES]);
int net_inner_unpack(const uint8_t *d, NetInner *out);
/* A hot swap (spec_multijoueur 6.2): the slot's car, the session clock of the change, the co-driver's name; with the
   state (NET_EV_SWAP) the car's inner state as its driver's machine left it (NetInner packed), the laps it has done,
   whether its setup follows. */
typedef struct NetSwap {
    uint8_t slot;
    float at;           /* 0..1e7 s */
    char name[NET_NAME_MAX + 1];
    uint8_t has_state;  /* 1 with the state (NET_EV_SWAP) */
    uint8_t inner[NET_INNER_BYTES];
    uint16_t laps;      /* 0..9999 */
    uint8_t setups;     /* 1: the setup follows (NET_EV_SETUP), 0 not passed */
    uint8_t pit;        /* 0..1: the swap of a pit stop's DRIVER line (sub_560670), not of Driver Hot Swap */
    /* With the state, the car's scoring (the game's scoring record, class 5 subtype 4, sent after it, sub_469E00): its lap
       open (0..1) and the race's mark of the line (0..3), the lap's start on the common clock (-1, or 0..1e7 s), the lap's
       sector times so far, its best and last laps (0..1e6 s, 0 none). */
    uint8_t lap_open, s1;
    float lap_start, split[2], best, last;
} NetSwap;
/* A part of a swap's setup: the car's settings from first, each its garage index (0..65535), count 1..NET_SETUP_PART,
   total at most 4096. */
#define NET_SETUP_PART 80
typedef struct NetSetup {
    uint16_t first, total;
    uint8_t count;
    uint16_t v[NET_SETUP_PART];
} NetSetup;
/* The effects (NET_EV_FX): up to NET_FX_MAX records of cars. */
#define NET_FX_MAX 8
typedef struct NetFxRec {
    uint8_t slot;       /* 0..NET_SLOTS-1 */
    uint8_t kind;       /* 0 the compact state, 1 a backfire, 2 a wall skid (vfx.h VfxRecord) */
    int16_t dt_ms;      /* its time less the event's stamp, ms, -10000..10000 */
    uint8_t n;          /* kind 0: its bytes, 6 or 16 */
    uint8_t state[16];
    float wall[7];      /* kind 2: the point (world, within 1e5 m), the wall's normal (each -1..1), the amount (0..1) */
} NetFxRec;
typedef struct NetFx {
    uint8_t count;      /* 1..NET_FX_MAX */
    NetFxRec rec[NET_FX_MAX];
} NetFx;
/* A car's damage (NET_EV_DAMAGE, protocol 20): kind 0, up to NET_DMG_OPS operations of its body (deform.h DeformOp, as
   the replay's event: the game's dent with its point and vector in the car's axes, a trim, a full repair), in their
   order; kind 1, its hubs as its physics last left them (physics.h PhysHub: each wheel's shift, turn and set, the pieces
   hanging and the halves torn off, 2 bits a piece). Times on the session clock (0..1e7 s). */
#define NET_DMG_OPS 5
typedef struct NetDent {
    uint8_t type;       /* DEFORM_DENT 0, DEFORM_TRIM 1, DEFORM_REPAIR 2 */
    float time;         /* 0..1e7 s */
    float p[3], v[3];   /* car axes, m, each within 50 */
} NetDent;
typedef struct NetDamage {
    uint8_t kind;       /* 0 the body's operations, 1 the hubs */
    uint8_t count;      /* kind 0: 1..NET_DMG_OPS */
    NetDent op[NET_DMG_OPS];
    float time;         /* kind 1: the hubs' change, 0..1e7 s */
    float shift[4][3];  /* kind 1: each hub's shift, car axes, m, each within 1 */
    float turn[4][2];   /* kind 1: its toe and camber turns, rad, each within pi */
    float set[4];       /* kind 1: its set (the sum of the hits' parts past ~Hub Damage From), 0..1000 */
    uint32_t semi, cut; /* kind 1: the pieces hanging, the halves torn off (2 bits a piece) */
} NetDamage;
/* A car's pit stop (NET_EV_STOP): times on the common clock (-1 none, else 0..1e7 s). */
typedef struct NetStop {
    uint8_t state;      /* 0 none (no crew called, or the stop over), 2 heading for its stall, 3 served there, 4 leaving */
    uint8_t plan;       /* the tyres the stop changes, a bit a wheel (LF RF LR RR), 0..15 */
    uint8_t stopgo;     /* 0..1: a stop/go penalty served alone (the lollipop man only) */
    float call, app;    /* the crew's call (the lane's entry for its stall), the car's approach (within 30 m of it) */
    float t0, until;    /* the service's start and release */
    float up[4], down[4]; /* each wheel's jacks up and down; down <= up: its tyre not changed */
    float flow_t0, flow_end; /* the fuel's flow; flow_end <= flow_t0: none */
} NetStop;
typedef struct NetStatus {
    uint8_t status;     /* 0 running, 1 finished, 2 retired, 3 disqualified */
    uint8_t why;        /* the retirement's reason, 0..15 */
    uint16_t laps;      /* 0..9999 */
    float finish_t;     /* 0..1e7 s */
} NetStatus;
typedef struct NetPenalty {
    uint8_t add;        /* 1 given, 0 taken off */
    uint8_t type;       /* 0 stop/go, 1 drive-through, 2 longest line; taken off: 3 all of them */
    uint8_t secs;       /* a stop/go's seconds, 0..60 */
} NetPenalty;
typedef struct NetChat {
    uint8_t from;       /* the sender's slot or node, 255 the server */
    uint8_t to;         /* 255 everyone, else a node */
    char text[NET_CHAT_MAX + 1];
} NetChat;
/* Step 5: a client's slash command (a chat line beginning with '/') sealed under the join's channel key
   (XChaCha20-Poly1305; the additional data a tag, the connection's token and the count): /admin's password
   (spec_multijoueur 5.1) and the administrators' commands never travel in clear; a command in clear is refused. */
typedef struct NetSeal {
    uint32_t count;     /* the client's sealed commands' number: 1.., each above the last one taken (a replay refused) */
    uint8_t nonce[24], mac[16];
    uint8_t size;       /* the line's bytes, 1..NET_CHAT_MAX */
    uint8_t data[NET_CHAT_MAX];
} NetSeal;
typedef struct NetClock {
    uint8_t answer;     /* 0 the question, 1 the answer */
    uint32_t seq;
    double t_client;    /* the asker's real clock, s */
    double t_server;    /* the server's session clock (answer), s */
} NetClock;
/* The files a client lacks (docs/MULTIPLAYER.md step 3, netdl.h; the game's rule: spec_multijoueur 14). Every field
   bounded here; the paths' rules (folders, types, names) and the sizes' limits are netdl_path_check's and
   netdl_type_limit's, applied by the client to every entry. */
#define NET_DL_ITEMS 64       /* the session's items (the last index: the server's replay) */
#define NET_DL_OFFER_PART 12  /* items in one OFFER */
#define NET_DL_FILES 4096     /* files of one item */
#define NET_DL_PATH 160       /* a file's path relative to the game's folder */
#define NET_DL_NAME 63        /* an item's name (its key file's) */
#define NET_DL_ENTRIES 5      /* manifest entries in one MANIFEST */
#define NET_DL_TEXT 159       /* an item's credit and source */
#define NET_DL_LIST 480       /* files asked in one GET */
#define NET_DL_LIST_PARTS 255 /* a GET's parts at most */
#define NET_DL_ARCS 16        /* the archives an offer names */
#define NET_DL_RANGES 120     /* runs of an archive's pieces asked in one GET */
#define NET_DL_PIECES (1u << 20) /* an archive's pieces (netarc.h NET_ARC_PIECES) */
#define NET_DL_MAX_BYTES 4294967295ull /* a file, an item: the port's zip (32-bit offsets) */
#define NET_DL_ARC_MAX (1ull << 40)     /* an archive sent whole (zip64) */
/* Protocol 22: an archive's directory sent (NET_GET_DIR), its members at most (netzip.h NET_ZIP_MEMBERS); the parts of
   the members a client asks of the archives not sent whole (MEMBERS), each an item of its own numbered from
   NET_DL_CHUNK0 (after the items and the archives: an FDATA's item tells them apart), NET_DL_FILES members and
   NET_DL_CHUNK_BYTES of content each (its hashing on the server stays within a few seconds of frames). */
#define NET_DL_DIR_MAX (64u << 20)
#define NET_DL_MEMBERS 1000000
#define NET_DL_CHUNKS 128
#define NET_DL_CHUNK_BYTES (256ull << 20)
#define NET_DL_CHUNK0 (NET_DL_ITEMS + NET_DL_ARCS)
#define NET_DL_IDS (NET_DL_CHUNK0 + NET_DL_CHUNKS)
enum { NET_FL_OFFER = 1, NET_FL_WANT = 2, NET_FL_MANIFEST = 3, NET_FL_CREDIT = 4, NET_FL_GET = 5, NET_FL_STOP = 6, NET_FL_NO = 7,
       NET_FL_ARCHIVE = 8, NET_FL_MEMBERS = 9, NET_FL_KINDS };
enum { NET_GET_FILES = 0, NET_GET_PIECES = 1, NET_GET_MAP = 2, NET_GET_DIR = 3 };
typedef struct NetDlRange {
    uint32_t first, count;
} NetDlRange;
enum { NET_DL_RFM = 1, NET_DL_TRACK = 2, NET_DL_VEHICLE = 3, NET_DL_REPLAY = 4 };
typedef struct NetDlItem {
    uint8_t kind;       /* NET_DL_* */
    char name[NET_DL_NAME + 1];
    uint16_t files;     /* 0..NET_DL_FILES */
    uint64_t bytes;     /* 0..NET_DL_MAX_BYTES */
} NetDlItem;
/* How a downloaded file's bytes travel (netwire.h): its own, or deflated. A manifest's entry is taken only when its
   sizes may be such a file's: stored, the same count each way; deflated, at least one compressed byte, the content at
   most deflate's own largest ratio (NET_WIRE_RATIO bytes from one: 258 bytes from a 2-bit code) of the compressed bytes
   (more is a trapped archive), and the compressed bytes at most the content's and a 1/256 more (deflate's stored
   blocks). 1 taken. */
enum { NET_WIRE_STORED = 0, NET_WIRE_DEFLATE = 8 };
#define NET_WIRE_RATIO 1032u
int net_dl_sizes_ok(int wire, uint64_t size, uint64_t wsize);
typedef struct NetDlEntry {
    char path[NET_DL_PATH + 1];
    uint64_t size;      /* the content's bytes, 0..NET_DL_MAX_BYTES */
    uint8_t sha[32];    /* the content's SHA-256 */
    uint8_t wire;       /* how its bytes travel: NET_WIRE_STORED its own, NET_WIRE_DEFLATE a zip member's deflated bytes as
                           the server's archive holds them (netwire.h); net_dl_sizes_ok */
    uint64_t wsize;     /* the bytes on the way, 0..NET_DL_MAX_BYTES */
    uint32_t crc;       /* the content's CRC-32 (the client's zip member's) */
} NetDlEntry;
typedef struct NetFiles {
    uint8_t kind;       /* NET_FL_* */
    uint8_t item;       /* CREDIT, MANIFEST, GET, STOP, NO: an item 0..NET_DL_ITEMS-1 or (protocol 22) a part of an archive's
                           members NET_DL_CHUNK0..NET_DL_IDS-1 (MEMBERS: that part) */
    /* OFFER: items first..first+count-1 of total (count 0..NET_DL_OFFER_PART, total 0..NET_DL_ITEMS-1), and the archives
       that hold them (arcs, 0..NET_DL_ARCS: as many ARCHIVE follow); WANT: count item indices (1..NET_DL_ITEMS); MANIFEST:
       count entries (1..NET_DL_ENTRIES) from file_first. */
    uint8_t first, total, count, arcs;
    NetDlItem items[NET_DL_OFFER_PART];
    uint8_t want[NET_DL_ITEMS];
    uint16_t file_first;
    NetDlEntry e[NET_DL_ENTRIES];
    /* CREDIT: the item's kind, name and file count, its authors and source from its own files. */
    uint8_t item_kind;
    char name[NET_DL_NAME + 1];
    uint16_t total_files; /* 1..NET_DL_FILES */
    char authors[NET_DL_TEXT + 1], source[NET_DL_TEXT + 1];
    /* CREDIT (protocol 21): the item's files of a type the port reads that the server cannot send (0..NET_DL_FILES), the
       first one and why */
    uint16_t held;
    char held_text[NET_DL_TEXT + 1];
    /* GET: the files of an item the client asks, in their order, as one stream of the downloads' flow (netflow.h): part
       `part` (0..parts-1) of `parts` (1..NET_DL_LIST_PARTS) of the list, list_n (1..NET_DL_LIST) indices of the
       manifest in this part; the stream's number (the client's, new for each list), the first file's first byte (a file
       begun before), the client's ceiling of the stream's rate (B/s, 0 none). STOP: the client ends that stream. NO: the
       file and the reason (1 not served, 2 not in the manifest, 3 not readable). */
    uint16_t stream;
    uint8_t part, parts;
    uint8_t mode;         /* GET: NET_GET_FILES an item's files (list), NET_GET_PIECES an archive's pieces (ranges), NET_GET_MAP
                             its map (one range {0, 1}), NET_GET_DIR (protocol 22) its directory's bytes (one range {0,
                             1}); an archive's GET names it by `item` (0..NET_DL_ARCS-1) */
    uint16_t list_n;
    uint16_t list[NET_DL_LIST];
    uint16_t range_n;     /* 1..NET_DL_RANGES */
    NetDlRange ranges[NET_DL_RANGES]; /* MEMBERS: runs of the members' places in the archive's directory (0..NET_DL_MEMBERS-1) */
    /* MEMBERS (protocol 22, client to server): the members of the archive arc (0..NET_DL_ARCS-1, not sent whole) the client
       asks as the part `item`, by their places in its directory, part `part` of `parts` of the list (NET_DL_FILES members
       in all at most); the server answers with that part's CREDIT and MANIFEST as an item's */
    uint8_t arc;
    uint32_t rate;
    /* ARCHIVE: an archive of the server's Mods folder that holds offered items (`item`: its index, 0..NET_DL_ARCS-1): its
       file name (name), its size (1..NET_DL_ARC_MAX), its SHA-256, its directory's (from the directory to the end), its
       map's and its pieces' count (netarc.h), its members, the offered items it holds (amask, bit i: item i); whole: 1 it
       is sent whole, 0 its items' files go one by one (source: why; protocol 21: its size and its directory's SHA-256
       still given when the server could read its directory, 0 else). */
    uint64_t asize, amask, members;
    uint8_t asha[32], cdsha[32], mapsha[32];
    uint32_t pieces;
    uint8_t whole;
    uint32_t dirlen;    /* ARCHIVE (protocol 22), not sent whole: its directory's bytes (to the file's end) a client may ask,
                           0..NET_DL_DIR_MAX (0: not offered) */
    uint16_t file;      /* NO: 0..NET_DL_FILES-1 */
    uint64_t offset;    /* GET: the first file's first byte, 0..NET_DL_MAX_BYTES */
    uint8_t why;        /* 1..3 */
} NetFiles;

/* The downloads' flow (docs/MULTIPLAYER.md, "The downloads' speed"; netflow.h): bare datagrams of the connection
   (its token, none of the reliable layer's numbers). FDATA: a segment of a stream, the file's bytes it carries (the
   bytes as they travel: the file's own, or its zip member's compressed bytes); FACK: the receiver's acknowledgement,
   sent once a frame while segments come. */
#define NET_FD_CHUNK 1152     /* a segment's bytes: 24 + 21 + 1152 = 1197 <= NET_MTU */
#define NET_FLOW_RING 8192    /* segments one stream may have past the receiver's next expected one (each side's ring:
                                 9.4 MB; 300 MB/s at a round trip of 30 ms) */
#define NET_FACK_RANGES 180   /* runs of segments received past the next expected one, in one FACK (1097 bytes) */
enum { NET_FACK_RACING = 1 };
typedef struct NetFdata {
    uint16_t stream;
    uint32_t seq;       /* the segment's number in its stream, from 0 */
    uint32_t stamp;     /* the sender's clock at this sending, ms (echoed by FACK: the round trip) */
    uint8_t item;       /* 0..NET_DL_ITEMS-1 an item's file, NET_DL_ITEMS + a an archive's piece (or its map, its directory),
                           NET_DL_CHUNK0.. (protocol 22) a file of a part of an archive's members */
    uint32_t file;      /* the file's index in its manifest, or the piece's in its archive: 0..NET_DL_PIECES-1 */
    uint32_t offset;    /* the segment's first byte in the file's (or the piece's) bytes as they travel; offset + len <=
                           NET_DL_MAX_BYTES */
    uint16_t len;       /* 1..NET_FD_CHUNK */
    uint8_t data[NET_FD_CHUNK];
} NetFdata;
typedef struct NetFack {
    uint16_t stream;
    uint32_t cum;       /* every segment before it received */
    uint16_t window;    /* segments the receiver takes from cum on: 1..NET_FLOW_RING */
    uint8_t flags;      /* NET_FACK_RACING: the receiver drives in a session (the stream stays discreet) */
    uint32_t echo;      /* the stamp of the newest segment received */
    uint16_t hold;      /* ms between that segment's arrival and this acknowledgement, 0..60000 */
    uint16_t nranges;   /* 0..NET_FACK_RANGES */
    struct {
        uint32_t start; /* the run's first segment: cum + 1 + start (0..NET_FLOW_RING - 2) */
        uint16_t len;   /* its segments, 1..NET_FLOW_RING - 1 - start */
    } ranges[NET_FACK_RANGES]; /* in order, apart: the segments received after cum (SACK's blocks, RFC 2018) */
} NetFack;

/* A setup file (docs/MULTIPLAYER.md, step 3; spec_multijoueur 6.3): the game's garage setup as the port's .svm text,
   in parts of at most NET_SVM_PART bytes, each a reliable message (the layer keeps their order). what 1: a player's
   setup sent by the vote page's Setup (class 5 subtype 38: to the server, relayed to its target), 2: the server's fixed
   setup for the car of the node it goes to (class 5 subtype 39). The text itself is read by netsvm_check (netsvm.h)
   once whole; this reader checks only the parts' framing. */
#define NET_SVM_PART 1024   /* a part's bytes */
#define NET_SVM_MAX 8192    /* a setup's bytes (the game's .svm of 105 settings, its gears and notes: 4 KiB at most) */
#define NET_SVM_PARTS (NET_SVM_MAX / NET_SVM_PART)
enum { NET_SVM_SENT = 1, NET_SVM_FIXED = 2 };
typedef struct NetSvm {
    uint8_t what;       /* NET_SVM_SENT or NET_SVM_FIXED */
    uint8_t from;       /* the sender's slot (0..104), 255 the server */
    uint8_t to;         /* the target's slot (0..104), 255 everyone */
    uint16_t serial;    /* the sender's setup number: the parts of one setup share it */
    uint8_t part, parts;/* 0..parts-1, 1..NET_SVM_PARTS */
    uint16_t total;     /* the whole text's bytes, 1..NET_SVM_MAX; parts = ceil(total / NET_SVM_PART) */
    uint16_t len;       /* this part's bytes: NET_SVM_PART, the last one's the rest */
    uint8_t sha[32];    /* the whole text's SHA-256, the same in every part (a setup changed on the way is refused) */
    uint8_t data[NET_SVM_PART]; /* bytes at part x NET_SVM_PART of the text; no NUL */
} NetSvm;

/* The re-simulation (docs/MULTIPLAYER.md, "Cheating: the re-simulation"; netreplay.h): the server asks a client for a
   span of its driving, past, on the session's clock (t1 - t0 from 0.5 to 10 s); the client answers with its window
   (netrpwin.h, deflated) in parts of at most NET_RP_PART bytes, each a reliable message, or with a refusal (status:
   netreplay.h's NETREPLAY_*, no part). The window itself is read by rpw_read (netrpwin.h) once inflated, within RPW_RAW_MAX. */
#define NET_RP_PART 1024
#define NET_RP_MAX (192 * 1024)
#define NET_RP_REASONS 10 /* the refusals' statuses: 1 .. NET_RP_REASONS */
typedef struct NetRpAsk {
    uint16_t serial;    /* the server's ask number for this client */
    uint32_t t0_ms, t1_ms; /* the span (session clock, ms) */
} NetRpAsk;
typedef struct NetRpWin {
    uint16_t serial;    /* the ask's */
    uint8_t status;     /* 0 a part of the window; else the refusal's reason (then no part) */
    uint16_t part, parts; /* 0..parts-1, 1..NET_RP_MAX / NET_RP_PART */
    uint32_t total;     /* the deflated window's bytes, 1..NET_RP_MAX; parts = ceil(total / NET_RP_PART) */
    uint16_t len;       /* this part's bytes: NET_RP_PART, the last one's the rest */
    uint8_t data[NET_RP_PART];
} NetRpWin;

/* Protocol 19, the cars in use (docs/MULTIPLAYER.md, "The cars in use"): a server with Unique Vehicle Check (spec_multijoueur
   13.5) says the cars its slots hold (the check's own list: every car of the session, the AI's too), each with its VEH
   file's name and its driver's, in parts of at most NET_USED_PART cars sharing one serial: bare on its query port, with
   the list's nonce, to a query that asks for them; reliable in the session (nonce 0), at a client's acceptance and at
   each change. A car held for its departed driver (~MP Car Hold) carries a tag of his player key, so that he knows it for
   his own (net.c used_tag). */
#define NET_USED_PART 16
#define NET_USED_MAX NET_SLOTS
#define NET_USED_PARTS ((NET_USED_MAX + NET_USED_PART - 1) / NET_USED_PART)
typedef struct NetUsedCar {
    uint8_t slot;                 /* 0..104 */
    uint8_t held;                 /* 0..1: held for its departed driver (~MP Car Hold) */
    uint8_t tag[8];               /* a held car's: its driver's player key's tag (zeros: none, or not held) */
    char veh[NET_VEH_MAX + 1];    /* the VEH file's name, never empty */
    char name[NET_NAME_MAX + 1];  /* its driver's */
} NetUsedCar;
typedef struct NetUsed {
    uint32_t nonce;               /* the list's query's (bare), 0 in the session */
    uint8_t sid[8];               /* the server's identifier (its information's) */
    uint16_t serial;              /* the list's number: the parts of one list share it */
    uint8_t part, parts;          /* 0..parts-1; parts = ceil(total / NET_USED_PART), 1 when total is 0 */
    uint8_t total;                /* the cars in use, 0..NET_USED_MAX */
    uint8_t count;                /* this part's: NET_USED_PART, the last part's the rest (0 when total is 0) */
    NetUsedCar car[NET_USED_PART];
} NetUsed;

typedef struct NetBye {
    uint8_t reason;     /* 0 left, 1 booted, 2 the server closed, 3 timed out, 4 not receiving updates, 5 mismatch, 6 the
                           server moves to its backup (step 5: its announcement follows), 7 the dedicated server loads its
                           next circuit (protocol 14: its clients join it again), 8 the server goes back to the first
                           server (protocol 16, the two machines' return: its clients join the address below) */
    char text[NET_TEXT_MAX + 1];
    uint8_t v6;         /* 8: the first server's address (its family, its 16 bytes, its port 1..65535) */
    uint8_t ip[16];
    uint16_t port;
} NetBye;

/* The server's migration (step 5, docs/MULTIPLAYER.md "Multiplayer: the server that moves and the driver who comes
   back"; the port's: the game's server closes with its host, spec_multijoueur 8.8.1). The kinds:
   BACKUP   server -> its chosen backup (reliable): be my backup for this epoch;
   BKEY     backup -> server (bare, each 2 s): its own Ed25519 key for the epoch, the clients it hears;
   NAME     server -> every client (reliable): the backup's slot and key for the epoch, signed with the session's key;
   STATE    server -> backup (bare, each second): records of the server's state (NetMRec) sealed under their channel's key;
   GO       server -> backup (reliable): the host leaves on purpose, take the server now;
   ASK      backup -> clients (bare): the server is silent here, is it there? (each 2 s too: the backup's reach);
   TELL     client -> backup (bare): how long the server has been silent here, ms;
   ANNOUNCE new server -> clients (bare, repeated): the server is here now, signed with the backup's key of NAME;
   HERE     client -> new server (bare): the client follows;
   PROBE    a server a lone backup took over -> the first server's address (bare, each 2 s; protocol 16): is the session
            still open there? (the session, the epoch of the take-over, a nonce; 64 zero bytes, so that the answer is
            never bigger than the question);
   HOME     the first server -> that server (bare): it is, the nonce signed with the session's key (net_mg_signed). */
enum { NET_MG_BACKUP = 1, NET_MG_BKEY = 2, NET_MG_NAME = 3, NET_MG_STATE = 4, NET_MG_GO = 5, NET_MG_ASK = 6, NET_MG_TELL = 7,
       NET_MG_ANNOUNCE = 8, NET_MG_HERE = 9, NET_MG_PROBE = 10, NET_MG_HOME = 11, NET_MG_KINDS };
#define NET_MG_SEALED 1024  /* a STATE's sealed bytes at most */
typedef struct NetMigrate {
    uint8_t kind;          /* NET_MG_* */
    uint16_t epoch;        /* the designation's number, 1..65535 */
    uint8_t slot;          /* NAME, ANNOUNCE: the backup's slot, 0..103, or 255 (a spectator) */
    uint8_t reach;         /* BKEY: clients heard, 0..104 */
    uint16_t silent_ms;    /* TELL */
    uint8_t sid[8];        /* NAME, ANNOUNCE, PROBE, HOME: the session's identifier */
    uint8_t key[32];       /* BKEY, NAME: the backup's Ed25519 public key for the epoch */
    uint8_t sig[64];       /* NAME, HOME: the session's key's signature (net_mg_signed); ANNOUNCE: the backup's key's;
                              PROBE: zeros */
    double clock;          /* ANNOUNCE: the session's clock at the move, -1..1e7 s */
    uint8_t nonce[24], mac[16]; /* STATE (PROBE, HOME: the nonce) */
    uint16_t size;         /* STATE: 1..NET_MG_SEALED */
    uint8_t data[NET_MG_SEALED];
} NetMigrate;
/* The bytes a NAME's, an ANNOUNCE's and a HOME's signatures cover (a tag, the kind, the session, the epoch, the slot,
   the key, the clock or the nonce): their count (at most 96). */
int net_mg_signed(const NetMigrate *m, uint8_t out[96]);
/* The bytes a JOIN's key signature (retake 0) and a reconnection proof (retake 1) cover (a tag, the cookie, the client's
   nonce, its X25519 key and the slot asked): their count (at most 128). */
int net_join_signed(const NetJoin *j, int retake, uint8_t out[128]);

/* A record of the server's state for its backup (NET_MG_STATE, opened). */
enum { NET_MR_PEER = 1, NET_MR_CAR = 2, NET_MR_SLOT = 3, NET_MR_GONE = 4, NET_MR_OPTS = 5, NET_MR_SERVER = 6, NET_MR_ADMKEY = 7,
       NET_MR_KINDS };
#define NET_MR_OPTS_MAX 96
typedef struct NetMRec {
    uint8_t type;           /* NET_MR_* */
    uint8_t slot;           /* PEER: 0..103 or 255 (none); CAR, SLOT: 0..104 */
    /* PEER: a client's connection (its token, node, address as the server has it), its driver, its rights */
    uint32_t token;         /* never 0 */
    uint8_t node, v6, ip[16];
    uint16_t port;
    char name[NET_NAME_MAX + 1]; /* PEER, GONE */
    uint16_t uid, hz;            /* PEER, GONE (uid); hz NET_HZ_MIN..NET_HZ_MAX */
    uint8_t nation, platform, spectator, admin, ride; /* admin 0..2, ride 0..104 or 255 */
    /* PEER, SLOT: the driver's reconnection secret and public key (zeros none); SLOT: the AI's hold left (0 none), s */
    uint8_t secret[16], pkey[32];
    /* PEER: the client's channel key with the backup once it is the server (one way from the client's channel with this
       server and the epoch, net.c's mg_chan_next: the channel itself never leaves the server) */
    uint8_t chan[32];
    float held;             /* 0..86400 */
    /* CAR: a car the server's AI drives (its own field cars, a held one): its inner state, gear and scoring */
    uint8_t inner[NET_INNER_BYTES];
    int8_t gear;            /* -1..40 */
    uint16_t laps;          /* CAR, GONE: 0..9999 */
    uint8_t lap_open, s1;   /* 0..1, 0..3 */
    float lap_start, split[2], best, last; /* -1 or 0..1e7; 0..1e6 */
    /* GONE: a driver who left (spec_multijoueur 8.8) */
    char veh[NET_VEH_MAX + 1];
    uint8_t upgrade[8];
    /* OPTS: the server's Multiplayer.ini values in net.c's table order */
    uint8_t count;          /* 1..NET_MR_OPTS_MAX */
    float opt[NET_MR_OPTS_MAX]; /* finite */
    /* SERVER: its join password's Argon2id salt and key (pw_on 0..1), its two admin passwords, how long its AI holds a
       departed driver's car (s, 0..3600) */
    uint8_t pw_on, pw_salt[16], pw_key[32];
    char admin_pw[NET_TEXT_MAX + 1], super_pw[NET_TEXT_MAX + 1];
    uint16_t hold;
    /* ADMKEY: an administrator by his player key (admin 1 regular, 2 super; pkey the key; name his name), the server's
       admin_keys.txt */
} NetMRec;
/* One record at byte at of an opened STATE: the next record's offset, -1 refused (the whole STATE is then refused). */
int net_read_mrec(const uint8_t *p, int n, int at, NetMRec *o);
/* The record's bytes, 0 when they do not fit cap. */
int net_write_mrec(uint8_t *p, int cap, const NetMRec *m);

/* Readers: 1 when the payload is valid and filled entirely, 0 refused. Writers: the bytes written, 0 when it does not
   fit cap. */
int net_read_query(const uint8_t *p, int n, NetQuery *o);
int net_read_info(const uint8_t *p, int n, NetInfo *o);
/* The head of another protocol's INFO (the server list: a server of another version listed by its own name): the
   fields every version since the first writes first, in the same order (the nonce, the name, the series, the circuit,
   the build, the network identity, the session's port, the session, its phase, the players); the rest of o left 0. 1
   when that head reads, whatever follows it. */
int net_read_info_head(const uint8_t *p, int n, NetInfo *o);
int net_read_hello(const uint8_t *p, int n, NetHello *o);
int net_read_challenge(const uint8_t *p, int n, NetChallenge *o);
int net_read_refuse(const uint8_t *p, int n, NetRefuse *o);
int net_read_join(const uint8_t *p, int n, NetJoin *o);
int net_read_session(const uint8_t *p, int n, NetSession *o);
int net_read_ready(const uint8_t *p, int n, NetReady *o);
int net_read_verify(const uint8_t *p, int n, NetVerify *o);
int net_read_check(const uint8_t *p, int n, NetCheck *o);
int net_read_vehicle(const uint8_t *p, int n, NetVehicle *o);
int net_read_cars(const uint8_t *p, int n, NetCars *o);
int net_read_event(const uint8_t *p, int n, NetEvent *o);
int net_read_chat(const uint8_t *p, int n, NetChat *o);
int net_read_seal(const uint8_t *p, int n, NetSeal *o);
int net_read_clock(const uint8_t *p, int n, NetClock *o);
int net_read_bye(const uint8_t *p, int n, NetBye *o);
int net_read_files(const uint8_t *p, int n, NetFiles *o);
int net_read_nat(const uint8_t *p, int n, NetNat *o);
int net_read_svm(const uint8_t *p, int n, NetSvm *o);
int net_read_fdata(const uint8_t *p, int n, NetFdata *o);
int net_read_fack(const uint8_t *p, int n, NetFack *o);
int net_read_migrate(const uint8_t *p, int n, NetMigrate *o);
int net_read_rpask(const uint8_t *p, int n, NetRpAsk *o);
int net_read_rpwin(const uint8_t *p, int n, NetRpWin *o);
int net_read_used(const uint8_t *p, int n, NetUsed *o);
/* An event's payload by its kind. */
int net_read_crossing(const NetEvent *e, NetCrossing *o);
int net_read_session_ev(const NetEvent *e, NetSessionEv *o);
int net_read_standings(const NetEvent *e, NetStandings *o);
int net_read_grid(const NetEvent *e, NetStandings *o);
int net_read_control(const NetEvent *e, NetControl *o);
int net_read_status(const NetEvent *e, NetStatus *o);
int net_read_penalty(const NetEvent *e, NetPenalty *o);
int net_read_laps(const NetEvent *e, int *delta);
/* /setmass's mass: kg 0..255 (spec_multijoueur 4.3). */
int net_read_mass(const NetEvent *e, int *kg);
int net_read_ride(const NetEvent *e, NetRide *o);
int net_read_swap(const NetEvent *e, NetSwap *o);
int net_read_setup(const NetEvent *e, NetSetup *o);
int net_read_weather(const NetEvent *e, NetWeather *o);
int net_read_fx(const NetEvent *e, NetFx *o);
int net_read_stop(const NetEvent *e, NetStop *o);
int net_read_damage(const NetEvent *e, NetDamage *o);

int net_write_query(uint8_t *p, int cap, const NetQuery *m);
int net_write_info(uint8_t *p, int cap, const NetInfo *m);
int net_write_hello(uint8_t *p, int cap, const NetHello *m);
int net_write_challenge(uint8_t *p, int cap, const NetChallenge *m);
int net_write_refuse(uint8_t *p, int cap, const NetRefuse *m);
int net_write_join(uint8_t *p, int cap, const NetJoin *m);
int net_write_session(uint8_t *p, int cap, const NetSession *m);
int net_write_ready(uint8_t *p, int cap, const NetReady *m);
int net_write_verify(uint8_t *p, int cap, const NetVerify *m);
int net_write_check(uint8_t *p, int cap, const NetCheck *m);
int net_write_vehicle(uint8_t *p, int cap, const NetVehicle *m);
int net_write_cars(uint8_t *p, int cap, const NetCars *m);
int net_write_event(uint8_t *p, int cap, const NetEvent *m);
int net_write_chat(uint8_t *p, int cap, const NetChat *m);
int net_write_seal(uint8_t *p, int cap, const NetSeal *m);
int net_write_clock(uint8_t *p, int cap, const NetClock *m);
int net_write_bye(uint8_t *p, int cap, const NetBye *m);
int net_write_files(uint8_t *p, int cap, const NetFiles *m);
int net_write_nat(uint8_t *p, int cap, const NetNat *m);
int net_write_svm(uint8_t *p, int cap, const NetSvm *m);
int net_write_fdata(uint8_t *p, int cap, const NetFdata *m);
int net_write_fack(uint8_t *p, int cap, const NetFack *m);
int net_write_migrate(uint8_t *p, int cap, const NetMigrate *m);
int net_write_rpask(uint8_t *p, int cap, const NetRpAsk *m);
int net_write_rpwin(uint8_t *p, int cap, const NetRpWin *m);
int net_write_used(uint8_t *p, int cap, const NetUsed *m);
void net_make_crossing(NetEvent *e, const NetCrossing *c);
void net_make_session_ev(NetEvent *e, const NetSessionEv *s);
void net_make_standings(NetEvent *e, const NetStandings *s);
void net_make_grid(NetEvent *e, const NetStandings *s);
void net_make_control(NetEvent *e, const NetControl *c);
void net_make_status(NetEvent *e, const NetStatus *s);
void net_make_penalty(NetEvent *e, const NetPenalty *p);
void net_make_laps(NetEvent *e, int delta);
void net_make_mass(NetEvent *e, int kg);
void net_make_ride(NetEvent *e, const NetRide *r);
void net_make_swap(NetEvent *e, const NetSwap *w);
void net_make_setup(NetEvent *e, const NetSetup *s);
void net_make_weather(NetEvent *e, const NetWeather *w);
void net_make_fx(NetEvent *e, const NetFx *f);
void net_make_stop(NetEvent *e, const NetStop *s);
void net_make_damage(NetEvent *e, const NetDamage *d);

/* A favourite server of the profile's bookmarks.xml (spec_multijoueur 1.3: name, address, port, password, comment; the
   port keeps no password). The reader takes the file's bytes and its count (at most 64 KiB) and fills at most cap
   favourites: each needs a name, an address and a port within 1..65535; a text longer than its field is cut, a text with
   a control character leaves its favourite out. */
typedef struct NetBookmark {
    char name[NET_GAME_MAX + 1];
    char ip[64];
    char comment[96];
    int port;
} NetBookmark;
int net_read_bookmarks(const char *text, int n, NetBookmark *out, int cap);

/* A text from the network or for it: at most max bytes, no control character (below 32, 127); 1 valid. Text received is
   shown as text only (no format string, no markup). */
int net_text_ok(const char *s, int max);
/* The game's compact car state's floats (position, angles) finite and within the track's bounds. */
int net_car_bytes_ok(const uint8_t *d);
