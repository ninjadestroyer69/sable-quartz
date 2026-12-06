# Multiplayer: the port's plan

The port's multiplayer is being built: step 4 (the Internet list by BitTorrent's DHT alone, the routers' ports, hole
punching through a port node: "Step 4: what is built", and its rest: "Step 4: the rest"; then the connection without
setting anything: the rendezvous through the DHT, IPv6 and Windows' firewall: "Step 4: the rendezvous", "Step 4: IPv6",
"Step 4: Windows' firewall") is done since 1 December 2026; step 3 (the passwords and the downloads, "Step 3: what is built"; the setups sent and fixed and the server's replay, "Step 3: the rest") is done since 1 December 2026; step 2 (a race weekend between PCs through the port's protocol, its pages on the
PC, the session and race control under the server, the garages, the contacts, the safety car and the weather of the
server, the passengers and the driver swaps) is done since 1 December 2026, below ("Step 2: what is built", "Step 2:
the session under the server", "Step 2: the end", "Step 2: the rest", "Step 2: the last points" and "Step 2: the
inventory"); the Vita's pages still answer with a message. This document is the plan to build it,
step by step. What
the real game does is in [`docs/specs/spec_multijoueur.md`](specs/spec_multijoueur.md) (cited below as
`spec_multijoueur` §N); this plan invents nothing about the game and refers to it. What the port adds or changes is a
**port choice**, named and reasoned here, and, when its code comes, a line of `game/port.h` (`~Name`).

The plan follows the decisions the project's author took between 25 November and 1 December 2026 (below). Each step
lists what is built, the game's rule it follows, the port's choices, the libraries considered, the protocol's shape,
the security model, how it is tried, what the author needs to provide, and the questions that are his to answer.

| Step | What | State |
|---|---|---|
| 1 | The game's rule (`spec_multijoueur`) and this plan | done (1 December 2026) |
| 2 | A race on the LAN and by direct IP: two `rfpc` on one PC, then two PCs; the cars as in the game (each driver's machine its car, the server the session); the game's menus; chat; the upgrade codes | done on 1 December 2026 in five parts (below, "Step 2: what is built", "Step 2: the session under the server", "Step 2: the end", "Step 2: the rest" and "Step 2: the last points"); its inventory, nothing of step 2 left: "Step 2: the inventory"; the trial on two PCs is the author's tester's |
| 3 | Missing mods downloaded when joining; passwords | done on 1 December 2026 ("Step 3: what is built", "Step 3: the rest", "Step 3: the inventory"); the trial on two PCs is the author's tester's |
| 4 | The Internet list by the BitTorrent DHT alone, and getting through home routers without any service | done on 1 December 2026 ("Step 4: what is built", "Step 4: the rest", "Step 4: the inventory"); the same day the connection without setting anything: the rendezvous through the DHT, IPv6 on the PC, Windows' firewall ("Step 4: the rendezvous", "Step 4: IPv6", "Step 4: Windows' firewall"); the trial between two Internet lines is the author's |
| 5 | Host migration, reconnection, a dedicated server and remote administration | done on 3 December 2026 in parts: host migration, reconnection, the administrators by a key, the commands sealed and remote administration done on 3 December 2026 ("Step 5: what is built", "Step 5: how it was tried"); the dedicated server and its votes done the same day ("Step 5: the dedicated server and its votes"), with its own profile and its page in the launcher ("Step 5: the dedicated server's page"); the cars in sync (the AI in a race only, back at the first try, no jumps, the remote cars' effects and pit crews, protocol 15) the same day ("Step 5: in sync"); a server of the dedicated program never moves, and the dedicated server as a player's server's backup dropped (the author's rule of 3 December 2026, "Step 5: no migration on a dedicated server"); the two machines' return (protocol 16, "Step 5: the two machines' return") and the host's own car at a hot swap ("Step 5: the host's own car") the same day; its inventory, nothing of step 5 left: "Step 5: the inventory"; the trial on two or three PCs is the author's tester's |
| 6 | The PS Vita and Android in the same races | open |
| Later | Cheating: plausibility checks and re-simulation by sampling; incremental mod updates; mods distributed by BitTorrent | in part: the cheating step done on 3 December 2026 on the PC, its plausibility checks ("Cheating: the plausibility checks", "Cheating: how it was tried") and its re-simulation by sampling ("Cheating: the re-simulation", "Cheating: how the re-simulation was tried", "Cheating: the inventory"), a Vita's car with step 6 ("Cheating: what remains"); incremental mod updates done on 2 December 2026 ("The downloads' speed"); BitTorrent open |

---

## The decisions this plan follows

- **The port's servers only** (25 November 2026). No compatibility with the real game's servers or its protocol: the
  port's protocol is its own, safe and versioned, and keeps the game's behaviour (rates, prediction:
  `spec_multijoueur` §10, §11).
- **The cars as in the game** (1 December 2026: "do as the game does"). Each driver's machine simulates its own car
  and sends its state; the server simulates its own car and the AI, and runs the session; exactly
  `spec_multijoueur` §12, with the game's rates, extrapolation, springs and `Collision Fade Thresh`. No rewind of the
  client's car, no full physics of every human car on the host (this replaces the host-decides-from-the-inputs model
  of 25 November).
- **Independent of any service** (1 December 2026: "the aim is to stay independent of any service"). Servers are found
  by the BitTorrent DHT alone (the port's own node of BEP 5, `game/netdht.c`, in place of Juliusz Chroboczek's library
  first named: "Libraries considered"; a key made of the port's name, its network identity and its protocol's
  version), plus the LAN, the direct IP and the favourites as in the game. No master server and no list of masters
  (this replaces the Cloudflare master and the list on GitHub of 25 November). The public bootstrap nodes of the
  BitTorrent programs are asked at a first start only, when the port's cache of nodes is empty; from then on the port
  starts from its cache (the author's answer of 1 December 2026). A server's router is asked to open its ports by a box
  of the creation page, ticked by default and kept (the same day's answer).
- **Missing mods are downloaded when joining** (25 November): opening a server means accepting that players download
  everything it runs (the creation page says so plainly; the download box shows the authors). Later, incremental
  updates (only the changed members of an archive) and distribution by BitTorrent.
- **Passwords** as in the game, never in clear (challenge-response or an encrypted channel), tries limited; a password
  server's mods download only after the password.
- **Continuity**: a host/administrator always designated; host migration to a backup chosen in advance and reachable
  (a PC preferably), taking over within one or two seconds; an administrator who does not play (`rfpc` without a window:
  `Headless=1`); administrator rights by a key, not a name; reconnection keeps the player's place, the AI driving his
  car for a time the server sets, taken back by a secret token or a key pair, never by the name alone.
- **Cross-platform**: PC, Vita, then Android in the same races; the creator ticks the platforms accepted (a filter, not
  a security); each driver's car runs on his own machine (on a Vita in its own precision), the session on the server;
  the port choices that change the simulation are imposed by the host; mods downloaded to a Vita follow its limits.
  The Vita comes after the PC.
- **The official release's network identity** (compatibility, not anti-cheat): the version and a hash of the code that
  touches the simulation and of the simulation-changing port choices (the same on PC, Vita and Android), compiled in by
  the official build only (a build from the sources says "unofficial build"); a server announces it (it is part of the
  DHT key), the official client lists and joins only the same, a server refuses another at the handshake. This is
  enough for compatibility; there is no signed "official" badge (it needed a master list).
- **Cheating** is a later step of its own: plausibility checks by the host and re-simulation of a car by sampling from
  its inputs (the simulation is deterministic), with the file hashes.
- **Security first** ("no code can be injected"): only data comes from the network, never a DLL, a plugin, an
  executable or a script; file types on an allow-list; downloads only into the port's folder (no `..`, no absolute
  path); each file's SHA-256 checked against the manifest; size quotas; the player's consent for each download (name,
  size, author, source); every reader of received or downloaded data bounded and fuzzed, with ASan/UBSan builds (the DHT,
  the protocol, MAS, GMT, DDS, TGA, WAV, INI-type files, SCN, AIW, HLSL).
- **The upgrade codes** travel in the messages (8 bytes per car, `spec_physique_inventaire` §3.6): the port carries
  them.

---

## What the port keeps of the game

Kept as the game does it (the PC is faithful; the Vita and Android may take lighter values as port choices):
- **who decides what** (`spec_multijoueur` §12): each driver's machine simulates its car and sends its state, its line
  crossings, its contacts and effects; the server simulates its own car and the AI and owns the session, race control,
  the slots, the votes and the checks;
- the pages and their commands (§3), `Multiplayer.ini`'s keys with their defaults and bounds (§2), the PLR's
  multiplayer keys (§1.3), `bookmarks.xml` and `friends.xml` (the friends' status has no service, §16);
- the session's flow: the server decides, ready and verify, joining a running session, the grid, race control, the
  automatic advance, what differs from single player (§8);
- the rates from the declared connection (§10.1), the client's send interval and its hold-back rule (§10.2), the
  per-client budget and the relay's order and car rates (§10.3, §10.4);
- the remote cars' clock, extrapolation, springs, late cars and remote contacts with the game's parameters (§11);
- chat, Quick Chat, the slash commands, the administrators and the votes (§4, §5), kick and ban (§5.3), spectators,
  passengers and driver swaps (§6), the dedicated server's options (§7);
- the checks' policy (`Report Mismatches`, `Mismatch Response`, the vehicle and its class, `Unique Vehicle Check`) (§13),
  the timeouts (§15), the upgrade code in the vehicle record (§9.4);
- the leaving driver's laps given back on his return (§8.8), now with the port's reconnection (step 5).

Changed by the port (each a port choice, reasoned in its step):
- **The protocol** (the game's transport and messages are not reproduced, `spec_multijoueur` §16): the port's own,
  versioned, every field bounded (step 2).
- **Discovery**: the BitTorrent DHT, with the LAN, the direct IP and the favourites, replaces ISI's matchmaker, which is
  closed (step 4).
- **Checks**: SHA-256 of the files the game sums (§13.2) and the network identity replace the game's salted 16-bit
  sums and version string (step 2, step 3).
- **Downloads**: the game's allow-list and folder rule (§14) are kept and hardened: manifest, SHA-256, quotas, consent,
  fuzzed readers, password first (step 3).
- **Passwords** never in clear; administrators by a key (steps 3 and 5).
- **Continuity**: migration and AI-held reconnection, where the game drops the car (§8.8) (step 5).

---

## Rules for every step

### Where the code goes

- The common code (`game/`) holds the session, the messages, the remote cars' prediction, the pages; it reaches the
  network only through new `plat.h` functions (UDP sockets, addresses, the local network's broadcast, the clock),
  implemented in `platforms/pc` (Winsock), then the Vita and Android. No socket call in common code.
- A message's encoding and decoding are written once, in one file, with no allocation driven by the message (sizes
  bounded by constants), so that the same reader is fuzzed and shipped.
- Network work never touches the simulation from another thread: received messages are queued and applied at the
  start of a tick, as the game applies its events (`spec_replay` §10). A remote car is a car of controller type 2 (the
  game's, `spec_multijoueur` vocabulary): shown from its messages, never simulated by the receiver. The determinism
  rules (AGENTS.md, "Determinism and threads") stay true for the cars a machine simulates.

### The protocol's shape (every message)

- UDP datagrams of at most 1200 bytes (below every common MTU), little-endian, fixed-width integers.
- A header: a 4-byte magic of the port, the protocol's version (16 bits), the message type (8 bits), flags (8 bits:
  reliable, fragment), a sequence number (16 bits), an acknowledgement field (16 bits + 32-bit mask), the payload's length
  (16 bits, checked against the datagram's).
- Every field has its bounds written beside its definition (a name: at most N bytes of UTF-8, no control character; a
  slot: 0 to 104; a count: at most the room; a float: finite and within the field's range); a message out of bounds is
  dropped and counted, never partly applied.
- Unknown message types and newer versions are refused with a reason, never guessed.
- Text sent by a player (names, chat) is shown as text only: no format strings, no markup.

### The security model

| Threat | Answer |
|---|---|
| Code injection | only data crosses the network; no DLL, plugin, executable or script is ever downloaded or loaded; file types on an allow-list (step 3) |
| Path tricks | a downloaded file's path is relative, without `..`, drive, root or alternate stream, written only under the port's folder (`plat_own_root`) |
| Malformed data | every reader bounded and fuzzed (libFuzzer or AFL++, ASan/UBSan builds), in CI for the protocol, the DHT and the file readers |
| Resource exhaustion | quotas: room, messages per second per node, bytes per second, pending reliable messages, download size per file and per server |
| Spoofed address | a handshake with a nonce before any state is kept for a node; the session key binds the rest |
| Password sniffing | challenge-response over an authenticated key exchange (step 3) |
| Impersonation on return | a secret session token or a key pair (step 5), never the name |
| A car's impossible state | the game trusts each driver for his car (§12); the port's server checks each received state's plausibility (done on 3 December 2026: `netcheat.c`, `~MP Cheat Checks`, "Cheating: the plausibility checks"), and replays samples of each client's driving on its own copy of the physics (done on 3 December 2026 on the PC: `netreplay.c`, protocol 17, "Cheating: the re-simulation"); the file hashes from step 2 |
| Forks on the same network | the network identity, in the DHT key and at the handshake |

### How every step is tried

- **Two `rfpc` on one PC** (loopback): each with its own `--run` folder and its own ports, one hosting, one joining, both
  `Headless` for automatic runs, the autotest words driving them (new words per step: `host`, `join=<address>`).
- **A loss and latency simulator**: a small UDP relay between them (a tool of `tools/`, local only) with latency,
  jitter, loss, duplication and reordering; the same race replayed under each profile.
- **Comparison**: each machine logs, with the common clock (§11.1), the cars it simulates and the remote cars it shows;
  the gap between a car as its driver's machine had it and as another machine showed it is measured per profile (the
  game's extrapolation and springs, §11, decide it; nothing is tuned by eye). A machine's own cars follow the offline
  simulation exactly: the harness, the smoke run and `simlog_diff` show no change.
- **Fuzzing**: each reader gets a fuzz target and a corpus of valid messages; CI runs them for a fixed time.

---

## Libraries considered

| Library | Licence | Size (approx.) | For | Notes |
|---|---|---|---|---|
| Juliusz Chroboczek's `dht` | MIT | one C file of about 3,000 lines | step 4: the BitTorrent DHT | first named by the plan; used by Transmission; not taken (below): the port's own node, `game/netdht.c` |
| The port's own DHT node (`game/netdht.c`) | GPL-3.0 (ours) | about 1,250 lines | step 4: the BitTorrent DHT | taken (1 December 2026): BEP 5's four queries, BEP 42's identifier made from the public address, the routing table, the lookups, the tokens, the stored addresses; its reader written to the protocol's rules (a fixed table of bencoded values, nothing allocated from a message) and fuzzed as a whole node; `plat.h`'s addresses only, no socket and no `struct sockaddr` in common code (jech's library takes the system's socket structures and calls the user's `sendto`; its parser is the hand-written `memmem` kind that had out-of-bounds faults); the same code for the Vita and Android; both families since 1 December 2026 (BEP 32: one node per family on one socket, siblings) |
| ENet | MIT | about 6,000 lines of C | step 2: reliable and ordered messages over UDP | mature, small; but its own packet format and limits, and a second header to fuzz |
| The port's own reliable layer over UDP | GPL-3.0 (ours) | a few hundred lines | step 2: the same | one header, one parser, the bounds we choose; proposed (below) |
| Monocypher | CC0-1.0 or BSD-2-Clause | one C file of about 3,000 lines | steps 3 and 5: X25519 key exchange, XChaCha20-Poly1305, BLAKE2b, Argon2, Ed25519 signatures | small, portable C99, no allocation, audited (2020); proposed |
| libsodium | ISC | far larger, its own build | the same | broader and also audited; heavier to build on the Vita and Android |
| A portable SHA-256 | public domain or our own | about 200 lines | step 3: manifests | the PC already has one through Windows' BCrypt (`orf_sha256`), not available on the Vita and Android; checked against FIPS 180-4's vectors |
| miniupnpc, libnatpmp | BSD-3-Clause | small C libraries | step 4: opening a port on the player's own router (UPnP IGD, NAT-PMP / PCP) | not taken: their sockets block and are the system's (no `plat.h`, no Vita), miniupnpc's discovery multicasts to the whole LAN; the port's own `game/netgate.c` (below) |
| The port's own router client (`game/netgate.c`) | GPL-3.0 (ours) | about 900 lines | step 4: the same | taken: PCP's MAP (asked again with no preference for the public port), NAT-PMP's mapping, UPnP IGD's SSDP (sent to the gateway's own address), its description and SOAP over `plat.h`'s TCP (v2's AddAnyPortMapping, the table read back), never blocking, one step a frame; only the default gateway asked, every answer bounded and fuzzed |
| libtorrent-rasterbar | BSD-3-Clause | large C++ | later: mods by BitTorrent | only if the simple transfer of step 3 is not enough; a big attack surface |
| libFuzzer / AFL++ | Apache-2.0 (tools, not shipped) | — | every step: fuzzing | a Linux CI job with clang; zig cc for the shipped builds |

All are compatible with the project's GPL-3.0-or-later; each one added gets its notice in `licenses/` and its row in
`THIRD_PARTY_NOTICES.md` (`cmake/notices.cmake`), at a fixed version with its SHA-256, vendored like `game/third_party`.

**Taken**: the port's own reliable layer over UDP (one format, one parser to fuzz, the game's rates kept exactly),
Monocypher for the cryptography (step 3), the port's own DHT node and router client (step 4: no library added), no
BitTorrent library before the "Later" step.

---

## Step 1 — The game's rule and this plan (done)

`spec_multijoueur` (the game's multiplayer read in the executable and the player's files) and this document;
`docs/ROADMAP.md`'s "Multiplayer" items, one per step.

---

## Step 2 — A race on the LAN and by direct IP

**What is built.**
- The platform's UDP sockets in `plat.h` (PC first), the protocol's header and reliable layer, the handshake, the
  session's messages.
- The game's pages for this step (`spec_multijoueur` §3.2–3.6): the server list filled from the LAN (a search on the
  query port, `Query Port Start`) and from typed addresses (**Add server**, `MPINTERNET`), the favourites
  (`bookmarks.xml`), **CREATE** (name, password field shown but kept for step 3, message of the day), the rules page,
  `MPHOSTGRID` / `MPCLIENTGRID` and their monitors, `CLIENT TEAM SELECT`, `JOIN FAILURE PAGE`, the network settings
  (the closed services' rows hidden; the connection type and rates too since the modern network, 4 December 2026), the
  chat boxes, Quick Chat, the vote page (votes only
  with a dedicated server: step 5).
- The session's flow (§8): ready, verify, joining a running session (not in the race: "Not Ready In Time For Race"),
  the grid and **Edit Grid**, race control from the host, the automatic advance of a host (`Server Session End
  Timeout`), the leaving driver's laps given back (§8.8), what differs from single player (§8.7: no pause, no time
  acceleration, no instant replay in the car, the aids capped, `Forced Driving View`, `Must Be Stopped`, `Allow AI
  Toggle`, AI added by the host only).
- **The cars, as in the game** (§10, §11, §12):
  - a **client** simulates its own car exactly as offline and sends its compact state at the game's interval (§10.2:
    4 to 35 Hz from its upload and the host's share, with the hold-back rule), with its car's events (line crossings,
    contacts, effects, detached parts: the classes 1 to 3 the game sends, §9.1);
  - the **host** simulates its own car and every AI as offline, samples them every 0.01 s into its pool of latest
    states (§10.2), keeps each client car's latest state (newer, of another session, or 5 s older, §9.1), and relays
    to each client the other cars with the game's budget, interval, order by distance and car rates (§10.3, §10.4);
    it runs race control, the standings, the grid, the AI and the checks; it drops a client whose car sends nothing for
    300 s (§15);
  - **every machine** shows the cars it does not simulate as remote cars (controller type 2): the common clock (§11.1),
    the extrapolation with `Path Prediction` (§11.2), the springs (`Position Spring`, `Orientation Spring`, `Damping
    Multiplier`, §11.3), disappearance after `Extrapolation Time` (§11.4), contacts with them as the game makes them
    (75 % of Δv to the shown remote car, `Collision Fade Thresh`, `Remote Vehicle Collision`, §11.5); a car hit on
    another machine gets its own impulse from its own machine's contact.
- Chat, `/w`, `/ping`, the administrator's commands of §4.3 on the host, **Boot**, and the upgrade code of each car in
  its vehicle record (`spec_physique_inventaire` §3.6; `docs/ROADMAP.md`, "The upgrade codes of the multiplayer").
- The results file's network fields (§1.3).
- The network identity in the handshake (an unofficial build sees and joins only unofficial builds of the same identity).

**The game's rule it follows.** `spec_multijoueur` §2–§12 and §15, including who decides what (§12).

**The port's choices.**
- **The protocol** (above) and the network identity.
- The host's **file check** at the join: the SHA-256 of the files the game sums (§13.2: the track's GDB, the rFm, the
  vehicle's files, the terrain), compared with the client's, with the game's `Report Mismatches` / `Mismatch Response`
  policy (§13.4); refusals with the game's reasons (§3.5).
- The car's state on the wire: the game's compact state (`spec_replay` §3.1: the same quantisation as the replay's
  record) as the model, so that the port's replay and network share one encoder, as the game's do.
- No inputs travel in this step (the later cheating step adds them for re-simulation).

**The protocol's messages** (each field bounded; a draft, fixed when the step is written):

| Message | Direction | Content and bounds |
|---|---|---|
| `HELLO` | client → server | protocol version; network identity (32 bytes); platform (PC, Vita, Android); nonce (16 bytes); spectator flag |
| `CHALLENGE` / `REFUSE` | server → client | the server's nonce and its session information; or a reason (the game's: incompatible, full, closed, bad password, banned, timed out) |
| `JOIN` | client → server | the nonce answered; player name (≤ 23 bytes, the game's limit), nationality (0–164), `Unique ID` (16 bits), VEH name (≤ 31 bytes), second name (≤ 23 bytes), upgrade code (8 bytes), declared download rate (10–10000 kbit/s) |
| `SESSION` | server → client | the server information of `spec_multijoueur` §9.3 (names ≤ 19 bytes for the rFm as the game; session lengths, rules, allowed aids, collision fade, rate, room, permission bits) |
| `CHECK` | client → server | the SHA-256 of the files of §13.2 (at most one per file of the vehicle and the track; count ≤ 64) |
| `VERIFY` | server → client | the slot (0–104), each car's laps (≤ 63 as the game, or wider) and time |
| `VEHICLE` | server → all | a slot's vehicle record (as `JOIN`, plus the slot) |
| `CAR` | client → server (its own car), server → client (the other cars) | a car's state stamped with the common clock: slot (0–104), the game's compact state (positions within the track's bounds, speeds and rates within the game's quantisation ranges, the 18 parts' bits); a short form for the far cars of a relay tick (§10.4) |
| `EVENT` | client → server (its car's crossings, contacts, effects), server → all (race control, standings, the other cars' events) | the game's classes 1, 2, 3 and 5 (`spec_multijoueur` §9.1), each with its own bounded payload |
| `CHAT` | both | text ≤ 125 bytes (the game's limit), target (all or a name) |
| `CLOCK` | both | the clock's question and answer (§11.1) |
| `BYE` | both | a reason |

**Security for this step.** No file is downloaded; the readers of all these messages are fuzzed from the start; the
handshake's nonce before any per-node state; quotas per node (messages, bytes, chat lines: the game's 0.667 s for Quick
Chat); a client may only send states and events of its own slot; the LAN search answers only on the query port and only
with the public session information.

**How to try it.** Two `rfpc` on one PC (loopback), then under the loss simulator (0, 50, 150, 300 ms; 0, 2, 10 % loss);
then two PCs on the LAN; the same race with AI added by the host; the comparisons of "How every step is tried"; the
offline checks unchanged (harness, smoke).

**What the author needs.** A second PC for the LAN test (or a tester's). Nothing else.

**Questions for the author.** Answered on 1 December 2026: the port's own reliable layer (not ENet); the game's connection
types kept as they are (no faster default); Monocypher when an encryption or a challenge-response is needed (not in
this step: the password's answer below is a keyed hash, the encrypted channel comes with step 3).

### Step 2: what is built (1 December 2026)

The code: `game/net.c` (the session), `game/netproto.c` (the messages' readers and writers), `game/netrel.c` (the
reliable layer), `game/nethash.c` (SHA-256, SipHash-2-4), `game/netcar.c` (the remote cars' extrapolation and springs),
the remote cars of `game/ai.c` (`ai_set_remote`), `plat.h`'s network and its PC implementation
(`platforms/pc/src/platform/plat_pc_net.c`); the tools `tools/netfuzz/` (fuzz targets), `tools/netsim.py` (the loss
and latency simulator), `tools/netgap.py` (the gaps). The manual's section "Multiplayer (step 2)" describes each piece
and how it was tried; the PC manual's "The network (multiplayer)" the sockets, the ports and Windows' firewall.

- **The protocol as built**: the header of "The protocol's shape" with a 32-bit token after the flags (24 bytes in
  all: magic, version, type, flags, token, sequence, acknowledgement and its mask, the reliable number, the length);
  the messages of the table above, with `READY` (the client's vehicle record once its track is loaded: VEH, second
  name, upgrade code), `CARS` (up to 20 car states in one datagram, the short form 18 bytes: position, packed
  orientation, speed along the heading), `QUERY` / `INFO` (the list), the events `CROSSING`, `SESSION`, `STANDINGS`
  (read, not yet sent), `MESSAGE`, `GRID` (defined, not yet used). Each field's bounds are in `netproto.h`.
- **The handshake**: `HELLO` (identity, nonce) is answered by `CHALLENGE` with a cookie (SipHash-2-4 of the address,
  the port, the nonce and a 10 s time bucket under the server's random key): nothing is kept for an address before
  its `JOIN` brings the cookie back. `JOIN` (the driver, the declared rates, the password's answer) is answered by
  `SESSION` (the connection's random token, the server's information) or by `REFUSE` with the game's texts:
  "Incompatible game versions." (another protocol version or network identity), "The game is full.", "Current session
  closed.", "Bad password.", the ban's text (UserData's `bans.txt`, the game's score), and the client's own "Join timed
  out." after 8 s. Every later datagram carries the token. The password is never sent: its answer is two SipHash-2-4 of
  the cookie and the nonce under a key made from it (SHA-256); step 3 adds the encrypted channel and Argon2.
- **The network identity**: SHA-256 of "protocol 1", the build's tag and `RFV_NET_ID` (`cmake/build_id.cmake`: the
  SHA-256 of the files of `RFV_NET_IDENTITY`, `cmake/sources.cmake`: the simulation's code, the port's choices and the
  protocol, line ends made LF). A build from the sources is tagged "unofficial build"; the official release's build
  defines `RFV_OFFICIAL_BUILD`.
- **The cars**: as listed above (§10.2 rate and hold-back, §10.3 budget, §10.4 interval, car rates, nearest first,
  half full and half short), with the host's pool sampled at each of its frames with a step (the game: every 0.01 s).
  The remote cars are field entries of `ai.c` marked remote: no controller, no physics pass, no walk; at each 40 Hz tick
  their pose from `netcar.c` at the tick's clock (§11.2 without the AI path's bend, §11.3 exactly, §11.4), set on their
  car's state for the contacts; their line crossings are their machine's (`CROSSING` events), scored as a field car's.
  A shown car is kept at its latest state's height over the ground (the port's stand-in for the game's collision of a
  remote car with the track).
- **The clock**: §11.1's rule; a client's session clock is moved to the server's (`race_clock_shift`), so the common
  clock is the session's clock on every machine.
- **The session**: the client takes the server's series, track and session at its join, its weekend's field is the
  server's cars (`apps_net_field`); it follows the server's later changes of session (the `SESSION` event). A client
  asking for a slot during the race gets none ("Not Ready In Time For Race").
- **Chat**: lines, `/w`, `/ping`, `/set upload` / `/set download`, `/vote` ("Voting not available on non-dedicated
  servers"), `/admin` (the `Admin Password`'s check and its texts); the Quick Chat commands (one line every 0.667 s);
  the system messages "has entered the game.", "left the game.", "was removed from the game:".
- **Boot** (the monitor's Boot on a client's car: "You have been booted"), leaving, the timeouts (25 s of silence, 300 s
  without a car state: "Server is not receiving updates from client").
- **The file check**: the SHA-256 of the track's GDB, the rFm and the client's VEH compared, `Report Mismatches` and
  `Mismatch Response` applied ("<name> "<item>" mismatch..."); the vehicle the server does not have: "Server Does Not
  Recognize Vehicle"; `Unique Vehicle Check`.
- **The aids** capped by the server's thirteen `Allowed ...` levels for the session.
- **The pages**: the Connect tabs open the server list (`MPLOBBY`: the LAN search at once, the list, Refresh, Add
  server, LOAD GAME, the password page, `JOIN FAILURE PAGE`), the creation page (`MULTIPLAYER_CREATEGAME`, then the
  circuit and the rules pages; their LOAD CIRCUIT opens the server on the track loaded) and the network settings
  (`MPSETTINGS`); the host's and the client's grids show the monitor's list.

**What remained of step 2** after its first part is the next section's.

### Step 2: the session under the server (1 December 2026)

The second part (`game/net.c`, `game/race.c`'s multiplayer part, `game/netproto.c`'s new events; the game's rule read on
1 December 2026: `spec_multijoueur` §8.9, §4.3, §11.2; manual, "Multiplayer (step 2)"):

- **The protocol, version 2**: the server's information carries its weekend as its `race.c` made it (each session's kind,
  length and lap limit), its sessions' serial (a restart is a new session) and its current rules (the start type, the flag
  rules, the walkthrough, the reconnaissance, the multipliers, the failures, the time scale and start, the parc fermé,
  the fixed upgrades: `k_rule_key`); new events: `CONTROL` (race control), `GRID`, `STANDINGS` (now sent), `STATUS`,
  `PENALTY`, `LAPS`; `SESSION` with the serial and how the session began (the next one, the race again, the weekend
  again). Each reader bounded and fuzzed as before.
- **The weekend is the server's**: a client builds its weekend from the server's sessions (`race_net_sessions`) and takes
  its rules as its current values for the session (the game's CURNT copy; its own come back when it leaves); in game
  mode 5 the bare option names read the profile's MULTI values (`settings_multi`), as the game. A client follows each
  session change from its start (`race_goto_session`: the next one, Restart Race, Restart Weekend, `/restartwarmup`,
  the host's automatic advance), back at its monitor as the game sends every machine (`sub_529880`); a client without
  a slot ("Not Ready In Time For Race") asks again at the next session.
- **The race's start is the server's** (§8.9): the host's start runs on the session's clock as the game's multiplayer
  start (the presentation at the race's loading, a formation or a rolling start at 35 s, a standing start's lights
  once the clock has passed 32 s), whoever is in his car; its phase, its start's times (the formation's, the lights'
  first light and green), the caution's state, the laps added, the race's length and its local yellows go to the
  clients as `CONTROL` (at once on a change, the local yellows every 0.25 s at most); a client begins its procedure,
  ends the presentation, launches its lights and gives the green at the server's times, and runs neither the
  incidents, nor the caution's cycle, nor a skip of its own (the game's `sub_48B200` runs only where the session is
  decided). A player who gets in before the green is put on his grid slot (the game's cars are on the grid from the
  race's loading); a player at his monitor before the green does not start the race again (the server's).
- **The grid** (§8.4): the race's order as the server has it (the qualifying's, Edit Grid's) goes to the clients as
  `GRID` ("Set slot %d to place %d"), each client's car on its place; `/editgrid <place> <name>` in the warm-up or the
  race before its start; a joiner after an edit makes the server warn as the game.
- **Race control and the standings** (§8.5): the server's order of the cars (`STANDINGS`, at each change, every 0.5 s
  at most) is each client's monitor order; a car's finish status (the flag, a retirement and its reason, a
  disqualification) comes from the machine that drives it (`STATUS`), the server relaying; the results' network fields
  (`<ServerName>`, `<MOTD>`) written beside `<Dedicated>`, `<ConnectionType>`, `<Connected>` and `<UpgradeCode>`.
- **The administrator's commands** (§4.3): `/admin` with the `Admin Password` (regular, three at most) or the
  `SuperAdminPassword` (super), its status to the client and its role in the vehicle record; `/apwd`, `/editgrid`,
  `/addpenalty`, `/subpenalty`, `/changelaps`, `/throwyellow`, `/clearyellow`, `/restartwarmup`, `/racelength` (1 to
  3), `/unthrottle`, `/batch` (a file of the profile's folder, plain name only); from the host's player or a client
  administrator. `/setmass` answers that it is not in this version (the physics has no penalty mass yet).
- **The remote cars** (§11.2, §11.5): the AI path's bend in the extrapolation (`Path Prediction`: the path's velocity
  from the waypoints and the reference profile's speeds, `ai_path_at`; its change of velocity and its turn, weighed
  as the game); a contact with a remote car (the player's pass and the AI's): the impulse faded by its state's age
  (`Collision Fade Thresh`, `PhysRival.fade_cut`) and 75 % of its change of velocity given to the shown car
  (`netcar_kick`); the shown car kept
  on the track only within `Remote Vehicle Collision` of the machine's own car; a remote car sounds while it is shown
  (its engine from its machine's revs and throttle); a silent car disappears after `Extrapolation Time` and comes back
  with its next state (logged: "hidden", "shown again").
- **The pages and the players**: `CLIENT TEAM SELECT` after the join (the server's series' vehicles; its LOAD CIRCUIT
  loads the track; `NO_PLAYER_CARS_PAGE` without any); the password typed on `MULTI CLIENT PASSWORD ENTRY` answers the
  cookie (the first part kept it unused); the favourites (`bookmarks.xml`: listed on `MPLOBBY_FR_AND_BK`, one picked
  asked for its information, the vote page's Bookmark adds the server joined; the port keeps no password in it); the
  nationality's index in the join; spectators (no slot, every car and the session's messages, `Allow Spectators`,
  "Spectators Disallowed In Race", `Allow Spectator Chat`).
- **The test words** (net.h): `mpdrive`, `mpsay=K,T,TEXT`, `mpkickname=`, `mpsilent=T0,T1` besides the first part's.

**What remained of step 2** after its second part is the next section's.

### Step 2: the end (1 December 2026)

The third part (`game/net.c`, `game/ai.c`'s garages, remote safety car and contacts, `game/race.c`, `game/weather.c`,
`game/physics.c`'s owed depth; the game's rule read on 1 December 2026: `spec_multijoueur` §8.10, §9.4, §11.5; manual,
"Multiplayer (step 2)", "The end of step 2"):

- **The protocol, version 3**: each car's pit and garage spot in its vehicle record; the safety car's state in the race
  control (in the session, leading, waiting for the head of the queue, going in, parked) and its states and crossings as
  slot 104's; a new event `WEATHER` (the server's session weather: its seed, Weather mode, start, scale, the mode 4
  file's seed and the clouds' maps; then its state as the game packs it). Each reader bounded and fuzzed.
- **The garages** (§8.10): the game searches every car's garage on each machine, at the car's load and again at a race's
  start in multiplayer, and sends nothing; the machines agree only when they load the same cars in the same order. The
  port's server keeps the game's search (its player and its AI at the track's load, each joiner at its ready message,
  every car again in the slots' order at a race's start, `ai_garages_again`) and **its result travels in each car's
  vehicle record** (a port choice of the protocol, which is the port's own: every machine has the same garages, also
  for a joiner during a session, a driver who left and freed his garage, an AI car added between two joins); a record is
  sent again when a garage changes. A client takes every car's, its own included (`race_net_garage`: its car put there
  again while it waits at the monitor).
- **The contacts** (§11.5, `spec_contact` §1.2): each machine judges its own cars' contacts as before; the AI against AI
  rate no longer filters an AI car's pass against a remote car (the game filters a pair only when both cars are its AI's):
  the host's AI cars meet a client's car at every pass, as they meet the host's own. The position correction's share
  (`spec_contact` §9) now goes to the shown car (75 % of its translation, `netcar_move`), with its change of velocity. Each
  machine logs its contacts with a shown car ("net: contact: ... of this machine with ... shown here").
- **The safety car** (§8.9): on a client it is the server's (`ai_set_sc_remote`): never driven there, switched on and off
  by the race control (the game's class 3 subtypes 24 to 27), shown from its states (slot 104, first in the relay while it
  leads), its line crossings the server's; the caution's rules judge the client's own car against it and against the
  queue the client builds from the server's crossings, as off line.
- **The weather** (§9.1, class 1 subtypes 4 and 5): the server sends its session's setup at each session and to a joiner,
  and its state when it changes or 2.5 s after the last, as the game records it; a client starts its session's weather
  again with the server's seed, mode, start and scale (the port's Variable weather, its storms and the port's dynamic sky
  are drawn from the seed: the same sky and the same rain at the same weather time on both machines), draws the mode 4
  file again from the server's seed, takes the server's clouds' maps, then the server's state (clouds, rain, both
  wetnesses, air, track, the parc ferme's flag), its own update going on from it.

**What remained of step 2** after its third part is the next section's.

### Step 2: the rest (1 December 2026)

The fourth part (`game/net.c`, `game/netproto.c`, `game/apps.c`, `game/career.c`, `game/settings.c`, `game/race.c`,
`game/physics.c`, `game/ai.c`, `game/results.c`; the game's rule read on 1 December 2026: `spec_multijoueur` §3.4, §3.6,
§4.3, §6.2, §8.7, §9.1, §9.4; manual, "Multiplayer (step 2)", "The rest of step 2"):

- **The protocol, version 4**: each car's co-drivers in its vehicle record; the server's `Driver Swap Setups` in its
  information's bits; new events `MASS` (`/setmass`, class 2 subtype 6), `RIDE` (a passenger, class 3 subtype 39),
  `SWAPAT` (a hot swap's time, class 3 subtype 38), `SWAP` (the car handed over, class 3 subtype 37) and `SETUP` (the setup
  passed with it, in parts). Each reader bounded and fuzzed.
- **Fixed Upgrades** (§9.4): the ready message's code is the owned car's installed levels or, with the server's Fixed
  Upgrades, the class package they score (`sub_585940`, the menus' `upgrades_score_class`), the host's own record too;
  the machine's own car is loaded with the same levels (the game loads it from its slot's record), so its physics, body,
  cockpit information and sounds are its code's on every machine; a record whose code, name, nationality, VEH or second
  name changes is a new car (`sub_530560`).
- **The rules page's server options** (§3.4): the eleven allowed aids' spinners and Forced Driving View read and write
  `Multiplayer.ini` (the settings' second file, `settings_on_mp_file`; the file's other lines kept), their texts the
  game's; the host applies its own information as the clients do (its aids capped, its Forced Driving View and Must Be
  Stopped, §8.7) and sends it.
- **Edit Grid** (§3.6): `MP HOST MODIFY QUALIFICATION ORDER` in the warm-up, its two panes, a double click moving a
  driver to the other pane's end, Accept once the left pane is empty (the race's grid in the right pane's order, the
  server's "edited" warning).
- **The penalty mass** (§4.3): `/setmass <car> <kg>` on every machine; the physics carries it as the game (the player's
  tank with the aids' weight penalties, an AI object's mass), 0 off line (the simulation unchanged to the bit); the
  results' `<PenaltyMass>`.
- **Passengers and hot swaps** (§6.2): Passenger Select by a spectator on the car it watches (`Allow Passengers`, an AI
  car refuses, the VEH needed), the riding view from the car's cockpit, the notices to the drivers, the co-drivers in the
  record (the vehicle's drivers), `Allow Passenger Chat`; Driver Hot Swap by the driver (`Allow Hotswaps`, `Driver Hotswap
  Delay`, the countdowns on both machines), the car's state and setup (`Driver Swap Setups`, the steering lock and the
  brake pressure kept) to the co-driver, who drives the slot from then on, the old driver riding it; the driver changes in
  the results.
- **Forced Driving View and Must Be Stopped** (§8.7): applied on every machine as the game's (`sub_43C3C0`, `sub_43B6A0`,
  `sub_4BD440`).
- **Spectators** now get every car's record at their join (they had the cars' states without their records).
- **The safety car's name on a client** (the vehicle labels): manual, "The rest of step 2".

The port's limits in this part, lifted by the last part below but the first: the host's own car is not handed over at a
hot swap (the port's server always drives its slot 0; lifted by step 5 on 3 December 2026: "Step 5: the host's own
car").

### Step 2: the last points (1 December 2026)

The fifth part (`game/net.c`, `game/netproto.c`, `game/physics.c`, `game/race.c`, `game/ai.c`, `game/hud.c`,
`game/spin.c`, `game/results.c`; the game's rule read on 1 December 2026: `spec_multijoueur` §2, §6.2, §11.4; manual,
"Multiplayer (step 2)", "The last points of step 2"):

- **The protocol, version 5**: `SWAP` carries the car's inner state as the game packs it (`NetInner`: the 120 bytes of
  `sub_56B270`, each wheel's detached, corner and burst bytes, its bends, tread zones, carcass, tread left and disc on 16
  bits over the game's ranges, then the fuel, the seven aero terms and the engine's life) and the car's scoring (its laps,
  the lap under way and its start, the sectors, best and last laps: the game's scoring record, class 5 subtype 4, after
  the swap), and both swap events a pit flag (the stop's DRIVER line). Each reader bounded and fuzzed.
- **The hot swap in motion** (§6.2, `sub_52D580`, `sub_59F670`, `sub_5780E0`, `sub_572CE0`): the co-driver's machine
  takes the car where it shows it, at the session's clock (the remote car's place, axes and velocity), every body given
  that velocity, the wheels rolling and the gear chosen from the speed, then the driver's inner state put back; the
  driver's machine shows the car at once as a remote car from its last state; every other machine keeps the car (a record
  whose new participant is one of its co-drivers is a driver change, not a new car). The server's relay ranks a
  passenger's cars from the car it rides (it had the slots' order, and the last car never fitted a narrow budget).
- **The swap at a pit stop** (§6.2, `sub_560670`): the pit menu's DRIVER line offers the car's drivers from its record
  (the participant and the passengers riding it); a stop on a riding co-driver swaps at the service's end and half a
  second, without `Allow Hotswaps` (which gates only the command).
- **A co-driver who chose another car** (§6.2, `sub_581220`): the game asks nothing of his own car; his machine loads the
  slot's car (its VEH and its record's upgrade code) during the countdown, and the server no longer refuses the swap.
- **The labels and the option that were left** (§2, §11.4): `Display Laggy Labels` (the laggy remote cars labelled when
  the labels are off, with `NetProblem.bmp`; a remote car's label ends with its latency " [n]"), `Show Seating` (the
  seats of the car shown and "STATUS: " with the machine's role) and `Delay Vehicle Graphics` (a car added while the
  player drives outside a race shown with the game's temporary vehicle, `MultiplayerVehicle.SCN`, until the monitor or
  the next session).
- **The laps after a swap** (§6.2): the car keeps one entry of the results on every machine, with all its laps and their
  times (the old driver's machine gives the player's entry's laps to the field car that shows it, the co-driver's gives
  the field car's to its player's entry), its scoring passed with the swap; a car added during a session gets its
  results' entry (Add AI's way) and its record's laps and best lap; the car's drivers in every machine's results are
  its record's, the participant at the wheel first (given again whenever the entry holds others: the old driver's
  machine named it after himself after a hand-back).
- **A spectator's standings** (§6.1): a client without a car of its own has no row in its standings (its monitor listed
  its chosen car, last without a lap).

The port's limits in this part (each said in the manual): the host's own car is not handed over (done in step 5 on 3
December 2026: "Step 5: the host's own car"); the driver's machine gives the car up at the swap's time (the game's keeps
driving it until it sees the co-driver's record); the car's own model is still read at a delayed car's join (the port's
physics takes its wheels and pieces from it), so Delay Vehicle Graphics does not spare that load's pause; this
installation's `FTINGAME01` sheet has no character 248, so Show Seating's seats are not drawn here (its status line
is), and no archive of it holds `NetProblem.bmp` (the game's from `uifont.mas`), so a laggy label has no mark here, in
the game as in the port.

### Step 2: the inventory

Each thing the game does in multiplayer (`spec_multijoueur`, section by section), and where the port stands on
1 December 2026: **done** (the first four parts), **done now** (the fifth, "Step 2: the last points"), or the step of
this plan it belongs to. Nothing of step 2 is left.

| `spec_multijoueur` | What the game does | The port |
|---|---|---|
| §1.1 | The transport (HotPacket), its ports, its flush threshold and Nagle, its keep-alive and 25 s drop | done: the port's own protocol and reliable layer (a port choice, §16), the game's ports, the 25 s drop; `Net Flush Threshold` and `Nagle Algorithm` belong to HotPacket, which the port does not reproduce |
| §1.2 | Roles: none, dedicated, host, joining, client | done (host and client); a dedicated server: step 5 (done, "Step 5: the dedicated server and its votes") |
| §1.3 | `Multiplayer.ini`, the PLR's keys, `bookmarks.xml`, `bans.txt`, the results' network fields | done; `friends.xml`'s status needs the closed services (§16) |
| §2 | `Multiplayer.ini`'s client options: connection type and rates, ports, springs, damping, path prediction, extrapolation, `Remote Vehicle Collision`, chat options, `Leave/Join Messages`, `Spectator Mode` | done; the connection type and rates ignored since 4 December 2026 ("The modern network") |
| §2 | `Display Laggy Labels`, `Show Seating`, `Delay Vehicle Graphics` / `Temporary Vehicle Graphics`, `Game List Sort Method`, `Concurrent Server Updates`, `Request Autodownloads`, `Auto Exit` | done now: the laggy labels, the seats and the status, the delayed car graphics with the temporary vehicle (their rule read in the executable, §2, §11.4); the list's sorts and its concurrent queries: step 4 (the Internet list); the autodownloads: step 3; `Auto Exit` with the command line's auto-join: step 5 |
| §2 | The server options: rules, room, rates, `Collision Fade Thresh`, the checks' policy, the allowed aids, `Forced Driving View`, `Must Be Stopped`, `Allow AI Toggle`, `Allow Spectators` / `Passengers` / `Hotswaps` / chats, `Driver Swap Setups`, `Unique Vehicle Check`, `Minimum AI`, `Server Session End Timeout`, administrators' passwords, `Unthrottle` | done; done now: the allowed aids and `Forced Driving View` from the rules page, `Must Be Stopped`, `Forced Driving View`'s rule, `Driver Swap Setups` |
| §2 | `Closed MP Qualify Sessions`, `Spectators When Closed` | done |
| §2 | The dedicated server's options, the votes' options, `Allow Any Event`, `Admin Functionality`, `Maximum AI`, `Delay Between Sessions` / `After Race`, `Allow Hotlap Completion`, `Pause While Zero Players` | step 5 |
| §2 | `Enable Autodownloads`, `Request Autodownloads` | step 3 |
| §2 | The matchmaker, RaceCast, voice, `Post Results`, `Announce` | not ported (closed services, §16) |
| §3.1 | The Connect tabs | done |
| §3.2 | The server list: the LAN search, Add server, LOAD GAME, the favourites | done; the Internet list, its sorts and filters: step 4 |
| §3.3 | `MPSETTINGS` | done (the closed services' rows hidden); the Hosting Test: step 4 |
| §3.4 | Creating a game: the creation page, the circuit, the rules page | done; done now: the rules page's server options |
| §3.5 | Joining: the password page, the refusals, `CLIENT TEAM SELECT`, `NO_PLAYER_CARS_PAGE`, the track missing | done |
| §3.6 | The host's and the client's grids, their buttons, the chat boxes | done; done now: Edit Grid's page |
| §3.6 | `VOTE_REMOTE_SERVER`'s votes | step 5; its Bookmark: done |
| §3.6 | `VOTE_REMOTE_SERVER`'s Setup (a setup sent to the others, their `Received` folder) | step 3 (a file written from the network) |
| §3.7 | The command line's auto-host and auto-join | step 5 (with the dedicated server) |
| §4.1 | Chat, `/w`, the in-car chat, the permissions | done; done now: `Allow Passenger Chat` |
| §4.2 | Quick Chat | done |
| §4.3 | The slash commands | done; done now: `/setmass`; `/vote`, `/callvote`: step 5; `/set nagle`, `/set warp`: HotPacket and voice (not ported) |
| §5.1 | Administrators | done (by password); by a key: step 5 |
| §5.2 | Votes | step 5 |
| §5.3 | Boot, bans | done |
| §6.1 | Spectators | done; done now: their cars' records |
| §6.2 | Passengers, hot swaps, swaps at a pit stop | done: Passenger Select, the riding view, the notices, the co-drivers, the hot swap with its countdowns, state and setup; done now: the hot swap in motion with the game's inner state, the swap at a pit stop's DRIVER line, a co-driver of another car (the slot's loaded on his machine), the laps and times of the car on every machine after a swap; the host's own car handed over: done in step 5 on 3 December 2026 ("Step 5: the host's own car") |
| §6.3 | Setups sent; fixed setups from the server | step 3 (setup files from the network) |
| §7 | The dedicated server | step 5 (done, "Step 5: the dedicated server and its votes") |
| §8.1-8.6 | The session under the server: ready, verify, joining, closed sessions, the grid, race control, the automatic advance | done; done now: Edit Grid |
| §8.7 | What differs from single player | done; done now: `Forced Driving View`, `Must Be Stopped`, the host's own aids capped, Fixed Upgrades |
| §8.8 | Leaving and coming back | done; the host who leaves closes his server, his own server in his list (§8.8.1): done on 2 December 2026 ("The host who leaves, his own server, the boxes and the client's car"); the car kept under the AI: step 5 |
| §8.9 | The race's start and race control on the network | done |
| §8.10 | The garages | done |
| §9.1-9.3 | The messages, the car state, the server's information | done (the port's protocol): classes 2/6, 3/37 to 39; done now: 3/37's 120 bytes and the scoring record after it |
| §9.4 | The vehicle record, the upgrade code, Fixed Upgrades | done; done now: Fixed Upgrades' package, a record's change |
| §10 | Rates, the client's sending, the relay | done |
| §11 | Remote cars: clock, extrapolation, springs, late cars, contacts | done; done now: the late cars' labels (§11.4) |
| §12 | Who decides what | done |
| §13 | The checks at the join | done (SHA-256 for the game's sums, a port choice) |
| §14 | File transfer, autodownloads, the server's replay | step 3 |
| §15 | Timeouts | done |
| §16 | The closed services | not ported (the port's DHT: step 4) |

Step 2 is closed: what it leaves to the author is the trial on two or three PCs (`docs/ROADMAP.md`, "Done": the
multiplayer, step 2's last points); the host's own car at a hot swap was done in step 5 ("Step 5: the host's own car").

---

## Step 3 — Mods downloaded when joining; passwords

**What is built.**
- **Passwords**: the creation page's password; the join page asks for it (`MULTI CLIENT PASSWORD ENTRY`); the client
  and the server agree a session key (X25519) at the handshake, and the password is proven by a challenge-response
  inside that channel (an HMAC of the server's nonce with a key derived from the password by Argon2, so the server need
  not keep the clear password); three failures from an address, then a growing wait; the game's "Bad password."
- **Downloads**: when the server's `CHECK` finds files the client lacks, the server sends a **manifest** (each file's
  path, size, SHA-256, and the mod's authors and source from its files); the client shows one box (the name, the total
  size, the authors, the server) and the player accepts or refuses; accepted files come from the server in chunks, each
  file checked against its SHA-256 before it is kept, written under the port's folder only, then the lists reloaded
  (as the game does after a transfer, `spec_multijoueur` §14). On a password server, nothing is offered before the
  password.
- The creation page's notice: opening a server means its players may download everything it runs.
- The mods are written as the port's archives (`~Mod Archives`, `docs/MODS.md`): a downloaded mod is one `.zip` in the
  port's `Mods` folder of the installer's copy (never the player's own installation).

**The game's rule it follows.** The game's download needs both `Enable Autodownloads` and `Request Autodownloads`, one
file at a time, listed types only, from the vehicles' and locations' folders (§14); the port keeps both options and
the folders, and narrows the types.

**The port's choices.**
- **The allow-list**: the game's types (§14) less the ones that are not needed (`VCR` except the server's replay on
  request), plus the mod archives (`.zip`, and `.7z` converted to zip by the launcher), and the files a mod carries that
  the port reads (MAS, GMT, DDS, TGA, BMP, JPG, WAV, MP3, INI-type files: VEH, HDV, TBC, INI, GDB, SFX, CAM, SCN, AIW, PM,
  GEN, RFM, HLSL / FX); never an executable, a library or a script (DLL, EXE, BAT, CMD, PS1, VBS, JS, plugins).
- **Quotas**: per file, per mod, per server (set by the player in the launcher, with a default), and a free-space check.
- **Consent**: one box per server join with everything listed; never a silent download (the game's `Request
  Autodownloads` 1 is the "ask me" switch, not "download without asking").
- The transfer uses the session's channel and the host's budget (§10.3), after the session's own messages.

**Security.** The manifest and every received chunk bounded and fuzzed; paths normalised and refused on `..`, a drive,
a root, a reserved Windows name, an alternate stream or a length over `PATH_CAP`; the SHA-256 checked before the file
is renamed into place; every reader of a downloaded file (MAS, GMT, DDS, TGA, WAV, INI-type, SCN, AIW, HLSL) has its
fuzz target and runs under ASan/UBSan in CI; a downloaded mod is opened only through the same readers as an installed
one.

**How to try it.** A client without the server's car and track, on loopback: the box, the transfer, the race; a
manifest or a file altered on the way (by the simulator): refused; a path attack and an oversize file: refused; the
fuzz targets.

**What the author needs.** Nothing new.

**Questions for the author.** Answered on 1 December 2026: no download limit per server (only the free space checked; the
limits per file that keep out an absurd file stay, each with its source); a mod's credit is its own files' (authors,
source), with no text of the server's.

### Step 3: what is built (1 December 2026)

The code: `game/netauth.c` (the password's channel over Monocypher 4.0.3, `game/third_party/monocypher`), `game/netdl.c`
(the downloads: the server's items and manifests, the client's box, transfer and archives, the rules of a downloaded
file), `game/net.c` (the handshake, the FILES messages in the session, the list), `game/netproto.c` (protocol 7),
`game/modfs.c` (`modfs_remount`), `game/apps.c` (the lists read again), `game/main.c` (the creation page's fields and
notice, the box); the tools `tools/netsim.py --alter`, `tools/netfuzz` (FILES, the channel's vectors) and
`tools/filefuzz` (the readers of a downloaded file). The manual's "Multiplayer (step 3)" describes each and how it was
tried.

- **Two defects of step 2**: no simulated end of a session on the network (`sub_529880`), a car finished outside a race
  by its crossing's own time; the host's own car's laps in its record, a joiner's laps timed from the event and numbered
  from the car's count, the standings sent to a joiner.
- **The list**: a server of another protocol's version listed by its answer's header, its join refused ("Incompatible
  game versions."), as the game lists every rFactor server whatever its version (`sub_537590`).
- **The passwords** (protocol 6): the creation page's fields are Multiplayer.ini's; X25519 keys in HELLO and CHALLENGE,
  the join's key a BLAKE2b of the secret, the keys and the nonces; the proof an HMAC-SHA-512 of the cookie, the nonce and
  the keys under the password's Argon2id key (12 MiB, 3 passes), sealed with XChaCha20-Poly1305; the server keeps the
  key, never the password; three failures, then 10 s doubling to 15 min; "Bad password.".
- **The downloads** (protocol 7): the offer after the join (after the password), the manifests (path, size, SHA-256,
  credit, source), one box per join, one file at a time in 1 KiB chunks within the client's budget after the session's
  messages, each file's SHA-256 checked, each item one zip of stored members in the port's own Mods folder, the archives
  mounted again and the lists read again; `Enable Autodownloads` and `Request Autodownloads` kept; the creation page's
  notice.
- **The rules** (the port's choices above): the allow-list, the paths' rules, each type's limit with its source, the
  free space checked first; the readers of a downloaded file fuzzed (`tools/filefuzz`: MAS, GMT, DDS, TGA, BMP, JPEG, PNG,
  WAV, the SFX and sound scripts, the shaders' assembly; four faults it found in the JPEG, BMP and WAV readers fixed).

**What remained of step 3** (built the same day: "Step 3: the rest"): the vote page's Setup (a setup sent to the
others, `spec_multijoueur` §6.3), the server's fixed setups, the server's replay on request (the protocol carried a
replay item; its button and file were not wired); the fuzz targets of the SCN, AIW, HLSL and cockpit readers; the fuzz
targets in the Linux CI.

### Step 3: the rest (1 December 2026)

What step 3 had left, built the same day (protocol 9; the manual's "Multiplayer: the rest of steps 3 and 4" describes
each and how it was tried):
- **The vote page's Setup** (`spec_multijoueur` §3.6, §6.3; `sub_4C2540` code 167, `sub_526750`): the garage's setup sent
  to the server, relayed to everybody or to the driver picked in the grid; a receiver with `Keep Received Setups` (0 to
  3, the game's meanings) keeps it in its `Settings\Received` folder (named through the dictionary) as `<sender>NN.svm`
  and says so; the FOLDERS list's " [n]" and "*" marks. The port's way: the sender's garage writes the `.svm` and its
  text travels (the receiver has no garage of another machine's car), in `NET_SVM` parts of 1 KiB, 8 KiB at most, the
  whole text's SHA-256 in each part; read by `game/netsvm.c`'s bounded reader on both sides, written only under the
  profile's `Settings` folder, never run.
- **The server's fixed setups** (§6.3; `sub_5A71A0`, `sub_5BC880`, `sub_526AE0`: class 5 subtype 39, slot 255): the setup
  the server's `FavoriteAndFixedSetups.gal` assigns to the track and the car's class sent to each client's car, held in
  its garage (only the FreeSettings change) as the game holds it, and only on the network (the port held the garage
  whenever the profile's Fixed Setups was 1).
- **The server's replay on request** (§14; `sub_4C2540` code 166, `sub_522C50`): the button (the page's gizmo, else drawn
  by the port on `VOTE_REMOTE_SERVER`, `~Replay Request Button`), the server's last session replay offered as a replay
  item of the downloads (the manifest, the box, the SHA-256, the VCR type's limit), written in the port's own replays'
  folder and listed by the page of the replays.
- **The fuzz targets** of the SCN, AIW, cockpit and HLSL readers (`tools/filefuzz/whole_*.c`: each built from the shipped
  file, the rest of the port answered by stubs written at each build), and every reader's target in the Linux CI under
  libFuzzer with ASan and UBSan; `NET_SVM` and the setup's text in `tools/netfuzz`. No fault found.
- **The port's texts in the game's language** (`game/porttext.c`, `~Translated Port Texts`): the 40 lines the port adds to
  the multiplayer's pages in the game's eight languages, chosen by its dictionary, English for another.
- **A test run never reaches the real router** (`netgate_loopback_only`, `net.c`'s single sender): seen when a test host
  asked this PC's own router; corrected first.

Nothing of step 3 remains but the trial on two PCs (the author's tester's).

### Step 3: the inventory

| `spec_multijoueur` | What the game does | The port |
|---|---|---|
| §2, §3.4 | The creation page's name, password and message of the day (Multiplayer.ini's keys) | done |
| §2 | `Enable Autodownloads`, `Request Autodownloads` | done (both needed, as the game) |
| §3.2 | A server of another version in the list | done |
| §3.5 | `MULTI CLIENT PASSWORD ENTRY`, "Bad password." | done, the password never in clear (a port choice) |
| §3.6 | `VOTE_REMOTE_SERVER`'s Setup | done (`sub_4C2540` code 167, `sub_526750`): to everybody or the driver picked, pressed again only 3 s later |
| §6.3 | Setups sent (class 5 subtype 38), `Keep Received Setups` 0 to 3, the `Received` folder | done; the setup's text travels (the port's way: the receiver has no garage of the sender's car), its notes blanked, read by a bounded reader, its SHA-256 checked |
| §6.3 | Fixed setups (class 5 subtype 39, slot 255; `FavoriteAndFixedSetups.gal`), the garage held | done, held only on the network as the game (the port held it off line too) |
| §8.6 | No simulated end on the network | done |
| §14 | File transfer, autodownloads | done (manifest, consent, SHA-256, archives: port choices) |
| §14 | The server's replay (`REPLAYFILE`, `sub_522C50`, `sub_4C2540` code 166) | done: the button (the page's gizmo, else the port's on `VOTE_REMOTE_SERVER`), the server's last session replay through the downloads (box, SHA-256), kept in the port's replays |

### The downloads' speed (2 December 2026)

The author's trial with a friend, each at home: the list found the server, but the mods came at 5.6 KB/s (the server's
log: `out 7.2 datagrams/s 5600 B/s`), a mod of 689 MiB in about 35 hours. The files went in 1 KiB chunks of the
session's reliable layer, inside the budget the game gives a client (`spec_multijoueur` §10.3) from `Upstream Rated KBPS`
(64 kbit/s without the key), one file after the other, unpacked. The author's decisions of the same day: fast without
setting anything; "the same ZIP as the server's at the end", and only the parts that changed; never send what the client
has; push the speed to what the line gives. Protocol 11. The manual's "Multiplayer: the downloads' speed" describes the
code; what follows is what the port does now.

- **A flow of its own** (`game/netflow.c`): the files' bytes leave the session's reliable layer and the game's budget
  (which stays the race's): segments of 1152 bytes (datagrams of 1197 bytes, under the 1200 of every message) numbered
  in a stream, acknowledged once a frame with the runs received after the next expected one (SACK's blocks), under a
  congestion control: TCP's slow start, then LEDBAT's target of added delay (60 ms; 15 ms while somebody races), the
  window a quarter more a round trip at most, halved on congestion (the queue risen, more than a tenth lost), a few per
  cent off for a random loss, a lost segment sent again (three later sendings overtook it below the highest segment said
  received, or its retransmission time passed). The server sends from a thread of its own, paced at the window over the
  round trip; the client writes from a thread of its own; each side keeps 8192 segments. The session's messages always
  go first. The ceiling `~Download Rate Limit` (KiB/s, 0 none: the default on the PC and the Vita).
- **The archive sent whole**: a zip of the server's `Mods` folder that holds the session's items goes as it is, byte for
  byte, under its name, into the client's `Mods`; nothing is unpacked or compressed again. Its layout is read and
  checked without unpacking (`game/netzip.c`, a bounded reader, zip64 too, fuzzed): every byte accounted for, the
  members' names safe relative paths, stored or deflated within deflate's ratio, not encrypted, no program (.exe, .dll,
  .bat, .ps1, a plugin...). Its map (`game/netarc.c`): its pieces (each member's local header, its data in pieces of 4
  MiB at most from its first byte, the directory), each with its SHA-256, and the whole file's SHA-256; the server makes
  it from a thread and keeps it in the cache of the maps (by the file's path, size and date: a mod is hashed once). The
  client checks the map against its announced SHA-256, the directory's rules on its bytes before the rest, each piece as
  its last byte comes, the whole file's SHA-256 on the way (never read again), the layout and the rules once more on the
  whole file, and only then gives it its name (an older one of that name kept until then; since protocol 21 never
  over the player's own, "Same name, other content").
- **Never send what the client has**: every zip of the client's `Mods` is mapped the same way (from the join on, by a
  thread, through the cache of the maps); a piece with the same count and SHA-256 in any of them (the older one of that
  name, another version, another name) or in the part a download that stopped kept is taken from there; only the rest
  comes from the server.
- **An archive with a program**, or whose layout does not pass: its items' files go one by one as in step 3 (the allowed
  types only, one zip per item, a zip's deflated members as the server's archive holds them, never compressed again), and
  the box says why. A mod installed as folders on the server: the same, item by item.
- **A download that stops goes on**: an archive's part and its journal (the pieces written, the SHA-256's state) stay in
  `Mods/Downloading`; an item's zip and its journal (its members checked) too; the next join that asks the same files
  goes on from there.
- **The box**: the archive's name and its real size, what comes and what is already on the machine; during the download
  the band shows the speed and the time left (the port's texts in the game's eight languages).

How it was tried, on the loopback only (two `rfpc`, `tools/netsim.py` between them), the F1 2000 mod of the game's
folders zipped (176.4 MiB, 510 members, 1036 pieces), each series once:

| Trial | Before (`main`) | After |
|---|---|---|
| 30 ms, 1 % lost | 5,600 B/s (the 689 MiB mod: 35.8 h) | 47.2 MiB/s through the Python relay (176.4 MiB in 3.7 s; the server's map from the cache) |
| 60 ms, 5 % lost | | 18.6 MiB/s (176.4 MiB in 9.5 s, 5.4 % sent again) |
| the loopback, no simulated delay | the same 5,600 B/s (the budget, whatever the line) | 172.6 MiB/s (176.4 MiB in 1.0 s, no loss; 18 MiB/s while the segments went once a frame) |
| the server's archive changed (one member changed, one added, one removed) | | 5 pieces received (0.1 MiB of 176.4), the client's the same |
| the client's copy under another name, without one team | | 23.0 MiB received of 176.4 (153.4 MiB from the copy) |
| a race on the server during a download, a line of 20 Mbit/s and 100 ms of queue | | 1.18 MiB/s, quiet (the queue 2 to 23 ms, target 15), the server's frames at most 29 ms but one of 0.79 s when its window changed |
| a download cut after 34 of 1036 pieces | | joined again: 167.2 MiB received from there, the archive the same |
| a trapped archive (a member `../../../evil.dds`) | | refused on its directory (0.1 MiB received), nothing kept |
| a piece changed on the way | | refused (its SHA-256), nothing kept |
| an archive with a library | | item by item, the box saying why |

At the line's speed (the payload is 94 % of a datagram with its IP and UDP headers), the author's mod of 689 MiB takes
about 10 minutes at 10 Mbit/s up, 2 at 50, 1 at 100; a mod like rFactor SSTR (46.7 GiB) about 11 h 50 min, 2 h 20 min
and 1 h 10 min.

**What remains** (not built in this step):
- **Several sources at once**: the pieces of one archive (the same SHA-256) asked in parallel to every player of the
  session who has it, beside the server, each piece checked by its SHA-256 (the map has them). It needs a link between
  two clients, which the port does not have: the server introduces them (each one's address as the server sees it, a
  token for the pair, sent to both through the session), both punch (the step-4 machinery: `NET_NAT`'s introduction,
  simultaneous datagrams), and the client that has the archive answers GET and FACK on that link from its own maps (its
  index); the downloader splits the plan's pieces between its sources by their measured speed, a piece late on one
  source asked again of another, each source with its own flow (`netflow.c`). Then the DHT: a node that has an archive
  announces itself under a key made of the archive's SHA-256 (BEP 5's `announce_peer`, the port's identity in the key as
  for the servers), the downloader looks the key up and reaches those nodes the same way (rendezvous, punch); the
  rules stay: only pieces whose SHA-256 the map gives, no relay, no service.
- **A download before joining**: the server's answer to the list's query naming its archives (name, size, SHA-256); the
  list's page a button that opens a connection for the files only (a join without a slot: the server's offer, the same
  box) and closes it when they are here. Today the join already downloads before the track loads, and a download that
  stops goes on.
- **A probe of the path's MTU**: segments of 1400 bytes (and 1452) tried once the stream runs without loss, kept when
  they are acknowledged, back to 1152 at the first sign of a black hole (a loss of the large ones only).

---

### Mods folder only: what a host offers (3 December 2026)

The user's wish of 3 December 2026: only the mods of the `Mods` folder count, "offline as online, the dedicated server
too"; rFactor's own content stays (port choice `~Mods Folder Only`, PC 1, Vita 1; the manual's "Mods folder only (port
choice)"). Nothing of the multiplayer handles it: the filter is in the file layer every reader goes through
(`modfs.c`), so the session reads the same catalogue as the menus.
- **A host offers only that catalogue**: its series, its track and its field's cars are rFactor's own or an archive's
  of its `Mods` folder, and its offer (`FILES`: the series' rFm, the track, the cars) holds nothing else. A mod it has
  only loose is not in its catalogue: it can neither run it nor offer it.
- **A client never takes a server's car or track from its own loose files**: it checks the server's series, track and
  cars through its catalogue, which leaves its loose mods out; one it has only loose is missing for it, and the box
  offers the server's files, kept as a zip of its `Mods` folder (an Open-rFactor copy), as any missing mod.
- **The dedicated server** reads the same catalogue from the same start (`main.c`: `modfs_only_mods` before the mount,
  the one mount of the program), with the same choice.

Tried on the loopback (two `rfpc`, 3 December 2026; the manual's section, its checks): a host whose `AE86_N2` lies loose
has no `AE86CLUB.rfm` and offers 12 items, all rFactor's own; with its `AE86_N2.zip` in `Mods` it offers the archive,
and a client that has the mod only loose downloads that zip (218.0 MiB, its SHA-256 checked) and opens the series.

### A mod as a folder: offline only (4 December 2026)

The user's wish of 4 December 2026: a mod read from a folder of `Mods` (`Mods\<name>\`, for modders; port choice
`~Mod Folders`; the manual's "A folder of Mods as a mod"), and his decision: **the multiplayer takes the ZIPs only**.
Nothing of the protocol, of `netdl.c` or of the downloads changed (protocol 18 as before):
- **A folder is offline only.** When the game goes online (the multiplayer's mode at the menus, a role on the network)
  `apps_mods_online` mounts the archives again without the folders (`modfs_remount`) and reads the lists again; back
  offline, the folders come back. A folder's series, track and cars are thus never listed, announced, offered or
  compared with a server's files: its hash is in no comparison.
- **The same mod as a folder and as its ZIP**: the folder offline (the ZIP not mounted), the ZIP online, offered and
  compared as any archive.
- **A series that only a folder holds cannot be hosted**: going online, the series in use gives way to `SRGrandPrix05`
  (else the first series), the profile keeping its choice, with the message "This mod is a folder: Repack it on the
  Mods page to play online." (`porttext.c`, in the game's languages); LOAD CIRCUIT, `mphost` and the dedicated server
  open no server for it. The launcher's "Dedicated server" page shows the same message and refuses its Start
  (`docs/PORTING_PC.md`, "The Mods page: a mod as a folder (4 December 2026)").
- **The dedicated server** mounts without the folders from its start.

Tried on the loopback (two `rfpc`, 4 December 2026; the manual's section, its checks): with `SSTR mini\` (mass 1611)
beside `SSTR mini.zip` (1511), offline the folder's car (1611); host and client both mount the archives again without
the folder, the server offers `SSTR mini.zip`, the client finds its own the same, both drive 1511. With the series only
in the folder: `mphost` opens no server, the creation page shows the message on `SRGrandPrix05`.

### Same name, other content (5 December 2026)

The user's trial with a tester on 5 December 2026: his dedicated server ran his repacked `C1.zip` (412.1 MiB, sent
whole); the tester had another track named C1 and drove it. Protocol 20 decided by names: an archive was asked only
when one of its items' key files (the series' rFm, the track's GDB, a car's VEH) was missing by its name, the track was
picked as the first visible one whose path or name held the server's (a part of a name), and an archive of the
server's name was downloaded over the player's own. The server's line `c1.000: not offered (a type off the
allow-list)` is written at every join's offer, whatever the client then asks: it was not the cause (a `.000` file is
the track editor's backup of a scene; the game reads the `.scn`). The author's idea, "take the archive's name into
account", made the rule, with its fingerprint beside it, since two `C1.zip` can differ. Protocol 21; the manual's
"Multiplayer: same name, other content" describes the code.

- **A server's archive is known by its name and its fingerprint**: its size and its central directory's SHA-256 (each
  member's name, sizes and CRC-32), announced now for an archive not sent whole too. The archives announced are those of
  every file of an item, not only of its key file.
- **During the session the server's archives are read first**: the player's own of that name when name and fingerprint
  are the same; else the copy a download made, `Mods/<name>` when the player has no archive of that name (as before),
  else `Mods/Servers/<the fingerprint's first 8 bytes>/<name>`: the player's file is never written over. They come
  before the series' archive and every other archive of the player's, by the server's own rule among them (its series'
  archive first, then the last by name; the game's own file before the others, as the server reads it); UIData stays
  the player's. The catalogue keeps the session's track of a GDB name, and the client picks the track by its GDB's exact
  name. At the menus, out of the session, the player's own rules again.
- **Every archive of the server's that is not here the same is offered whole** in the box, even when another archive of
  the player's holds a track or a car of that name; the pieces of the player's archives (another version, another name)
  are taken from them, as before. A second join finds the copy again and downloads nothing.
- **An archive the server cannot send whole** (a program in it, its layout): another archive of that name here refused
  the join (protocol 21; since protocol 22 only its members that differ are asked: below, "The members that differ");
  none here, its items' files are compared with the player's by their content (the size, then the CRC-32: a
  zip's member by its directory's record, any other file read), the missing ones kept in `Mods/<item> (downloaded).zip`
  as before, those that differ in `Mods/Servers/<the download's key>/<item> (downloaded).zip`, read first for the
  session and found again at the next join. An item none of whose archives is the session's (rFactor's own content, an
  archive of another kind) is compared the same way.
- **A file the server cannot send**: a type the port reads whose name or size is off the rules (the credit's `held`)
  refuses the join, the file and the archive named. A type off the allow-list is no file of the game's: it plays no
  part.
- **No join on another track**: the box refused, a download not made, or the rules above: JOIN FAILURE PAGE says why
  ("C1.zip differs from the server's, which cannot send it whole.", "con.tga of C1.zip cannot be sent by the server.",
  "Joining needs the server's C1.zip.", "The server's C1.zip could not be downloaded."; the port's texts in the game's
  languages).
- **`Mods/Servers` is never a mod**: an archive there is mounted only during a session whose archives it holds. Without
  downloads (the server's `Enable Autodownloads` and the client's `Request Autodownloads` 0 with `~Mod Downloads` off)
  nothing is offered: the join by the names alone, as the game.
- **Each copy has its note, and the game deletes the copies it no longer needs** (since 5 December 2026): below, "The
  servers' copies cleaned". A copy deleted is downloaded again at the next session on its server.
- **The allow-list is unchanged**: `.000` is not a game file. The tracks' `.cin` (their cameras' events, `cinema.c`) is
  read by the game and off the list: its reader has no fuzz target yet, so it is not added (remaining).
- **Protocol 21**: a client of protocol 20 lists the server under its own name and cannot join it, as between any two
  versions.

How it was tried (5 December 2026, on the loopback: a dedicated server and one client, two copies marked by the
installer, the user's C1 copied, the other C1 made of Brianza_JR's files under `C1/C1/`; each load of a track logs its
GDB and SCN with their SHA-256 and their archive; the server's C1: GDB `f958b77a…`, SCN `4de5b9fc…`):

| The client's `Mods` | `main` (protocol 20) | Protocol 21 |
|---|---|---|
| another `C1.zip` | the server's written over the player's ("it is updated"), the server's C1 | the server's kept as `Servers/0275549db3c16e95/C1.zip` (412.1 MiB in 2.0 s), the player's untouched, the server's C1 |
| the same again | | the copy found again, nothing downloaded, the server's C1 |
| another `C1.zip`, the box refused | | refused: "Joining needs the server's C1.zip." |
| `AAA_C1.zip` (the other C1) and the same `C1.zip` | the server's C1 (by the alphabet) | the server's C1 |
| `ZZ_C1.zip` and the same `C1.zip` | **the other C1** ("here the same"), silently | the server's C1 |
| `ZZ_C1.zip` alone | **the other C1**, nothing downloaded | `C1.zip` downloaded, the server's C1 |
| the other C1 in the series' archive | **the other C1** | `C1.zip` downloaded, the server's C1 |
| the server's archive not sent whole (a program), another `C1.zip` | **the other C1** ("nothing missing") | refused: "C1.zip differs from the server's, which cannot send it whole." |
| the same, no C1 | file by file into `C1 (downloaded).zip`, the server's C1 | the same |
| the same, `ZZ_C1.zip` | | the 13 files that differ or are missing into `Servers/082abd3930111788/C1 (downloaded).zip`, the server's C1; joined again, found again |
| the same, a `con.tga` in the server's C1 | | refused: "con.tga of C1.zip cannot be sent by the server." |

The comparison of the items' files cost 8 to 9 ms (76 to 90 files, 22 to 26 MiB read).

#### The members that differ (protocol 22, 5 December 2026)

The real trial of 5 December 2026: the user's dedicated server ran `rFactor SSTR.zip` (46,681.6 MiB, 101,921 files)
and `C1_outer.zip`; his tester had a newer `rFactor SSTR.zip` (47,911.3 MiB, 105,332 files). The server's archive holds
a program (`4gb_patch.exe`): it is never sent whole, and protocol 21 refused the join ("rFactor SSTR.zip differs from the
server's, which cannot send it whole."). The author asked for a rule without a hole: two versions of an archive of the
same name that cannot be sent whole play together, and nobody on track downloads. Protocol 22; the manual's
"Multiplayer: same name, other content" describes the code.

- **The server offers its directory**: an archive not sent whole is announced with its central directory's length too
  (at most 64 MiB, about 600,000 members): the very bytes its fingerprint sums, nothing computed again over the
  archive. A client that has another archive of that name asks for them, checks that their SHA-256 is the fingerprint
  announced, keeps them in its cache (the next join reads them there) and reads them with a bounded reader: the
  members' count, the names' length, no `..`, no absolute path, no drive, every record within the directory.
- **The whole archive compared**: each member of the server's under `GameData` or `rFm` (its path as the port mounts
  it, its size, its CRC-32) with the player's archive of that name. The same: the player's is read. Different or missing
  here: asked member by member, by their places in the server's directory (never a path), in parts of at most 4,096
  members and 256 MiB, each part an item whose manifest the server makes from its directory, its members travelling as
  the zip holds them (stored or deflated, never unpacked on the server), each checked against its size, CRC-32 and
  SHA-256 before it is kept.
- **Kept apart**: a part is a zip `Mods/Servers/<its key>/<name> (downloaded).zip`, its key the digest of the server's
  fingerprint and of its members as the directory gives them; the player's archive is never written. A part found again
  at the next join (its members checked) is not asked again; a part whose download stopped goes on where it stopped.
  The parts have their notes, and the cleaning of the servers' copies applies to them.
- **The player's other members hidden**: during the session the player's archive is read as the server's: its members
  the same as the server's are kept, its other members under `GameData` and `rFm` (newer files, files the server has
  otherwise, files the server's archive does not have) are hidden, and the parts are read above it. Every car and track
  of the archive is the server's. Its other folders (`UIData`: the series' menus) stay the player's. At the menus, the
  player's own archive as it is.
- **Programs and types off the allow-list never travel**: a member the port does not read (`4gb_patch.exe`, a
  `Thumbs.db`) that differs or is missing is logged and left out, and the join goes on. A member the port reads that
  cannot travel (a name off the rules, a size over its type's limit, a compression method the port does not read)
  refuses the join, as before ("con.tga of C1.zip cannot be sent by the server."). Two types the game reads are off the
  allow-list: the tracks' `.cin` (`cinema.c`) and Bink videos (`.bik`: a series' menu videos under `rFm`, a material's
  video texture): one that differs is left out of the session (hidden, not sent).
- **Consent**: the box shows one line per archive, "Differences in rFactor SSTR.zip: N files, X MiB" and "only the files
  that differ from yours, kept apart (yours untouched)", before anything comes. `~Mod Downloads` off asks nothing (the
  join by the names, as the game); the box refused: "Joining needs the server's rFactor SSTR.zip."
- **Both ways**: an archive newer here (the server's older members asked, the newer ones and the extras hidden) or older
  (the server's changed and added members asked, the ones it removed hidden).
- **Host migration** (a server hosted by a game only: never on or to a dedicated server): a client that becomes the host
  serves the session as it read it. Its archive is offered with the first server's fingerprint and directory, never
  whole, and each member asked is read where it is on that machine: in a part (the first server's version) or in its
  own archive when its member is the same. A client of the new host with another archive of that name compares with
  that directory: every machine keeps reading the first server's content.
- **Joins during a race**: a joining client settles its files before the track loads, and a player already on track
  never downloads. While somebody races, the server's hashing of the parts a client asks is 1 MiB a frame and the
  files' flow keeps its quiet target; the server's directory is read once, by its hasher thread, out of the frames.
- **Protocol 22**: a program of protocol 21 lists the server under its own name and cannot join it ("Incompatible game
  versions."), as between any two versions.
- **Tried** (5 December 2026, 127.0.0.1 only; `captures/mp_same_name/` outside the repository): two unmarked roots of
  rFactor 1's own content, a host and a client; a mod made of a subset of a series, `MPSame.zip`, in two versions with a
  program at the top of each: A (211 members, 71.3 MiB) and B (198 members, 69.3 MiB: one car of A's removed, 15 members;
  3 members changed, among them the car `Minardi_20.veh`; 2 added). The client drove `Minardi_20.veh`.

| Trial | Downloaded | The client's members hidden | Outcome |
|---|---|---|---|
| Client newer (server A, client B), the box refused | nothing (the directory, 20.1 KiB) | - | "Joining needs the server's MPSame.zip." |
| The same, the box accepted ("Differences in MPSame.zip: 16 files, 2.0 MiB") | 16 members (3 that differ, 13 missing): 2.0 MiB of 71.3 | 5 | joined; the car's VEH read from the part |
| The same, a second join | nothing (the directory from the cache, the part found again) | 5 | joined; the same |
| Client older (server B, client A) | 5 members (3 that differ, 2 missing): 4.3 KiB of 69.3 MiB | 16 | joined; the car's VEH (B's) read from the part |
| The same, a second join | nothing | 16 | joined; the same |
| A client of `main` (protocol 21) | - | - | "Incompatible game versions." |

  134 members were the same both ways (read from the player's archive); the program and the `Thumbs.db` never left the
  server. Not tried: a host migration with such an archive (three programs at once).

### The servers' copies cleaned (5 December 2026)

The author's request of 5 December 2026: the copies of `Mods/Servers` (above) were never deleted, so a player who joins
many servers would keep every archive he was ever sent (the user's `C1.zip` alone: 412.1 MiB). Now each copy has a note
beside it, and the game deletes the copies it no longer needs. The note: `game/srvnote.c`; the rules: `game/srvcopy.c`;
the launcher's line and button: `platforms/pc/launcher/mods.c`. The protocol is unchanged (21).

- **Each copy has its note.** When a download makes a copy (an archive whole, `Servers/<16 hex>/<name>`, or an item's
  files that differ, `Servers/<the download's key>/<item> (downloaded).zip`), the game writes `copy.ini` in its folder:
  the archive's name, its fingerprint (its size and its central directory's SHA-256), the server it came from (its name
  and address), the date it was downloaded and the date a session last read it (UTC). Each session that reads the copy
  (the archives `modfs_session` mounts for it) sets its last read to now. The archive and its date are never touched:
  the mod cache knows an archive by its size and its date. The note is written whole or not at all (a temporary file
  renamed); a note that does not read is never trusted.
- **Only a folder with a valid note is cleaned.** Its name is 16 hexadecimal digits, its note names that folder (and,
  for an archive whole, the folder is its fingerprint's first 8 bytes), its archive is there at the note's size, and
  its fingerprint is read again just before it is deleted. Anything else in `Mods/Servers` (a file the player put
  there, a folder of another name, a note that does not read, an archive that is no longer the note's) is left as it is,
  and `log.txt` says so.
- **A copy from before the notes is adopted** at the first meeting (a copy protocol 21 made before 5 December): the
  folder's one archive under `Servers/<16 hex>/<name>.zip`, and its recomputed fingerprint is a copy's (the folder named
  by it, or an item's copy's name, `<item> (downloaded).zip`); its note is then written, the file's date as its last
  read (now when a session reads it). Nothing else is adopted.
- **When.** In `rfpc` only (never the dedicated program: it downloads nothing), at its start, before the archives are
  mounted, and once back at the menus after an online session. Never during a session, a join (its box, its download),
  a join again (`~MP Car Hold`'s return) or a download: the copies the session in progress reads are never deleted. In
  an Open-rFactor copy and on the PS Vita only, the only folders downloads go to (`plat_own_root`).
- **What goes**, in this order:
  1. a copy whose very archive the player now has as `Mods/<its name>` (the same size and directory's SHA-256): the
     session reads the player's own first, so the copy is no longer read;
  2. a copy no session read for more than `~MP Server Copies Days` days (30 on the PC and the Vita; 0: never by its age);
  3. while the copies take more than `~MP Server Copies Max` GiB (10 on the PC and the Vita; 0: no limit), the least
     recently read first, until they are back under it. A download is never refused because of the limit: it applies
     at the next cleaning.

  Each copy deleted is a line of `log.txt` (`srvcopy: Servers/<key>/<name> deleted (its MiB, from <its server>, last
  read <date>, N days ago): <why>`), then a summary; its folder is removed once empty (kept when something else is in it).
- **A copy deleted is downloaded again** at the next session on its server, with the download box as any download (the
  pieces the player's other archives hold are taken from them, as always).
- **The launcher's Mods page** (card "The Mods folder", in an Open-rFactor copy): "Servers' copies", "N archives, X GB",
  and **Empty…**, greyed while the copy's game runs. Its question says how many archives and how much, and that each one
  is downloaded again the next time its server is joined; it deletes only the folders with a valid note (the archive
  at the note's size, the note, then the folder once empty), each one in the launcher's log. Its command line:
  `Open-rFactor.exe --mods-servers` (the line), `--mods-servers-empty` (the question; with `--mods-yes`, the answer).

The note, plain text (`game/srvnote.h`; a reader of a file the player can change, so it has its fuzz target in
`tools/filefuzz`):

```
; (three lines of comment)
[Server copy]
Version=1
Kind=archive
Key=db31f41d68092094
Archive=SrvTest.zip
Size=1509227
Directory SHA-256=db31f41d68092094fbaf15dda9802483ec8b21a94fed2447fbf8a393486f6d06
Server=Open-rFactor (127.0.0.1:34417)
Downloaded=2026-11-15 01:37:23 UTC
Last read=2026-12-05 01:38:00 UTC
```
How it was tried (5 December 2026; an Open-rFactor copy marked by hand, so no entry in Windows' programs, `Headless`,
sound at 2 %):

- **The rules, at `rfpc`'s start**, `~MP Server Copies Max` at 0.001 GiB, an artificial `Mods/Servers`: four copies
  with their note (last read 40 days ago; 1 day ago, its archive the same as the player's `Mods/TestB.zip`; 2 hours; 5
  days), two from before the notes (an archive whole in its fingerprint's folder, its file an hour old; an item's copy
  `TestF_track (downloaded).zip`, ten days old), a note whose archive has another size (60 days), and the player's own
  things (a file at the top, a folder `MyStuff`, a folder of 16 hex digits whose archive is no copy's). Deleted: TestB
  (the same as the player's), TestA (40 days), then TestF (10 days) and TestD (5 days) by the size, the least recently
  read first, until 0.8 MiB were left; kept: TestC and TestE (adopted, its note written); left, each with its reason in
  `log.txt`: the five others. The emptied folders removed, the archives kept never touched (their dates the same).
  Started again: nothing deleted.
- **The launcher** on that copy: "2 archives, 782 KB" (the note whose archive changed size not counted); the question
  without `--mods-yes` deleted nothing; Empty deleted the two copies, their notes and folders, and left the rest; while
  the copy's game ran (the loopback's second join below), Empty was refused ("The game is running: empty the servers'
  copies once it has ended.") and the copy stayed.
- **On the loopback** (two `rfpc`; the host `mphost rfm=SrvTest.rfm` with its series in `Mods/SrvTest.zip`, 1.4 MiB;
  the client with another `SrvTest.zip`, `mpjoin=127.0.0.1:P mpdl=accept mpleavetrack=15`): the first join kept the
  server's as `Servers/db31f41d68092094/SrvTest.zip` and wrote its note (the server `Open-rFactor (127.0.0.1:34417)`),
  the session set its last read, and back at the menus the cleaning ran and kept it (1 copy, 1.4 MiB). Its note set 20
  days back, the second join found the copy again ("nothing to download"), and its last read became the session's date
  (the note above); the archive's date did not change.

## Step 4 — The list on the Internet: the DHT alone, home routers without a service

**What is built.**
- **The DHT** (jech's `dht`): every server and every player of the port is a DHT node (BitTorrent's mainline DHT, the
  same network Transmission and the other BitTorrent programs use). A server announces its game port under a key made
  of the port's name and its network identity, and announces it again before the DHT forgets it; a client looks the key
  up, gets addresses, and queries each server directly for its information (as the game queries its list's servers,
  `spec_multijoueur` §3.2), shown as they answer.
- **Entering the DHT the first time**: a node with no contact must be given known nodes. The port carries a few public
  BitTorrent bootstrap nodes (the ones BitTorrent clients and Transmission use; several, none indispensable: any one
  that answers is enough) and also uses any port node it already knows: a server joined by its IP, a favourite, a LAN
  server. From then on the port keeps a **cache of the DHT nodes** it met (in the port's own folder), and starts again from that cache, without the bootstrap nodes. Only a first start with an empty cache, no favourite,
  no LAN server and none of the bootstrap nodes reachable cannot find Internet servers; the LAN, the direct IP and the
  favourites still work.
- **Filling the list**: a DHT lookup converges in several seconds, and a busy key's nodes each return a limited number
  of addresses. Without any service, the port shortens it by:
  - a **cache of the servers already seen** (their addresses and information, with the time seen): queried directly and
    at once when the list opens, in parallel, as the game queries `Concurrent Server Updates` servers at a time (§10.5),
    so the known servers show in about a round trip while the DHT search runs;
  - **parallel lookups**: the key split into a fixed number of shards (a server announces under one shard chosen from
    its address; a client looks all of them up at once), so no single key holds every server and the shards' searches
    run together;
  - the favourites and the LAN search, at the same time.
- **Home routers, without a third-party service**:
  - the server opens its port on the player's **own router** by UPnP IGD or NAT-PMP / PCP, when the player allows it;
  - otherwise the page tells how to forward the port by hand, as in the game (its "Hosting Test", §3.3, done by the
    port: another port node is asked to reach the server);
  - **UDP hole punching** only through a peer of the port that both sides can reach: a server or a player of the port
    whose port is open introduces the two (each tells the other's public address, both send at once). The server keeps
    in touch with a few such reachable port nodes (found in the DHT under a separate key of the port); without any
    reachable port node, or behind a NAT that changes the port for each destination (some mobile and carrier-grade
    NATs), hole punching fails: such a player can still join servers that are reachable, but cannot host for the
    Internet. No outside rendezvous or relay service is used. (Since 1 December 2026 the two meet in the DHT itself, no
    third player needed: "Step 4: the rendezvous".)
- The platforms a server accepts (ticked at creation) in its information and the list's filter.

**The game's rule it follows.** The list's sorts, filters and refresh (§3.2), `Concurrent Server Updates` (§10.5), the
server's information (§9.3).

**The port's choices.** The DHT replaces ISI's matchmaker (§16), which is closed; the server cache, the shards and the
port's introducers are the port's.

**Security.** The DHT's messages are data, bounded and fuzzed (the port's own reader, fuzzed as a whole node); what the
list shows is only what a server answers when asked directly (the DHT gives addresses, never information); a flood of
false addresses under the key costs only queries, limited in number and in rate; UPnP only on the default gateway, its
XML fuzzed; an introducer only passes addresses, never traffic.

**How to try it.** A local DHT of several nodes on loopback (no request to the real DHT in tests): announce, lookup,
the caches, the shards, a restart from the cache with no bootstrap node; a hole punch between two machines behind two
routers through a third, reachable `rfpc`; a server behind a router opened by UPnP.

**What the author needs.** A tester on another Internet line (and, for hole punching, a third machine with an open
port). Nothing else: no account, no server.

**Questions for the author.** Answered on 1 December 2026: the public bootstrap nodes at a first start only (an empty
cache), several, none indispensable, said in the manual and on the page; the router's ports opened by a box of the
creation page, ticked by default and kept.

### Step 4: what is built (1 December 2026)

The code: `game/netdht.c` (the DHT, BEP 5), `game/netfind.c` (the port's node: its caches, its keys, its announces and
lookups), `game/netgate.c` (the router: PCP, NAT-PMP, UPnP IGD), `game/net.c` ("the Internet list": the queries'
queue, the sorts; "the Internet's ways in": the Hosting Test, the introducers, hole punching), `game/netproto.c`
(protocol 8), `plat.h`'s gateway and TCP (`plat_pc_net.c`), the pages (`apps.c`, `main.c`: the list's sorts, Stop and
status, the creation page's boxes, the network settings' Hosting Test and REFRESH LIST TYPE); the tools
`tools/netdht/dhtlab.c` (a local DHT), `tools/natsim.py` (a NAT and a router on the loopback) and `tools/netfuzz`'s new
targets. The manual's "The Internet list (step 4)" describes each piece and how it was tried.

- **The protocol, version 8**: the server's information carries the platforms it takes (three bits) and its session's
  port as the Internet sees it; a new refusal (another platform); a new message `NAT` outside any connection (the
  Hosting Test's ask, answer and probe; an introducer's registration, introduction and the punches), each field bounded
  and fuzzed.
- **The DHT**: every server and every player of the port is a node, from the multiplayer's first page, on its query or
  list socket; its caches of nodes and of servers seen in the port's folder; the public bootstrap nodes at a first start
  only; a server announces under one of 4 shards of its version's key and under the key of every version, again every 15
  minutes; the list looks every shard and that key up at once with the servers seen, the LAN and the favourites, asked
  `Concurrent Server Updates` at a time (§10.5).
- **The routers**: `~Router Port` (the creation page's box), the ports given back at the server's end; the Hosting Test
  made by a port node; hole punching through introducers (reachable servers found under their own key); its failures said
  in the list.
- **The list** (§3.2): the sorts by the game's toggle, Stop, "Searching..." and "No Games Available", REFRESH LIST TYPE,
  the platforms' filter, another version's servers shown with their version.
- **Mod downloads** on by default (`~Mod Downloads`, the author's addition of 1 December 2026; manual, "The downloads"),
  and a fault of step 3 corrected (the first join closed the music stream's file handle, which then closed a download's
  archive).

**What remained of step 4** ("Step 4: the rest": built the same day but IPv6 and the trial): the trial between two Internet lines
(the author and his tester); IPv6 (the DHT's BEP 32, the platform's sockets are IPv4); BEP 42's secure node
identifiers; a UPnP router behind which the public port differs from the internal one was trusted at its word.

### Step 4: the rest (1 December 2026)

What step 4 had left, built the same day (the manual's "Multiplayer: the rest of steps 3 and 4"):
- **The router's public port**: PCP asked again with no preference after NO_RESOURCES or CANNOT_PROVIDE_EXTERNAL; UPnP IGD
  v2's `AddAnyPortMapping` when `AddPortMapping` is refused (a box whose public address is shared forwards a range of
  ports); an `AddPortMapping` that succeeded read back from the router's table (`GetSpecificPortMappingEntry`) and not
  used, with its text, when the table does not send that public port to this machine; the public ports given back at the
  end and probed by the Hosting Test before they are announced. `tools/natsim.py --igd 2 --range LO-HI` simulates such a
  router; a client joined a server behind it at the port the router chose.
- **BEP 42**: the port's node makes its identifier from its public address once two answers agree on it (a local
  address changes nothing); the others' identifiers are checked and counted, not refused.
- **IPv6**: not built; `plat.h`'s addresses are IPv4 and the Vita's network library has none. What it takes is written
  in step 6 below.

**What remains of step 4** after its rest: the trial between two Internet lines (the author and his tester); a
connection without any setting (built the same day: the next three sections).

### Step 4: the rendezvous (1 December 2026)

The author's request of 1 December 2026: play with a friend, each at home, **without setting anything** (no port to
forward, no address to type), his box refusing UPnP (during a trial: PCP "NO_RESOURCES", UPnP IGD v2 error 501); his
decisions kept: the DHT alone, no central server, no rendezvous service, **no relay**, the port's servers only, security
first. The introducers of "Step 4: what is built" need a third player whose port is open; two players behind two boxes
had none. The code: `game/netfind.c` (the rendezvous keys, a client's announce, a server's reads), `game/netdht.c` (the
reflection: `dht_reflect_query`, `dht_reflect_answer`; BEP 43's read-only node), `game/net.c` ("the rendezvous through
the DHT"); port choices `~DHT Rendezvous` (PC and Vita 1) and `~NAT Keepalive` (15 s); protocol 10.

- **The key**: a server's own, made of the port's name, the network identity and the server's identifier, its query
  address as the DHT gives it to the clients (the address the DHT's nodes see its query socket under: its router's
  mapping); a server reads the keys of its IPv4 address (and of its router's opened port, when it has one) and of its
  IPv6 address.
- **The list**: an address of the Internet list that does not answer directly (three tries, a second apart) is a server
  behind a router that lets nobody in, or one that is gone. The client announces its list socket under that server's key
  (BEP 5's announce with the implied port: the address its own router shows the others) and asks the server every half
  second; the server reads its keys at a short interval (a lookup, then the next 2 s after it ends) and sends from its
  query socket towards every address it finds, a datagram every quarter of a second for 10 s: each router lets in the
  datagrams of an address it has sent to (UDP hole punching, both sides at once); the client's question passes, the
  server's answer comes back. 30 s at most, then the introducers (the last way).
- **The join**: the session's sockets are others, so are their routers' ways. The client's session socket learns its
  address as the Internet sees it from the DHT's nodes (a read-only ping, BEP 43; their BEP 42 "ip": the reflection);
  it tells it to the server through the list's way just opened (NAT `RDV_JOIN`, the asker's own address only); the
  server sends towards it from its session socket and answers with its own session socket's address (`RDV_OK`, reflected
  the same way and kept fresh); the client sends towards it and joins there (2 s and 6 s at most, then the join as it
  is). The same begins when the session's port stays silent 3 s while the list's answered (a server that does not say
  it is reachable).
- **The order of the ways** (the list's and the log's words, "reached ..."): directly (a server whose box opened its
  port is announced at that port: "directly, at the port its router opened"), then the rendezvous through the DHT, then
  an introducer; when none worked the log says why: this machine's router keeps its port as the DHT's nodes see it or
  not (a symmetric NAT is named), the server's then changes its ports or lets nothing in, or is gone. The list's last
  line counts the servers reached by hole punching and those not reached.
- **Keeping the ways open** (`~NAT Keepalive`, 15 s: home routers forget a UDP way after 30 s to 2 minutes, RFC 4787's
  REQ-5 asks 2 minutes): a punched list entry is asked again at that rate while the list is shown; a server shows its
  session socket to the DHT's nodes again at that rate; a session sends every second anyway.
- **A list's DHT node is read-only** (BEP 43) until it hosts: a node that lives while a list is open, behind a router
  that keeps it unreachable, has no place in the others' tables.
- **Security**: only addresses pass, never traffic; a server sends only to addresses read under its own keys or to the
  asker's own address (`RDV_JOIN` names its sender's address), a series a minute per address at most, none once that
  address reached it, 8 new series every 10 s at most; the reflection's reader is the DHT's, bounded, fuzzed
  (`tools/netfuzz`'s "dht reflection").
- **Its limit**: a router that gives another port to each address it sends to (a symmetric NAT: some mobile and
  carrier-grade NATs) defeats every hole punching; its owner's server says so once (the DHT's nodes see its ports
  change) and reads no IPv4 key; its clients say why they cannot reach it. IPv6 has no NAT: the same rendezvous gets
  through its firewall.

### Step 4: IPv6 (1 December 2026)

The author's line has IPv6 (public `2001:` addresses): his box has no NAT in IPv6, only a firewall, which the same
rendezvous gets through, whatever it does with UPnP in IPv4. Port choice `~IPv6` (PC 1, Vita 0: the Vita's network
library has no `AF_INET6`; its code still builds, IPv4 only). What step 6 listed for it, built on the PC:
- **`plat.h`**: `PlatAddr` holds either family (16 bytes, `v6`, the scope of a link-local address); `plat_udp_open`'s
  `PLAT_UDP_BOTH` opens an IPv6 socket beside the IPv4 one at the same port (`IPV6_V6ONLY`: no IPv4-mapped peer, and a
  test run binds 127.0.0.1 and ::1 side by side); `plat_udp_families`, `plat_net_resolve_family`, `plat_net_gateway6`
  (this machine's global address and its IPv6 gateway from the system's tables; nothing sent); `game/netaddr.h` compares,
  classes, writes (RFC 5952) and reads both families.
- **The DHT**: BEP 32 in `netdht.c` (`nodes6`, 18-byte compact addresses for the nodes, the values and the "ip", `want`
  asked and answered with the sibling node's nodes, BEP 42's IPv6 mask); `netfind.c` runs one node per family on the
  DHT's socket (the IPv6 one only where the machine has a global IPv6 address), announces and looks up in both (IPv6 at
  its own port: no NAT), keeps both in its caches (`node [x::y]:p`, `id6`) and resolves the public bootstrap names in
  both families at a first start only, as in IPv4.
- **The protocol (10)**: the `NAT` message's addresses carry their family; the server's information its identifier
  (`sid`, random at each opening), its IPv6 way and session port.
- **The list and the join**: a server announced in both families and answering in both is one row (its identifier);
  **IPv6 is tried first** when both sides have it, IPv4 after 4 s without an answer ("net: ipv6:" lines); the rendezvous
  and hole punching run in either family.
- **The router**: IPv6's pinholes are asked beside the IPv4 ports: PCP's MAP over IPv6 to the IPv6 gateway from this
  machine's global address (RFC 6887: a firewall's mapping is a pinhole), else UPnP IGD's `WANIPv6FirewallControl`
  (`AddPinhole`, `DeletePinhole` at the end; error 702 FirewallDisabled taken as open). Refused, nothing is lost: the
  rendezvous gets through the firewall.
- **The Hosting Test** per family: an IPv6 node probes this machine's own ports; the page shows the better of the two
  outcomes, the log both.
- **A test run** asks no IPv6 router but a test's on ::1 (`mpgateway6=`); `mpipv6=0|1` for a run without or with IPv6.

### Step 4: Windows' firewall (1 December 2026)

The first time a program receives from the network, Windows' firewall stops it with its own window; in full screen it
falls in the middle of the multiplayer's first game. The launcher (`platforms/pc/launcher/install.c`, "Windows'
firewall") gives the copy's `rfpc.exe` an inbound rule of its own when it installs or updates the copy: one confirmation
of Windows (UAC) runs `Open-rFactor.exe` once more, elevated, with `--firewall-apply`, which runs Windows' own `netsh`
(the rule of that name removed, then added for that program); a rule of that name already there for that program is
left, so an update asks nothing again; uninstalling the copy removes it. The rule is named after the copy's entry in
Windows' installed programs ("Open-rFactor-<id>"). Declined or failed, nothing changes: Windows asks with its window at
the first game, as before. `--firewall-dry-run` (tests) runs nothing and writes the commands in the log. Since
5 December 2026 the dedicated server is its own program, `dedicated.exe` ("Step 5: the dedicated server, a closed
program"): its rule, "Open-rFactor-<id> dedicated", is given and taken back with `rfpc.exe`'s, under the same one
confirmation (`--firewall-apply` takes both programs and both names).

### Step 4: how the connection was tried (1 December 2026)

On this PC, on 127.0.0.1 and ::1 only (no request to the real DHT, the public nodes or the real box), a local DHT of
20 nodes (`tools/netdht/dhtlab.c`, `--family both` for IPv6), the boxes of `tools/natsim.py` (`--proto userbox`: the
author's box as his trial saw it), two `rfpc`:
- **Two cone NATs, no UPnP** (the server's box refusing it): the list reached by the rendezvous through the DHT 4.5 s
  after the server was first asked, no introducer, no relay; the join accepted 1.0 s after JOIN, the client in the
  session 2.9 s after JOIN. The first try found two defects (the list's way opened by the DHT's own traffic on a small
  test DHT: the list's node made read-only; a join whose list answered directly timing out: the join's rendezvous over
  the list's way), corrected before the run kept.
- **A symmetric NAT** in front of the server: not reached; the client says that its own router keeps its port, so the
  server's changes them, or lets nothing in, or is gone.
- **IPv6 on ::1** beside IPv4, both boxes' firewalls, the server's refusing PCP and the pinholes: the server announced
  in both families, listed once, IPv6 first; the join through IPv6's rendezvous accepted 1.0 s after JOIN, in the session
  2.9 s after.
- **Windows' firewall**: the dry run on a trial copy (its mark only): the commands written, none run.
- **Fuzzing**: `tools/netfuzz` 180 s, 58 million inputs (the IPv6 node 2.6 million, the reflection 1.6 million, the NAT
  message in both families 12.9 million, the IPv6 firewall's description 1.3 million), no fault.

**What remains of step 4**: the trial between two Internet lines (the author and his friend: the LISEZMOI of the test
package).

### The DHT made reliable (2 December 2026)

The author's trial of 2 December 2026 (he hosted, his friend joined from home, both on protocol 11): the client found the
server's address in 1.3 to 2.8 s, but the stores failed: the server's announce under its shard was taken by one node,
the client's rendezvous deposit under the server's key by none, and the server, reading its key every 2 s, always found
it empty; the client also tried strangers the DHT gave (port 19300 and others). The author's request: "make it as
reliable as possible, and make the list come faster", **the DHT alone** (no master server, no service, no relay). The
code: `game/netdht.c`, `game/netfind.c`, `game/net.c` ("the Internet list", "the rendezvous through the DHT"),
`game/netproto.c` (protocol 12); port choice `~DHT At Start`; the tools `tools/netdht/dhtlab.c` (the real DHT's faults),
`tools/natsim.py` (`--mode pool`), `tools/netfuzz` (BEP 44). The manual's "Multiplayer: the DHT made reliable".

- **Why the nodes did not keep them** (read against BEP 5, 42, 43 and the practice of libtorrent and jech's `dht`): a
  lookup kept 16 candidates and a node that failed kept its place, so the unreachable nodes that fill a key's
  neighbourhood pushed out those that had answered and the announces went to one node or none; a query was given up at 2 s
  and its late answer (its token) refused; the announces' answers were waited for 2 s and none replaced; the friend's
  BEP 42 identifier was made twice in a second (two nodes saw one public address, two others another; two answers were
  enough, and one node could vote twice); nodes that had only queried this one started lookups; a node moving from the
  list's socket to the server's kept tokens that belong to the old address (libtorrent's token is made of the asker's
  address and the key, jech's of its address and port). And a node that answers an announce has not always kept it:
  libtorrent drops it in silence when its tables are full, jech's `dht` says it took what it did not, on purpose.
- **Lookups**: 48 candidates, the failed ones make room first, an answered one never; a node silent for 2 s is passed
  over, its answer taken until 10 s; only nodes that answered start a lookup or fill an answer; 32 lookups at once.
  BEP 42: one vote per node, three nodes and two thirds of those that told, one change at most in a run.
- **Stores** (`dht_store`): the announces go to the 8 closest nodes that gave a token, then as many spares as did not
  take it within 2 s; the key is then read back by a new lookup and the nodes holding this machine's address are counted
  (the log says it: "8 node(s) took this server's address, 5 hold it read back"). A server's keys (its shard, the key of
  every version, the introducers') are announced again in 90 s while fewer than 4 nodes hold them, then every 10 minutes
  (the nodes keep 30). The client's rendezvous deposit is stored and read back again 10 s after the last ended, all
  along the rendezvous, now 150 s (30). A refusal is named in the log with the node's error, the first six.
- **Watches** (`dht_watch`): a server reads each of its rendezvous keys at their 12 closest nodes that answered every 2 s,
  its lookup made again every 30 s or when fewer than 4 answer (it ran one lookup at a time, 2 s after the last ended).
- **Strangers left out**: an address of the DHT that did not answer directly is used for a rendezvous only once proven a
  server of the port: a server stores its own address under each of its rendezvous keys (a BEP 5 announce: a node takes
  it only from that address, with the token it gave it), and the client stores its own there only once it finds the
  server's, given by a node that does not give it for a random key too (a node that lies gives the same addresses for
  every key); nothing is sent to that address meanwhile but its three direct queries, and it is left out after 40 s
  without the proof. The servers already seen, the favourites, the addresses typed and the players met need none.
- **BEP 44** (signed mutable items, ed25519, Monocypher's): the port's node keeps the items others put (64, two hours,
  BEP 44's checks and error codes) and gets and puts its own. A signed item cannot vouch for a server found by its
  address alone: its target is SHA-1 of its public key and salt, and a BEP 5 value is an address and nothing else, so a
  client that never met a server has no key to look its record up with. It serves **the players who met**.
- **The players who met** (protocol 12): each machine has a key (`player_key.txt`, made once) and puts a record signed
  with it (its DHT socket as the IPv4 and IPv6 nodes see it, whether it hosts), again when that changes and every 20
  minutes; the host's key is in its information, the client's in JOIN with its list socket's address (kept only on the
  join's own host). After a game each side remembers the other (`players_met.txt`, 16): a list asks the hosts met within
  30 days at their last addresses at once, and looks their records up; a server reads its players' records every minute
  and sends a datagram towards each one's list socket every 15 s (its router then lets that player's queries in). A
  record is believed only when its signature holds under the remembered key.
- **Faster**: `~DHT At Start` (PC 1, Vita 0) starts the node at the main menu, its cache asked again at once (the dead
  nodes not written again; 500 good nodes kept, written every 30 s); the list's socket keeps its port from one run to the
  next (`list_port.txt`: a router that keeps a socket's port shows this machine at the same address again); the servers
  seen and the players met asked at once, the lookups together; the rendezvous begun at once with the list, 8 at once; a
  node that no node answered asks its start again every 5 s.
- **The list in seconds** (the user's requirement of the same day: "the list within 10 seconds", the rendezvous before
  the click): a server puts, under each of its query addresses A, a BEP 44 item whose key pair is made from the network
  identity and A (a list that found A computes it; it vouches for nothing by itself), its value holding the server's
  information, its own key K and K's signature over A and that information; it stores its address under the key of A
  and K (taken only from A's address). A list looks the record up at once beside its direct queries, checks K's
  signature and finds A under the key of A and K from an honest node (`dht_prove`): the server is shown then, with that
  information, "rendezvous, connecting N s" (in the log only since 4 December 2026: "The server list: the name
  alone"), answering or not; an address without such a record is never shown before it
  answers; a record not put again for 10 minutes is a server gone (it is put every 2), and a row that does not answer
  within 20 s is taken off (it comes back when it answers). The rendezvous begins at once with the list (it was after
  three unanswered queries), the server reads its
  keys every 1.5 s at their 16 closest nodes, the deposit also goes to the nodes that see a line of two addresses under
  its other one; a join from a row still connecting waits 30 s for its way. The 150 s window stays, in the background.
- **How it was tried** (on the loopback only): a local DHT of 60 nodes that behaves like the real one (`dhtlab`: 30 %
  silent from 15 s, 25 % taking announces and keeping nothing, 15 % with short-lived tokens, 10 % adding two addresses
  of nobody to every answer, 3 % of the datagrams lost, 20 to 150 ms each way), the host behind a box like the author's
  (`natsim.py`: cone NAT, port-restricted filtering, `--proto userbox`), the client behind a line of two public
  addresses (`--mode pool`), 10 trials each, the same conditions: `main` (protocol 11) joined 1 of 10 (the server shown
  in 2 of 10, 7.6 and 7.7 s; the other eight lists empty after 90 s: a client whose one bootstrap answer was lost stayed
  alone, a join through the two addresses timed out); this change joined 10 of 10, the server shown 0.4 to 6.1 s after
  the list opened (median 2.4 s), in the session 2.4 to 2.5 s after JOIN (the click 3 s after the row showed). The liars'
  addresses were never shown nor sent anything beyond three direct queries (24 proofs refused); the rows of the servers
  closed in the minutes before were taken off after 20 s (7). On the DHT alone (150 nodes, harsher faults), an announce
  was taken by 4 to 8 nodes before (mean 6.0), 7 to 8 now (mean 7.9), read back held by 2 to 7. Fuzzing: `netfuzz` 120 s,
  23.8 million inputs, no fault (BEP 44's get and put through a node, a player's record's reader).
- **What remains**: the trial between the two lines (the LISEZMOI of the test package); a server still sends
  its series of punches towards an address a lying node put under its key (bounded: 10 s, once a minute, 8 new ones
  every 10 s); a symmetric NAT in IPv4 is still out of reach; a server closed without the time to put a last record
  shows as a ghost row for 20 s within 10 minutes; the lab's lookups from a node of a 150-node DHT with half its nodes
  silent did not end within 30 s (a lab's limit, not measured further).

### The host who leaves, his own server, the boxes and the client's car (2 December 2026)

The author's trial of 2 December 2026 (protocol 12, two PCs over the Internet): his friend found the server in seconds
and they drove; then the author left the session, opened JOIN and saw his own server in the list (remembered in
`servers_seen.txt` at a virtual private network's address and at another of his IPv6 addresses), chose it: the port
closed his server (the friend saw "*** The server closed") and joined the author's own addresses: "Join timed out.", on
a page nothing could close. His log also showed the friend's car at 0.2 to 1 state a second for minutes, hidden and
shown again every 2 s. The code: `game/main.c` (`leave_session`, the boxes' keys, the menu of Escape online),
`game/net.c` (`server_gone`, `net_session_lost`, `own_server`), `game/apps.c` (LOAD GAME), `game/nav.c` (the failure
page's button), `game/race.c` (the menu of Escape, the monitor's replay); port choices `~MP Box Keys` and `~Online
Monitor Replay`; `spec_multijoueur` §8.8.1. **Protocol 12, unchanged** (no message changed). The manual's "Multiplayer:
the host who leaves and his own server".

- **What the game does** (§8.8.1, read in the executable): the session's leave (`sub_4BDA30`: LEAVE TRACK, the main
  menu's "Check, then goto Main") closes the network in multiplayer (`sub_522940`, the transport leaving its session
  `sub_615FF0`): a host who leaves closes his server, without any confirmation. Each client sees its session gone
  (`sub_533310`), says "Connection lost" in the chat (`sub_521680`) and 5 s later leaves for the main menu. The JOIN tab
  opens the monitor while a multiplayer session is loaded (`sub_4BE390` case 10): the game never shows a host his own
  running server. There is no host migration (step 5).
- **The port now**: the same. Leaving the session closes the network (the clients get the server's farewell, the
  router's pinholes are given back); a client whose server is gone (its farewell, a boot, 25 s without a word) says
  "Connection lost" and goes back to MAIN MENU 5 s later. No confirmation, as the game. Until step 5 a session ends with
  its host (since 3 December 2026, with `~Host Migration` at 1, leaving passes the server to its backup and `/close`
  closes it as here: "Step 5: what is built").
- **His own server in the list**: known by the server's identity, never by its address (a virtual private network,
  several IPv6 addresses, the LAN): the server's information carries its opening's identifier (`sid`, new at each
  opening) and the host's key. The running server of this machine is shown "[your server]" (since 4 December 2026 not
  listed at all: "The server list: the name alone") (`port_tr`, in the game's
  languages), is never remembered among the servers seen nor taken as an introducer, and LOAD GAME with a multiplayer
  session loaded goes back to its monitor (the game's JOIN tab), never closing a server behind its players' backs.
  Another server under this machine's host key (an old one, its record still in the DHT) is never listed. Joining
  another game while hosting: as the game, leave the session first (which closes the server).
- **The failure page** (`JOIN FAILURE PAGE`: "Join timed out." and the refusals): its one button, Back
  (`GENERIC_BUTTON_NORMAL`, Do_Page `MPLOBBY_MINI_CHAT`), opens the list page that holds the IRC lobby's small chat; the
  port hides every button that opens one of the lobby chat's pages (their tabs), so Back was hidden, and the page has no
  `EnterTarget` nor `EscTarget`: nothing closed it, in the game's menus or in a theme. A button alone on its row that
  opens such a page now opens the page without the chat (`MPLOBBY`) and stays shown (the only one in the game's menus).
  `~MP Box Keys` (PC and Vita 1): on that page, `NO_PLAYER_CARS_PAGE` and `MULTI CLIENT PASSWORD ENTRY`, Enter and Cross
  (A) press the page's button (not on the password page, whose Enter is the text's), Escape and Circle (B) go back to
  the list, before the game's menus and the themes read the frame; the port's download box takes Enter (Download),
  Escape (Refuse) and Cross at the pointer.
- **The client's car that blinked**: the client's session waited, so its clock and its car's states stood still, and the
  host hid the car once its latest state was 2 s old. Two causes: the menu of Escape paused the session online (the game
  pauses only off the network, `sub_4BD440`), and the monitor's instant replay (`Auto Monitor Replay`) played with the
  session waiting (the game plays it while the session goes on, `sub_44DDE0`; the port's replay poses the player's car,
  the one the network sends). Online the session now goes on under the menu of Escape (which closes as Cancel once the
  car moves faster than 4 m/s with `Must Be Stopped`, as the game), and `~Online Monitor Replay` 0 (PC and Vita) does
  not play the monitor's replay online. A window without the focus was not a cause: the port never pauses online for it.
- **How it was tried** (127.0.0.1 only, two `rfpc`, Brianza_JR, `OWChallenge06`, `nopad`, sound at 2 %): the host's
  server shown "[your server]", LOAD GAME back to the monitor with the server running; the host leaving: the client's
  "Connection lost" then MAIN MENU 5 s later, the host's list empty after it; the failure page closed by the mouse,
  Enter, Escape, A and B in the game's menus, by the keys and the pad in the desk theme, by the pad's Cross on the Back
  each of the seven themes draws. The client's car states the host took in: before, 2.6 and 0.8 a second under the menu
  of Escape, 1.0, 0.4 and 0.6 during the monitor's replay (the car hidden at 2.02 s old four times in 10 s); after, 10.2
  a second throughout, never hidden. Test words `mpleavetrack=T`, `mpthenlist`, `mpownlist=T`, `mpboxtest`.
- **What remains**: the host's migration (step 5); the trial between two PCs (the LISEZMOI of the next package).

### Step 4: the inventory

| `spec_multijoueur` | What the game does | The port |
|---|---|---|
| §2 | `Multiplayer Enum Type`, `Gamelist AutoRefresh (LAN)`, `Concurrent Server Updates`, `Game List Sort Method` | done: the Internet list's type, the refresh at the page's activation (and the Internet list's by itself, `~Internet List`), the queries' limit (`sub_538AC0`), the sorts kept |
| §3.2 | The Internet list from the matchmaker; the LAN search; Add server; the favourites | done: the DHT's list with the LAN, the favourites and the servers seen at once |
| §3.2 | The sorts, Refresh, Stop, the status texts | done (`sub_535BD0`, `sub_535950`, `sub_4DE470`, `sub_4DDBE0`); the order a click gives first: the port's (not in the executable) |
| §3.2 | A server of another version | done (step 3 on the LAN; now the Internet's, by the key of every version) |
| §3.3 | The Hosting Test (`sub_529A30`) | done by the port: a port node probes the ports; the game's three texts |
| §3.4 | The creation page | done: the port's boxes (the router, the platforms) and their line |
| §10.5 | `Concurrent Server Updates` | done |
| §16 | The matchmaker, its firewall test, `Announce Host` | replaced by the DHT and the Hosting Test made by the port (no service) |
| — | (the port's) the router's public port, BEP 42 | done ("Step 4: the rest") |
| — | (the port's) the rendezvous through the DHT (no third player), the ways' order and their keepalive | done ("Step 4: the rendezvous") |
| — | (the port's) IPv6: BEP 32, the sockets in both families, the pinholes, the Hosting Test per family | done on the PC ("Step 4: IPv6"); the Vita stays IPv4, Android with step 6 |
| — | (the port's) Windows' firewall: the copy's rule given by the launcher | done ("Step 4: Windows' firewall") |
| — | (the port's) the DHT made reliable: stores read back, keys watched, strangers left out, BEP 44, the players who met, the list faster | done ("The DHT made reliable", protocol 12) |

---

## Step 5 — Host migration, reconnection, the dedicated server, remote administration

**What is built.**
- **The dedicated server**: `rfpc` with `Headless=1` and no player, the game's `Dedicated Target Rate`, `Pause While
  Zero Players`, the automatic advance (`Delay Between Sessions`, `Delay After Race`, `Allow Hotlap Completion`), the
  circuit list, and the **votes** the game offers only there (§5.2, §7).
- **Administrators by a key**: an administrator is a key pair the server knows (Ed25519); `/admin` with a password
  stays possible as in the game (§5.1), over the encrypted channel; the super-administrator role kept; remote
  administration from a client's pages and slash commands.
- **Reconnection**: a dropped player keeps his slot; the AI drives his car (the port already hands the player's car to
  the AI; on the host, as for the host's other AI) for a delay the server sets; he takes it back with the session's
  secret token (or his key pair) on rejoining, his machine taking the car's state from the host. The results mark the
  AI's laps as the game marks mixed control (`ControlAndAids`).
- **Host migration**: the server names a backup in advance (reachable, a PC preferably); the backup keeps a copy of what
  the server owns (the session, the clock, race control, the standings, the weather, and the AI cars it simulates)
  refreshed by the host; the human cars stay on their drivers' machines, which send their states to the backup instead.
  When the host is gone, the backup announces itself to the clients and in the DHT within one or two seconds and goes on.

**The game's rule it follows.** The dedicated server's options and the votes (§5, §7), the leaving driver's laps
(§8.8: the game gives them back on the same name, `Unique ID`, VEH and upgrade code; the port keeps the car meanwhile).

**The port's choices.** Migration, AI-held reconnection and key-based administration do not exist in the game.

**Security.** The token is random (128 bits), sent only inside the encrypted channel, valid for one session and one
slot; a key-pair identity never leaves the player's machine; the backup is chosen among nodes that passed the
checks; a migration's announcement is signed with the session's key.

**How to try it.** Three `rfpc` on loopback (host, backup, client): the host killed in the race; a client's cable
pulled and plugged back; the dedicated server run for hours with joins and leaves.

**What the author needs.** A spare PC or a free virtual machine for the dedicated server.

**Questions for the author.** Answered on 1 December 2026:
1. The default AI-held delay (the game's own drop is immediate): **5 minutes by default, the host can change it**
   (`~MP Car Hold`, 300; the host's `/carhold <s>`).
2. Is a backup on a client that also races acceptable, or only a dedicated one? **A client PC that races and can be
   reached is an acceptable backup** (the backup is chosen among the clients that passed the checks, a PC first). The
   answer of 1 December 2026 preferred a dedicated server when there was one; **the author decided on 3 December 2026
   that the server never moves to a dedicated server, nor from one** ("no, we never migrate to a dedicated server"; "Step
   5: no migration on a dedicated server").

### Step 5: what is built (3 December 2026)

The code: `game/net.c` ("step 5: the server that moves", "step 5: the driver who comes back", "step 5: the
administrators by a key"), `game/netproto.c` (protocol 13: `NET_MIGRATE` and its state's records, `NET_SEAL`, the
session key, the reconnection secret and proof, the player key's signature in `JOIN`), `game/netauth.c` (Ed25519, sealed
boxes of any length), `game/netfind.c` (the player key's signature), `game/results.c` (the laps' control words of a
held car), `game/physics.c` (an AI that takes a moving car), the port choices `~Host Migration` and `~MP Car Hold`
(`port.h`, hidden in the launcher), `tools/netfuzz`'s targets `migrate`, `migrate: the server's state records` and
`seal`. The manual's "Multiplayer: the server that moves and the driver who comes back" describes each piece.

- **Host migration** (`~Host Migration`, PC 1, Vita 1; 0 the game's: the server closes with its host, §8.8.1,
  `sub_4BDA30` → `sub_522940`). The server makes a session key (Ed25519) at its opening and names a backup among its
  clients that passed the checks and drove 10 s (a PC first, then the shortest round trip), signed with that key; the
  backup makes its own key for the epoch, asks the other clients each 2 s (its reach) and receives each second, sealed
  under its channel key, what a client does not follow: the other clients' connections and rights, the field cars the
  server's AI drives (inner state, gear, scoring), the held cars, the drivers who left, the options, the passwords' keys,
  the administrators' keys. The server silent for a second, the backup asks the clients; when they do not hear it
  either (or the host passed it on purpose) it takes the server over: the same session, clock, race control, standings
  and weather, the old server's AI cars driven on from where they are shown, its query port open, the DHT announced,
  the router asked. It announces itself signed with its key of the epoch; a client refuses an announcement not signed by
  the key the session key named, keeps a server it still hears, and follows with one line ("<name> takes the server
  over: the session goes on."), no menu, no load. Only a server a player opened from the game moves: a server of the
  dedicated program never does ("Step 5: no migration on a dedicated server"). Measured on the loopback: the host killed in the race, the backup the
  server 1.00 s after its last word, the other client following 1.004 s after its own last packet from the old one.
- **The host who leaves**: leaving passes the server (the port's choice, the author's trial: a host who leaves means the
  session to go on); no confirmation box (the game asks none: §8.8.1); `/close` closes the server for everyone as the
  game's leaving does. The old host who comes back finds the moved server in the list (its information carries its real
  port) and takes his car back as below.
- **Reconnection** (`~MP Car Hold`, 300 s by default, the host's `/carhold <s>` from 0 to 3600; 0 the game's: the car
  unloaded at once, §8.8). **In a race only** (the author's rule of 3 December 2026, after his trial: the AI took a car
  over in practice): in practice, qualifying, the warm-up and a test day the lost connection is closed and the car goes
  as the game's (§8.8). In a race, a driver who leaves or whose line goes silent keeps his place: the server's AI drives
  his car from where it is shown. His machine kept the random 128-bit secret the server sealed to it at his join (under the
  join's channel key); his next join proves it (a keyed BLAKE2b of that join's cookie, nonce, key and slot), or proves
  his player key (Ed25519, proved at his first join); never by his name. His machine takes the car's state and laps where
  the AI left it (a hot swap's way, `sub_52D580`), the results marking the AI's laps `AIControl` and those of the changes
  `MixedControl` (`ControlAndAids`). A wrong proof joins as any other driver ("Not Ready In Time For Race" in a race).
  Past the delay, the game's rule: the car removed, its laps kept for a join with the same name, `Unique ID`, VEH and
  upgrade code (`sub_52A480`, `sub_530820`). A client without a car (a spectator, a driver back until his car is his)
  gets the field's full states in turn: the relay's half in full went always to the same slots, and a short form needs
  a full one before it (the field's second half was never shown to him, his held car among it).
- **The administrators by a key**: `admin_keys.txt` in the server's profile folder (`super` or `admin`, the player key's
  64 hexadecimal digits that `/mykey` shows on the player's machine, a name); a driver whose join proved one of them is
  that administrator at once. `/adminkey <name> [admin|super|none]` (the super-administrator, the host) writes it.
  `/admin <password>` stays as in the game (§5.1, regular and super, three regular at most), **sealed**: every slash
  command a client types travels in `NET_SEAL` (XChaCha20-Poly1305 under the join's channel key, a count against
  replays); a command in clear is refused.
- **Remote administration**: an administrator's commands from his chat (§4.3's, and the port's `/boot <driver>`,
  `/addai`, `/restartrace`, `/restartweekend`, `/nextsession`, `/carhold`, `/adminkey`); on a client administrator the
  monitor's Boot, Add AI, Restart Race and Restart Weekend send them. The rights survive a migration (each client's in
  its record, the passwords and the keys in the state; the new server keeps the list for the session, its own file
  untouched).
- **Security** (the plan's rules): the secret random, 128 bits, sent only sealed in the channel, valid for its session
  and its slot (a new one after each return); a private key never leaves its machine (the session's, the backup's of the
  epoch, the player's); the backup chosen among the nodes that passed the checks; the announcement signed by the key the
  session key named; the channel itself never leaves the server (a client and the backup derive the next epoch's key from
  it, `mg_chan_next`); every new reader bounded and fuzzed. **Protocol 13** (12 before).

**What the game does** (H): §8.8.1 the server closes with its host, no confirmation, the clients' "Connection lost" and
the main menu 5 s later (`sub_533310`); §8.8 a departed driver's car unloaded, his laps back at a later join
(`sub_52A480`, `sub_530820`); §5.1 the administrators by the two passwords, the chat in clear. Everything else of this
part is the port's, each behind a port choice or a command the game does not have.

### Step 5: how it was tried (3 December 2026)

On this PC, 127.0.0.1 only, three `rfpc` without a window (`Headless=1`), Brianza_JR, `OWChallenge06`, 3 AI, `nopad`;
the logs kept with the work's captures, outside the repository.

- **The host killed** (`T1`; the host `mpvanish=170`, the race under way): Alice, the backup, heard nothing for 1.001 s,
  asked Bob, who did not hear the host either, and took the server at the session clock 126.017 s, the host's last
  word at 125.017 s (1.00 s); Bob followed her announcement 1.004 s after his last packet from the host, the three AI
  cars driven on at Alice's. Alice leaving later passed the server to Bob (epoch 2) at once.
- **The host who leaves, the old host back, the administrators** (`T5`; three `rfpc`, the host `mpleavetrack=60
  mpthenlist`): Alice `/admin <password>` sealed, "has become an administrator"; Bob `/mykey`, his `/carhold 100` refused
  before the host's `/adminkey Bob` and taken after it (`/carhold 200`), his monitor's Add AI sent sealed and an AI car
  added. The host left at 60.000 s: Alice's server at once (`GO`), Bob following 3 ms later; the host's car held by
  Alice's AI; the host back through the list took it at 63.534 s where the AI had it (132.4 km/h, 14.35 l), his
  super-administrator's key carried by the `ADMKEY` records ("is an administrator by his player key (super)"). Bob's
  line cut at 170 s for 27 s (he was Alice's backup): Alice held his car at 195 s (25 s of silence), gave him up as the
  backup and named the old host; Bob back through the list proved his secret, took his car back with its 2 laps at
  203.433 s and was an administrator again by his key. His machine had no state of the car to take it from: the relay to
  a client without a car always sent the same half of the field in full (below, fixed and tried again in `R2`).
- **Back with the state, a stolen claim, the hold over** (`R2`, after the relay's fix; the host's `/carhold 40`): Alice's
  line cut at 60 s for 27 s: her car held at 25 s of silence, she given up as the backup (Bob named), back through the
  list, her secret proved, her car hers at 93.534 s where the AI had it (stuck off the track, 0.9 km/h, 14.33 l) and no
  longer "from its garage". Bob (`mpretake=5`: a wrong secret and no player key, his name the same) cut at 100 s:
  "Bob claims the car of slot 5: refused (not its secret)", "Not Ready In Time For Race" as any joiner in a race; 40 s
  later "Bob's car (slot 5) leaves the session: its hold is over (1 laps kept for his return)".
- **Before** (`T2` to `T4`), each run found one thing fixed in the code above: the moved server's real port in its
  information (the list's join timed out); the next epoch's channel key derived on both sides (the new backup refused the
  state); the backup the server gave up still acting as one (two servers); a lone backup taking the server after 2 s
  (now 10 s); a returning client who never said ready.
- `tools/netfuzz` (its self-test of 140 seeds, then 300 s: 59 496 325 inputs, no fault; `migrate` 1 357 449, its records 912 779, `seal` 912 130) on the new readers: `migrate`, the state's records (with
  `ADMKEY`), `seal`; no refusal of a good message, no crash, every reader within its bounds.

### Step 5: the dedicated server and its votes (3 December 2026)

Since 5 December 2026 the dedicated server is its own program, `dedicated.exe`, closed, and the code this section and
the next ones name for it (`main.c`'s dedicated server, `net.c`'s list, pause, advance and votes, `netded.c`,
`plat_pc_server.c`) is its own files: "Step 5: the dedicated server, a closed program". What it does is unchanged.

The code: `game/main.c` ("Step 5: the dedicated server": the word `+dedicated`, the start without a player, the loop at
`Dedicated Target Rate`, the next circuit, the end; a client's join again), `game/net.c` ("the dedicated server": the
circuit list, the pause, the automatic advance, the votes; the dedicated bit in the server information; `/vote` and
`/callvote` sent to a dedicated server), `game/netded.c` (the rules that need no session: the list's file, a vote's
line, the yes needed, a circuit's name matched, a session's end), `game/netproto.c` (protocol 14: `BYE`'s reason 7),
`game/race.c` (the server's pause, the session's end and the race's time since its green), `game/apps.c` (the vote
pages' buttons, the catalogue's events), `game/results.c` (`<Dedicated>`), `platforms/pc/launcher/settings.c` and
`ui/` (the Play page's "Dedicated server"), `tools/netfuzz`'s targets "dedicated: the circuit list's file" and
"dedicated: a vote's command". The manual's "Multiplayer: the dedicated server and its votes" describes each piece;
the PC manual's §61 its command line.

- **The program**: `rfpc --Headless 1 +dedicated` (the launcher's Play page: "Dedicated server", then "Stop the
  dedicated server"). The profile's multiplayer series, its circuit list (`Dedicated<rFm>.ini`, the game's file and
  form; every track of the series when it is empty, written when it is missing), the profile's `Multiplayer.ini`; no
  player's car, no window; the loop at `Dedicated Target Rate`. The circuits are the series' tracks as the menus'
  catalogue lists them (the same functions as the circuit page): whatever the catalogue leaves out (the mods outside the
  `Mods` folder, the user's rule of 3 December 2026, done in its own branch), the dedicated server leaves out too.
- **The game's options and rules** (`spec_multijoueur` §7.1, §8.6, read in `rFactor Dedicated.exe`): `Pause While Zero
  Players` (paused while no client or no human car), the end of a session (`Allow Hotlap Completion`, the race's
  rules), `Delay Between Sessions` and `Delay After Race`, the next circuit of the list after the race, the weekend
  again when a session ends without a human car, the next session otherwise.
- **The votes** (§5.2.1, the dedicated program's `sub_500870`, `sub_5005C0`, `sub_508EE0`): every command and button of
  the game, its checks in its order, its texts, its 45 s, its needed yes, its actions; one vote per player proved by his
  connection, his car's slot or his player key, never by his name. On a player's server the game's own answer: "Voting
  not available on non-dedicated servers".
- **The next circuit, the port's way**: the server closes for its clients with `BYE` 7 ("The server loads the next
  circuit: <event>"), loads it, opens again; the clients join it again by themselves (every 5 s for 2 minutes, their
  car kept). The game changes the track under the live connection (§8.1, subtype 3), which the port's session does not
  have.
- **Remote administration**: step 5's administrators (password or player key) on the dedicated server, its
  `/shutdownserver`.

**What was left of step 5** (its second part, done on 3 December 2026): the **two machines' limit** (below; "Step 5: the
two machines' return") and the host's own car at a hot swap ("Step 5: the host's own car"). The dedicated server as the
preferred backup of a player's server, planned here, was dropped by the author on 3 December 2026: a server never moves
to a dedicated server, nor from one ("Step 5: no migration on a dedicated server").

**The two machines' limit, weighed** (3 December 2026). A lone backup whose own line is cut for more than 10 s takes the
server while the host still runs: two servers, each holding the other's car. Of the two ways out, the dedicated server
deciding needed it as the backup (dropped since: "Step 5: no migration on a dedicated server"); the return to the first
server when the two see each other again (the
new server, still without a client of its own, finding the old one answering its queries, closes and joins it again,
its car held there and its secret proving it: the join again of the dedicated's next circuit, `net_rejoin_take`, is
the piece it would use) needs each side to know which one goes on (the old host answers the lone server's queries too,
and a third player may have joined either) and a trial of a cut line on two machines. Done the same day: the first server
goes on, the other returns to it ("Step 5: the two machines' return").

### Step 5: the dedicated server's page (3 December 2026)

The user's request of 3 December 2026: the dedicated server gets a section of its own in `Open-rFactor.exe`, just under
Home, where everything a multiplayer server defines is set. What the game's dedicated program sets, page by page and
file by file, is `spec_multijoueur` §7.2 (read in `rFactor Dedicated.exe`: `sub_506BA0`, `sub_50B090`, `sub_50BA80`,
`sub_507B20`, `sub_507350`, `sub_500060`).

- **Its own profile**, as the game's: `rfpc +dedicated` starts on `UserData/DedicatedServer/DedicatedServer.plr` (made
  when it is missing), its `Multiplayer.ini`, its `Dedicated<rFm>.ini` and its `rfvita_options.ini` (the port's network
  choices for that server only), no longer the player's first profile (`game/apps.c` `apps_profile_want`,
  `game/main.c`). The list's `[SETTINGS]` `MaxClients=` is the room (`game/netded.c`, `net.c`); its AI drive the
  classes the server allows (`MULTI Allowed Vehicles`, the career's `MultiPlayerFilter`: `apps.c` `pool_fill`); every
  server's practice 1, qualifying and warm-up take `Multiplayer.ini`'s lengths and qualifying's laps (`Practice 1
  Time`, `Qualifying Time`, `Warmup Time`, `Qualifying Laps`; `race.c` `build_sessions`, `spec_seances` §3.1).
- **The page** (`platforms/pc/launcher/dedicated.c`; `docs/PORTING_PC.md` §61.2): every key of §7.2 with the game's
  values, bounds and defaults, in the files above, a line changed in place; the series from the copy and its `Mods`
  archives (`~Mods Folder Only` applied), its classes, its circuits chosen and ordered; Start (no window) and Stop; its
  state, its drivers and its log; the administrator's next session, restarts, an AI added, a driver kicked, a message.
- **The channel** between the page and the running server is two files of its run folder (`dedicated.status` written
  each second, `dedicated.cmd` taken each second as its administrator's chat line: `main.c` `ded_channel`): nothing is
  opened on the network for it, and the commands are the ones an administrator already has (`net.c` `command_host`).
- **Left**: a client's own car checked against the classes allowed (the AI's are); the running page's "Go To Next
  Race" and "Ban" (the votes have them); `~Host Migration` is not on the page (a dedicated server has no host to
  replace).

### Step 5: how the dedicated server was tried (3 December 2026)

On this PC, 127.0.0.1 only, at most three `rfpc` at once without a window (`Headless=1`): the dedicated server
(`--Headless 1 +dedicated`, the profile's series `F1_2000_RVR.rfm`, its list cut to two circuits, `sesmins=2`, `Delay
Between Sessions` 5, `Delay After Race` 10, `Allow Hotlap Completion` 1, the warm-up off, 2 race laps), clients joining
by its address; `nopad`; the logs kept with the work's captures, outside the repository.

- **Alone** (`probe`): the list written with the series' 37 events ("written: every track of the series"), the first
  circuit loaded and the server open in 35 s, paused at once ("paused, no player in a car (0 client(s), 0 human
  car(s))", said once), ended 1 s after `dedicated.stop`.
- **A weekend with two clients** (`A`): the first join woke it ("running again"). Bob's `/vote yes` before any vote:
  "Vote ignored: There is no vote in progress". **Won**: Alice's `/callvote nextsession` at 70 s of practice ("1 vote
  needed to pass", 60 % of 2 voters + 1), Bob's yes, "vote PASSED", the qualifying at once. **Lost**: Alice's
  `/callvote restartweekend` in qualifying, her own `/vote yes` again ("Vote ignored: You can only vote once per
  issue"), Bob's no: "failed (1 yes, 1 no, 2 needed)", the weekend not restarted; a `/callvote bogus` answered "Unknown
  vote command" to her only. The qualifying ended alone at its clock's end ("session 5 over"), the race after the 5 s;
  the two cars left on the grid without a driver, the race was over by the game's third rule (300 s from the green, no
  lap, every car stopped); 15 s later "Dedicated server prepping event: Joesville Runabout", the clients told "The
  server loads the next circuit", the track loaded and the server open again; both clients joined again by themselves
  once it was open ("joining the dedicated server again", "joined 502 ms after JOIN") and loaded the track. A test run's join sent its ready message
  only from its own steps: the two stayed without a car (fixed: the join again sends it, tried in `B`). Carol arrived
  on the second circuit (a car, "running again"), left cleanly 60 s later (her car held by the server's AI, the server
  paused: no human car in it); `dedicated.stop` ended the program. The new circuit's start at zero players also began
  its weekend again once (fixed: a new circuit counts as started).
- **The next circuit, departures, the pause, the end** (`B`, after those fixes; `~MP Car Hold` 20 s in the dedicated
  server's profile, an `Admin Password`): Alice `/admin <password>` ("has become an administrator"), her `/callvote
  nextrace` "proposed by Alice (ADMIN): vote PASSED" at once (an administrator's call needs one yes), "Dedicated server
  prepping event: Joesville Runabout", the server open again and paused, Alice and Bob back with a car 10 s after the
  vote ("running again (2 client(s), 2 human car(s))"), the new circuit's weekend not started again.
  Bob left cleanly (his car held by the server's AI 20 s, then "Bob left the game"), Alice too: "paused, no player in a
  car (0 client(s), 0 human car(s))", "no human car: the weekend again", once. Carol came (an arrival: "running again"),
  `/admin <password>`, `/shutdownserver`: "Server shutting down", the program ended, Carol "Connection lost" and the
  main menu 5 s later, as the game's; the server was not passed to her (the first run of `B` had passed it: fixed,
  `net_ded_close`).
- `tools/netfuzz` (its self-test of 154 seeds: the two new targets' seeds and the game's examples of the list, the
  lines, the yes needed and the circuit's match; then 180 s: 36 871 844 inputs, no fault; the circuit list's file
  658 271, 177 908 accepted; a vote's line 1 914 153, 40 733 accepted). zig's toolchain has no AddressSanitizer for
  Windows: UndefinedBehaviorSanitizer and the input at the end of a guarded page (a read past it stops the run), as
  every target of `tools/netfuzz`; the CI's Linux job runs libFuzzer with AddressSanitizer on the same targets.
- The launcher: its texts in the 26 languages (`gen_ui_data --check`: 0 to translate), `--check-fit`: 0 texts out of
  their box on 3,510 screens.
- The vote page in the seven themes (`themetest`, each theme): `VOTE_REMOTE_SERVER` drawn by the theme, its 11 buttons
  drawn where they take a press, 0 not, in desk, engineer, paddock, pitwall, retro, telemetry and timing.

### Step 5: several dedicated servers, and the game beside them (3 December 2026)

The user's request of 3 December 2026: the game starts while a dedicated server runs and joins it; the launcher stays
open; several servers saved on the page, and several running at once, each with its own ports, buttons and state.

- **The lock**: `rFactor Dedicated.exe` takes no named lock (`spec_multijoueur` §7.3: its `CreateMutexA` calls are
  unnamed; only the game takes `Global\rFactor_APP_MUTEX_`). `rfpc +dedicated` now does the same (`plat_pc.c`
  `single_instance`: "no single instance's mutex (rFactor Dedicated.exe takes none)"); the game keeps one game at a
  time. Before, the server without a window took the game's mutex, and Play then showed "Another instance of rFactor is
  already running.".
- **Nothing else is shared**: each server runs in its own folder (`--run`: its `log.txt`, its `player_key.txt`, so its
  own player key and identity in the list; its `list_port.txt`; its status and command files) on its own profile, and
  takes its own ports (`Port Start`, `Query Port Start`, each with the nine after it when it is taken; `SO_EXCLUSIVEADDRUSE`:
  never a port another program holds). The game's own key is in its run folder: the list shows it the dedicated
  servers of its machine as servers like any other (`net.c` `own_server` marks only the servers under its own key),
  and it joins them by the LAN list, `127.0.0.1` or the PC's address. The router is asked for each server's own ports.
- **The ports a server holds** are written in its status (`port=`, `qport=`: `net_host_ports`), so the launcher shows
  them and keeps another server off them.
- **The launcher keeps running after Play** (its window hidden until the game ends) and reads from the system what runs (the copy's `rfpc.exe`, `+dedicated` and
  `--run` on its command line): Play waits while the game runs, a setting changed meanwhile is said to apply at the
  game's next start, a copy whose game or servers run is neither repaired nor uninstalled, and the launcher closed then
  opened again finds its servers (`docs/PORTING_PC.md` §61.3).
- **Several saved servers**: the page keeps a list (`rfpc\DedicatedServers.ini`), each server with its name, its own
  profile (`UserData\DedicatedServer<N>`, chosen with the game's own word `+profile "<name>"`) and its own run folder
  (`rfpc\dedicated<N>`); create, duplicate, rename, delete (moved to `rfpc\DedicatedServers.deleted`, never erased).
  The server there was stays the first, untouched (`docs/PORTING_PC.md` §61.3).
- **Several servers at once**: each saved server has its own card (its state from its own status, its ports, Start,
  Stop, its log, Show for its settings and its administration). A new server gets free ports (`Port Start` and `Query
  Port Start` + n, the first ten within the game's LAN search); a port another running server or program holds is said
  before the start, with the port and who holds it. The game of the PC joins any of them (the LAN list, `127.0.0.1:`
  its game port, the PC's address).

### Step 5: in sync (3 December 2026)

The author's trial with a friend on 3 December 2026 (manual, "Multiplayer: back at the first try, the remote cars in
sync"): the AI took a departed driver's car in practice, a join back failed the first time ("Join timed out."), the
cars jumped on the client, and the remote cars had neither their smoke and sparks nor their pit crew.

- **The AI in a race only** (`~MP Car Hold`): in practice, qualifying, the warm-up and a test day the game's rule at once
  (`spec_multijoueur` §8.8, `sub_52A480`, `sub_530820`).
- **Back at the first try.** The cause, in the author's log: the join's rendezvous waited for the DHT's nodes to tell
  the new session socket's address, asked three nodes once for 2 s, and none answered (the DHT had just moved its
  socket); the join went on without its rendezvous towards a box that lets nothing in. Now the server is asked over the
  list's way from the start and during the whole join wait (the address the nodes told, else a guess: the list's host
  at the session socket's port), the reflection asks three other nodes every 0.7 s while none answers, a server reached
  directly whose session port is not known open gets the rendezvous at once (it waited 3 s), and the server closes a
  returning driver's old connection as soon as his join proves his slot's secret or his player key.
- **Tried** (127.0.0.1 only: `tools/netdht` 40 nodes, 20 to 120 ms of delay, 3 % lost; `tools/natsim.py` two cone NATs,
  2 % lost each way (`--loss`), the server's box refusing everything unasked and its router no mapping; the client's
  test words `mpreturns=10,12 mpreflmute=3`: ten returns, the three nodes asked first silent as on the author's trial):
  before, the first return never came back (27 joins in 6.5 minutes, each "Join timed out.": the join asked the same
  three silent nodes each time); after, **10 returns of 10 at the first try**, joined 1.2 to 1.8 s after JOIN (in the
  session 1.9 to 2.5 s after it), no "Join timed out.".
- **The remote cars without jumps** (manual, "The remote cars without jumps"; measured first on the loopback through
  `tools/netsim.py`, 50 ms of round trip, 20 ms of jitter, 1.5 % lost; `mpgap` now writes every remote car as each frame
  draws it, `tools/netgap.py` reads them as a screen of 60 Hz shows them). Three causes: the client's clock moved at
  once by each answer's share (`sub_52A1C0`: 92 shifts in 100 s, every remote car jumping by its speed times the shift),
  the port's springs' sub-steps left off the tick's clock once it had moved (the client drew the remote cars up to
  25 ms late: fixed, `netcar.c`), and the game's 64 / 64 kbit/s with each send due from the frame that sent (8.7 states
  a second of the client's car). Now: the port choices `~MP Modern Rates` (at least 1024 kbit/s up, 8 times down;
  replaced on 4 December 2026 by the modern network, "The modern network") and
  `~MP Smooth Cars` (the clock from the best of 8 answers, spread at 2 %; the sends on their due times; the drawing's
  carry by the shown car's velocity). The server's car drawn by the client: gap mean 0.448 to 0.027 m, refreshes a
  minute jumping past 25 cm 33.1 to 1.7, 5 m/s off its speed 47.9 to 1.7; the client's car drawn by the server: 0.081 to
  0.034 m, jumps past 10 cm 87.9 to 0 a minute; the client's states a second 8.7 to 17.5.
- **The remote cars' effects** (manual, "The remote cars' effects"; protocol 15, `NET_EV_FX`). Nothing of a car's
  effects left its machine. Now each machine sends its own cars' records of the effects as the game's class 1 events
  (`spec_multijoueur` §9.1): the compact state of the effects (16 or 6 bytes, at most every 0.125 s when it changed,
  else every 4 s), the backfires, the wall skids; unreliable as the car states, up to 8 in an event, the server's
  relay sending them first within each client's budget (§10.4). A receiver passes each remote car's last state at
  40 Hz on the car as it shows it, as a replay does (`sub_59B9E0`, cases 2 and 3): tyre smoke, dirt, dust, the rain's
  spray, sparks, the engine's smokes and flames, backfires, skids; from the car's own wheels, also while it is shown
  with the temporary vehicle (`Delay Vehicle Graphics`, `sub_480B90`: its drawing has none). The thrown pieces are dead
  in rFactor 1.255 (`spec_effets_restants` §3); a part lost is in the car's state. Tried on the loopback (the host's
  car driven by `fxdrive`): 43 of its 44 states after the join at the client, particles there in 15 of the 20 seconds
  the host had some (184 against 277 in all); 0.3 to 0.9 records a second a car, under 0.5 kbit/s.
- **The remote cars' pit crews** (manual, "The remote cars' pit crews"; protocol 15, `NET_EV_STOP`). A remote car is
  not run where it is shown, so the port's animated crew never came out for it: it stopped at an empty stall. The game
  sends each change of a crew's state as an event (`sub_562E30`, class 5, subtype 2) and applies it to a remote car
  only (`sub_491C60`). Now each machine sends its own cars' stops as their crews read them (the state, the crew's call,
  the approach, the service's start and release, each wheel's jacks, the fuel's flow, the tyres, a stop/go), reliably
  at each change, on the session's clock the machines share; the server passes a client's to the others and refuses
  a client's stop for another car. A receiver's crew of that car is called, serves it and lets it go at those times,
  at this machine's stall and from the car's own wheels (also under the temporary vehicle). Tried on the loopback
  (`mppit=60` on both machines): each crew called at 60.02 on both, the host's car served 111.09 to 119.16 and the
  client's 122.38 to 130.45 on both to the hundredth, jacks and fuel the same; an AI car's stop called off in its
  garage on both; every stop message delivered (8 and 4). Before, the remote cars' crews never came out.

### Step 5: no migration on a dedicated server (3 December 2026)

The author's rule of 3 December 2026: "the migration is useful only for the servers made from the game, not from the
dedicated one", and, the same day, "no, we never migrate to a dedicated server". The code: `game/net.c`'s `mg_on`, the
gate of every piece of the server that moves.
- **A server of the dedicated program** (`rfpc --Headless 1 +dedicated`, the launcher's "Dedicated server") names no
  backup, sends no state and never passes itself on; a client of a server whose information carries the dedicated bit
  takes no backup's part and follows no announcement. When it stops (`/shutdownserver`, the launcher's Stop: "Server
  shutting down") or dies (its line silent for 25 s), its clients read "Connection lost" and go back to the main menu
  5 s later, as the game's (§8.8.1, `sub_533310`). Its held cars (`~MP Car Hold`) and its clients' joins again on its
  next circuit stay: the same server.
- **`~Host Migration`** is only for a server a player opened from the game; its backup is a player's PC.
- **The dedicated server as a player's server's backup** (it would have joined that server without a car and gone on as
  a dedicated server when the host left: the first point of this part's brief, begun and set aside on its own branch)
  is **dropped**: a dedicated server never joins a player's server, and nothing of it is in the port.
- **Measured once** on the loopback (three `rfpc` without a window: the dedicated server on Brianza_Oval,
  `SRGrandPrix05`, practice; Alice and Bob driving): no backup named in 166 s; the dedicated server gone without a word
  (`mpvanish=170`, at its clock 165.92 s); each client "Connection lost" 25 s later and the main menu 5 s after, neither
  taking the server (no announcement, no take-over in the three logs).

### Step 5: the two machines' return (3 December 2026)

Two machines, a host and its only client: the client is the backup, and no other client can tell it whether the server
is gone or its own line is cut. After 10 s of silence it takes the server over (`MG_SURE`), and when only its own line
was cut, two servers run: the host's, its AI holding the client's car (`~MP Car Hold`), and the backup's, its AI holding
the host's. The rule now: **the first server goes on**; the other one closes and its machine joins the first again
(`game/net.c`, "step 5's rest: the two machines' return"; protocol 16).
- **Who asks.** Only a server a backup took over alone (no client said the server was gone, the server never said so:
  `mg_backup_frame`) keeps the first server's address, its session identifier, the key that signed the session
  (`SESSION`'s session key) and the epoch, and asks that address each 2 s for 10 minutes whether the session is still
  open there (`MIGRATE` kind `PROBE`: the session, a fresh 24-byte nonce, 64 zero bytes so that the answer is not bigger
  than the question). A server taken over with a client's confirmation, or past those 10 minutes, goes on alone, as
  before.
- **Who answers.** The first server, still the host of that session (`mg_on`: a player's server), answers (`HOME`: the
  nonce, the session and the epoch signed with the session key) only the address of a backup it named for that epoch,
  twice a second at most; any other question is ignored. The lone server checks the signature against the key the
  session named; an unsigned or wrongly signed answer is refused and counted.
- **The return.** The answer checked, the lone server closes as a server whose host leaves (`BYE` reason 8 with the
  first server's address: a driver who joined it meanwhile follows to the first server, "The server goes back to the
  first server: this machine joins it."), its machine shows "The first server is back: this machine joins it again." and
  joins the first server through the join again of the dedicated server's next circuit (`net_rejoin_take`, `main.c`):
  its slot's secret (`g_back`) or its player key proves its held car, which its machine takes back where the AI left it
  (`back_go`). When the first server has a join password, the backup's state carried its Argon2id key (never the
  password): kept 150 s for this join only, wiped when the join is accepted.
- **What it does not do.** A driver who joined the lone server with a password other than the first server's types the
  first server's at his join again. Past the first server's hold (`~MP Car Hold`, 300 s by default) or outside a race,
  the returning machine joins as any joiner (in a race, the game's "Not Ready In Time For Race"). The first server gone
  meanwhile: no answer, the lone server goes on.
- **Tried** (127.0.0.1 only, two `rfpc` without a window, Brianza_JR, `OWChallenge06`, 3 AI, a join password; the
  client's line cut by the test word `mpcut=60,40` in the race): the client took the server over alone 10 s after the
  host's last word, its AI holding the host's car, while the host's AI held the client's 25 s after it (timed out); the
  line back at 100 s, the first server answered the next question (2.1 s later, one answer in all), the lone server
  closed, its machine joined again 3 s after the main menu (the password proved with the kept key) and took its car back
  at 108.27 s, at 93.2 km/h where the first server's AI left it; it was named the backup again (epoch 2), no "Connection
  lost" on either machine. The first try found a fault of step 5's first part: a take-over kept only the state records
  of the 5 s before its own time, so a lone backup (10 s after the server's last word) took none (no options, no
  password key: "Bad password." at the join again, its field cars from no inner state); the records' age is now counted
  from the server's last word (`mg_stale`).

### Step 5: the host's own car (3 December 2026)

The game's host of a server opened from the game is a node like the others (`spec_multijoueur` §6.2): its record and its
slot as a participant's; Driver Hot Swap (`sub_461870`: `Allow Hotswaps`, a car of more than one driver under the
player's control), the swap (`sub_528670`, `sub_528A10`, `sub_52D580`), the pit menu's DRIVER line (`sub_560670`) and
Passenger Select (`sub_52AE90`) test nothing of the host. The port's server kept its own car out of the swaps since step
2 (its slot 0 always the host's). Now, on a player's server (`game/net.c`, "passengers and driver swaps"):
- **A spectator rides the host's car** as any participant's ("You are now riding with: <host>", "is now riding with
  you."); the host's pit menu's DRIVER line lists him (`host_own_drivers`, as a client's car lists its riders).
- **The host hands it over**: his Driver Hot Swap (the server's `Allow Hotswaps`, his own `Driver Hotswap Delay`) or the
  DRIVER line at a stop sends the co-driver the time (class 3 subtype 38), "You Lose Control In:", then the car's state
  and, with the server's `Driver Swap Setups`, its setup to him alone (subtype 37); his machine takes the car in motion
  as from a client. The slot is the co-driver's (its node, name, `Unique ID`); the host rides his car: no car of his own
  (`net_spectating`, `race_can_drive`, a spectator's standings and results), the car shown on his machine as a remote
  car.
- **It comes back** as to any co-driver: the co-driver's Driver Hot Swap names the host, the server's own machine takes
  the state and the setup as a client's machine does (`client_swap_in`) and drives it again, the record the host's
  again.
- The setup's parts of a swap now go to the co-driver its SWAPAT named (`Slot.swap_to`), no longer to the car's first
  rider. No protocol change. A dedicated server has no car of its own: unchanged.
- **Tried** (127.0.0.1 only, two `rfpc` without a window, Brianza_JR, `OWChallenge06`, 2 AI; the host's `Allow Hotswaps`
  1, the client a spectator; both cars driven by `mppilot`, the client riding by `mpride=40,host`): the host's Driver
  Hot Swap at 74 s, the client drove the host's car from 77.08 s, taken 0.01 m from where the host left it at 164.6
  km/h; its own swap gave it back at 116.05 s, the host's machine taking it 0.76 m from the client's last place at 164.9
  km/h; at the host's stop (the DRIVER line on the client, served 149.75 to 166.13 s) the client took the car at rest in
  the stall at 166.63 s (the release and 0.5 s), refuelled. Three driver changes in the host's results; no "HotSwapping
  Disallowed". The first run showed the host's DRIVER line still changing the driver locally as off line (`race.c` asked
  a client's role for the network's swap at a stop): now any multiplayer machine whose car's drivers came from the
  network.

### Step 5: the dedicated program, its stop and its window (4 December 2026)

The user's report of 4 December 2026: a dedicated server started as the game (its start videos with their sound, the
controllers and the force feedback, the menus) before it opened the server, and `dedicated.stop` was not read
meanwhile: "a server must start, not the game". The launcher's Stop did nothing for minutes, and a copy not up to date
started a server its `rfpc.exe` could not run. The user's addition of the same day: the real dedicated program has a
window that runs the session, boots people, adds AI and moves to the next session.

- **What `rFactor Dedicated.exe` starts** (`spec_multijoueur` §7.4, read in the program): the network and its own
  window only. No Direct3D, DirectInput or Bink among its imports; Miles is imported but never opened; its Bink opener
  (`sub_5DA390`) returns no movie; `Sound::Setup` (`sub_526CB0`) only writes its line, and the sound object is made only
  through `sub_4C4AD0`, which this program never runs. The port now does the same (`main.c`, `movie.c` `movie_none`,
  `plat_pc.c`, `plat_pc_dinput.c`, `apps.c`): `+dedicated` is read right after the platform's start; no video, no sound
  device, no SDL gamepad or joystick and no DirectInput (so no force feedback), no menu pictures, cursors, theme, kiosk,
  HUD or showroom car, the menus' frame neither read nor drawn. Kept: the catalogue, the series and its archive, the
  profile, the circuit's load (through the renderer without a window), the sessions, the network, the status and
  command files.
- **Measured** (the F1 2000 RVR series from its archive in Mods, 127.0.0.1, the same machine): before (b5552c55) the
  catalogue at 2.99 s, then `ISILogo.bik` and `F1_2000_RVR.bik` played with their sound on the sound device, the wheels
  enumerated, the server open at 267.88 s; now the catalogue at 3.04 s, "movie: none in the dedicated program", no sound
  device, no controller, the server open at 7.84 s. An rfpc client joined it 504 ms after its JOIN and drove.
- **Stop at any moment** (`main.c` `ded_watch`): from the program's start a thread looks every 250 ms for
  `dedicated.stop` (or the window closed). The loop ends the program cleanly as before whenever it turns; when it has
  not turned for a second (a circuit's load holds it) the watcher ends the program 2 s after the stop at most
  (`plat_exit_now`). Measured: a stop during the start, 0.35 s; a stop during Metropolitan Express's load, 2.27 s.
- **Force stop** (the launcher, `docs/PORTING_PC.md` §61.4): a server that still runs 10 s after Stop gets "Force
  stop" on its card, which ends that server's program only (the process found for its run folder). Tried with the
  `rfpc.exe` of b5552c55, which reads the stop only once open, on a test copy: the row was there 11 s after Stop, and
  the process ended.
- **A copy not up to date** (§61.4): a copy whose mark's version (the one Your copies shows) is not the launcher's
  starts no server: "This copy is version {0}, the launcher {1}: its rfpc.exe cannot run this page's servers. Update
  this copy first (Your copies > Repair or update).", said at Start and above the page's servers. Stop and Force stop
  are never refused. Tried on a test copy marked `0.1 (4e03ed56)`.
- **The server's window** (`plat_pc_server.c`; `main.c` `ded_window_view`, `ded_window_commands`; `net.c`
  `net_ded_admin`): a plain Windows window on its own thread, as the running page of `rFactor Dedicated.exe`
  (`spec_multijoueur` §7.2, `sub_507350`), never the game's renderer. "Game Information:": the game's name, its version
  (the protocol), the data rate (up and down; since the modern network, as measured in kbit/s), the frame rate, the
  clients (humans /
  `Max MP Players`), the track, the event, the session with its clock, its phase (paused with no player in a car, before
  the green flag, green flag with its lap of the race's, race over, session over), the vote in progress (its issue, yes,
  no, needed, seconds left) and the uptime; the vehicles' line, and the list of the drivers and the AI (name, vehicle,
  AI or ping). Its buttons: Boot, Ban, Add AI, Add 5 AI, < Restart Race, < Restart Warmup, Next Session >, << Restart
  Weekend, Go To Next Race >>, a chat line to all with Send Chat (Enter sends it), and Exit. Each goes through the
  server's own administration (the votes' and the commands' way, `ded_apply`), and only once the server is open; Ban
  needs a client (an AI is booted, not banned). Closing the window stops the server as `dedicated.stop` does (its
  clients told "Server shutting down"). `+nowindow`, the game's own word, keeps it without a window; the launcher has a
  switch per server, "Its window", on by default, and its card keeps its state and its buttons. Add AI, Add 5 AI and
  Restart Warmup are the user's, besides the game's; the game's Edit, Grid and Options are not there (the launcher's
  page sets a server).
- **Tried** (127.0.0.1): the window with one rfpc client and two AI added by its Add AI button, a chat line sent, Boot
  on an AI, Next Session to the qualifying, Ban on an AI refused, then its close box: the program ended (code 0), the
  client said "Connection lost"; `+nowindow`: no window, the server open at 4.31 s; a server started by the launcher:
  its window there 1.5 s after Start, the card saying it runs, Stop ending it in 1 s.

### Step 5: the dedicated server, a closed program (5 December 2026)

The author's rule of 5 December 2026, before the first publication: the sources given are the engine's; what is around
it is given as a program, not as sources. The launcher (`Open-rFactor.exe`) and Car Tool (`cartool.exe`,
`docs/CAR_TOOL.md`) were closed already; the dedicated server, until then `rfpc` started with `+dedicated`, becomes
`dedicated.exe`, a closed program of Open-rFactor's releases beside `rfpc.exe`, under the launcher's licence
(`platforms/pc/launcher/LICENSE.txt`), built of the engine's objects and its own files, as Car Tool is.

- **The program**: `dedicated.exe --Headless 1 --run <its folder> +dedicated [+profile "<name>"] [+nowindow]`, the
  game's words as before. It serves what `rfpc +dedicated` served (the sections above): no video, sound, game
  controller or menu (it links `game/bink_none.c`: no FFmpeg in a closed program), its window and its buttons,
  `+nowindow`, Stop at any moment, the votes, remote administration, its place in the Internet list. Its log says
  "dedicated: dedicated.exe: a server without a player, started as the dedicated program: ...".
- **The launcher**: its page starts it with the same arguments (`settings.c` `app_dedicated`, `ORF_DEDICATED_EXE`) and
  finds its servers among the copy's `dedicated.exe` processes (`ded_proc_of`: Force stop ends that process only); the
  rest of the page is unchanged (several saved servers, the game beside them, Stop, Force stop, a copy not up to date
  refused; "dedicated.exe is missing in this copy. Repair it on the Your copies page." in the 26 languages when the copy
  has none). Everything that waits for the copy's programs counts it (`install.c` `setup_copy_game_running`: Repair or
  update, Uninstall, the automatic update), and Windows' firewall gets a rule for it beside `rfpc.exe`'s ("Step 4:
  Windows' firewall").
- **`rfpc.exe` without it**: `rfpc.exe` links the public piece `game/dedicated_public.c` (`cmake/sources.cmake`
  `RFV_SOURCES_DEDICATED_PUBLIC`; its interface `game/dedicated.h`), as it links `game/cartool_public.c`: `+dedicated`
  writes "dedicated: +dedicated: the dedicated server is not this program: it is dedicated.exe, ..." in its log, shows
  a box of the system saying so (`plat.h` `plat_message_box`), and the program ends. It takes no lock and opens neither
  sound nor controller before (`plat_pc.c` `pc_dedicated`), so a launcher that still starts `rfpc +dedicated` gets the
  message, not the game. No `#ifdef`: the engine calls the interface, the piece linked decides.
- **The split**, the author's rule: the game's multiplayer stays whole in the public engine (hosting from the game,
  joining, the session, the protocol, host migration, the cheating checks, the downloads, the DHT); everything a server
  hosted from the game uses stays public; only what exists for the dedicated server alone is closed.

  | Piece | Where | Why |
  |---|---|---|
  | The program: its start without a player and its profile (`+profile`), its pace at `Dedicated Target Rate`, the circuit loaded then the server opened, its end, the watcher of `dedicated.stop`, the launcher's channel (`dedicated.status`, `dedicated.cmd`), its window's state and buttons | closed, `game/dedicated.c` (until then `main.c`'s "Step 5: the dedicated server") | only the dedicated program runs them |
  | The circuit list, the pause without players, the automatic advance from session to session and from circuit to circuit, the votes (their call, their cast, their tick, their actions), `/shutdownserver`, the window's Boot, Ban, Add AI, restarts and next session, the ban list's line | closed, `game/dedicated_server.c` (until then `net.c`'s "the dedicated server") | the game offers votes on a dedicated server only ("Voting not available on non-dedicated servers", `spec_multijoueur` §5.2); a server of the game advances by its host (`net.c` `host_auto_advance`, public) |
  | The rules that need no session: the list's file, a vote's line, the yes needed, a circuit's name matched, a session's end | closed, `game/netded.c` (its two fuzz targets of `tools/netfuzz` leave the public tree with it) | the dedicated server's only |
  | The server's window | closed, `platforms/pc/src/platform/plat_pc_server.c` and its interface `game/dedicated_window.h` (out of `plat.h`; the Vita's empty stubs gone) | the dedicated program's only |
  | A server without a car of its own: `net_ded_set` and its conditions (no host car, the dedicated bit of the server's information, never moved, its chat as the system's, the results' `<Dedicated>`) | public, `net.c` | the clients read the dedicated bit (the list, the votes' pages, no migration toward a dedicated server: `spec_multijoueur` §8.6); the session's code is the host's, shared with a server of the game |
  | What the program reads and does through the engine: its clients as their connection proves them (`net_peer_view`), its cars (`net_slot_view`), a line to one or to all (`net_peer_tell`, `net_system_message`), its room (`net_room_set`), its two ways of closing (`net_close_all`, `net_close_next`), the flow measured (`net_flow_rates`), the build's name (`net_build`) | public, `net.h` | views of the session and the host's own actions; no rule of the dedicated server in them |
  | A player's side of a dedicated server: the join again at the next circuit (`BYE` 7, `net_rejoin_take`, `main.c`), `/vote` and `/callvote` sent, the votes' pages' buttons (`net_vote_button`), "Voting not available on non-dedicated servers" | public, `net.c`, `apps.c`, `main.c` | the game joins dedicated servers |
  | `Multiplayer.ini`'s options of the dedicated server and of the votes | public, `net.c` | the game's file, read and written whole by the game and the launcher |
  | The engine's switches of a session without a player: `race_server_pause`, `race_dedicated_frame`, `race_session_end`, `race_since_green` (`race.c`), `display_dedicated` (`display.c`), `apps_set_dedicated`, `apps_profile_want` (`apps.c`), `profile_is_server` (`profile.c`), `movie_none` (`movie.c`), `net_host_ports` (`net.c`), `plat_exit_now` (`plat.h`) | public | they act on the engine's own state (its session, its display, its menus, its profiles, its videos): moving them would put the engine's insides into a closed file; each is a switch, not a rule of the dedicated server |
  | The platform's start without sound or controllers (`plat_pc.c` `pc_dedicated`, no single instance's lock) | public | the same start for `dedicated.exe` and for `rfpc +dedicated`'s message |

- **The network's identity is unchanged**: of the 31 files of `RFV_NET_IDENTITY` (`cmake/sources.cmake`), none moved
  and none changed (`net.c`, `net.h`, `main.c` and `netded.c` are not among them); `rfpc.exe` and `dedicated.exe` of a
  build compute the same identity, and a public build computes its own from the same files, all public.
- **What builds it**: `platforms/pc/CMakeLists.txt` makes `dedicated.exe` where `game/dedicated.c` is (the working
  repository): its objects (`rfpc_dedicated`), its window (`rfpc_dedicated_window`), `rfpc_video_none`, Car Tool's
  public piece, `rfpc.res`'s icon, the launcher's licence in `licenses\`; the public tree holds none of its files
  (`tools/public_release.txt`) and builds `rfpc.exe` alone ("dedicated.exe: the dedicated server's sources are not in
  this checkout"). `tools/ci_pc.py` requires `dist/rfpc/dedicated.exe` where its sources are, `tools/check_build.py`
  compiles both lists, the package (`tools/make_release_package.py`) refuses a payload without it; the setup carries it
  in the whole of `dist\rfpc` (the installation, the repair, the automatic update; signed with `Open-rFactor.exe`).

### The modern network (4 December 2026)

The author's trial with a friend on 4 December 2026, a dedicated server and the game: "really much better, the sync is
nearly perfect". His request the same day: the game's connection types (28k, 56k, ISDN) gone for one modern and fast
option, the real line used for better sync and refresh, the dedicated server's as the game's; the 2048 kbit/s he had
typed up and down had changed nothing. Then his choice: no switch back to the game's state, the modern network is the
only one (the manual's "Multiplayer: the modern network" describes the code; protocol 18).

- **What the game does** (`spec_multijoueur` §10, kept there for the record): nothing measured, the player's word for
  everything: a client's car at 4 to 35 states a second, the relay's class, each other car at 6 to 32 a second, each
  client's budget, the list's queries, all from `Net Connection Type` and the `Upstream` / `Downstream Rated KBPS`. The
  port's former `~MP Modern Rates` read them as at least 1024 / 8192 kbit/s: the game's ceilings already, so the
  author's 2048 changed nothing.
- **Now** (the author's choice of 4 December 2026, on the PC and the Vita): one rate, the port's `~MP Net Rate` (PC 60
  states a second, Vita 30; hidden), announced by the server and by each join, each stream at the lower of its two
  machines'; each stream (the server's to each client, a client's car) measures its line (the reliable layer's
  acknowledgements: the datagrams lost, the round trip and the queue it adds, the downloads' meter of `netflow.c`) and
  sends what it carries, down at losses or a growing queue, back slowly; never under the game's slowest (4 a second a
  client's car, 6 the relay); when the bytes run short, the game's order (§10.4: the nearest first, in full then short).
  A client's car sends every state at its rate: the game's hold (`sub_480780`, a state held back while the server's
  extrapolation stays close) halved its states and put the server's picture of it further off. The declared connection
  is ignored and said so in the log (`Net Connection Type`, both `Rated KBPS`, `/set upload`, `/set download`); the
  game's Connection Type row is hidden, the launcher has no rate row.
- **The other regular messages** and their pace (before, now): a client's car (4 to 35, the line's up to 60); each other
  car to each client (6 to 32, the line's up to 60); the clock's questions (1 s, 0.25 s: a round trip without waits for
  the measure; the client's clock still takes the best answer of 8 s); the standings at a change (0.5 s at most, 0.1 s);
  the local yellows (0.25 s, 0.1 s); the cars' effects with each relay (at most every 0.125 s a car when they changed,
  else 4 s: unchanged); the session's state, the garages, the stops, the chat at their change (unchanged); the weather
  at its change (minutes: unchanged); the backup's state (unchanged, no display); the re-simulation's windows (4 KiB/s
  at the line's full rate, less when the line's measure is lower); an acknowledgement at least every 16 datagrams
  received (new: the measures). No rule of the race changed.
- **What follows the rate**: the plausibility checks (`netcheat.c`: 400 states a car, the speed runs timed), the
  re-simulation (`netreplay.c`: its window and its ring for 100 a second), `~MP Smooth Cars` (the due times), the
  dedicated server's window (its data rate as measured, kbit/s up and down).
- **Tried** (127.0.0.1 only, a test root of junctions to a clean copy; a race of 4 laps on Brianza_JR, the host's car on
  the line and three AI cars on the server, the client's car driven by the AI; `tools/netsim.py`, 50 ms of round trip,
  10 ms of jitter, 1 % lost): each other car at 60 a second to the client (32 on `main`), 20.2 kB/s from the server
  (9.3), the client's car at its frames (26 to 29 a second, 18 on `main`); the AI cars on the client 0.019 to 0.029 m
  off on average, 0.04 to 0.08 at 95 % (0.045 and 0.15 on `main`), the client's car on the server 0.023 m (0.032), the
  host's car on the client 0.011 to 0.024 m with the client's frames (0.025); a line held to 64 kbit/s (`--rate-from`,
  `--rate-until`) dropped to 6 to 20 a second without a lasting loss and came back to 60 within 10 s of its release. The
  manual's table has every figure; the logs are outside the repository (`captures/modern_net_rate/`). Left: a trial on
  two machines (the client's car on the server jumps by more, smaller steps than with the game's hold).

### The server list: the name alone (4 December 2026)

The author's request of 4 December 2026: nothing after a server's name in the list. The game shows the name alone
(`sub_537590`); the port added "[direct]", "[rendezvous]", "[rendezvous, connecting N s]", "[your server]",
"[protocol N]" or "[another build]" (their translations gone from `porttext.c`).

- **The name alone** (`apps.c`, the list's rows): how a row is reached and another version's mark go to the log only
  (the list's lines of `net.c`; the test words' "mpselfjoin: row" lines, `net_list_way` and `net_list_other`).
- **This machine's own server is not listed** (the one it runs, known by its identifier, as the old ones under its host
  key already were): it cannot be joined, and the game never shows a host his own server (§8.8.1). LOAD GAME with a
  session loaded still goes back to its monitor (`mpownlist`: the list without it, then the monitor).
- **A server of another version** stays listed by its own name, series, circuit and players: the head of its
  information is the same in every version since the first (`netproto.c` `net_read_info_head`, fuzzed with the
  information's reader); its join gives the game's "Incompatible game versions.". Before, it was listed as
  "Protocol N (this one M)".
- **Tried** (127.0.0.1 only): a server of `main`'s build (protocol 17, "Old Club") and a host of this branch ("New
  Club") whose list opened from its monitor (`mpownlist`): one row, "Old Club" with its series, circuit, players and
  ping and nothing after its name; "New Club", its own, not shown ("is this machine's own server (its identifier): not
  shown" in the log); LOAD GAME back to the monitor. A client of this branch joining the old server: "Incompatible game
  versions." (`captures/modern_net_rate/list_name_alone.png`, `list_*`, outside the repository).

### The cars in use (4 December 2026)

The author's request of 4 December 2026: with a server's `Unique Vehicle Check`, the vehicle list should say which cars
are in use, and refuse one with a message, so that a player does not join to be kicked. The game says nothing before
(`spec_multijoueur` §13.5, `sub_530820`): the server compares the driver's VEH with every car of its session only when
his ready message comes, once his track is loaded, and sends him away ("Unique Vehicle Check").

- **Where the player chooses his car**: CLIENT TEAM SELECT (`spec_multijoueur` §3.5), the page the join opens once the
  server accepted it, before LOAD CIRCUIT loads the track; the JOIN tab (MPLOBBY) has no vehicle list. Its tree and its
  vehicle list are the vehicle page's (`APP_SELBOX_VEHICLETREELIST_MP`, `APP_UNIQUE_SELBOX_VEHICLEFILELIST_MP`).
- **Protocol 19**: a server with `Unique Vehicle Check` and the port's choice sets its information's bit
  `NET_SI_USED_CARS`; a list's query may ask for its cars in use (`NetQuery.ask`, `NET_ASK_USED`), which it answers
  after its information on the query port (bare `USED` parts, the query's nonce, counted in the same 20 answers a
  second); in the session it sends them to each client at its acceptance and at each change (reliable `USED`, looked at
  every 0.5 s). The list is the check's own: every car of the session (a client's, the host's own, an AI's), each with
  its slot, its VEH file's name and its driver's name, in parts of 16 cars (at most 105). A car the server's AI holds
  for a driver who left (`~MP Car Hold`) carries a tag: 8 bytes of a keyed BLAKE2b of the server's identifier under
  that driver's player key (the one he proved at his join), so that its driver knows it for his own and a list says
  nothing of who drives on another server. The reader is bounded and fuzzed (`netproto.c` `net_read_used`, the target
  "used" of `tools/netfuzz`). A server of protocol 18 or less sets no bit and sends nothing: no mark, the game's rule.
- **The client**: the JOIN tab's row clicked asks its server (`net_used_ask`); the session's list replaces it. On
  CLIENT TEAM SELECT (`apps.c`) a car another driver has is drawn in red with its driver's name in its price's place; a
  team whose cars are all in use is red in the tree, and a click on a team gives its first free car. Clicking a car in
  use, or LOAD CIRCUIT with it, is refused on the page's message line ("%s drives this vehicle on this server: choose
  another one.", or "This vehicle is already in use on this server: choose another one." when the driver is not
  known; `porttext.c`, the game's seven languages): the track is not loaded, the server's refusal not reached. The page
  opening with the profile's car in use says so at once. The player's own car is never his: his slot, or his held car
  known by its tag.
- **Two drivers at once**: the server's check stays the game's, the last word when two drivers choose the same free car
  on their pages before either has loaded his track. A client of this version told so (BYE 5 "Unique Vehicle Check")
  leaves the session at once, joins the same server again 1 s later (`net_rejoin_take` 2; a password server's join
  proved with the key kept from the first one, as the two machines' return does) and CLIENT TEAM SELECT opens with the
  refusal, nothing pressed: he chooses again. Without the choice, the game's disconnection.
- **The port's choice** `~MP Used Cars` (PC 1, Vita 1, hidden in the launcher): 0 the game's, nothing asked, sent or
  marked, the server's refusal only.
- **Tried** (4 December 2026, 127.0.0.1 only; `captures/mp_used_cars/` outside the repository): a server with `Unique
  Vehicle Check` (its own car rF301, "Host", and one AI): a query of protocol 19 read its two cars. Bob through the
  pages: his JOIN tab's row asked them; on CLIENT TEAM SELECT rF301 in red with "Host", its click and LOAD CIRCUIT with
  it refused with "Host drives this vehicle on this server: choose another one.", the track not loaded; rF302 chosen, 90
  s on the page, joined (3 cars). He left the practice: his car gone from the list (the query's and his JOIN tab's),
  back through the pages. Carl with `~MP Used Cars 0`: nothing asked, kept or marked, rF301 loaded and the server's
  check sent him away ("Unique Vehicle Check", the main menu): the game's. Dana with the test word `mpusedskip` (LOAD
  CIRCUIT not refused on her machine, as two drivers at once): the server's refusal once her track was loaded, the same
  server joined again 1 s later, CLIENT TEAM SELECT with "This vehicle is already in use on this server: choose another
  one.", then joined with another car. A race: Bob left it, his car held by the server's AI with its tag; his JOIN tab
  and CLIENT TEAM SELECT knew it for his own, and the server gave it back. A server without the check: no bit, no list,
  Bob's rF301 (the host's car too) chosen and joined, the game's rule. The fuzz target "used": 240 s of the whole target
  set, 64,151,287 inputs, no fault (1,429,203 of them "used").

### The remote cars' sound and the AI after a hit (4 December 2026)

The author's game of 4 December 2026 (his dedicated server from the launcher, F1 2000, Brianza_ItalianGP, he and a
friend as clients): "the sound has big problems: out of sync, or the stereo inverted, and it does not feel 3D at all";
"several bots bent a suspension; after that they crawled and made a queue; I did not see that in solo"; "when the others
have a bent suspension we see them with a wheel locked for good". The manual's "Multiplayer: the sound, the damaged AI
cars and their hubs" has the code and every figure.

- **The sound, measured** (the test word `soundlog`: each car that sounds, its side of the image, each voice's gain and
  pan), in solo and on a client of a dedicated server on the loopback:
  - **The stereo was inverted, in solo too**: a car on the image's right was heard on the left (of the cars' first
    voices, their engines', panned past 0.1: 7 of 3,017 on the image's side in solo, 0 of 3,318 on the client). The
    listener's right was a right-handed frame's, the image's left in the game's axes (a car's +x is its left). Now the
    image's right (the renderer's); `spec_son` §2.3's rule unchanged: 3,004 of 3,014 in solo, 2,296 of 2,296 on the
    client.
  - **A remote car had no tyre sound**: the game gives every remote car (control type 2), as every replayed car, its
    skid and its road noise, watched or not (`spec_son` §3.5: the contact from the wheel's height over the ground, the
    skid from the hard mark of its compact state); the port gave them to a replay's cars only. Now shared: 0 of 3,928
    lines of other cars with a tyre voice before, 446 of 2,880 after.
  - **A remote car's gearbox** read nothing (its shaft and its torque stayed 0): `spec_son` §4.4 takes them, for the AI
    and the replay, from the driven wheels' mean spin and the bounded throttle, which its state carries. Now filled. F1
    2000 has no gearbox sound: this one was not heard there.
  - **Where and when**: a remote car sounds at the pose it is drawn with at the frame's clock, as an AI car in solo (the
    drawn pose differs by the display's lead, under a frame): no lag of the multiplayer's own. The attenuation, the
    Doppler (the velocity its state gives) and the voices' pool are solo's.
- **The AI after a hit** (counters of the test words `mechlog` and `hubwatch`; a practice of about 12 minutes, F1 2000,
  15 AI cars, Brianza_ItalianGP):
  - The game's rule (`spec_degats_ia` §1, §2): an AI car never bends a wheel; an aerodynamic hit or a lost wing puts it
    in state 1 (it comes in at its next decision), a lost wheel retires it ("Accident"). The moved hub, rubbing or locked,
    is the port's choice `~Hub Damage` (an AI car whose hub moved has to pit, state 1); it applies in solo as on a
    server.
  - Solo (the player at the monitor): 16 changes of state (8 wings lost, 8 repairs), no hub moved, no retirement. A
    dedicated server with one client whose car the AI drove: 19 (10 wings, 9 repairs), no hub, no retirement; 4
    contacts with the client's car (its share 0.9 to 3.5 m/s), no damage from them.
  - The same hit on AI car 0 (its front left hub moved, set 0.44: rubbing, its front wing off). Solo: a crawl of 14.4
    m/s on average to its stall 359 s later, mended there, passed by 3 AI cars, at most 1 within 150 m behind it. The
    server (hit further on the lap, counted on the client): 14.5 m/s, 258 s, mended, passed by 7, at most 2 behind it
    for 4 of 128 samples. The same hit at the same place of the lap (112 s on the server), the 138 s after: 13.4 m/s in
    solo, passed by 1; 14.9 m/s on the server, passed by 9 (an earlier moment of the practice, more cars out); at most 1
    behind it on both. No queue lasts behind it, on either.
  - The author's server log: in 640 s, three contacts of its AI cars with a driver's car, two of them big (the driver's
    share 6.4 and 7.4 m/s), each followed by that AI car's retirement (41 s and 5 s later); a third AI car waited for
    its stop from 309 s to the session's end (its pit's other car held behind it by the game's queue).
  - So the server's AI after a hit is the solo's: the same rule, the same counters, the same crawl to the pits and the
    same passes. What was more is the drivers' hits, which damage an AI car on a server as the player's do in solo. Its
    locked wheel is its own: the AI model's spin, which every state carried already (`spec_multijoueur` §9.2); what the
    others did not see was its hub (below).

### The damaged cars seen by the others (4 December 2026)

What the game sends (`spec_multijoueur` §9.1, §9.2): each car's compact state with each wheel's rotation and the
presence of its 18 parts, and its class 1 events, the dents among them (`sub_5A5250`: class 1 sub-type 7, the point and
the vector in the car's axes), which dent the car on every machine. The port sent the states (the wheels' spins, the
parts torn off) and, since protocol 15, the effects; no dent and no hub.

- **Protocol 20**: a car's damage as its own machine's physics leaves it, reliable (`NET_EV_DAMAGE`): kind 0, up to 5
  operations of its body in their order (the game's dent with its point, its vector and its time; a trim; a full
  repair), as the replay's event; kind 1, its hubs (the port's `~Hub Damage`: each wheel's shift, toe and camber turns
  and set; the pieces hanging and the halves the air tore off, 2 bits a piece). Each machine sends its own cars' (a
  client its car, the server its host's car and its AI cars'); the server passes a client's to the others and gives a
  joiner, a spectator too, every car's hubs as they stand (a dent before his join he does not see, as in the game). The
  receiver puts the dents into the car's drawn body (with `~Deform AI Cars`, as its own machine's) and the hubs into the
  car's history (drawn as on its own machine, the replay recording both as the car's own). The reader is bounded (kind 0
  or 1, 1 to 5 operations, each type, time, point and vector within its range; each shift within 1 m, each turn within
  pi, each set within 1,000) and fuzzed (`tools/netfuzz`, its round trips and refusals in the self-test). A server of
  protocol 19 stays listed by its own name (`net_read_info_head`); a join between 19 and 20 gives the game's
  "Incompatible game versions.".
- **The rate** (`~MP Net Rate` unchanged): the one hit on AI car 0, 3 events and 270 bytes to the client (0.6 events and
  54 bytes a second over that 5 s window, then nothing), against about 53 kB/s of car states to the same client.
- **Tried**, on the loopback only (a marked test copy; F1 2000, Brianza_ItalianGP, 15 AI cars): on a dedicated server
  with one client, AI car 0 hit at its front left hub (the test words `aipart` and `aiat`): the client's first sample
  after it held the same hubs (set 0.44, rubbing, stamped at the hit's 111.8 s) and its pictures show that car with its
  front wing off and its body dented (`watchcar=hub`, `shots=`); a spectator who joined a game-hosted race 76 s after
  the same hit had its hubs at his first sample (stamped at the hit's 30.0 s); a client of protocol 19 (main's build)
  listed the server by its name ("answers with protocol 20 ... listed by its name, its join will be refused");
  `tools/netfuzz`: the self-test passed, then 180 s, 58,304,003 inputs, no fault.

### Step 5: the inventory

| `spec_multijoueur` | What the game does | The port |
|---|---|---|
| §8.8.1 | The server closes with its host (`sub_4BDA30` → `sub_522940`), no confirmation; the clients' "Connection lost", the main menu 5 s later (`sub_533310`) | the port's choice `~Host Migration` (PC 1, Vita 1): the server passes to its backup, killed or left; `/close` closes it as the game; 0 the game's |
| §8.8 | A departed driver's car unloaded at once; his laps back at a join with the same name, `Unique ID`, VEH and upgrade code (`sub_52A480`, `sub_530820`) | the port's choice `~MP Car Hold` (300 s, the host's `/carhold`), in a race only: the AI holds the car, his secret or his player key gives it back; past the delay, and in the other sessions, the game's rule; 0 the game's |
| §5.1 | `/admin` with the Admin Password or the SuperAdminPassword (three regular at most), the chat in clear | done, sealed (`NET_SEAL`); the port's administrators by a player key (`admin_keys.txt`, `/adminkey`, `/mykey`) |
| §4.3 | The administrators' commands, run where the session is decided (`sub_52DD70`) | done from a client's chat, sealed; the port's `/boot`, `/addai`, `/restartrace`, `/restartweekend`, `/nextsession`, and the monitor's buttons on a client administrator |
| §5.2, §7, §8.6 | The dedicated server (`rFactor Dedicated.exe`: `sub_50CA70`, `sub_509F60`, `sub_502810`, `sub_501120`): `Dedicated Target Rate`, `Pause While Zero Players`, the automatic advance (`Delay Between Sessions`, `Delay After Race`, `Allow Hotlap Completion`), the circuit list (`sub_4FF720`, `sub_502480`), the votes (`sub_500870`, `sub_5005C0`, `sub_508EE0`) | done ("Step 5: the dedicated server and its votes"): `rfpc --Headless 1 +dedicated`, the launcher's "Dedicated server"; the next circuit by closing and opening the server (`BYE` 7), its clients joining again by themselves (the port's way) |
| — | (the port's) the backup: a client that passed the checks, a PC first (the author's answer of 1 December 2026: a client that races is acceptable) | done; the dedicated server first: **dropped (the author, 3 December 2026)**: the server never moves to a dedicated server, nor from one ("Step 5: no migration on a dedicated server") |
| §7, §8.8.1 | The dedicated program's server ends with its program: its clients' "Connection lost", the main menu 5 s later (`sub_533310`) | done (the author's rule of 3 December 2026): a server of the dedicated program names no backup and never moves, its clients never take it over; measured: the dedicated server gone, its two clients at the main menu 30 s later, neither taking the server |
| — | (the port's) a lone backup (two machines): its own line cut and the server gone look alike | it waits 10 s of silence; a cut longer than that leaves two servers for a while: done (protocol 16, "Step 5: the two machines' return"): the first server goes on, the server a lone backup took asks it each 2 s for 10 minutes, closes when it answers (signed by the session key, to a named backup only) and its machine joins the first again, its held car taken back; measured with a line cut 40 s in a race |
| §6.2 | The host of a server opened from the game is a node like the others: Driver Hot Swap (`sub_461870`), the swap (`sub_528670`, `sub_528A10`, `sub_52D580`), the stop's DRIVER line (`sub_560670`) and Passenger Select (`sub_52AE90`) test nothing of the host | done ("Step 5: the host's own car"): a spectator rides the host's car, the host hands it over in motion or at a stop and rides it, its co-driver gives it back; a dedicated server has no car of its own |
| — | (the port's) a driver back through the list, his first try (the author's trial of 3 December 2026: "Join timed out.", the second try joined) | done: the join's rendezvous for the whole join wait, the reflection asking other nodes, the old connection closed at once on the secret; 10 returns of 10 at the first try on the loopback with loss |
| §10, §11 | The rates by the declared connection (`sub_533760`, `sub_5337D0`, `sub_52B900`, `sub_533E20`, `sub_534180`); the client's clock moved at once by a share of each answer's gap (`sub_52A1C0`); the remote cars extrapolated (`sub_5C0B30`), followed by springs at 40 Hz (`sub_524DA0`), carried to the frame's clock by the target's velocities (`sub_5BF780`) | the game's at 0; the port's choices `~MP Modern Rates` (1024) and `~MP Smooth Cars` (1): the rates of a line of today, the clock spread, the sends on their due times, the carry by the shown car's velocity; the springs' pose carried to the tick's time (a port defect, fixed); since 4 December 2026 the modern network instead of the declared rates (`~MP Net Rate`, "The modern network", no mode of the game's) |
| §9.1, §10.4 | A car's effects as class 1 events through the cars' queue: its compact state (16 or 6 bytes, at most every 0.125 s when it changed, else 4 s), backfires, wall skids, relayed first; a remote car's emitted from its last state at 40 Hz (`sub_59B9E0`, cases 2 and 3) | done (protocol 15, `NET_EV_FX`): sent unreliable, up to 8 in an event, passed as the replay passes them, the car's own wheels under the temporary vehicle |
| §9.1 (class 5) | A crew's change of state as an event (`sub_562E30`, class 5, subtype 2), applied to a remote car only (`sub_491C60`); the pit object of a car its machine runs (`sub_563750`, vehicle types 0 and 1) | done (protocol 15, `NET_EV_STOP`): the stop's state and times sent reliably at each change, the receiver's crew serving the remote car at those times on the shared clock |
| §7.2, §7.4 | The dedicated program starts the network and its window only: no Direct3D, DirectInput or Bink, Miles never opened (`sub_5DA390`, `sub_526CB0`, `sub_4C4AD0`); its running page (`sub_507350`) with its buttons; `+nowindow` | done ("Step 5: the dedicated program, its stop and its window"): no video, sound, controller or menu, the server open at 7.84 s instead of 267.88 s; Stop at any moment, the launcher's Force stop, no server on a copy not up to date; the server's own window (Add AI, Add 5 AI and Restart Warmup besides the game's buttons; its Edit, Grid and Options not there) |
| — | (the port's) the trial on two or three PCs | the author's tester's (`LISEZMOI_multijoueur.txt` of step 5, of its sync: protocol 15, and of its end: protocol 16) |
| §7 | The dedicated server is its own program, `rFactor Dedicated.exe` | done (5 December 2026, the author's rule: "Step 5: the dedicated server, a closed program"): `dedicated.exe`, closed, beside `rfpc.exe`; `rfpc +dedicated` says where it is and ends |

Step 5 is closed (3 December 2026): nothing of its inventory is left to build; the trial on two or three PCs is the
author's tester's.

---

## Step 6 — The PS Vita and Android

**What is built.** The sockets of `plat.h` on the Vita and Android; the pages on their controls; the platforms' filter;
the Vita's limits applied to downloaded mods (`~Max Opponents`, `~Texture Max Size`, memory) and shown before the
download; the simulation-changing port choices imposed by the host.

**The game's rule it follows.** The same as step 2: a client simulates its own car and sends its state.

**The port's choices.** A Vita or an Android device joins, never hosts (a host simulates the AI and relays every car);
its own car runs on it, in its own precision, and the other machines show it like any remote car.

**How to try it.** Vita3K against a PC host on the LAN, then the real console; the same race with a PC and a Vita.

**IPv6** (left by step 4, then built on the PC the same day: "Step 4: IPv6"; what follows was its plan, kept). Left for
this step: Android's sockets in both families (Bionic has IPv6 as the PC); the Vita stays IPv4. The plan:
- **`plat.h`**: `PlatAddr` made a family and 16 bytes (with IPv6's scope for a link-local address) instead of its four
  bytes; the PC's and Android's UDP sockets opened dual-stack (`AF_INET6` with `IPV6_V6ONLY` off, an IPv4 peer then
  seen as `::ffff:a.b.c.d`); the gateway query and the address helpers (`addr_eq`, the hashes, the logs' format) for
  both families; a test run's rule widened to `::1`.
- **The PS Vita**: its network library (`SceNet`) has no IPv6 socket (no `AF_INET6`), so a Vita stays IPv4: it reaches a
  dual-stack server over IPv4, never an IPv6-only one; the list marks such a server for it. Android's Bionic has IPv6
  as the PC.
- **The protocol** (a new version): the server information's public address and the `NAT` message's addresses (the
  Hosting Test's probe, the introducers' registrations and introductions) carry a family and 16 bytes.
- **The DHT**: BEP 32 in `netdht.c` (the `nodes6` and `values6` compact formats, the `want` key, a second routing table
  and node identifier on the IPv6 socket, BEP 42's IPv6 mask); `netfind.c` announces and looks up on both.
- **The router**: IPv6 has no NAT in front of a home PC but a firewall: PCP's MAP for IPv6 opens a pinhole, UPnP's
  `WANIPv6FirewallControl` `AddPinhole`; the Hosting Test made per family.
- **The fuzz targets** for the new formats (KRPC's `nodes6`, the `NAT` message's addresses).

**The re-simulation of a Vita's car** (left by the cheating step: "Cheating: what remains"): a PC server judges a
Vita's windows on a copy of the physics in float, the Vita's precision; until then it leaves them unjudged ("another
physics").

**What the author needs.** The Vita on the LAN; an Android device when that version exists (`docs/ROADMAP.md`,
"The Android version").

---

## Later — Cheating; incremental mod updates; BitTorrent

- **Cheating** (a step of its own): the host checks each received state for plausibility (speed, acceleration, a jump
  of position, the car on the track, the laps against the track's length); the client also sends its inputs, and the
  host re-simulates a car by sampling, from a state and the inputs that follow (the simulation is deterministic), and
  flags a mismatch: both done on 3 December 2026 on the PC (below). A car is re-simulated in its driver's platform
  precision: a Vita's float car with step 6 ("Cheating: what remains").
- **Incremental mod updates**: done on 2 December 2026 ("The downloads' speed": an archive sent whole and the same,
  each piece of its map with its SHA-256, the pieces the client has in any of its archives kept, the archive checked by
  the port's reader before it replaces the old one, kept until then). A solid 7z cannot give its members one by one:
  such a mod is distributed as a zip, or the player's 7z is converted to zip once (the launcher's conversion).
- Distribution by **BitTorrent**, by hash, beside the server's own transfer: the pieces asked of several sources (the
  session's players, then nodes of the DHT under the archive's SHA-256), "The downloads' speed", "What remains".
- The same security rules as step 3.

### Cheating: the plausibility checks (3 December 2026)

The step's first part: the server's plausibility checks of the cars its clients drive (`game/netcheat.c`, `net.c` "the
cheating checks"; manual, "Multiplayer: the cheating checks"); the protocol stays 16 (nothing new travels).

**What the game does** (`spec_multijoueur` §12.1, §12.2): the server takes a received state when the sender drives the
slot (`sub_532800`, `sub_5217C0`) and it is newer (`sub_533AC0`); it checks none of its values. A lap is the crossing
the car's machine sends (`sub_491C60` → `sub_46A5C0`, the steward's sector-1 rule). No rule meets a cheater: `/kick`,
`/ban` (§5.3), the dedicated server's votes (§5.2); `Report Mismatches` / `Mismatch Response` (§13.4) are the files'.

**The port's choices** (beyond the game): `~MP Cheat Checks` (PC 1; the Vita never hosts: 0) and `~MP Cheat Kick` (0:
never).
- The checks, on each state a client sends of its own car and each line it says the car crossed: a move its speeds
  cannot make to no place the game puts a car; a speed past its gearing's top speed × 1.5 + 10 m/s; positions that
  disagree with the speeds sent with them; a car 25 m over the ground (or none) without falling; a clock ahead of the
  server's; the lap's line crossed far from the line; a lap watched whole far shorter than the track, or faster than the
  speed cap allows; numbers no car has. Their bounds are named in `netcheat.c` and wide enough that an honest car never
  reaches them (each watch's margins logged at its end).
- Allowed as in the game: Escape to the garage and back, the pits, a tow, the grid, the AIW's teleport places (a move
  there starts the watch again), contacts, rollovers, landings (a window with a speed change no tyre gives is not
  judged), lost or late states, a stalled server (a move's time is the larger of the stamps' and the server's wall
  clock's), the step 5 take-backs and driver swaps and the AI's takeover (another connection's token starts the watch
  afresh), a car placed in its stall (a state in the pits at a place of the game leaves its window unjudged), a new
  session (2 s of quiet).
- The response: each report (one per kind each 10 s) in the server's log with its numbers, on the host's screen and in
  each administrator's chat (`Check: NAME: EVIDENCE [n]`, the port's texts in the host's language); the kick only when
  the host sets `~MP Cheat Kick` (after that many reports, as `/kick`). Set in the game's Create page (two boxes, over
  the 7 themes too) and the launcher's "Dedicated server" page (27 languages).

### Cheating: how it was tried (3 December 2026)

On this PC, 127.0.0.1 only, three `rfpc` without a window (`Headless=1`), Brianza_JR, `OWChallenge06`, three AI cars,
the host and two clients each driving their own car (`mppilot=170`, or the AI with Toggle AI Control); the logs, each
report and each watch's margins kept with the work's captures, outside the repository (`C1` to `C3` the cheats, `H1` to
`H3` the honest runs).

- the cheats (`mpcheat=KIND,60` on a client): a jump of 300 m reported at once (then over no ground, then its lap's line
  302 m from the line); its speeds sent × 1.5 reported by its positions 4.35 s later; its clock 25 % fast by its
  positions 4.3 s later and by its clock 17 s later; a lap's line faked at its first false crossing (the line, the cut
  and the lap time); with the host's `~MP Cheat Kick` 3, the jumping client kicked at its third report, 13 s after its
  cheat began; the client that took the server over when the host left (step 5) went on checking;
- honest: a 25-minute session (practice, then a 10-lap race) with one client through `tools/netsim.py` (150 ms, 40 ms of
  jitter, 3 % lost, 2 % reordered, 1 % doubled) and its Escape to the monitor and back in the car (its watch started
  again in the garage), the other's line cut 12 s, 88 wall and 23 cone contacts and 2 between cars: nothing reported;
  the host's car handed to a client in motion at 164.7 km/h, given back at 166.9 km/h and handed over again at the
  host's stop: nothing; the clients' cars driven by the AI (Toggle AI Control) with a stop each: nothing reported, but
  one window each 6.7 m and 6.3 m off its speeds at rest in the pits (the stall's placement): since then a state in the
  pits at a place of the game leaves its window unjudged, and the same trial gave 0.02 and 0.05 of the bound. The
  largest shares of their bounds an honest car reached in all the runs: a move 0.41, a speed 0.58, positions against
  speeds 0.27, a lap's length 0.69 (the bound's share of the lap driven), a lap's time 0.24, the line 0.06, the clock
  0.03, the height 0.01. No car rolled over in these runs (a rollover's speed change leaves its window unjudged as a
  contact's). The checks' own arithmetic costs 32 ns a state (2,000,000 states of a car on a circle), with one ground
  probe per state on the server; nothing new travels.

### Cheating: the re-simulation (3 December 2026)

The step's second part: the server runs again, now and then, a short stretch of a client's driving in its own copy of
the player's physics and compares where the car went with what the client said (`game/netreplay.c`, `netrpwin.c`,
`physrp.c`, `physrp_mb.c`; `net.c` "the re-simulation"; manual, "Multiplayer: the re-simulation"); protocol 17 (two new
messages, `RPASK` and `RPWIN`).

**What the game does** (`spec_multijoueur` §12.1, §12.2): each machine simulates its own car; the server keeps the
states it receives and runs no other machine's car; no command travels. Nothing tells a stronger car within what a car
can do from an honest one.

**The port's choices** (beyond the game; under `~MP Cheat Checks`, the first part's switch, with its reports and
`~MP Cheat Kick`):
- **The copy**: `physics.c` and `mbody.c` compiled a second time with their names renamed (`physrp_names.h`, written by
  `tools/gen_physrp.py`), in the build's precision, beside the game's own; the car's files and setup loaded as the
  server has them, the player file's keys and the port's choices the physics reads taken from the client; its questions
  to the game (ground, walls, line, weather, wake) answered from the window; nothing of the game's simulation touched.
  The PC's only: the Vita never hosts and keeps the 2.2 MiB it would take.
- **What travels**: nothing until the server asks (`RPASK`: a past span of 2 to 3 s, each client every 15 to 30 s after
  its last verdict); the client answers with its window (`RPWIN`, deflated, in parts of 1 KiB on the reliable layer at a
  tenth of its usable upload, 4 KiB/s at most): its physics' signature, keys, choices and setup, the car's whole state
  at the window's start (25 kB raw for the rTrainer), each call's clock, time step, environment and the commands of each
  step of 1/360 s, the hash of the car after the last call. 12 to 15 kB a window once deflated. The client keeps the
  last 68 s of its driving for that (3.7 MiB).
- **The judgement**: each state the client sent while it drove, compared with the copy's car after the same call
  (0.05 m, 0.1 m/s), and the whole car's hash at the end: equal or apart; two windows apart among the last four, a
  report (`Check: NAME: its own commands put its car 3.12 m from its states in 2.5 s [n]`); six refusals in a row the
  server cannot confirm, a report too (`... 6 checks of its driving refused in a row`).
- **Not judged** (what the copy cannot run again): a contact with another car or an object, a draw of the game's tables
  (damage, failures), water on the track (the port's standing water or a wet surface's cells: the weather itself, rain
  included, is replayed), the pit lane, Brake Help (its brakes are the client's AI's), not driving (the monitor, the
  garage), a car touched between two calls (a stop, a repair, a placement), another precision (a Vita's float build,
  step 6). A refusal the server's view confirms (a car within 15 m or a track object within reach, the pits, its own
  water, a car at rest) is left alone. A broken car replays as it broke and is judged.

**The cost** (this PC): a window replayed in 48 ms on average (66 ms at most), sliced at 1.5 ms a frame, a car's files
loaded once (3.8 ms): about 2 ms of the server's processor a second per client (20 clients, 4 % of a core); the client's
recorder 22 µs a call (1.3 ms a second) and 3.7 MiB while it drives; about 0.55 kB/s a client on average, in bursts of
4 KiB/s for 3 to 4 s, at `~MP Modern Rates`. At the game's 64 kbit/s, a window takes 24 s (a tenth of the upload), one
each 40 s or so, fewer states in it.

### Cheating: how the re-simulation was tried (3 December 2026)

On this PC, 127.0.0.1 only, two `rfpc` without a window (`Headless=1`), Brianza_JR, `OWChallenge06`, three AI cars, the
host and a client each driving their own car (`mppilot=170`); the logs, each verdict and each report kept with the
work's captures, outside the repository (`SW` the self-test, `RH` honest, `RC` the cheats, `R64` the game's rates).

- The replay exact to the bit: one machine's own windows replayed on its own copy (`mprpself`), 151 of 151 over 1,000 s
  alone with 63 incidents; between two machines, every state 0.0000 m from the copy's car.
- Honest, no report: a 15-minute session through `tools/netsim.py` (150 ms, 40 ms of jitter, 3 % lost, 2 % reordered,
  1 % doubled) with an Escape to the monitor and back and 59 contacts of the client's car, 56 windows equal and 4
  refusals confirmed; the host's car taken by the client in motion, given back and taken again at its stop: 9 windows
  equal, then with the final build 7 (the watch ending with its driver), no report.
- The cheats (`mpcheat=KIND,60` on the client), each judged window after the cheat apart: the engine × 1.2 reported 43 s
  after it began, the tyres × 1.5 after 69 s, the car × 0.8 as heavy after 45 s, the commands made up after 78 s
  (Brianza_JR's lap: 69 to 75 s).
- The game's rates (`~MP Modern Rates` 0): each window 24 s on the way (a tenth of the upload), one each 40 s or so; the
  cheat `power` reported 115 s after it began, nothing timed out.
- Fuzzing (`tools/netfuzz`, UBSan, 300 s): `RPASK`, `RPWIN` and the inflated window, 3.4 million inputs, nothing past
  its bounds.

### Cheating: the inventory

| What | The game | The port |
|---|---|---|
| A received car's values (§12.1) | taken when the sender drives the slot and newer, never checked | checked (`~MP Cheat Checks`): moves, speed, positions against speeds, height over the ground, clock, lap line, lap length and time, numbers |
| A cheater (§12.2) | no rule: `/kick`, `/ban`, the votes | reported with numbers (log, host, administrators); kicked only with `~MP Cheat Kick` |
| A teleport, a falsified speed or clock, a faked lap or line, a hovering car | not seen | reported (the trials above: each within 4.4 s of the cheat's start, a faked lap at its first false crossing) |
| A car's driving (its commands) | never travels | a past span asked now and then (`RPASK`), the client's window (`RPWIN`) replayed on the server's copy of the physics and compared with its states (the PC's; a Vita's with step 6) |
| More power, more grip, a lighter car, falsified commands | not seen | reported by the re-simulation (the trials: 43 to 78 s after the cheat began, at `~MP Modern Rates`; 115 s at 64 kbit/s); not seen by plausibility while the car stays within what a car can do |
| What the copy cannot replay (a contact with a car or an object, the tables' draws, the port's water on the track, the pits, Brake Help) | — | refused by the client, left alone when the server's own view confirms it, reported after six in a row it cannot ("Cheating: what remains") |
| The new readers | — | the plausibility checks: none (no new message), fed any bytes by `tools/netfuzz` (`cheat`); the re-simulation: `RPASK`, `RPWIN` and the window, each number bounded, fed any bytes (`rpask`, `rpwin` and the re-simulation's window) |

### Cheating: what remains

- **A Vita's car** (step 6): a Vita's window carries its physics' signature (the walk's layout and the precision), so a
  PC server leaves it unjudged today ("another physics"). The plan: the PC server builds the copy a second time in
  float, the Vita's precision (`physics.c` and `mbody.c` without `RFV_DEFINITIONS_PC`, their names given another prefix
  by `tools/gen_physrp.py`; 2.6 MiB more on the server), and replays a Vita's window on it, chosen by the signature;
  first the PC's float build measured against the Vita's own runs, call by call (the harness's float build is the Vita's
  arithmetic, `-ffp-contract=off` on both; the C library's `sinf`, `powf` and others are the point to check), and the
  Vita's recorder measured there (its 3.7 MiB while it drives, the hash of the car at each call).
- **What the copy cannot replay**, refused and confirmed by the server's own view (or counted toward the six in a row):
  a contact with another car or an object (the other side's motion is not the copy's), a draw of the game's tables (the
  window could carry the random state), the port's water on the track (the client's puddles and wet cells: the window
  could carry them), the pit lane (the stall's placement, the limiter), Brake Help (the client's AI's brakes). A driver
  with Brake Help is never judged (its refusals are logged, not counted): the host may want to forbid that aid when it
  checks. A cheat kept to what is refused (driving within 15 m of another car, in the wet) is not judged there.
- **Sampling**: a window covers 2 to 3 s of each 15 to 30 s, its span chosen afterwards among the last seconds, so a
  client cannot tell which part will be asked; a cheat on all the time is reported at the second window apart, a cheat
  switched on for a moment now and then is seen in proportion to its share of the driving.
- **The game's 64 kbit/s** (`~MP Modern Rates` 0): the windows go at a tenth of the usable upload, about 24 s each, so
  fewer are judged ("Cheating: how the re-simulation was tried").
- **The trial on two PCs** (the author's tester: `LISEZMOI_multijoueur.txt` of the cheating step's second part).

---

## Points to watch (from the reading of the game)

- **The game trusts each driver for his car** (`spec_multijoueur` §12); the port's server checks each state's
  plausibility and replays samples of each PC client's driving since 3 December 2026 ("Cheating: the plausibility
  checks", "Cheating: the re-simulation"); a cheat kept to what the copy cannot replay (contacts, the wet, the pits,
  Brake Help) or switched on only for moments is seen less, and a Vita's car not yet ("Cheating: what remains"). The
  network identity keeps honest forks apart.
- **Each platform drives its own car in its own precision**: a Vita's car runs in float, a PC's in the PC's precision;
  the two may not behave identically to the last digit (the remote cars are shown, not simulated, so nothing
  desynchronises). Whether the difference is felt in a race is to be measured in step 6.
- **The DHT alone**: a first start needs one known node (the public bootstrap nodes or an address the player gives);
  the list fills over seconds, the cache of servers making the known ones immediate; a player behind a router that
  changes the port for each address (a symmetric NAT, some carrier-grade NATs) can join reachable servers but not host
  in IPv4; IPv6 has no NAT, and its firewall lets the rendezvous through.
- **The game drops a leaving driver's car** (§8.8); keeping it under the AI (step 5) changes the race's field during the
  delay: the results must say it (mixed control).
- **The game's checks are weak by design** (salted 16-bit sums, a version string, §13): they show what to compare, not
  how; the port's SHA-256 and network identity replace them.
- **The game's download has no consent, no sum and no quota** (§14): the port's step 3 adds them.

---

## Related

- `docs/specs/spec_multijoueur.md`: the game's multiplayer.
- `docs/ROADMAP.md`, "Multiplayer": the open items of steps 2 to 6 and later.
- `docs/MODS.md`: the mod archives the downloads will use.
