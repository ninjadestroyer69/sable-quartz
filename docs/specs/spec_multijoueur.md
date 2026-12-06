# Clean-room specification — Multiplayer: pages, session, messages, rates, prediction, checks (rFactor 1.255)

1 December 2026. Behaviour note for the port's multiplayer (`docs/MULTIPLAYER.md`, step 1). It describes what the
game's multiplayer does, in words: its pages and commands, how a session runs over the network, what travels between
the machines and how often, how a remote car is shown, who decides what, what is checked when a player joins, and when
a player is dropped. The port has no multiplayer yet; its plan is `docs/MULTIPLAYER.md`, and the port's protocol is its
own (`docs/MULTIPLAYER.md`, "What the port keeps of the game"): this note is the game's rule the port follows, not a
wire format to copy.

**Sources.**
- `rFactor.exe` 1.255: private working copy `mp_1/rf.i64` made from the master (never the master itself; queries
  `q01` to `q04`), and the full decompilation dump `pits/all_dec.txt` with its string list, read for the behaviour
  only. The `sub_XXXXXX`, `dword_XXXXXX`, byte offsets and message numbers are **landmarks**. No listing is reproduced.
- The player's files, read without modification: `UserData/xfg/Multiplayer.ini` (written by the game: every key, its
  default and its comment), `UserData/xfg/xfg.PLR`, `UserData/xfg/bookmarks.xml`, `UserData/xfg/friends.xml`,
  `Config.ini`, `UIData/UI.OSC` (the multiplayer pages and their gizmos).
- `rFactor Dedicated.exe` 1.255: read on 3 December 2026 in a private working copy of its own (a database made from a
  copy of the program, never the installed file; never started): its options, its loop, its automatic advance, its
  circuit list and its votes (§5.2.1, §7.1, §8.6), its window's pages and what each sets (§7.2). Its `sub_XXXXXX` and `dword_XXXXXX` are landmarks **of that
  program**, not of `rFactor.exe`; each section says "(dedicated)".
- Neither the game nor its dedicated server was started; no network traffic was made or recorded.
- Related notes, not copied: `spec_pages_osc` §4 (the multiplayer pages without a network), `spec_menus_avant_piste`
  §1.2–1.3 and §2.1 (the Connect tabs, mode 5), `spec_menus_seance_options` §2.6 (Boot and Add AI offline), `spec_commandes` §15, §11
  and §22 (chat, Quick Chat, passengers, hot swap; pause, instant replay and time acceleration in multiplayer),
  `spec_controle_ia` §2.5 (`Allow AI Toggle`), `spec_contact` §1.3, §6.2, §8 and §9 (contacts with a remote car),
  `spec_replay` §0, §3 and §10 (the event messages, the same on the network), `spec_physique_inventaire` §3.5–3.6 (the
  upgrade code in the messages), `spec_carriere` (`MultiPlayerFilter`, `MultiPlayerAIStrength`).

**Confidence.** **H**: seen in the executable or in the files. **M**: deduced (names, adjacency, data), not followed to
the end. **L**: hypothesis. Each section says which.

**Vocabulary.**
- **Server**: the machine that opened the session. A **host** is a server that also drives (it has a player); a
  **dedicated server** has no player (`rFactor Dedicated.exe`, §7). **Client**: a machine that joined. **Node**: a
  machine in the session (the transport's word).
- **Slot**: one of the session's vehicle places (0 to 104, `spec_replay` §0). A **participant** has a slot and drives;
  a **spectator** watches without a car; a **passenger** rides in another player's car (and may take it over, §6).
- **Remote car**: a car simulated on another machine and shown here from its messages: controller type **2** of the
  vehicle (+0x1FB4; 0 player, 1 AI, 2 remote, 3 replay).
- **Event message**: the game's 32-bit-headed message, the same in the replay and on the network (`spec_replay` §0 and
  §10): bits 0–7 the slot, 8–17 the payload's size (0 to 1023), 18–23 the subtype, 24–26 the session type, 27–28 a value
  of the event's own, 29–31 the class; in memory a float time before it and the origin node after it (431 bytes at
  most).
- Session types (`*dword_9C814C`): 0 test day, 1–4 practice, 5 qualifying, 6 warm-up, 7 race (`spec_seances`).

---

## 0. To remember

1. **Each machine simulates the cars it drives and sends their states**: a client its player's car, the server its own
   car and every AI. The others show those cars as remote cars, by extrapolation and springs (§11). The game is
   therefore not "server-authoritative" for the cars' motion: the driver's machine decides where its car is (§12); the
   server checks only that a state is the sender's own car's and newer, never its values, and has no rule for a cheater
   (§12.1, §12.2).
2. **The server owns the session**: its type, phase and clock reference, the rules, the slots, race control, the AI,
   the votes and the administrators, the files it serves, the checks of the joiners (§8, §12, §13).
3. **Star topology**: a client talks only to the server; the server relays each car to every other client, with a
   per-client byte budget, nearest cars first, each car at 6 to 32 Hz by the client's connection class (§10).
4. **Rates come from the player's declared connection** (`Net Connection Type`, `Upstream/Downstream Rated KBPS`), not
   from a measurement (§10.1).
5. **Joining checks**: the game's version string, a password, room, an open session, a ban list, then salted 16-bit
   sums of the executable, the track's geometry, the vehicle's files, the terrain file, the GDB, the rFm and the
   collision of other cars; the server's policy (`Report Mismatches`, `Mismatch Response`) decides the kick (§13).
6. **Missing files** may be downloaded from the server (both sides must allow it), one file at a time, only of listed
   types and only from the vehicles' and the locations' folders (§14).
7. **A driver who leaves loses his car**; his laps come back if he returns with the same name, profile number, vehicle
   and upgrade code (§8.8).
8. No pause, no time acceleration, no instant replay in the car; aids capped by the server; votes only on a dedicated
   server (§5, §8.7).

---

## 1. The pieces

### 1.1 The transport (H for the names and constants, M for the rest)

- The game's network layer is a library named in its own strings `HotPacket over Winsock` (`sub_615E20` opens a
  session, `sub_615F00` joins, `sub_615FF0` leaves, `sub_616A00` and `sub_61B300` its Winsock errors), used through the
  game's `NetComm` object (`unk_AB9C20`, source file `NetComm.cpp`, its helpers `NetCommUtil.cpp`). It offers sends to
  one node or to all, with a reliability argument (`sub_521DB0`); which messages are guaranteed was not followed (M).
- Ports: the game's connection from `Port Start` (34397) and the queries (server list, LAN search) from
  `Query Port Start` (34297), both settable (1025–65535), both on the command line (`+portstart`,
  `+queryportstart`, §3.7).
- Packets are filled up to `Net Flush Threshold` bytes (472 by default: an MTU of 536 less 64 bytes of headers) before
  they are flushed (`sub_6161A0`). `Nagle Algorithm` (server, default 0) delays the server's system messages for
  better packing; `/set nagle` toggles it (§4.3).
- **Keep-alive and drop** (`sub_61AC30`, every 0.05 s): a connection silent for more than its timeout is dropped
  ("Maint Drop"); after half that time, a keep-alive is sent at most every fifth of it. The timeout is the transport's
  25 s (`sub_61F2C0`; M that the game never changes it).
- The library carries a deflate decompressor (zlib 1.1.3 strings); whether messages are compressed was not followed.

### 1.2 Roles (H)

The `NetComm` object's role (+90848, `sub_521C90`): **0** none, **1** dedicated server, **2** host (a server that
drives: the server information's byte +108 bit 0 chooses, `sub_52B200`), **5** joining (`sub_525E70`), **3** joined
client (set when the transport reports the join done). A second word (`dword_9C8148`) is **3** where the machine decides
the session (offline, host, dedicated) and **2** on a client: the administrator's commands run only where it is 3
(§4.3).

### 1.3 The files of the multiplayer (H)

| File | What |
|---|---|
| `UserData/<profile>/Multiplayer.ini` | every network and server option (§2); written back by the game |
| `<profile>.PLR` | `Unique ID` (a number that identifies the player with his name when he returns, §8.8), `Quick Chat #1`–`#12`, `Net Race Warning` (the sound when the session becomes the race, which also takes the window's focus), `Fixed Upgrades`, `Monitor AI Postfix` / `Monitor Admin Postfix` (shown after AI / administrator names at the monitor), `Keep Received Setups`, `Load Opponent Cockpits` (keep for hot swaps), `Driver Hotswap Delay`, `Save Game Description` / `Save Season` / `Save Vehicle File` (restored after a multiplayer session changed them), `MultiPlayerFilter` / `MultiPlayerAIStrength` (in the career files, `spec_carriere`) |
| `UserData/<profile>/bookmarks.xml` | favourite servers: name, address, port, password, comment (`sub_535520`, `sub_536A20`): `<bookmarklist>`, one `<bookmark>` each with `<name>`, `<ip>`, `<port>` (`%i`), `<password>`, `<comment>`, indented by two and four spaces, the whole file written again at each change |
| `UserData/<profile>/friends.xml` | the friends list: names (`sub_535400`, `sub_536650`) |
| `bans.txt` (in the folder `dword_AAD728` names) and a `banlist` XML of addresses | the server's bans: one line per ban, address, profile number, name (`sub_5246C0`, `sub_52BDC0`) |
| `UserData/DedicatedServer/DedicatedServer.plr` | the dedicated server's profile (skipped by the profile lists, `spec_menus_avant_piste` §3.1) |
| the setups' `Received` folder | setups other players sent (`%02d.svm`, §6.3) |
| the results file | `<ServerName>`, `<MOTD>`, `<Dedicated>`, `<ConnectionType>`, each driver's `<Connected>`, `<UpgradeCode>` (`spec_menus_seance_options` §3) |

---

## 2. `Multiplayer.ini` (H: registered by `sub_447130`, object at `0x74F9CC`; applied by the pages and `sub_5259A0`)

Client-side options (`[ Multiplayer General Options ]`), with default and bounds:

| Key | Default (bounds) | Role |
|---|---|---|
| `Net Connection Type` | 2 (0–6) | 0 28k, 1 56k, 2 ISDN, 3 cable/DSL 128k, 4 cable/DSL 256k, 5 LAN, 6 custom; choosing one sets the two rates (§10.1) |
| `Upstream Rated KBPS` / `Downstream Rated KBPS` | 64 (10 – 2³¹) | the declared rates, kbit/s (§10) |
| `Multiplayer Enum Type` | 1 (0–1) | where the list looks: 0 LAN, 1 Internet (the matchmaker, §16) |
| `Net Flush Threshold` | 472 (0–1024) | §1.1 |
| `Net Join Timeout` | 150 s (10–1200) | how long a join may stay unanswered |
| `Gamelist AutoRefresh (LAN)` | 1 | refresh the LAN list when the page opens |
| `Query Port Start` / `Port Start` | 34297 / 34397 | §1.1 |
| `Game List Sort Method` | 1 (0–4) | 0 name, 1 ping, 2 circuit, 3 players (4: the rFm button) |
| `Allow Chat In Car`, `Autoscroll Chat`, `Colorcode Chat` | 1, 1, 1 | §4.1 |
| `Display Laggy Labels` | 0 | label the cars whose messages are late (§11.4) |
| `Delay Vehicle Graphics` / `Temporary Vehicle Graphics` | 1 / 10 (0–104) | load a joiner's car graphics later, using one of N preloaded temporary instances meanwhile (quality drops past N); read on 1 December 2026, below |
| `Extrapolation Time` | 2.0 s | how long a silent remote car is extrapolated before it disappears (§11.4) |
| `Position Spring` / `Orientation Spring` | 16 (8–512) / 28 (14–512) | the springs that pull a remote car to its prediction, given at 1000 ms of latency, stronger at lower latency (§11.3) |
| `Damping Multiplier` | 1.0 (0.25–4) | 1 is critical damping (§11.3) |
| `Path Prediction` | 1.0 (0–1) | how much the AI path bends a remote car's extrapolation (§11.2) |
| `Remote Vehicle Collision` | 200 m | remote cars collide with the track only this close to the local car (§11.5) |
| `Concurrent Server Updates` | 400 (1–1000) | servers queried at once for the list; more when 3 × download kbit/s exceeds it (`sub_538AC0`) |
| `Request Autodownloads` | 0 | ask the server for missing files (§14) |
| `Leave/Join Messages` | 3 (0–3) | 0 none, 1 in the car, 2 at the monitor, 3 both |
| `Alternate Matchmaker Address`, `Matchmaker TCP Port` / `UDP Port`, `Default IP Address`, `Buddy List Announce`, `Auto Join Chat Server`, `Lobby Chat Nickname`, `Live Updates`, `RaceCast Auto Login`, `Enable Voice Chat` | — | the closed services and voice (§16) |
| `Spectator Mode` | 0 | join as a spectator (§6) |
| `Show Seating` | 0 | show driver / passenger / spectator in the car labels (§11.4) |
| `Auto Exit` | 0 | quit after leaving an auto-hosted or auto-joined game (§3.7) |

**Delay Vehicle Graphics** (read on 1 December 2026, H; `sub_4612F0`, `sub_460FC0`, `sub_4609E0`, `sub_460A30`,
`sub_480B90`, `sub_47FB20`, `sub_590CB0`, `sub_481640`, `sub_4BC7C0`, `sub_461680`, the options' bytes `0x74FCBC`,
`0x74FCD4`). In multiplayer the track's preparation (`DynMan::Init`) loads `Temporary Vehicle Graphics` instances of the
temporary vehicle, the instance `TEMPNETVEH` of `<VehiclesDir>MultiplayerVehicle.SCN` (the game's own file: a simple
body and four wheels of `Multicar.mas`, "a pool of these vehicles at track initialization time", renamed
`TEMPNETVEHLOADED` while free). When a vehicle is loaded on a machine that is not a dedicated server, in a multiplayer
session that is not the race (or a vehicle the machine does not have, "Unknown"), its graphics are not loaded: it is
marked delayed and takes a free temporary instance (`sub_590CB0` with 0; a new one is made when none is free, the
option's "quality will deteriorate"). Its own graphics are loaded later for every delayed vehicle when the machine goes
back to its monitor (`sub_4BC7C0`), at a session's start (`DynMan::Restart`, `sub_461680`), or at once in the race.
The option's aim: no pause while a player drives when another joins.

Server-side options (`[ Multiplayer Server Options ]`):

| Key | Default (bounds) | Role |
|---|---|---|
| `Default Game Name`, `Join Password`, `MOTD` | "" | the creation page's three fields (§3.4) |
| `Collision Fade Thresh` | 0.7 s (0–65) | contacts with a remote car fade to nothing at this latency (§11.5); sent to the clients |
| `Post Results`, `Announce Allowed`, `Announce Host` | 0 | results to RaceCast; listing on the matchmaker after its firewall test (§16) |
| `Closed MP Qualify Sessions` / `Spectators When Closed` | 0 / 0 | close the session to joiners during qualifying; spectators still allowed or not |
| `Driver Swap Setups` | 1 | a driver swap passes the setup (not the steering lock nor the brake pressure) (§6) |
| `Nagle Algorithm` | 0 | §1.1 |
| `Dedicated Target Rate`, `Loading Sleep Time`, `Loading Priority`, `Pause While Zero Players` | 250 Hz (32–1024), 0 ms, 1, 1 | the dedicated server's loop and loading (§7) |
| `Report Mismatches` / `Mismatch Response` | 3 (0–3) / 1 (0–3) | §13.4 |
| `Allowed Traction Control` … `Allowed Auto Blip` (13 keys) | TC 3, ABS 2, stability 2, auto shift 3, auto clutch 1, invulnerability 0, opposite lock 1, steering 2, braking 2, spin recovery 1, auto pit 1, auto lift 1, auto blip 1 | the highest level of each aid a client may use (§8.7) |
| `Forced Driving View` | 0 (0–4) | 0 free, 1 cockpit / TV cockpit / nose, 2 cockpit / nose, 3 cockpit only, 4 tracksides |
| `Must Be Stopped` | 1 | a driver must stop before going back to the monitor ("Vehicle must be stopped before exiting in multiplayer", `sub_4BD440`) |
| `Allow AI Toggle` | 0 | clients may hand their car to the AI (`spec_controle_ia` §2.5) |
| `Allow Spectators`, `Allow Passengers`, `Allow Hotswaps`, `Allow Spectator Chat`, `Allow Passenger Chat` | 1, 1, 0, 1, 1 | §6, §4.1 |
| `Max MP Players` | 16 (2–104) | room; the slots are also bounded by the rFm's `Max Opponents` + 1 (20 without the key, `sub_52C3D0`) |
| `Max Data Per Client` | 9999 kbit/s (10–9999) | a per-client cap on the server's upload (§10.3) |
| `Unique Vehicle Check` | 0 | refuse a second car of the same vehicle (§13.5) |
| `Minimum AI` / `Maximum AI` | 0 / 32 (0–32) | AI the server keeps at the start of practice and qualifying / never exceeds |
| `Vote Percentage Add AI` / `Next Session` / `Other` | 50 / 60 / 70 % | a vote passes when the yes **exceed** it (100 disables) (§5.2) |
| `Vote Min Voters` / `Vote Max Race Restarts` | 2 / 1 | §5.2 |
| `SuperAdminPassword`, `Admin Password`, `Admin Functionality`, `Allow Any Event` | "", "", 1 (0–3), 1 (0–2) | §5 |
| `Practice 1 Time`, `Qualifying Time`, `Qualifying Laps`, `Warmup Time` | 20, 10 min, 255 laps, 5 min | 0 takes the GDB's (§8.1) |
| `Allow Hotlap Completion` | 16 (1–63) | bit mask of the sessions (1 practice 1 … 16 qualifying, 32 warm-up) where a lap begun may end before the session changes |
| `Delay Between Sessions` / `Delay After Race` | 30 s / 90 s | the dedicated server's automatic advance (§8.6) |
| `Server Session End Timeout` | 300 s | a host's automatic advance after a session's end |
| `Enable Autodownloads` | 0 | serve missing files (§14) |
| `Enable Voice Chat Server`, `Enable Voice Chat Echo`, `RC Rank Type` / `Minimum` / `Maximum` | — | voice; RaceCast ranks as a join condition (§16) |
| `Unthrottle Prefix` / `Unthrottle ID` | "_" / −9999999 | clients exempt from the per-client cap (§10.3) |
| `Lessen Restrictions` | 0 | not followed |

---

## 3. The pages and their commands

The page names are `UI.OSC`'s; `spec_pages_osc` §4 lists which ones the game opens without a network and which are dead.

### 3.1 Entries (H, `spec_pages_osc` §4.1)

The navigation bar's **Connect** branch has **JOIN** (code 10: queries the matchmaker, then mode 5 and the server
list), **CREATE** (code 11: mode 5, the creation page) and **SETTINGS** (code 12: the network settings). The game mode 5
is "Multiplayer" (`spec_menus_seance_options` §0). The port answers these three tabs with a message (`main.c`
`run_code`).

### 3.2 The server list (`MPLOBBY_MINI_CHAT`, `MPLOBBY`, `MPLOBBY_ADVANCED_TAB`, `MPLOBBY_EXPANDED`, `MPLOBBY_FR_AND_BK`) — H for the gizmos, M for the details

- The list of servers (`APP_UNIQUE_SELBOX_MULTIPLAYER_GAMELIST`), its status line (`APP_TEXTVALUE_MP_ENUM_STATUS`:
  "Internet Update Complete", "Added <address>"…), **Refresh** / **Stop** (`REFRESHGAMELIST`, `REFRESHGAMELISTSTOP`),
  sorts by **game name**, **circuit**, **players**, **ping** and **race series** (rFm) (`APP_Button_Multiplayer_Sort_By_*`,
  `Game List Sort Method`). The list is filled from the LAN (a search on the query ports, "Starting LAN update on ports
  %d - %d", `sub_535950`) or from the matchmaker (`Multiplayer Enum Type`, §16). Each server answers a query with its
  information (§9.3) and the list measures its ping. A server refused by the list is logged ("Refused to add a network
  game to list", `sub_537590`). Read on 1 December 2026 (H): `sub_537590` refuses only an answer whose game type is not
  "rFactor" (`_stricmp` on its type field); a server of another version is listed like any other (the list's drawing,
  `sub_4DDBE0`, marks only a password), and its join is refused with "Incompatible game
  versions." (§13.1).
- The selected server's information: damage multiplier, flag rules, time and laps remaining, session, race series
  (`APP_TEXTVALUES_MPINFO_*`), and the aids it allows (the lobby's `APP_CHECKBOX_DRIVINGAID_*` and **free driving
  view**, read only); the advanced tab adds **force cockpit view**, **identical performance**, the **data rate** and the
  **upgrade credits**.
- **Add server** (`MULTIPLAYER ADD SERVER`): an address typed by hand (default `Default IP Address`), added to the list
  (`APP_Button_Multiplayer_AddServer`, "MatcherAddServer(): Adding "%s" @ port %d", `sub_535A40`). `MPINTERNET`:
  "Enter IP address of host, or leave blank to search" (it opens instead of the list when the connection type is 56k,
  `sub_4D9180`; M: why).
- **Favourites and friends** (`MPLOBBY_FR_AND_BK`): the bookmarks (`APP_SELBOX_MULTIPLAYER_BOOKMARK`, from
  `bookmarks.xml`) and the friends (`APP_SELBOX_MULTIPLAYER_FRIENDS`, add a friend by name, refresh; their status needs
  the closed services, §16). **Bookmark** on the in-session vote page saves the current server (§3.6).
- **Lobby chat** and **news/info**: the IRC room and the live news (§16).
- **LOAD GAME** (`APP_BUTTON_MULTIPLAYER_JOIN`) joins the selected server (§3.5).
- **The update, the sorts and the status** (read on 1 December 2026, H, private copy `mp_8`; the port's step 4). Refresh
  (`sub_4C2300`) starts the update of the list's type (`sub_535950`): with `Multiplayer Enum Type` 1 the matchmaker's
  ("Starting Internet update..."), else the LAN's ("Starting LAN update on ports %d - %d..."); the page's activation
  (`sub_4DE380`) starts it only when `Gamelist AutoRefresh (LAN)` is on (and a flag of the first activation), and says
  "Internet connection blocked, try restarting rFactor" when the network cannot be used. Stop (`sub_4DE470`) ends the
  update and draws the list again. A sort button (`sub_4C23B0` to `sub_4C24B0`, the five columns: name 0, ping 1,
  circuit 2, players 3, series 4) calls `sub_535BD0`: the list's reverse flag becomes 1 when the column is another than
  `Game List Sort Method`'s, else it turns (1 to 0, 0 to 1); the method is kept in the option, and the list sorted by the
  plugin with the flag (which order the flag gives is the plugin's, `NetCommUtilPlugin.dll`, not in the executable);
  once an update is complete the list is sorted again with the kept method and flag. The list's drawing
  (`sub_4DDBE0`): for each server a mark for a password, its name, its series (the rFm's own name when the series is
  installed, else its file's base name), its track, "players/max", the ping (999 at most); its status line "No Games
  Available" once the update is over without any, "Searching..." while it runs, and the matchmaker's own messages ("no
  longer available", "temporarily unavailable", "updates are being paused. Too many refreshes.").

### 3.3 Network settings (`MPSETTINGS`) — H

Connection type, upload and download ratings (§10.1), list refresh type (LAN / Internet), the matchmaker's address and
its **Hosting Test** (`APP_BUTTON_TESTFIREWALL`: "Your connection should work with rFactor" / "Please verify that your
firewall is setup correctly", `sub_529A30`), **Spectate** (`Spectator Mode`), friend-list status, post results and
announce on the matchmaker, and the RaceCast sign-on and registration (§16).

The Hosting Test (read on 1 December 2026, H, `sub_529A30`; the port's step 4): it opens a UDP and a TCP listener on two
threads, asks the matchmaker over TCP (its port 34384) to connect back to them, and waits about a second for each; the
matchmaker unreachable: "Could not determine the status of your connection"; a listener not reached: "Please verify that
your firewall is setup correctly"; both: "Your connection should work with rFactor". The outcome is shown in a message
box and kept (`sub_448390`).

### 3.4 Creating a game (H, `spec_pages_osc` §4.1)

1. `MULTIPLAYER_CREATEGAME`: **online game name**, **password (optional)**, **message of the day (optional)**; ACCEPT.
2. `SELECTCIRCUITPAGE` in mode 5: the track (and the rFm, whose name must fit 19 characters for the transfer: "RFM
   filename "%s" too long for multiplayer transfer", `sub_4654D0`).
3. `MPRULESSETTINGS` ("MULTIPLAYER RULES" and "MULTIPLAYER DIFFICULTY"): RaceCast rank type and bounds, flag rules,
   fuel usage, tyre wear, mechanical failures, fixed setups, race start time, race time scale, type of start, race
   length type, race laps, race time, fixed upgrades, AI strength, damage multiplier, and the allowed aids and the
   forced driving view. **LOAD CIRCUIT** (`APP_BUTTON_MULTIPLAYER_SETTINGSOKBUTTON`).
   The server options of "MULTIPLAYER DIFFICULTY" (read on 1 December 2026, H): eleven spinners
   `APP_SPINBOX_MULTIALLOWEDAID_THROTTLE`, `_ANTILOCK`, `_STABILITY`, `_AUTOSHIFT`, `_AUTOCLUTCH`, `_INVULNERABLE`,
   `_OPPOSITE`, `_STEERING`, `_BRAKING`, `_SPINRECOVERY`, `_AUTOPIT` (the thirteen `Allowed ...` keys but `Allowed Auto
   Lift` and `Allowed Auto Blip`, which have no gizmo) and `APP_SPINBOX_MULTIFORCEDRIVINGVIEW` edit `Multiplayer.ini`'s
   values themselves (the options registered by `sub_447130`), not the player file's: each arrow steps the value by one
   within the key's bounds, wrapping at both ends (`sub_4DD520`); the text (`sub_4DD640`) is "Disallowed" at 0, at 1 "Low
   Allowed" for traction control, ABS, stability, steering and braking help, "Up Allowed" for the shifting, else
   "Allowed"; at 2 "Medium Allowed" for traction control and steering help, "Up or Down Only" for the shifting, else
   "Allowed"; at 3 "Allowed"; the forced view "None", "No Swingman", "Nose" ", " "Cockpit" (each word translated),
   "Cockpit", "Tracking Cameras". `Multiplayer.ini` is written whole with the profile (`sub_45C600` -> `sub_447EE0`,
   `sub_446EF0`: every registered key on its line with its comment; read by `sub_447F90`, written with the defaults when
   it is missing).
4. "Starting Session..." (`sub_4CF730`): `sub_52B200` checks the full version, builds the server information (§9.3),
   opens the session on the ports (`sub_615E20`), sets the role (1 or 2), makes the table of the file sums and the two
   salt bytes (`sub_52A0F0`, §13.2), then the track loads and the host's page is **`MPHOSTGRID`**.

### 3.5 Joining (H)

1. LOAD GAME on a selected server: if its entry says it needs a password and none was typed, **`MULTI CLIENT PASSWORD
   ENTRY`** opens ("Enter Password", OK joins); otherwise the join request goes ("Sending Join Request to "%s"",
   `sub_5378D0` → `sub_525E70`, role 5), with the password and the spectator flag.
2. The page waits up to **8 s** (`sub_4C1CD0`); a refusal or that delay opens **`JOIN FAILURE PAGE`** with the reason
   (`sub_5224C0`): "Incompatible game versions.", "The game is full.", "Current session closed.", "Bad password.",
   "Join timed out.", or the ban's text (§13.6).
   Its one button, **Back** (`GENERIC_BUTTON_NORMAL`, Do_Page `MPLOBBY_MINI_CHAT`: the list with the IRC lobby's small
   chat), is the only way out: `UI.OSC` gives the page no `EnterTarget` nor `EscTarget`; `MULTI CLIENT PASSWORD ENTRY`
   has its OK only, `NO_PLAYER_CARS_PAGE` its bouncer (`GENERIC_BOUNCER`) (read on 2 December 2026).
3. Accepted (role 3): the server's information is applied (§9.3: the rFm, the track, the rules), the profile's series is
   switched to the server's, and **`CLIENT TEAM SELECT`** opens: the vehicles the server's filter allows
   (`APP_UNIQUE_SELBOX_VEHICLEFILELIST_MP`, `APP_SELBOX_VEHICLETREELIST_MP`, "Class as configured"), INFORMATION and
   SKINS. None: **`NO_PLAYER_CARS_PAGE`** (`sub_4E3B50`). **LOAD CIRCUIT** (`APP_BUTTON_TEAMDRIVER`) loads the track,
   then the client says it is ready (§8.2) and its page is **`MPCLIENTGRID`**.
4. A client that cannot find the server's track (or whose rFm differs) shows "Cannot find the current track (or rFm
   mismatch): <name>.SCN" and leaves after **5 s** (`sub_52C540`).

### 3.6 In the session (H for the gizmos; actions §4–§8)

- **Host** (`MPHOSTGRID`, `MP HOST GRID MONITOR`, `HOST_CIRCUIT_SELECT`): the grid list (`APP_UNIQUE_SELBOX_HOSTRACEGRID`),
  **Finish** (end the session), **Next Session**, **Add AI**, **Boot** (kick the selected driver), **New Circuit**,
  **Restart Race**, **Restart Weekend**, **Edit Grid** (`MP HOST MODIFY QUALIFICATION ORDER`: two panes, Accept enacts
  the qualifying order, `APP_Button_MultiplayerEnactQualPositions`), garage, settings, the weather and setup texts, the
  viewed car, the chat box and its input, **Vote Yes / Vote No**.
- **Edit Grid** (read on 1 December 2026, H): its entry `APP_BUTTON_GOTOMULTIPLAYERENACTQUALPOSITIONS` is active only in
  the warm-up (session type 6, `sub_4C3430` with its +292 set). The page's two lists are two tables of 104 car indices
  (`dword_AB8B08` the left pane, `dword_AB8CA8` the right one, -1 ends each): at the page's entry the left pane takes
  every loaded car in the vehicle list's order (`sub_4C1390`: `dword_756A78`'s, the slots' order), the right one is
  emptied; each row shows its car's current driver's name (`sub_4C1430`; a car without one leaves its pane). A double
  click on a row (`sub_4CEAD0`) takes the car out of its pane (`sub_4C1330`) and adds it at the end of the other
  (`sub_4CEA30` with -1). **Accept** (`APP_BUTTON_MULTIPLAYERENACTQUALPOSITIONS`, the same class with +292 clear) is active
  only once the left pane is empty (`sub_4C1540`); it gives each car of the right pane its place in it as its qualifying
  place (the vehicle's +15640, `sub_4C1550`, the order `sub_52B6F0` sets the race's grid from) and sets the server's
  "edited" flag (`sub_522420`, +90873: the joiner's warning of §8.3). No message is sent by the page itself.
- **Client** (`MPCLIENTGRID`, `MP CLIENT GRID MONITOR`, `MP CLIENT SETTINGS VIEW`): the grid
  (`APP_UNIQUE_SELBOX_CLIENTRACEGRID`), the session and its time, **RACE SETTINGS** (read-only view of the server's
  rules, aids and data rate: `APP_TEXTVALUE_MPSETTING_*`), circuit, garage, settings, chat, **Vote Yes / Vote No**, and a
  button to **`VOTE_REMOTE_SERVER`**.
- **`VOTE_REMOTE_SERVER`**: call a vote to add an AI, add five AIs, boot, ban, change session, change circuit, restart
  the weekend, restart the race; **Bookmark** the server; **Setup** sends the current setup to the others (§6.3): to the
  driver picked in the grid, else to everybody. Its class of buttons also has **Request Replay** (code 166, §14), which
  the game's own page does not place (read on 1 December 2026: no gizmo of that name in its `VOTE_REMOTE_SERVER`; a
  mod's page may place one).
- **`MULTIPLAYER_QUICKCHAT`**: edit the Quick Chat lines (§4.2). `CHAT_EXPANDED`, `MP_HOST_CHAT_EXPANDED`: a larger chat.
- The race monitor's **LOBBY CHAT** button opens the IRC pages (§16).

### 3.7 Command line and automatic pages (H, `sub_525F40`, `sub_526CB0`)

`+host` (auto-host), `+connect <address[:port]>` (auto-join; port 0 takes the profile's), `+name`, `+password`,
`+gamename`, `+maxplayers`, `+portstart`, `+queryportstart`. Auto-join presses the list's JOIN button (`AUTOJOIN WAIT
PAGE`, `AUTOJOIN FAILURE PAGE`); `Auto Exit` quits after leaving.

### 3.8 Dead pages

`MP RULES SETTINGS 2`, `CLIENT VEHICLE SELECT`, `CLIENT_TEAM-SELECT_PARTS`, `MP_CLIENT_CHAT_EXPANDED`, `MPCLIENT TRACK
MAP`, `MPCLIENTCHAT`, `HOST CIRCUIT SELECT TRACK INFO`, `HOST CIRCUIT SELECT WEATHER`, `MP_HOST`, `MPHOSTCHAT`
(`spec_pages_osc` §4.2).

---

## 4. Chat, Quick Chat and the slash commands

### 4.1 Chat (H)

- Typed in a page's chat input or, in the car, after the **Realtime Chat** key ("Chat:" line, Enter sends, Escape
  cancels, `sub_52F7C0`). A chat is a class 3 subtype 4 message to the server (`sub_52DD70`), shown in the chat boxes
  and, with `Allow Chat In Car`, in the car; `Colorcode Chat` colours it, `Autoscroll Chat` scrolls the box.
- "Chatting Disallowed" when the server forbids it: spectators' chat (`Allow Spectator Chat`), passengers' chat
  (`Allow Passenger Chat`).
- `/w <name> <text>` (`/whisper`) goes to one player (`sub_523870` on the server).
- Join and leave notices ("has entered the game.", "left the game.") follow `Leave/Join Messages`.
- The AI's insults and apologies of a contact go only to the chat (`spec_contact` §16.9).

### 4.2 Quick Chat (H, `spec_commandes` §15)

Twelve lines of the PLR (`Quick Chat #1`–`#12`), sent by the Quick Chat keys, at most one every 0.667 s; the lines
`/vote yes`, `/vote no`, `/ping` are labelled "Vote Yes", "Vote No", "Ping" in the controls.

### 4.3 Slash commands (H, `sub_52DD70`; their effects M unless stated)

| Command | Who | Effect |
|---|---|---|
| `/ping` | anyone | "Ping: <n>ms (Best: <n>ms)" from the clock synchronisation (§11.1) |
| `/vote yes`, `/vote no`, `/callvote <issue> [arg]` | participants | §5.2; "Voting not available on non-dedicated servers" on a host |
| `/set upload <kbps>`, `/set download <kbps>` | anyone | change the declared rates, 10 to 10000 kbit/s (H) |
| `/set nagle <0/1>` | server | §1.1 |
| `/set warp <n>` | — | the voice chat's speed (voice, §16) |
| `/admin <password>`, `/admin` | anyone | become an administrator; alone, stop being one (§5.1) |
| `/apwd <new>` | super-administrator | change the administrator password and drop the regular administrators |
| `/editgrid <car> <place>` | administrator | move a car on the qualifying order ("moved to position … on the grid by the administrator") |
| `/setmass <slot> <kg>` | administrator | a penalty mass (0 to 255) on a car ("penalty mass applied to") |
| `/changelaps <slot> <n>` | administrator | add or remove −10 to 10 laps ("lap adjustment applied to") |
| `/addpenalty <slot> <n>` | administrator | add a penalty: −1 and −2 two kinds, 0 to 60 a third with that number (M: which kind is which, `spec_penalites`) |
| `/subpenalty <type> <slot>` | administrator | remove one penalty of a type, or all (type 3) |
| `/throwyellow [n]`, `/clearyellow` | administrator | a full-course yellow (M: the number's meaning); end it |
| `/restartwarmup` | administrator | back to the warm-up from the warm-up or the race |
| `/racelength …` | administrator | change the race's length |
| `/unthrottle <name>` | administrator | exempt a client from the per-client cap (§10.3) |
| `/batch <file>` | administrator | run a file of commands ("Must be administrator to run batch commands") |

The administrator's commands run where the session is decided (the game's `dword_9C8148` bit 0: offline, a host, a
dedicated server; `sub_52DD70`), read on 1 December 2026 (private copy `mp_2`, H for what follows):
- `/addpenalty <car> <n>`: n from −2 to 60; −2 a longest-line penalty, −1 a drive-through, 0 to 60 a stop-and-go of n
  seconds, given to the car's record (`sub_4673F0` with no reason text; its event goes to the car's machine, class 2
  subtypes 8 and 9).
- `/subpenalty <type> <car>`: one penalty of the type taken off (0 stop-and-go, 1 drive-through, 2 longest line), 3 all
  of them (`sub_4678E0`).
- `/changelaps <car> <n>`: n within −10..10 and not 0: the event class 2 subtype 7 (slot and n), applied on every
  machine (`sub_5241C0`).
- `/setmass <car> <kg>`: 0 to 255 kg, the event class 2 subtype 6 (slot and mass), applied by every machine
  (`sub_526630`, read on 1 December 2026, H): the vehicle's penalty mass (+15812) takes the kg, the vehicle's AI object's
  mass with fuel (+10456) the difference at once, and "<kg> kg penalty mass applied to <driver>" is said ("%.1f lb" with
  `Measurement Units` 1, the kg times 2.2054). In the physics: the player's tank step adds the penalty mass, then the
  aids' weight penalties, to the tank's mass with the fuel times 0.74 and 0.5 kg at every step (`sub_572E80`); an AI
  object's preparation makes its base mass the penalty mass + the HDV's `Mass` + 0.5 (`sub_5A1630`), and its refuelling
  its mass from that base and the fuel (`sub_593310`). The results write `<PenaltyMass>%.1f</PenaltyMass>` after the
  finish status when above 0 (`sub_48C600`).
- `/throwyellow [n]`: with `Flag Rules` 2 only, the full-course caution's state 1 (`sub_48A810` → `sub_48A3B0`), and n
  laps of caution when n is over 1 (the steward's +492); `/clearyellow` sets the steward's +488 to 2.
- `/restartwarmup`: from the warm-up or the race, the session change to 6 (`sub_529880`).
- `/racelength <criterion> <a> [b]`: 0 a share (a / 100) of the track's length, 1 laps a, 2 minutes a, 3 laps a and
  minutes b, each within its option's bounds; the server's information made and sent again.
- `/unthrottle [name]`: every client's exemption cleared, then the one named exempted ("Unthrottled Client:").
- `/editgrid <place> <name>` (the batch template's form: `spec_menus_seance_options` §3.3): the car moved in the
  qualifying order (`sub_52DC70`).

---

## 5. Administrators, votes, kick and ban (H for the texts and options, M for the order of the checks)

### 5.1 Administrators

- `/admin <Admin Password>` makes a **regular** administrator, `/admin <SuperAdminPassword>` the (secret)
  **super-administrator**; one super plus three regular at most. The status goes to the client ("Your new admin status
  is: None / Regular / Super", class 5 subtype 44) and to everyone ("has become an administrator", "is no longer an
  administrator"); `Monitor Admin Postfix` ("*") marks them at the monitor. "Administrator password is not set on the
  server", "Administrator password has been reset".
- The host is the session's authority without a password; on a dedicated server, an administrator is the only one who
  can act (§7).

### 5.2 Votes (only on a dedicated server: the server information's +108 bit 0)

- Issues (`sub_520CD0`): advance to the next session, load the next circuit, load a given circuit, restart the race,
  restart the warm-up, restart the weekend, add an AI, add five AIs, assign remote server access, kick, ban.
- Calling (`sub_528AA0`): only a server or an active participant; one vote at a time, a pause after the last one; at
  least `Vote Min Voters` voters (except for adding AI); `Vote Max Race Restarts`; no restart of a race not started, no
  advance past the race; a circuit must exist and be allowed (`Allow Any Event`: 0 none, 1 those of the server's list,
  2 any); AI only while more can be added. The refusals are texts ("Cannot call vote: …").
- Voting: active participants only, once per issue; a vote passes when the yes **exceed** the issue's percentage
  (`Vote Percentage Add AI`, `Next Session`, `Other`; 100 disables), with "votes needed to pass" shown.
- `Admin Functionality`: 0 non-administrators never call nor vote; 1 not while an administrator is present; 2 they may,
  but an administrator's vote wins; 3 voting is normal, but an administrator's call passes at once.
- **Assign remote server access**: gives a player the control of a dedicated server (M: the name and the vote are seen;
  what the control allows was not followed).
- `rFactor.exe` itself (H, read on 3 December 2026): it registers the vote options (`sub_447130`) but never reads them;
  its `/vote` and `/callvote` answer "Voting not available on non-dedicated servers" when the server information's
  dedicated bit is clear (`sub_52DD70`, `sub_52B1D0`), and send the command to the server otherwise; it only shows the
  server's answers (class 5 system messages, `sub_528AA0`). Every rule below is the dedicated program's.

#### 5.2.1 The vote on the dedicated server (H, read on 3 December 2026; all landmarks "(dedicated)")

- **The commands** (`sub_50A210`; the chat's handler at `0x4F8EC0` routes them through `sub_4F6410`): `/vote yes`,
  `/vote no`, `/callvote nextsession`, `/callvote nextrace` (the next circuit of the list), `/callvote event <name>` (a
  given circuit), `/callvote restartrace`, `/callvote restartwarmup`, `/callvote restartweekend`, `/callvote addai`,
  `/callvote add5ai`, `/callvote kingme` (assign remote server access: the caller), `/callvote kick <name>`, `/callvote
  ban <name>`. Each command but `/admin` and `/apwd` is written "<name>: <command>" in the server window's vote log.
  The client pages' buttons (`VOTE_REMOTE_SERVER`: ADD AI, ADD 5 AI, BOOT, BAN, SESSION, CIRCUIT, WEEKEND, RACE; the
  monitors' VOTE YES / VOTE NO) send the same requests; BOOT and BAN name the driver picked in the grid.
- **The vote's record** (the dedicated object's +224): its issue and argument, the race restarts made by vote (reset at
  each new circuit, `sub_503C60`), a timer, the voters counted at the call, the yes needed, the yes and the no so far,
  the nodes that voted (once each: by node, never by name), whether an administrator is present.
- **A call** (`sub_500870`), checked in this order; the refusal's text goes to the caller only (class 5, `sub_528AA0`):
  1. `Admin Functionality` with an administrator password set: 0, a non-administrator "cannot call votes"; 1, the same
     "when administrator is present" while one is connected.
  2. The issue's percentage 100 or more: "disabled".
  3. A vote in progress: "vote in progress".
  4. With more than two humans connected, the 15 s after the last vote's end: "vote just ended (wait N s)".
  5. The caller must be the server or an **active participant** (a node with a vehicle in the session, not a spectator
     nor a passenger): "must be server or active participant".
  6. Restart race: only in the race once it has begun ("cannot restart race before race starts"), and not beyond `Vote
     Max Race Restarts` restarts by vote on this circuit for a non-administrator ("no more race restarts allowed").
     Restart warm-up: only in the warm-up or the race ("cannot restart warmup before warmup starts"). Next session:
     never from the race ("cannot advance session past race").
  7. Kick and ban: exactly one driver of that name ("player specified not found").
  8. A given circuit: a name is needed, and an administrator or `Allow Any Event` above 0; it must be in the server's
     list unless the caller is an administrator or `Allow Any Event` is 2; the circuit is the best match of the name's
     first letters (more than two) on the event names (`EventName` of the GDB): "circuit not found or request
     disallowed".
  9. Add AI: not in the race, a free vehicle place and fewer than `Maximum AI` AI ("no more AIs can be added").
  10. Otherwise, a non-administrator's call needs at least `Vote Min Voters` active participants ("N voters required");
      adding AI does not.

  A call accepted starts the vote: 45 s to vote; the voters are the active participants at the call; the yes needed
  are `percentage x voters / 100 + 1` (integer division: the yes must **exceed** the percentage); the caller's yes is
  counted at once without a message. An administrator's call needs one yes (it passes at the next tick); the message
  names him "<name> (ADMIN)", the super-administrator "(SUPERADMIN)". Everyone receives "\"<issue>[ <argument>]\"
  proposed by <name>: N votes needed to pass" (subtype 29).
- **A vote** (`sub_5005C0`): only an active participant or an administrator ("Only active participants may vote"); a
  vote in progress ("no vote in progress"); once per node and issue ("once per issue"). Everyone sees "<name> voted
  YES: N more to pass" or, with the last yes needed, "vote PASSED" (subtype 17), "<name> voted NO" (subtype 18). With
  `Admin Functionality` below 3 an administrator's yes passes the vote at once and his no cancels it.
- **The tick** (`sub_508EE0`, at most three times a second): the timer runs down from 45 s. Passed (the yes reach the
  needed): the action at once (next session; next circuit of the list; the named circuit; restart race, counted;
  restart warm-up; restart weekend; one or five AI; remote access: nothing more is done; kick; ban), then a wait of
  1 s before the next call. Failed (the no make the yes impossible: no above voters less needed, or the 45 s over): no
  message, a wait of 15 s before the next call (none with two humans or fewer). The record is cleared at each new
  circuit (a call possible at once).
- Options: `Vote Percentage Add AI` 50, `Next Session` 60, `Other` 70 (0 to 100); `Vote Min Voters` 2 (1 to 104); `Vote
  Max Race Restarts` 1; `Admin Functionality` 1 (0 to 3); `Allow Any Event` 1 (0 to 2) (`rFactor.exe`'s `sub_447130`;
  the dedicated's own registration of the same keys at `0x7E7310`).

### 5.3 Kick and ban

- **Boot** (host page) or a kick vote: the client receives "You have been booted[: reason]" (class 3 subtype 19), is
  disconnected and shows it for 2 s; the others see "<name> was removed from the game: <reason>" (`sub_531170`). "Cannot boot server."
- **Ban**: the address, the profile's `Unique ID` and the name are added to `bans.txt` (`sub_52EEC0`, `sub_5246C0`: a line
  each, the address, the number as a signed 16-bit value and the name, separated by spaces). At
  a join, each ban is scored: the address's matching dotted parts (up to 4), +2 for the same name, +2 for the same
  profile number; 4 or more refuses the joiner with the ban's text (§13.6).

---

## 6. Spectators, passengers and driver swaps (H for the options and texts, M for the flows)

### 6.1 Spectators

A client joins as a spectator with `Spectator Mode` (its ready message's role bits, `sub_52C6E0`), if the server
allows it (`Allow Spectators`); a spectator has no slot, watches with the spectator cameras, may chat if allowed.
"Spectators Disallowed In Race" (`sub_523EC0`): with `Allow Spectators` 0, the spectators are removed when the race
begins. A closed qualifying (`Closed MP Qualify Sessions`) refuses joiners except spectators with `Spectators When
Closed`.

### 6.2 Passengers and hot swaps

- **Passenger Select** (`sub_52D580`): a spectator rides in a chosen car if `Allow Passengers` ("You are now riding
  with: …", "is now riding with you.", "has refused you as a passenger.", "Passengers Disallowed").
- A passenger may take the car over: at a pit stop through the pit menu's `DRIVER:` line, or at any time with **Driver
  Hot Swap** when `Allow Hotswaps` (countdown "You Lose Control In: n seconds" / "You Gain Control In:", `Driver Hotswap
  Delay`, `spec_commandes` §15). `Driver Swap Setups` passes the setup. The results count `NumDriverChanges` and `Swap`.

The flows, read on 1 December 2026 (H unless marked):
- **The records.** Every node's record (§9.4) carries its role in bits 1-2 of its byte +27 (3 a participant, 2 a
  passenger or spectator) and its slot (+33). Each frame every machine makes each vehicle's drivers again from the
  records (`sub_532CE0`): the participant of a slot first (`sub_530820`), then each node riding it (`sub_5278B0`, four
  drivers at most), each with its name, nationality and `Unique ID`.
- **Passenger Select** (the command's key, read each frame by `sub_52D580`): a node that is not a participant (role 0
  or 2, its take-over bit clear) asks `sub_52AE90` when the server's information has `Allow Passengers` (else "Passengers
  Disallowed"). The car is the one the cameras follow (`dword_756A60`); the same car again stops the ride ("You are no
  longer riding with:"). Another car: a slot of 72 or more refuses it ("%s has refused you as a passenger.", M: the AI's
  slots), a vehicle whose file is not installed too ("Vehicle File Missing"); else the event class 3 subtype 39 (the node,
  the slot ridden and the one left) goes to the server, which relays it to the drivers of both cars (`sub_531170` case
  39: "<name> is now riding with you." / "is no longer riding with you."), the node's record becomes role 2 with that
  slot, the camera goes into the car (`sub_5BC880`), the car becomes the machine's followed vehicle (`sub_45F6C0`) and
  "You are now riding with: <driver>" is said.
- **Driver Hot Swap** (`sub_461870`, the driver's machine): without `Allow Hotswaps`, "HotSwapping Disallowed"; with it,
  a car with more than one driver under the player's control (type 0) takes its next driver after the current one
  (wrapping) and a time now + `Driver Hotswap Delay` (the player file's); `sub_528A10` finds that driver's node
  (`sub_528430`: a passenger of this car whose name and `Unique ID` are the driver entry's) and sends it class 3 subtype
  38 with the time; none found, nothing happens. Meanwhile "You Lose Control In: n seconds" is posted; the passenger's
  machine posts "You Gain Control In: n seconds" (`sub_52D580`, from the time received, `sub_531170` case 38).
- **The swap** at the time (`sub_528670`): the driver's record takes its bit 0x08 and class 3 subtype 37 goes to the
  passenger: the car's physics state (120 bytes, `sub_56B270`) and, with `Driver Swap Setups` (the server's information),
  the garage's setup with the car's current values (`sub_5B3540`, 274 bytes at most), then the car's scoring record. The
  passenger (`sub_531170` case 37) takes its own bit 0x08, keeps the state and loads the setup but for three values of
  its own (the steering lock, the brake pressure and one not identified, M). Its next frame (`sub_52D580`): it becomes the
  slot's participant (the driver's record copied, role 3), the car its player's vehicle with the setup, the physics made
  again from the vehicle (`sub_581220`) and the state put back (`sub_572CE0`), under the player's control, "GO!". The old
  driver's machine, seeing another participant in its slot, becomes its passenger (role 2): its car is then a remote
  car (`sub_59F670(2, 1)`), its current driver the new one (`sub_47F770`).
- **The swap's state** (read on 1 December 2026 in the decompilation dump, H unless marked; `sub_528670`, `sub_56B270`,
  `sub_572CE0`, `sub_5728A0`, `sub_469E00`, `sub_52D580`, `sub_581220`, `sub_57F5B0`, `sub_59F670`, `sub_5780E0`). Class 3
  subtype 37 carries the co-driver's node and 120 bytes (its size 121, more with the setup): for each wheel 21 bytes, its
  detached byte (the wheel's +0x1EC), its corner's byte (+0x228) and its burst byte (+0x53C) as they are, then on 16 bits
  each, a range divided into 65,535 steps (below it 0, above it the top): the bends' sum (+0x208, in rad, times 180 / (10
  pi), over -0.1 to 1; 0 itself sent as 0), the three tread zones and the carcass (+0x404 to +0x41C, K, over -100 to
  1000), the tread left (+0x454, 0 to 1), the disc's temperature (over -100 to 5000), its thickness and the thickness it
  breaks at (m, 0 to 0.1); then nine floats: the fuel (+0x358, l), the front wing's lift and drag terms (+0x21D4,
  +0x21EC), two terms of the body (+0x2234, +0x2244; M: which), the diffuser's base (+0x2684), the rear wing's lift and
  drag terms (+0x2204, +0x221C) (the terms a hit changes, so the car's aero damage), the engine's life left (+0x29C4,
  held to the float's largest: an endless life stays so). Then the setup with `Driver Swap Setups`. A second message
  follows at once, class 5 subtype 4: the car's scoring record (`sub_469E00`: its laps and the fields of its lap, the
  session's phase and caution, the slot). **Nothing of the car's place or speeds travels**: on the co-driver's machine the
  car is a remote car, shown where that machine extrapolates it (§11).
- **The take-over in motion** (the co-driver's next frame, `sub_52D580`): the player's physics is made again from the
  slot's vehicle (`sub_581220`: its HDV with the vehicle's own upgrade list, its setup; placed at the vehicle's place at
  rest, `sub_57F5B0`), then the vehicle becomes the player's (`sub_59F670(0, 1)`), which from a remote car takes its
  shown state: its shown place moved on by its velocity over the time to the physics' next step ((frame + 8) mod 9 /
  360 s), its shown orientation, every body of the car given the shown velocity and no spin, each wheel turning at its
  rolling speed and the gear chosen from the speed (`sub_5780E0`), the fuel and each wheel's angle and tread the remote
  car's; then the 120 bytes are put back (`sub_572CE0`): the three bytes as they came; each wheel's bends by `sub_5728A0`
  (a value of 0 or less: the wheel straight again; else a bend of the value times 5 degrees in a direction drawn from the
  shared table as a hit's, added to the sum: half the sum the driver had, in a new direction); the zones, the carcass,
  the tread, the disc's three values, the fuel, the seven aero terms, the engine's life. So the car goes on from where
  and as fast as the co-driver's machine showed it, its tyres, brakes, damage, fuel and engine as the driver left them;
  its states come from the co-driver's machine from then on and the others' springs (§11.3) take the shown car from the
  driver's last states to the co-driver's. The driver's machine keeps the car (and its control) until it sees another
  participant in its slot, then shows it as a remote car (`sub_59F670(2, 1)`: the remote's shown place, velocity and
  wheels taken from the physics).
- **What the co-driver needs** (read on 1 December 2026, H). Nothing of his own car: the swap's conditions are the
  driver's (`sub_461870`: `Allow Hotswaps`, a car of more than one driver under the player's control; `sub_528A10` /
  `sub_528430`: a node riding the car with the driver entry's name and `Unique ID`); riding needs the car's VEH installed
  on the passenger's machine ("Vehicle File Missing", `sub_52D580`, on the car the cameras follow) and the car not an AI's.
  The car he then drives is the slot's own vehicle: the take-over makes the player's physics from the slot's vehicle
  (`sub_581220` on the vehicle of the slot, with that vehicle's upgrade list, which its record's code gave it,
  `sub_585DF0` on its +24368; the HDV, the engine, the tyres and the setup), the record copied to his node is the
  driver's (its VEH and code), and the vehicle's graphics and cockpit are those the machine already shows for that slot
  (`Load Opponent Cockpits` kept on for the hot swaps, §8.7). "HotSwapping Disallowed" is said only by the driver's
  machine without `Allow Hotswaps`.
- **At a pit stop** (`sub_560670`): the pit menu's DRIVER line on a driver of the car whose node rides it makes the same
  swap at the stop's end (`sub_528670` with its test only, then `sub_528A10`). Read on 1 December 2026 (H): the menu's
  DRIVER line offers the vehicle's drivers, which on the network are its participant and the passengers riding it
  (`sub_532CE0`); when the stop's service is planned (the stop begins), a DRIVER line on another driver adds the driver's
  time (`DriverTime[0]` + a draw times `DriverTime[1]` + ..., its concurrent part `DriverTime[3]`) as off line, but when
  the machine is on the network and `sub_528670`'s test finds that driver's node riding the car, the local change
  (`sub_47F770`, the AI's switch by `AI Controls Driver`) is not made; once the service's whole length is known, if no
  hot swap is pending, the swap's time is the stop's start (the vehicle's +10352) plus that length plus 0.5 s, sent to
  the co-driver as the command's (class 3 subtype 38, `sub_528A10`), and the command's countdown and swap follow
  (`sub_461870`: "You Lose Control In:", then `sub_528670` at the time, the car standing in its stall). `Allow Hotswaps`
  is not asked: it gates only the Driver Hot Swap command (its comment in `Multiplayer.ini`: "0=drivers can only change
  at pitstops using the pit menu, 1=Drivers can switch at anytime with the Driver Hotswap key"). A driver whose node does
  not ride the car is changed locally as off line.
- Chat: a passenger's lines need `Allow Passenger Chat`. The results write each driver's laps (`<Swap>`) and the changes
  (`<NumDriverChanges>`), `sub_48C600`.
- **The car's laps after a swap** (M from the flows above, H for the messages): the vehicle is the same object on every
  machine before and after the swap (the driver's machine makes it a remote car, `sub_59F670(2, 1)`; the co-driver's its
  player's, `sub_59F670(0, 1)`; the others only change its current driver, `sub_47F770`), so its scoring and its laps'
  records stay with it and each machine's results list the car once with all its laps; the scoring record sent after the
  swap's state (class 5 subtype 4) gives the co-driver's machine the driver's own count and lap. A car loaded during a
  session takes its laps and a time from its vehicle message (class 3 subtype 42, §9.4: the laps' word and the time,
  `sub_530560`), not 0.

### 6.3 Setups

- **Send setup** (vote page): the current setup goes to the others, who keep it in their `Received` folder as
  `NN.svm` ("sent a garage setup (see Received folder)", `sub_526750`, `Keep Received Setups`).
- **Fixed setups**: the server sends its fixed setup to each client ("Failed to send fixed setup to", `sub_526AE0`).
- Read on 1 December 2026 (H; `sub_4C2540`, `sub_526750`, `sub_526AE0`, `sub_522C50`): the vote page's two buttons are one
  class (its +292): code 167 **Setup** packs the garage's setup (`sub_5B3D30`, 394 bytes at most) into a class 5 subtype
  38 message of the player's slot, sends it to the server (which relays it, `sub_524280`) and says "You sent a garage
  setup."; code 166 **Request Replay** asks the server's file `REPLAYFILE` (`sub_522C50`, the transfer's type 2, §14);
  either is pressed again only 3 s later. A receiver with `Keep Received Setups` reads the setup into the sending car's
  setup (`sub_5B80C0`), writes it into its settings folder's file named after the sender, the first free `NN.svm` of 1 to
  99, and says "<name> sent a garage setup (see Received folder)".
- Read again on 1 December 2026 (H, private copy `mp_9`; `sub_526750`, `sub_524280`, `sub_5B9130`, `sub_5B77B0`,
  `sub_529D70`, `sub_52C180`, `sub_5A71A0`, `sub_5BC880`, `sub_5BBAD0`, `sub_526AE0`, `sub_52C3D0`, `sub_5BAC30`,
  `sub_5BAB50`; **corrects** the reading above on the fixed setup's message):
  - **Setup**: the message's first byte is the target: the slot picked in the grid, 255 everybody. The server relays it
    (`sub_524280`) to the node of every client's car but the sender's, or to the picked one only, and keeps it itself
    when it is the target or everybody is.
  - **`Keep Received Setups`**: 0 the setup is not accepted, 1 kept until the next track (the folder emptied when the
    session is left, `sub_529D70`), 2 until the program's exit (emptied at the next start, `sub_52C180`), 3 for ever.
    The folder is the player's `Settings` folder + "Received" through the dictionary (`sub_5B9130`; "Reçu" with the
    French one); the file the sender's name followed by the first free `NN` of 01 to 99, written by the garage's writer
    (`sub_5B77B0`) with the sending car's garage. The garage's FOLDERS list shows that folder with " [n]" (its setup
    files) and the current track's with "*" (`spec_garage_moniteur` §6.1).
  - **Fixed setups**: the server with `Fixed Setups`, when it loads a client's car (`sub_5A71A0`), takes the setup its
    own `FavoriteAndFixedSetups.gal` assigns to the track and that car's class (`sub_5BC880`'s branch for another
    player's car, `sub_5BBAD0`) and sends it to the car's node in **class 5 subtype 39** (`sub_526AE0`; its first byte
    255, not a target), unless the last one sent there was the same; "Failed to send fixed setup to" otherwise. The
    client keeps the message (its network object's +0x7E44, forgotten when the session resets, `sub_52C3D0`) and loads
    its car's setup again from it (`sub_5BC880` -> `sub_5BAC30`: the notches over the HDV's setup). The garage is held
    to the `FreeSettings` (`dword_B237B8`, `spec_garage_moniteur` §3.8) only on the network: on a server with `Fixed
    Setups` (its own car keeps its `.gal` favourite) and on a client holding the server's fixed setup; "<Fixed Setup>"
    is then the current setup (`sub_5BAB50`). Off line `Fixed Setups` holds nothing.
  - The port (`docs/MULTIPLAYER.md`, "Step 3: the rest"): its protocol is its own; the sender's garage writes the
    `.svm` and its text travels, its notes blanked, read by a bounded reader on every side.

---

## 7. The dedicated server (H for the strings and options, M for the rest)

- A separate program, `rFactor Dedicated.exe` ("Initializing ISI Dedicated Server...", `NetCommDedicated.cpp`,
  `+dedicated`, `+nowindow`), with its own profile `DedicatedServer.plr`. It runs the same session code without a
  player: role 1, the server information's dedicated bit, `byte_AB8ADC` in the shared code (no local car commands,
  `spec_controle_ia` §2.4).
- Its loop runs at `Dedicated Target Rate` (250 Hz by default) instead of `Max Framerate`; while loading it sleeps
  `Loading Sleep Time` ms per instance at `Loading Priority`.
- With `Pause While Zero Players`, it stays paused in practice while no human is connected.
- It advances the sessions itself (§8.6) and only it offers the votes (§5.2).

### 7.1 Read in the program (H, read on 3 December 2026; all landmarks "(dedicated)")

- **Its options** (the object at `0x7E7310`, each value at the option's +0x14): `Dedicated Target Rate` (`0x7E7A58`, 250,
  32 to 1024), `Pause While Zero Players` (`0x7E7AC4`, 1), the votes' (§5.2.1: `0x7E7E6C`, `0x7E7E90`, `0x7E7EB4`,
  `0x7E7ED8`, `0x7E7EFC`), `Admin Functionality` (`0x7E7F68`), `Allow Any Event` (`0x7E7F8C`), `Delay Between Sessions`
  (`0x7E8040`, 30 s, 5 to 900000), `Delay After Race` (`0x7E8064`, 90 s, 0 to 900000), `Allow Hotlap Completion`
  (`0x7E8088`, 16, 1 to 63), `Minimum AI` / `Maximum AI` (`0x7E7E24`, `0x7E7E48`). `Server Session End Timeout` is
  registered but not read: it is the player host's (§8.6).
- **The loop** (`sub_50CA70`): a period of 1 / `Dedicated Target Rate`; each turn runs the queued commands
  (`sub_509700`), then the state machine (`sub_509F60`), and sleeps what is left of the period (the budget held between
  -0.05 and 1 s).
- **The states** (`sub_509F60`): 1 starting (to 5); 2 restart the race, 3 restart the warm-up, 4 restart the weekend;
  5 the next event (`sub_503C60`: "Dedicated server prepping event: %s", the circuit loaded); 6 the next session; 7
  running (the vote's tick `sub_508EE0`, the game's frame, the automatic advance `sub_502810`); 10 quit. The queued
  commands (`sub_502300`): restart race (race only), restart warm-up (warm-up or race), restart weekend, next session,
  next event, add one or five AI, boot, ban, and the administrators' others.
- **The circuit list** (`sub_4FF720`, `sub_500060`, `sub_502480`): a file named "Dedicated" + the rFm's name without its
  extension + ".ini" in the profile's folder (written by the event page's choices, `sub_50BA80`): `[SETTINGS]` with
  `MaxClients=` and the others of the page, and `[TRACKS]` with one circuit per line, each written with its vote's
  reminder " //callvote event <EventName>" (comments are cut at the reading). An empty list means every event of the
  rFm. The list is circular: after its last circuit the first comes again.
- **Arrivals and departures**: a human's join wakes the server (the pause ends, §8.6) and, in practice and qualifying,
  the field is filled again to `Minimum AI` (`sub_4FA270`); a departure leaves the human's car as in §8.8; with no human
  left the session is over (§8.6).
- **What the clients see**: the server information's dedicated bit (+108 bit 0) shows in the list and decides whether
  `/vote` and `/callvote` go to the server (§5.2); the results' `<Dedicated>` is 1; the server is never a car: the
  grid, the standings and the field hold the humans and the AI only; the server's messages are system messages
  (class 5). The server's window shows its rates ("%d%% up, %d%% down", "%d fps"), the clients ("%d / %d"), the session
  and its time, the race's phase and laps, its uptime, and the vote ("No vote in progress", or the issue with its yes,
  no and needed).

### 7.2 The program's window and files: what a server sets (H, read on 3 December 2026; all landmarks "(dedicated)")

The program sets a whole server in four pages of one window; every value is one of the files below, so the same server
starts again from its files alone (`+dedicated` with `+nowindow`).

- **The start page** (`sub_506BA0`): "Select which player file to use for this server:" (a list of every `*.PLR` under the
  profiles folder, the current one selected; on OK that file is loaded, `sub_45ADE0`; M: the dedicated's own
  `UserData\DedicatedServer\DedicatedServer.plr`, §1.3, at the first start), "Select which game database to use for this
  server:" (every rFm of the games folder by its `Mod Name`; OK loads it, `sub_460A80`, which writes the profile's `Game
  Description`), "Administrator Password:" (`Admin Password`, 26 characters at most); then "Vehicles >>".
- **The vehicles page** (`sub_50B090`): "Available Vehicle Filters:" and "Selected Vehicle Filters:" with Add and Remove:
  the rFm's classes but `NO_AI`, `AI_ONLY` and the pace car (`sub_504800` case 4); the selection is joined with "|" into
  the profile's `MULTI Allowed Vehicles` (`sub_500410`) and applied at once (`sub_479230`), and "Available Opponents:"
  shows the vehicles it lets in (the AI's choice, and the cars a client may take). "Fixed Setups" and "Fixed Upgrades"
  (the profile's `Fixed Setups`, `Fixed Upgrades`), "Forced Driving View" (None, No Swingman, Nose, Cockpit, Tracking
  Cameras: `Forced Driving View` 0–4), RaceCast's rank type and bounds (§16); then "Config >>".
- **The events and network page** (`sub_50BA80`): "Select Events To Run:": "Available Events:" (the rFm's tracks by its
  `Track Filter`, `sub_4773A0`) and "Selected Events:", with Add, Remove, Move Up, Move Down and "Rotate To Top", the
  chosen track's name, type and length shown; the selection is the circuit list (§7.1, `[TRACKS]`). "Connection Type:"
  (56K Modem, ISDN, Cable/DSL 128 kbps upload, Cable/DSL 256 kbps upload, LAN, Custom: `Net Connection Type` 1–6),
  "Upload Speed:" and "Download Speed:" (`Upstream Rated KBPS`, `Downstream Rated KBPS`; a slider step c is
  ((c & 31) + 32) × 2^(c >> 5) − 32 above the lowest rate, `sub_4F1410`), "Players:" (2 to the rFm's `Max Opponents` + 1,
  at most 32, or 104 with the key: `Max MP Players`, and the list's `MaxClients=`, `sub_502060`), RaceCast and the
  matchmaker's announce (§16); then "Options >>".
- **The event options page** (`sub_507B20`, filled by `sub_504800` case 7): "Race Name" (`Default Game Name`, 26
  characters), "Password" (`Join Password`, 15), "MOTD" (95); "Flag Rules" (None, Black Only, Full: `MULTI Flag Rules`
  0–2); "Fuel Usage" and "Tire Usage" (Off, Normal, 2x … 7x: `MULTI Fuel Consumption Multiplier`, `MULTI Tire Wear
  Multiplier` 0–7); "Mech Failures" (Off, Normal, Time Scaled: `MULTI Failure Rate` 0–2); the weather (Random, Season,
  Sunny, Overcast, Rainy, Monsoon: `MULTI Weather`, whose values are `spec_meteo` §15's 0 to 5:
  the list's places to them not followed, M); "Practice Time", "Qualify Time", "Warmup Time" ("Use Track
  Default" = 0, then 1–10, 15–90 by 5 and 105–165 by 15 minutes, `sub_4EC0B0` and its inverse `sub_4EC070`: `Practice 1
  Time`, `Qualifying Time`, `Warmup Time`); "Qualify Laps" (Use Track Default = 0, 3 to 15, Unlimited = 255:
  `Qualifying Laps`); "Min # of AI" and "Max # of AI" (0–32: `Minimum AI`, `Maximum AI`); "Type of Start" (Standing,
  Formation/Standing, Rolling, Use Track Default, Fast Rolling: `MULTI Formation Lap` 0–4); "Race Start Time" (Random,
  Random Daytime, Track Default, then 12:00 AM to 11:30 PM by half hours: `MULTI RaceStartingTime` −3, −2, −1, minutes);
  "Race Time Scale" (Use Race %, None, Normal, x2, x3, x4, x5, x10, x15, x20, x25, x30, x45, x60: `MULTI RaceTimeScale`
  −1, 0, 1 … 60); the race length type (% Track Default, Laps, Time, Laps and Time: `MULTI Race Finish Criteria` 0–3) with
  its laps (2 at least, `MULTI Race Laps`), its time (h:mm:ss, 3 minutes at least, `MULTI Race Time`) or its share
  (`MULTI Race Length`, shown × 100); the eleven aids' highest levels (traction control, ABS, stability, auto shift,
  steering help, braking help as spinners; invulnerability, spin recovery, auto clutch, auto pit, opposite lock as boxes:
  the `Allowed ...` keys of §2) and "AI Toggle" (`Allow AI Toggle`); "Damage Multiplier" (0–200: `MULTI Damage
  Multiplier`) and "AI Strength" (70–120: `MULTI AI Driver Strength`); then "Load Track >>" (the queued command 6,
  §7.1) opens the running page.
- **The running page** (`sub_507350`): the game's information (vehicles, name, version, rates, frame rate, clients, track,
  event, session, its phase, the vote, the uptime) and the administrator's buttons: "< Restart Race", "Next Session >",
  "<< Restart Weekend", "Go To Next Race >>", "Boot", "Ban", "Send Chat", "Edit", "Grid", "Options" (each one a queued
  command, §7.1).
- **What it does not set in a page**: the other keys of §2 (spectators, passengers, hot swaps, closed qualifying, votes,
  advance, `Max Data Per Client`, the ports, the downloads, `SuperAdminPassword`) stay in the
  profile's `Multiplayer.ini`, and the profile's other `MULTI` keys (`Reconnaissance`, `Grid Walkthrough`, `Safety Car
  Collidable`, `Safety Car Thresh`, `BlueFlags`, `TimeScaledWeather`, `PrivateQualifying`, `ParcFerme`, `FreeSettings`,
  `Speed Compensation`, `CrashRecovery`, `Opponents`) and the unprefixed `Run Practice1`–`4`, `Run Qualify`, `Run Warmup`,
  `Practice1StartingTime`, `QualifyingStartingTime`, `WarmupStartingTime`, `Fixed AI Setups` stay in its player file;
  the program reads them as the game does (only the `QUICK` and `MULTI` keys of a mode are kept, `spec_reglages`). The
  career file of the rFm keeps `MultiPlayerFilter` and `MultiPlayerAIStrength`, which replace the profile's filter and
  AI strength when the rFm loads (`spec_carriere`). rFactor 1 has no mandatory pit stop nor pit speed setting for a
  server: the pit lane's limit is the track's and the rFm's.
- **The circuit list's file** (`sub_500060`): a header of comments ("Dedicated Server configuration file": most settings
  are the player file's, the others and the aids `Multiplayer.ini`'s), `[SETTINGS]` with `MaxClients=` (to override `Max
  MP Players`, like the command line's `+maxplayers <X>`), then `[TRACKS]` (the list depends on the rFm's track filter).

### 7.3 Several programs on one machine (H, read on 3 December 2026; landmarks "(dedicated)" unless said)

- **The game takes one named lock**: `Global\rFactor_APP_MUTEX_`, at its start (`sub_4668D0` of the game,
  `spec_finitions_pc` 2.1); a second game finds it taken and ends with "Another instance of rFactor is already
  running.".
- **The dedicated program takes none.** Neither that name nor any other lock name is in it: every `CreateMutexA` it
  calls passes no name (the locks of its threads and sockets: `sub_50CC80`, `sub_5F1630`, `sub_5ECA80`); its only named
  objects are two events of its network threads' start ("UDP Start", "TCP Start", `sub_4F4C50`), created without a look
  at whether they already exist. Nothing in it looks for another rFactor running, and its own start of a server
  (`sub_4EFDE0`: its own file's name followed by `+dedicated`, `+gamename` and `+password`, a new process) never asks.
  So the game starts while a dedicated server runs, and several dedicated programs run at once on one machine.
- **What tells them apart** is their ports and their profile: each opens `Port Start` and `Query Port Start` of its
  profile's `Multiplayer.ini` (§2), each with the nine ports after it when it is taken (M: the port's rule, the game's
  own fallback not read), and runs on the player file chosen on its start page (§7.2).
- **The game on the same machine joins it as any client**: in the LAN list (the game asks the query ports `Query Port
  Start` to `Query Port Start` + 9: "Starting LAN update on ports %d - %d", `sub_535950` of the game) or by its address.
- **The words of their command lines** (`sub_44D9A0` and `sub_4F1BA0` of the dedicated program, `sub_453FB0` and
  `sub_525F40` of the game): `+profile "<name>"` chooses the player file to run on (the name up to the closing quote; a
  name that holds `.plr` is not taken), `+portstart` and `+queryportstart` the first ports (kept within their options'
  bounds), `+maxplayers` the room (2 to 104), `+gamename "..."` and `+password "..."` the server's name and password,
  `+nowindow` no window, `+oneclick` the start without its pages. So two servers of one machine differ by their
  profiles and their ports, given on their command lines or in their profiles' `Multiplayer.ini`.

### 7.4 What the program starts, and what it does not (H, read on 4 December 2026; landmarks "(dedicated)")

The dedicated program is a server, not the game without its window: of the game's devices it opens the network and its
own window only.

- **Its modules**: no Direct3D, no DirectInput and no Bink (`binkw32.dll`) among its imports; `WS2_32` (the network),
  `USER32` (its window, §7.2) and Miles's 49 functions (`mss32`), which it never opens (below).
- **No video.** Its Bink opener (`sub_5DA390`, called by the video manager's "Trying to Play Bink File" `sub_48EB40`)
  returns no movie, so nothing plays: no start video, no `LegalNotice`, no game title, no animated menu background, no
  championship video. The options' setup (`sub_4C1DB0`) returns at once in this program, and the start's pages and
  videos (`sub_4D7CF0`) are reached only through `sub_4C4AD0`, which it never runs.
- **No sound.** `Sound::Setup` (`sub_526CB0`) writes its trace line and returns. The sound object (`dword_AAD894`) is
  made only by `sub_5273C0`, called only from `sub_4C4AD0`: no sound device is opened and no sound is played.
- **No controllers.** Without DirectInput no wheel, pedals or pad is enumerated or read, and there is no force feedback.
- **No game interface.** Without Direct3D there are no menu layers, fonts, cursors or pages: its only interface is its
  window (§7.2), or none with `+nowindow`.
- **What it starts**: the game's database (the rFm, its vehicles and tracks), the profile, the multiplayer options, the
  network, a circuit's load, then its loop (§7.1).

**The port** (`game/main.c`, M for the way): `+dedicated` is read right after the platform's start, before any file of
the game, and the program goes straight to the server. No video: every Bink open returns none (`movie.c`
`movie_none`). No sound output: the mixer is not started and SDL's audio is not opened (`plat_pc.c`). No controller:
SDL's gamepad and joystick parts are not started and DirectInput enumerates nothing (`plat_pc_dinput.c`), so there is
no force feedback. The menus' pictures (their MAS), cursors, theme, kiosk and HUD are not loaded; the menus' frame is
neither read for input nor drawn. Kept: the catalogue, the series and its archive, the profile, the circuit's load
(through the renderer without a window, `Headless`), the sessions, the network, and the status and command files.

**The port's stop and window** (`game/main.c`, `platforms/pc/src/platform/plat_pc_server.c`, M for the way): the
program looks for `dedicated.stop` from its start, and ends within 2 s even while a circuit loads. Its own window is
the running page of §7.2 (the game's information, the drivers and the AI, Boot, Ban, < Restart Race, Next Session >,
<< Restart Weekend, Go To Next Race >>, Send Chat; the port adds Add AI, Add 5 AI and < Restart Warmup; Edit, Grid and
Options are not there), on its own thread, never the game's renderer; closing it stops the server, and `+nowindow`
makes none. The setup pages of §7.2 are the launcher's page.

---

## 8. A session in multiplayer

### 8.1 Who decides (H)

The server. Its rules (the creation page, `Multiplayer.ini`, the rFm and the GDB: session lengths from `Practice 1
Time`, `Qualifying Time`, `Qualifying Laps`, `Warmup Time`, 0 for the GDB's) go to everyone in the server information
(§9.3). A change of session is a class 3 subtype 0 message ("Next session": 105 bytes of session state copied by the
client, `sub_531170`); a change of track is subtype 3 ("Next Track": the clients load it, `sub_52C540`). The clients'
own session type follows the server's clock answers (§11.1: a different session type triggers the change, `sub_529880`).

### 8.2 Joining a running session (H for the steps, M for their order)

1. The join is accepted by the transport (§3.5, §13.1, §13.6). The client applies the server information, chooses its
   vehicle and loads the track (§3.5).
2. It sends its **ready** message (`NetComm::SetSelfAsReady`, `sub_52C6E0`): its record (§9.4: name, nationality, the
   profile's `Unique ID`, vehicle, upgrade code, download rate, participant or spectator).
3. The server answers with its **verify** (class 3 subtype 2, `sub_531170` case 1 on the server): every car's laps (6
   bits, up to 63) and a time (19 bits, ms), the slot it gives the joiner, and the **two salt bytes** of the session's
   file sums (§13.2). The client sets itself in that slot ("Setting self as slot %d").
4. The client sends its **file check** (class 3 subtype 22, §13.3); the server judges it (§13.4).
5. The server sends every node the joiner's vehicle record (class 3 subtype 42, `sub_530560`), each loads the car
   ("*** LOADING Human Slot …", `sub_52FA50`): "<name> has entered the game."; the server logs "<name>(slot)
   <address> has joined as a participant".
6. The client's clock is synchronised (§11.1, "Synchronizing game"), the grid's order comes from the server ("Set slot
   %d to place %d", `sub_522530`; a client missing from it is put last).

### 8.3 Ready, closed sessions, joining during the race (H for the texts, M for the consequences)

- A client that asks for a slot while the session is the **race** is refused one: "Not Ready In Time For Race"
  (`sub_531170`); it stays without a car until the next session (M).
- `Closed MP Qualify Sessions`: no joiner during qualifying (§6.1).
- A client that joins after the administrator edited the qualifying order makes the server warn "New client joined
  after qualifying positions were manually edited.  Please re-check qualifying order!" (also for a returning client
  and an added AI).

### 8.4 The grid (H)

The race's grid is the qualifying order (`sub_4647E0`, "Multiplayer mode: setting vehicle places for RACE"), which the
host or an administrator can edit (**Edit Grid**, `/editgrid`) before the race; the server sends each car's place.

### 8.5 Race control (M)

The flags, the full-course yellows (`/throwyellow`), the penalties (`/addpenalty`, and the steward's own,
`spec_penalites`), the safety car, the standings and the session's phases are the server's: they travel as the class 3
events of race control (§9.1) and are applied on the clients (`spec_replay` §10.1: "applied only live or on the
network"). Each car's line crossings, by contrast, are made by the machine that drives it (§12).

### 8.6 End of a session and automatic advance (H for the options, M for the sequence)

- A host advances by its buttons (Finish, Next Session, Restart Race, Restart Weekend, New Circuit), or by itself
  `Server Session End Timeout` seconds after a session ended.
- A dedicated server advances alone: when a session is over and the laps begun are done (`Allow Hotlap Completion`),
  after `Delay Between Sessions`; after the race, `Delay After Race` more, then it loads the next circuit of its list
  ("Dedicated server prepping event: %s").
- **The dedicated's advance** (H, read on 3 December 2026; landmarks "(dedicated)": `sub_502810` each turn of the
  running state, `sub_501120` the session's end, `sub_5010A0` the sessions kept):
  - **Pause**: with `Pause While Zero Players`, the session is paused while no client is connected or no human car is
    in it, and goes on when one comes.
  - **A session is over** (`sub_501120`): with no client and no human car, at once. Practice, qualifying and warm-up:
    when the clock passes the session's end, and, if the session's bit of `Allow Hotlap Completion` is set (bit 0
    practice 1 to bit 3 practice 4, bit 4 qualifying, bit 5 warm-up; 16 by default: qualifying only), not while a human
    car that has not finished moves faster than 1 m/s, for at most `min(3 x B, max(B + 15 s, 600 s))` after the end, B
    being the session's best lap. Race: when every car has finished; or, from the first car's flag, after `k x` its
    best lap held between 30 and 600 s (k 2.5 while a car that has not finished moves, else 0.5); or 300 s into the
    race with nobody's lap done and every car stopped (0.25 m/s at most).
  - **Then** (`sub_502810`): a timer that the running session keeps at zero; once over it waits `Delay Between
    Sessions` (after the race, plus `Delay After Race`), at once without a client (outside the race only with `Pause
    While Zero Players`). The race over: the **next circuit** of the list (§7.1). Another session over with no human
    car and `Pause While Zero Players`: the **weekend again** from its first session. Otherwise the **next session**;
    a session the event's options leave out is passed over (`sub_5010A0`).
  - Each new circuit clears the vote's record and the race restarts made by vote (§5.2.1).
- `Minimum AI` is filled at the start of practice and qualifying; `Maximum AI` bounds them.
- At the end each machine writes its results file (§1.3); `Post Results` would post them (§16).
- **No simulated end on the network** (read on 1 December 2026, H; `sub_4C21D0`, `sub_529880`, `sub_4C0F30`, `sub_471630`,
  `sub_46CC50`): the monitor's next session on a server (role 1 or 2) calls the session change (`sub_529880` → `sub_4647E0`)
  at once; only off line does it go to `sub_4647E0` by itself, and the simulation of a session's rest (`sub_4C0F30` →
  `sub_471630`, ended by `sub_46CC50`, which gives status 1 to every car still at 0) runs only from the single-player
  monitor's buttons (`sub_4C1AE0`, `sub_4D8AC0`, `sub_4E3AA0`, the race's `sub_4BDA30`). A car still running when a
  server changes the session keeps status 0 ("None" in the results) on every machine, the server's included; a car that
  crossed the line after the session's end has status 1 on every machine (below).
- **A car's status outside a race on every machine** (read on 1 December 2026, H; `sub_491C60` class 3 subtype 6,
  `sub_46A5C0`, `sub_46A350`): a remote car's crossing is applied outside a race on a client (and in every phase but 0)
  by the same scoring as a local one, `sub_46A5C0` with the event's two floats: the first the lap's time its machine
  measured, the second the crossing's own time. Outside a race the car is finished (status 1, `sub_46A350`) when its laps
  reach the session's limit or when that crossing's time is the session's end or later (`flt_9D4B2C <= a3`): the
  crossing's time, not the receiver's clock, so every machine judges it alike. The lap's time travels in the event, so a
  machine that never saw the lap begin (a client that joined during it) still times it as its driver's machine did.

### 8.7 What differs from single player (H unless stated)

| Topic | Multiplayer |
|---|---|
| Pause | refused: "A multiplayer event can not be paused" (`sub_48F620`, `spec_commandes` §11.2, §22) |
| Time acceleration | none: the scale is set back to 1 at every frame (`spec_commandes` §11.3) |
| Instant replay | not in the car; at the monitor, a tape delay while the session goes on, track camera (`spec_replay` §5) |
| Replays | each machine records its own (`Record Replays`); a client may ask for the server's (`Request Replay`, the symbolic file `REPLAYFILE`, §14) |
| Aids | each capped at the server's `Allowed …` level (the client's aid settings are bounded by the received values, `sub_5259A0`) |
| Driving view | `Forced Driving View` (read on 1 December 2026, H: every machine applies the server's information, the host its own, `sub_527D50` -> `sub_5259A0` -> `sub_4595E0`; while the player drives his own car and the view is on it, `sub_43C3C0` each frame replaces a view the rule does not allow by the starting view under the rule, `sub_43B6A0`, and says "Forced Driving View: " with the views allowed: 1 TV cockpit, nosecam or cockpit, 2 nosecam or cockpit, 3 cockpit, 4 the tracking cameras; the starting view at getting in follows the same rule) |
| The menu of Escape | the session goes on under it: `sub_4BD440` pauses (`sub_4634E0(1)`, the sound's `sub_54A5E0`) only when `sub_521C90` is 0, off the network; online with `Must Be Stopped` the open box closes as Cancel once the player's car under his control goes faster than 4 m/s (its speed squared above 16) without falling faster than 20 m/s (state 1; read on 2 December 2026) |
| Back to the monitor | only stopped, with `Must Be Stopped` (`sub_4BD440`, H: the player's car under his control going faster than 2.5 m/s, its speed squared above 6.25, and not falling faster than 20 m/s: "Vehicle must be stopped before exiting in multiplayer", the car stays) |
| AI | added by the server only (Add AI, votes, `Minimum AI`), from the server's opponent filter and `MultiPlayerAIStrength` ("Could not generate multiplayer AI opponent with filter", `sub_52FF90`); they run on the server |
| Giving one's car to the AI | only with `Allow AI Toggle` (`spec_controle_ia` §2.5) |
| Upgrades | the owned car's installed levels, or with **Fixed Upgrades** the class package they score (`spec_physique_inventaire` §3.6) |
| Setups | fixed setups from the server; setups sent between players (§6.3) |
| Career, saves | the multiplayer changes the profile's series, season and vehicle and restores them (the PLR's `Save …` keys); no career progress (mode 5) |
| Opponents' cockpits | `Load Opponent Cockpits` kept on for hot swaps |
| Focus | `Net Race Warning`: a sound, and the window takes the focus, when the session becomes the race |

### 8.8 Leaving and coming back (H, `sub_52A480`, `sub_530820`)

- A client that leaves (or is dropped, §15) loses its car: its slot is unloaded at once ("<name> left the game.",
  "*** UNLOADING Slot"). The server keeps a record of it: name, VEH, upgrade code, its `Unique ID`, its last state and
  its laps.
- A driver who joins again with the **same name and Unique ID, the same VEH and the same upgrade code** gets his laps
  back: "<name> returned with matching vehicle/upgrades: restoring score (n laps)[ and parc fermé setup]"; otherwise
  "<name> may have returned with a different vehicle or upgrades (all session joins recorded)". In the warm-up his
  qualifying place is given back (M).
- A system message "has left the game but vehicle has been stored in the garage" exists (M: its case was not
  followed).

#### 8.8.1 The host who leaves, and the clients then (H, read on 2 December 2026, private copy `mp_sj`)

- **Leaving the session closes the network.** The session's leave (`sub_4BDA30`: LEAVE TRACK, the main menu's "Check,
  then goto Main" and the delayed actions through `sub_4BE390` cases 15 and 16) calls, in game mode 5 (multiplayer,
  `dword_755B88`), the network's close (`sub_522940`): its helpers are emptied (`sub_53B6F0`, the file transfers
  `sub_520490`, `sub_54C840`, `sub_54E460`), the transport leaves its session (`sub_615FF0`) and the role becomes 0.
  The same for a client and for the host: **a host who leaves closes his server**; nothing keeps it running at the
  menus. The game has no host migration.
- **No confirmation for the host.** LEAVE TRACK (`sub_4DDB30`, type 116, every `APP_BUTTON_BACKTOMAIN` of `UI.OSC`:
  Do_Page MAIN MENU, Run_Code "Reset Main Nav Menu") leaves at once; "Check, then goto Main" asks only when the replay
  studio's edit flag is up (`byte_AEDFD4`, the page CHAMPIONSHIP START NEW SEASON WANING), as off the network.
- **The clients.** The server gives no farewell text: each client's network frame (`sub_533310`) sees its transport's
  session gone (`sub_6162C0`), puts **"Connection lost"** in the chat (`sub_521680`, when its countdown of +1336 reads
  5 s) and, **5 s later**, closes its network (`sub_4BB990(1)`, `byte_AB8AE8`, `sub_4BB500`), leaves the session
  (`sub_4BDA30`), runs "Reset Main Nav Menu" and opens **MAIN MENU**. "*** The server opened/closed" (`sub_5257A0`,
  from `sub_526C70`) is the session opened or closed to joiners, not the server's end.
- **The list and joining while hosting.** The JOIN tab (`sub_4BE390` case 10) with a session loaded in game mode 5
  opens the monitor (MONITORPAGE), never the list: a host cannot reach the server list while his session is loaded,
  and once he has left it his server is closed. So the game never shows a host his own running server.
- "Join timed out." and "Current session closed." are reasons of the join's failure (`sub_5224C0`, §3.5).

---

### 8.9 The race's start and race control on the network (H, read on 1 December 2026, private copy `mp_2`)

- **Two halves of the steward.** `sub_488900` (the session's clock: practice, qualifying and warm-up from phase 0 to 5
  at their start and to 8 at their end; the race's phase 0 to 3 at the formation's time) runs on **every machine**.
  `sub_48B200` (the race's steps: the end of the presentation, phase 2; the lights' launch after the formation or at a
  standing start; the rolling start's green; the incidents and the full-course caution of phases 5 to 8, `sub_48A870`)
  runs only where the session is decided (`dword_9C8148` bit 0: offline, the host, a dedicated server), called by
  `sub_48B630`.
- **The race's loading** (`sub_489470`): with reconnaissance laps, phase 0 then 1 at 30 s; with the walkthrough
  (`Grid Walkthrough`), phase 2 at once (its end at the latest 300 s later); otherwise a formation or a rolling start
  begins at **35 s** of the session's clock in multiplayer (**5 s** offline), and a standing start is in phase 4 at once
  with its lights not yet scheduled. Every phase change places the cars (`sub_464AE0`): they are on the grid from the
  race's loading, whoever is in his car.
- **The lights' launch** (`sub_4844A0`): in multiplayer only once the session's clock has passed **32 s**; it is an
  event, class 3 subtype 10 (two floats: the first light at the clock + 3, the green at that + 2r + 5, r the shared
  table's next value), queued and sent like the other events; every machine applies it with `sub_484560` (phase 4, the
  session's start and end times, each car's lap from the green). A phase change decided by the server goes as class 3
  subtype 11 (the phase and the end time, `sub_484450`).
- **Each car's scoring record** (class 5 subtype 4, `sub_469940`): on a client, the record of its own car brings the
  session's phase (`dword_9C8150`), the full-course caution's state (`dword_9D4C54`), the session's start and end times
  and the three sectors' flags (`sub_487B50`, `sub_487D00`).
- **Race control's events** in the dispatcher (`sub_491C60`): class 3 subtype 5 the standings (each car takes its place),
  6 a line crossing (a remote car's, applied in phases other than 0, or outside a race on a client; slot 104 the safety
  car's, `sub_5B2A90`), 8 and 9 the flags (`sub_483B40`), 10 and 11 above, 12 a session value (`flt_9D4B44`), 13 the
  caution's state on a client in phases 5 to 7 (`sub_488180`), 16 to 18 a car's record (18: the car out, its status 3),
  20 and 21 a flag of the steward, 24 to 27 the safety car on a client (`sub_5B29F0` on and off), 28 to 31 requests the
  server handles (in the warm-up, a car's; `sub_482250`, `sub_484F80`); class 2 subtypes 4 to 11 the cars' penalties and
  records (8 and 9 a penalty given, 10 and 11 one served, `sub_467600`, `sub_467980`).
- **A session change** (`sub_529880`): every machine but a dedicated server goes back to its monitor (`sub_4BC7C0`) and
  the session begins from its start (`sub_4647E0`); the server sends class 3 subtype 44 with the new type.

### 8.10 The cars' garages (H, read on 1 December 2026 in the decompilation dump)

- **The search.** A car's pit (its vehicle's +23868, 0 to 51) and garage spot (+23872, 0 to 2) are found by `sub_480190`
  (the rule of `spec_nombre_adversaires` §3.3): its own pit first (in a race whose rFm orders the pits by the qualifying,
  its grid place less one, held within 0..51; otherwise the first pit of the rFm's table whose group is its VEH's
  PitGroup, its slot modulo 15 when none is), its spots in the order 0, 2, 1, as many as share that pit; then every pit
  in three rounds. A spot is free when no other car of the vehicle list holds it: the list `dword_756A78` (count `Value`)
  is the loaded vehicles in the order of their slots, made again at each load or unload (`sub_45F700`).
- **When.** A vehicle's pit is set to -1 when it loads or unloads (`sub_480B90`, `sub_481980`); preparing it
  (`sub_480D90`) asks its garage at once (`sub_482E30`, `sub_482E80`, which search when the pit is -1). Each machine
  therefore searches a car's garage when the car loads **there**, seeing the cars loaded before it with what they found:
  the server its own cars at the track's load, then each joiner's car when its ready message comes; a client the cars
  in the order the server's vehicle records reach it (`sub_530560` → `sub_52FA50` → `sub_480B90`, `sub_480D90`), its
  own car with the record of its own slot (which makes it the player's vehicle, `sub_45F6C0`).
- **The race in multiplayer.** At a race's start in a network session (`sub_4647E0`, "Multiplayer mode: setting vehicle
  places for RACE": the server sets the grid's places, `sub_52B6F0`; a client takes the server's, `sub_522530`), every
  car of the list is searched again, in the list's order, without its pit and spot cleared first: each search sees the
  others' garages as they stand. Off line nothing is searched again at the race.
- **Nothing of it travels.** No message carries a pit or a spot (+23868 and +23872 are written only by `sub_480190` and
  the loads' -1). The machines agree when they load the same cars in the same order; a client's search does not know a
  car's history on the server (a driver who left and freed his garage, an AI car added between two joins), where they
  can differ.
- The port's server keeps the game's search; its clients take its result in each car's vehicle record
  (`docs/MULTIPLAYER.md`, "Step 2: the end").

## 9. What travels

### 9.1 The messages (H for the classes and the subtypes listed, M for their names)

Every message is an event message (vocabulary). On the network:

- **Class 0, subtypes 7 to 48: car states** ("loc events"): the sender's car's compact state (§9.2), stored as the
  car's latest state on the receiver (`sub_531170`, then `sub_533AC0` on the server, which keeps a newer one, or one of
  another session, or one more than 5 s older).
- **Classes 1 and 2**: the effects and the contacts of a car (`spec_replay` §3.4, §10.1): sparks, smoke, marks, parts,
  sounds, penalty masses, penalties. They go out through the same queue as the car states (`dword_AAD66C`, at most
  1023 waiting).
- **Class 3: the system and race control.** Read: 0 next session (105 bytes); 1 a client's join or ready request
  (server); 2 the server's verify (§8.2); 3 next track; 4 chat; 5 standings; 6 a line crossing (`spec_replay` §10.3:
  sent with the fuel's fraction × 255 and, on a client, 3 more bytes); 14, 15 voice; 19 boot; 22 the file check (§13.3);
  23 the server's eye points of a car under `Forced Driving View` (sent after a client's file check, `sub_436060`,
  applied by `sub_436A00`; M on their use); 32–36 not identified; 37 a driver swap with the car's state and setup, 38 a
  hot swap's time, 39 passengers (§6.2); 40 a file request,
  41 a file's header or data (§14); 42 a vehicle record (§9.4); 43 a mask of 32 nodes to drop (M); 44 a session change;
  45 a node's rate byte and a position (M).
- **Class 5**: 38 a received setup (§6.3); 39 the server's fixed setup (H, `sub_526AE0`, read on 1 December 2026, §6.3;
  taken before for a passengers' copy); 40 a slot's message copied for the passengers (M); 41 sends the local car
  to the monitor (`dword_AB8AE0` 2, M); 43 a per-slot value (`sub_55DF90`, M); 44 the administrator status; the other
  subtypes are the **system messages** (`sub_528AA0`, about forty texts: votes, administrators, penalties, mismatches,
  "Unthrottled Client:", …).

### 9.2 The car state (H, `spec_replay` §3.1)

The compact state of class 0 subtype 8 + variant: 50 bytes of payload (flags such as headlights, brake, pit lane;
quantised speeds, angular speeds, accelerations, each wheel's suspension travel and rotation, the engine's rpm, two
controls, a level, the presence of 18 parts) then the position (3 floats) and the orientation (3 floats); the same
record the replay keeps. On the server's relay each full state costs **44 bytes** of its budget; the farther cars of a
tick may go as a **short form of 14 bytes** (subtype 16, made by `sub_533610` from the stored state; M: its content).

### 9.3 The server information (H for the fields, `sub_527D50` writing, `sub_5259A0` reading)

About 116 bytes, sent in the list's query answers and kept by the clients: the game's name, the rFm (19 characters),
the track's base name and the season; the race's laps or time, the session lengths, the start type and time, the
time scale; the flag rules, damage multiplier, fuel and tyre multipliers, mechanical failures, fixed setups, fixed
upgrades, parc fermé, the AI strength; the thirteen allowed aids and the forced view; `Collision Fade Thresh` in ms
(16 bits); the server's data rate as a rate byte (5-bit mantissa, 3-bit exponent, `sub_525860` / `sub_525940`); the
room (`Max MP Players`); and the bits dedicated, must be stopped, spectators, passengers, hot swaps, spectators' chat,
passengers' chat, autodownloads, AI toggle. A password flag is in the list entry (M).

### 9.4 The vehicle record and the ready message (H, `sub_521B40`, `sub_52C6E0`, `sub_530560`)

114 bytes per slot: the driver's name (23 characters), a 16-bit word (M: the profile's `Unique ID`), the nationality (index in the
game's list of 165), the slot, the VEH's file name, a second name (23 characters), the role bits (participant,
spectator, ready, administrator level), the download rate byte, and **the upgrade code** (8 bytes,
`spec_physique_inventaire` §3.5–3.6). The vehicle message (class 3 subtype 42) carries the slot, a word of laps (top
13 bits) and a time (low 19 bits, ms), the code (bytes 13 to 20), the name, the nationality, the VEH and the second
name.

**Fixed Upgrades' class package** (H, read on 1 December 2026; M where stated). With the server's fixed upgrades (its
information's byte +106, bit 0x20), the ready message's upgrade code is a class package's (`sub_52C6E0`): `sub_585940`
walks the vehicle's upgrade types in the file's order and sums the score of the owned car's installed level of each
(the level's ClassScore, its Price when ClassScore is negative; a type that is not Incremental its installed level, level
0 included; an Incremental type every level from the installed one down to level 1, level 0 not counted); a level that
names a minimum class (MinimumClass) later in the file's UpgradeClass list than the class noted so far moves the note to
it (the note starts at the list's first class). The package is the class whose MaxScoreForClass is nearest the sum (the
first of equals), among the noted class and the classes after it in the list; when the last minimum class sought was not
found after the noted one, the list's cursor is at its end and the noted class is taken without a comparison
(`sub_47FC70` returns nothing past the end); its code is that class's AIList levels packed (`sub_585CE0`: a type the
list does not name, 0). A car the career does not own sends a code of zeros, and no package. `sub_52C6E0` runs on the
host as on a client ("Setting self as server node"), so the host's record carries the package too.

Every machine loads a slot's car from its record (§8.10; `sub_532CE0` each frame -> `sub_530820` for the participants'
records, `sub_530560` for the vehicle messages): a slot not loaded yet is given the record's code (`sub_480A90`: its
levels, then the track's configuration) and loaded (`sub_52FA50`: its own slot as the player's vehicle, `sub_45F6C0`).
So a client's own car and the host's (M: the host's own car is not loaded before its record) have the package's levels
under Fixed Upgrades. A slot whose record changes its code, its name, its nationality, its VEH or its second name is
unloaded (`sub_52B560`) and loaded again with the new record (`sub_530560`, H).

### 9.5 What does not travel

The setups (except §6.3), the tyres' and the engine's inner states, the inputs: a remote car is only shown, never
simulated, by the receivers (§11, §12).

---

## 10. Rates

### 10.1 The declared connection (H, `sub_534490`, `sub_533760`, `sub_5337D0`)

Choosing a connection type sets both declared rates (kbit/s): 28k → 14 / 14, 56k → 28 / 28, ISDN → 64 / 64, 128k → 128 /
128, 256k → 256 / 256, LAN → 5000 / 5000, custom → 128 / 128 (then typed, or `/set upload`, `/set download`). The game
turns a rate in kbit/s into usable bytes per second as kbit/s × 1024 / 8 times an efficiency: for what a machine itself
can send (`sub_533760`) 0.65 under 5000 B/s, 0.70 under 10000, 0.75 under 500000, 0.80 above; for a class or a peer's
rate (`sub_5337D0`) 0.70, 0.75, 0.80, 0.85 at the same steps. Nothing is measured: the rates are the player's word.

### 10.2 What a client sends: its car (H for the formula, `sub_52B900`, `sub_4814A0`)

- The interval between two states of the client's car: U = own upload (usable) × 0.7; S = the server's rate (from its
  information's rate byte, the smaller of its upload and download; 14 kbit/s without information) × 0.6, divided by the
  session's count of nodes (at least 1; M which count); r = min(U, S) / 104 states a second (104 bytes a state with
  their overhead, M); above 6, r = 6 + 0.8 (r − 6); r is held to **4 to 35 Hz**; the interval is 1 / r.
- A server samples its own cars (its player, every AI) every **0.01 s** into its pool of latest states.
- A client may hold a state back by half an interval when the others' extrapolation of its last state is still close to
  the truth (`sub_480780`: same light and pit flags, position within 0.15 m, speed within 0.5 m/s, angular speed and
  orientation close; M on the direction of the rule).
- Example (computed from the formulas, M): an ISDN client (64) on a 256k server with 8 nodes: U = 4014 B/s, S = 1966 B/s,
  r = 18.9 → 16.3 Hz; with 2 nodes, r = 38.6 → 32.1 Hz.

### 10.3 What the server may send one client (H, `sub_5345C0`, `sub_534580`, `sub_533E80`)

The budget is the smallest of: the server's upload (usable, `sub_533760`) divided by its count of clients, the client's
declared download, and `Max Data Per Client`. A client whose name starts with `Unthrottle Prefix`, or whose number is
`Unthrottle ID`, or that `/unthrottle` named, gets `Max Data Per Client` instead ("Unthrottled Client:").

### 10.4 The server's relay to each client (H for the constants, M for some steps, `sub_534600`)

- **Interval by the client's class** (`sub_533E20` on its budget against the 28k, 56k, ISDN, 128k and 256k classes,
  `dword_ACD848`… set at the start from `sub_5337D0`): 1/6 s at 28k or below, 1/8 s (or 1/9) up to 56k, 1/12 s up to
  ISDN, 1/14 s up to 128k, 1/16 s up to 256k, 1/64 s above.
- **Bytes of the tick**: the budget × the elapsed time, with a carry of at most a quarter of a second's budget either
  way. First the waiting events not coming from that client (6 bytes + their size each), then the cars.
- **The cars**: each other car's latest state, extrapolated to now, is ranked by its squared distance to the client's
  car or to the car it views (the nearer of the two; ×16 for a car flagged as out of play, M); with the race's start
  order on (`dword_9D4C54`, M) the cars of the client's place and the safety car come first. Nearest first, a car is sent
  only if its credit for this client has reached the client's car rate (`sub_534180` / `sub_533C00`, from the client's
  declared download: **6 Hz** below the 56k class, **10** from 56k, **16** from ISDN, **18** from 128k, **20** from 256k,
  **32** from LAN; credits grow with time, `sub_533D60`), until the bytes run out; about the first half of what fits go as full states (44 bytes), the rest as the short form (14 + 6).

### 10.5 The list

The list queries at most `Concurrent Server Updates` servers at once (more when 3 × the download kbit/s exceeds it).
Read on 1 December 2026 (H, `sub_538AC0`): the number handed to the matchmaker's update is the larger of `Concurrent
Server Updates` and three times `Downstream Rated KBPS`, 65535 at most.

---

## 11. Remote cars: clock, prediction, correction (H for the parameters and the structure, M for the exact formulas)

### 11.1 The clock (`sub_52A1C0`)

A client asks the server's clock at a regular interval and receives it with the round trip; the best round trip is
kept (`/ping` shows both). A gap of at most 1 s is closed gradually (a share 0.25 + 0.75 × best / current round trip,
held within half a round trip), by steps of at most 0.5 s ("Synchronizing game (n ms)"); a larger gap jumps to the
server's clock ("Synchronizing game"; in the first two minutes of a session, more than 5 s also restarts the replay's
recording). Every message is stamped with this common clock.

### 11.2 Extrapolation (`sub_5C0B30`)

A remote car's target at the time t is its latest state moved forward by Δt = t − its stamp, Δt held within ±(`Extrapolation
Time` + 1 s): the position by its speed and a part of its acceleration (that part shrinking as Δt grows: full under
0.4 s, a fixed 0.2 s beyond) with the gravity and the car's downforce term; the orientation by its angular speed (the
share capped likewise); with `Path Prediction` above 0, the move is bent along the AI path: the car keeps its place
relative to the path and turns with it, the weight falling as the car's own motion departs from the path's. Past the
bound the speeds are set to zero.

The shares, read on 1 December 2026 (private copy `mp_2`, H): the acceleration acts over h = Δt (1 − 1.25 |Δt|) under
0.4 s (0.2 s beyond, with Δt's sign); the roll and pitch rates (the car's x and z axes) over Δt (1 − 5 |Δt|) under 0.1 s
(0.05 s beyond); the yaw rate over Δt (1 − |Δt| / 1.5) under 0.75 s (0.375 s beyond); each share is continuous at its
bound. The position moves by (v + a h / 2) Δt, the vertical also by −9.81 h / 2 Δt (more, by a term of the car's own
values, in a case not followed, M); the record has no vertical acceleration (`sub_491430` leaves it 0). The target's
velocity is v + a h; its angular velocity is the turn made (the rates times their shares) over Δt, in the car's axes.
The path's weight is `Path Prediction` less the distance between the car's velocity and the path's, over the car's speed
(at least 0); the path's own turn between the two places weighs (π/4 − the car's angle to the path) × 4/π ×
`Path Prediction` (at least 0).

The bend, read on 1 December 2026 (H): the path's velocity at a place (`sub_5BFC60`) comes from the car's waypoint
(`sub_593FE0`): back to the previous waypoint while the place's projection on the waypoint's direction (+0xF0, from its
`wp_pos` to the next one's) is negative, on to the next while it is past the waypoint's step (+0x7C); at the fraction f
of the step, between the waypoint's own velocity (the unit chord from its previous point to its next one times its
speed of the reference profile, +0xD4: the profile of the last vehicle computed, the local player's, `spec_speed` §3.2)
and the next one's (the chord from the waypoint to the one after the next, times that one's speed), and its normal (+0x4C,
`wp_normal`) likewise. With a0 the path's velocity where the state was and a1 where the straight extrapolation goes:
the path's change of velocity a_p = (a1 − a0) / Δt; the weight w = `Path Prediction` − √(|v − a0|² / (|v|² + 0.01)),
at least 0; the position moves by a_p w (Δt − h) Δt / 2 and the velocity by a_p w (Δt − h) (h the acceleration's share).
The turn: the frames of the path at the two places (−z along its velocity, y its normal), the rotation from the first to
the second over Δt in the car's axes, times (Δt − the yaw's share) and the weight above, added to the rotation of the
car's own rates. With Δt 0 nothing bends.

### 11.3 Correction by springs (`sub_524DA0`, `sub_524A10`, `sub_524CD0`)

The shown car is not set to the target: it is pulled to it in fixed sub-steps of 0.025 s by a spring and a damper on
the position and another on the orientation. The stiffness is `Position Spring` (`Orientation Spring`) times a factor of
the car's latency (2 / (latency + age), so at 1000 ms the value given, stronger below), capped; the damping is 2 ×
`Damping Multiplier` × √stiffness (critical at 1.0). A shown car more than 10 m from its target (or invalid) jumps to it.

The step, read on 1 December 2026 (private copy `mp_2`, H): two targets are made, at t − 0.025 and at t (§11.2), their
angular velocities taken to world axes by their own orientation. More than 10 m (or not a number): the shown car takes
the target t (position, velocity, orientation, angular velocity). Otherwise the target's own change over the sub-step
is given to the shown car first (its velocity + Δv, its position + v × 0.025 + Δv × 0.0125, the same for the angular
velocity and the orientation), then the springs: an acceleration k (target − shown) + c (target's velocity − shown's)
over 0.025 s, the position moving by its half (× 0.0125), on each axis; on the orientation the rotation from the shown
to the target (world axes) times its stiffness plus the damper on the angular velocities. The stiffness's cap is the
key's upper bound (512); the vertical axis takes at least an eighth of that bound (64), whatever the latency. The
latency's factor (`sub_524CD0`) is 2 / (l + a), l the latency of the car's node within 0 to 1 s (`sub_523610`, M: the
measure), a the state's age within 1 s; 1 when both are 0. The car is then given the shown position and orientation and
the target's velocities (`sub_5BF780`). Two flags of the vehicle are set at each step: visible when its state is of the
current session and younger than `Extrapolation Time` (+24327), collidable when younger than the server's `Collision
Fade Thresh` (+13358).

### 11.4 Late cars

- A car whose latest state is older than `Extrapolation Time` (2 s) disappears (`+24327`); the replay records a car
  silent for more than 4 s far away (`spec_replay` §3.1).
- `Display Laggy Labels` labels the late cars. Read on 1 December 2026 (H; `sub_4BA630`, `sub_524010`, `sub_524090`,
  `sub_523610`, `sub_4B7D20`, `sub_4B7CC0`, the option's byte `0x74FCA4`): a car's latency is its node's (`sub_523610`:
  the node's last 16 measures sorted, the middle third averaged; 9.999 s with none; 0 for a car of this machine or a
  car that is not a remote one), and a car is **laggy** when that latency exceeds the server's `Collision Fade Thresh`
  as received (`flt_74FFCC`, `sub_5259A0`). The labels' loop takes, among the cars ranked by distance (three at most), a
  car when the labels are on (Display Vehicle Labels' bit) **or** when it is laggy and `Display Laggy Labels` is 1: with
  the labels off, only the laggy cars are labelled. A remote car's label ends with its latency in milliseconds, " [n]"
  (always, the labels on or not). A label drawn for a laggy car while the labels are off has, after its text, the
  picture `NetProblem.bmp` (the second of the HUD's four network pictures, `VehicleDisplay.bmp`, `NetProblem.bmp`,
  `NextTrack.bmp`, `NextSession.bmp`, loaded 32 x 32 by `sub_4B7B40` with the interface folder's `uifont.mas` opened for
  them; a picture not found is left out) in a square of the text's height plus 4 pixels, its colour faded
  from transparent white to white and back over each second of the session's clock (`sub_4B7CC0`).
- `Show Seating` (H; `sub_51E260`, `sub_51B0E0`, `sub_51B1B0`, `sub_4B5F20`, `sub_4B5F30`, `sub_4B7070`, `sub_5283B0`,
  the option's byte `0x74FE3C`): each frame of the car's display, with the option on and the vehicle labels on (their
  multiplayer bit on the network, their single-player bit off line), the four seats of the car the cameras show are
  drawn as the icon font's (font 3, `FTINGAME01`) character 248, at 0 and 27 across and 50 and 77 down of the 800 x 600
  screen, the font at the screen's width / 800 and height / 600: seat i dark grey (0xFF444444) from the car's count of
  drivers on (its drivers are the participant and the passengers riding it, `sub_532CE0`), yellow below it, and red the
  seat of this machine's node in that car counted from the driver at the wheel (only when the car shown is this
  machine's vehicle; none off line). On the network a text follows at (0, 106): "STATUS: " and the machine's role from
  its own record's bits (0 "Spectator", 1 "Steward", 2 "Passenger", 3 "Driver"), through the dictionary, yellow, in the
  font 0 (`FTFU30WH`) at half that scale. (M: the `FTINGAME01` sheet of this installation's interface has 120 glyphs,
  codes 32 to 151, so its character 248 draws nothing; whether another sheet has the seat was not seen.)

### 11.5 Collisions with a remote car (`spec_contact`)

- The local machine computes the contacts of its own car with the remote cars: its car takes the whole impulse; the
  remote car's shown state takes 75 % of its Δv and of its position correction (`spec_contact` §8, §9) until its own
  machine's next state.
- A remote car is not collidable when its state is older than the server's `Collision Fade Thresh` (`spec_contact`
  §1.3), and an impulse with it is scaled by max(0, 1 − |t_A − t_B| / threshold) (§6.2).
- Remote cars collide with the track only within `Remote Vehicle Collision` (200 m) of the local car (`sub_5A7BD0`), so
  that the near ones do not seem to cross walls.
- A remote car's own pass (`sub_5A7BD0`, controller type 2, read on 1 December 2026, H) tests only the track, and only
  while two of its times are within 0.5 s of each other (M: its physics' clock and its vehicle's, not named further) and
  it is within `Remote Vehicle Collision` of the local car: it finds no car. The contacts with a remote car are therefore its partners' passes on each machine: the local player's and the
  machine's AI cars'. The AI against AI rate filters a pair only when both cars are of type 1 (`spec_contact` §1.2,
  §16.3): an AI car meets a remote car at every pass, as it meets the player's car.

---

## 12. Who decides what (H where cited, M for the overall split)

| Matter | Decided by |
|---|---|
| A car's motion, its damage, its parts, its line crossings and lap times | the machine that drives it: the client for its player's car, the server for its own and every AI (§10.2, `sub_46C6F0`) |
| The session's type, phase, clock, weather, rules, room, slots, grid, AI | the server |
| Race control: flags, yellows, safety car, penalties, standings | the server (§8.5) |
| Who may join, stay, chat, spectate, ride; kicks, bans, votes, administrators | the server |
| What a remote car looks like on a screen | each receiver (§11) |
| A contact between two cars | each driver's machine for its own car (§11.5) |

The server therefore trusts each client for its own car; its checks are those of §13 and the 5-minute silence of §15.

### 12.1 What the server checks of a received car (H, read on 3 December 2026)

- **A client speaks only for its own car.** The server's receive loop (`sub_532800`, roles 1 and 2) maps the node that
  sent each message to that node's slot (`sub_5217C0`) and writes that slot into the message's slot byte before the
  message is handled (`sub_531170`): whatever slot a client wrote, its car states, effects and crossings are its own
  car's. A node the server cannot map (after asking the session's records again, `sub_527AC0`) is logged "Cannot map
  NodeID %d to any slot (et=%.3f)" and its message goes on with the slot byte 0x47 (M: that value's purpose not followed).
- **A car state's checks are its slot and its time.** A car state (class 0, subtypes 7 to 48) of a slot above 104 is
  dropped and logged "received loc event from unknown or invalid owner (slotid=%d, nodeid=%d)" (`sub_531170`); any
  other sets the vehicle's time of its last state and goes to the events' queue (1023 at most waiting), and on the
  server to the slot's store (`sub_533AC0`), which keeps it when it is newer than the one stored, of another session,
  or more than 5 s older (a clock that went back), as it was received. Nothing of the state is bounded or compared:
  neither its position nor its speeds, accelerations, wheel speeds or engine speed, against the car's last state, its
  physics or the track.
- **A crossing is the sender's.** A remote car's line crossing (class 3 subtype 6) is applied as it came by the events'
  dispatcher (`sub_491C60`) through the same lap scoring as a local car's (`sub_46A5C0`, with the sector the message
  names and its time): the one rule is the scoring's own, the same on every machine (`spec_commissaire` §3: a lap counts
  only once sector 1 was seen since the last line); the lap's time is the sender's.
- The other checks are those of the join (§13: the version, "Incompatible game versions."; the salted sums of the
  executable, the track's geometry, the vehicle and its upgrades, the terrain, the GDB, the rFm and the other cars'
  collision; the vehicle and its class; the bans) and the silence of §15 (300 s).

### 12.2 What the game does with a cheater (H, read on 3 December 2026)

Nothing of its own: no rule flags a car's state or laps, no text names a cheat and no automatic kick follows one. The
answers the game gives a player who cheats are the people's: the administrator's `/kick` and `/ban` (§5.3), the
dedicated server's kick and ban votes (§5.2), and, for files that differ, the server's `Report Mismatches` and
`Mismatch Response` (§13.4). The dedicated program does the same (dedicated: `sub_4FBBB0` the same owner's check and
text, `sub_4FD250` the node's slot, `sub_4EF1F0` the silent client, `sub_4F3C40` the mismatches); neither program has a
text about cheating in its strings (both read whole on 3 December 2026; the AIW's `wp_cheat` key is a waypoint's, not a
check). The port's plausibility checks and re-simulation are its own choices (`docs/MULTIPLAYER.md`, "Cheating").

---

## 13. Checks at the connection

### 13.1 Version (M)

The session's name for the transport is "rFactor" with the version (`sub_52C180`: "%s %.3f"); a different version is
refused: "Incompatible game versions.".

### 13.2 The server's table of sums (H, `sub_52A0F0`, `sub_529F40`, `sub_52A920`)

When it opens the session, the server draws **two salt bytes** (8–254 and 0–255) and sums, salted by them: every
`*.gdb` of the track's folder, every `*.rfm`, the files of each vehicle (the VEH, and what it and its upgrades name:
`PhysicalModelFile`, `TireBrand` with the track's `TireBrandOverride`, `GearFile`, `DamageFile`, `RestrictorPlate`,
`Normal`), and the terrain's `*.tdf`. The algorithm was not followed (M).

### 13.3 The client's check (H, class 3 subtype 22, `sub_52D0C0`)

After the verify, the client sends seven 16- or 32-bit sums made with the server's salt: **EXE** (a value of the
executable), **track geometry**, its **vehicle** (32 bits, and the upgrade's), the **terrain** (TDF), the **GDB**, the
**rFm**, and the **collision** values of up to four other cars. The server compares each with its own.

### 13.4 The response (H, `sub_531170` case 22)

- `Report Mismatches`: bit 0 adds the EXE, bit 1 the track geometry (0 physics/GDB/rFm only … 3 everything). A mismatch
  is logged and announced ("<name> "<item>" mismatch", with ": server allows mismatches", ": will be kicked from race",
  ": will be kicked from qualifying or race"). An EXE mismatch is only logged.
- `Mismatch Response`: 0 nothing; 1 kick at the start of the race ("Mismatch Detected"), at once if it is the race; 2
  kick at once; 3 kick from qualifying or the race. A collision mismatch counts only in the race.

### 13.5 The vehicle (H, `sub_530820`)

When a mismatch response is set: a VEH the server does not have is kicked ("Server Does Not Recognize Vehicle"), one
whose class does not pass the server's filter too ("Configured Vehicle Class Does Not Pass Filter"); a client without
the vehicle another chose shows "Vehicle File Missing". `Unique Vehicle Check` refuses a second car of the same VEH.

### 13.6 The ban list (H, `sub_531170` case 1)

At a join or ready request, the joiner's address, name and profile number are scored against `bans.txt` (§5.3); a
banned joiner gets the ban's text.

---

## 14. File transfer: autodownloads (H, `FileTransfer.cpp`: `sub_51F720`, `sub_51FDB0`, `sub_520910`)

- Both sides must agree: the server's `Enable Autodownloads` (sent in its information) and the client's `Request
  Autodownloads`.
- The client keeps a queue of the files it lacks and asks for **one at a time** ("Requesting file from server");
  a file not fully received is deleted. When the queue is empty, it reloads its track and vehicle lists.
- The server serves a file only if its **extension is listed** (`sub_51F0D0`: VCR, DDS, TBC, PM, TGA, VEH, HDV, GEN,
  SFX, MAS, INI, JPG, BMP, SCN, AIW, GDB, CAM) and it lies under the game's vehicles or locations folder
  (`sub_51F030`); one file per client at a time. Otherwise it answers with an empty header ("Request for non-existent
  file", "Received request for non-autodownloadable file").
- `REPLAYFILE` is a symbolic name for the server's current replay (the **Request Replay** button, which the game's own
  `VOTE_REMOTE_SERVER` does not place, §3.6). The port serves the session's replay the server wrote last, through its
  downloads (`docs/MULTIPLAYER.md`, "Step 3: the rest").
- No size limit, no confirmation and no sum check of a received file were seen (M); the transfer's rate is part of the
  server's budget (M).
- Read on 1 December 2026 (H; `sub_51F720`, `sub_51FDB0`, `sub_520370`, `sub_5204A0`, `sub_520910`, `sub_4B7510`): a request
  names a file; the server, unless the request is the replay's (its type 2), finds the name along its search paths when it
  does not lie under an allowed folder (`sub_60E1C0`), answers a file it cannot find with an empty header ("Could not find
  file", "Sending empty file header") and a second request from a client already receiving one is refused ("from client
  already receiving one"); the client keeps the files asked in a queue ("Added to the AttemptedFiles", "Removing from the
  FTQ"), takes a file the server says it lacks off it ("Requested file unavailable from the server"), and shows the
  download on its screen: "Downloading scene files...track will reload when complete" and "Downloading: %s ... %02.2f%c"
  (`sub_4B7510`): the game downloads while the client is in the session and loads its track again once done. The port's
  downloads (`docs/MULTIPLAYER.md`, step 3) come before the track's load instead, behind a box the player answers, with
  a manifest and each file's SHA-256, and keep the game's two options, its folders and one file at a time. Since
  5 December 2026 (the port's protocol 22) an archive of the server's that the client has otherwise under its name and
  that the server cannot send whole is compared member by member: only the members that differ or are missing travel,
  kept apart (`docs/MULTIPLAYER.md`, "The members that differ (protocol 22, 5 December 2026)").

---

## 15. Timeouts and disconnections

| Case | What happens | Confidence |
|---|---|---|
| A join unanswered | `Net Join Timeout` (150 s) for the transport; the join page gives up after 8 s ("Join timed out.") | H |
| A connection silent | dropped after 25 s; keep-alive after half of it | H (constant), M (never changed) |
| A remote car silent | hidden after `Extrapolation Time`; no contact after `Collision Fade Thresh` | H |
| The server receives no state of a client's car | "Server is not receiving updates from client" kick after 300 s; the node destroyed after 310 s (`sub_523CB0`) | H |
| The track or rFm not found | leave after 5 s (§3.5) | H |
| The server closes | "*** The server closed", "Connection lost": back to the main menu (`sub_533310`) | H |
| A client leaves | its car unloaded, its record kept (§8.8) | H |
| The transport's send buffer full | "BUFFER FULL ON SEND TO NODE", "Message Send Failure" logged | H |

---

## 16. What does not apply to the port (named only)

ISI's **matchmaker** (`match.rfactor.net`, TCP 39001 / UDP 39002, its firewall test, `Announce Host`), the **RaceCast**
services (sign-on, registration, ranks as a join condition, posted results, `racecast.rfactor.net`), the **Live
Updates** (news, banner, message of the day), the **lobby chat** (an IRC room) and the **buddy list**, the **voice
chat** (Miles sound codecs), the networking plugins (`NetCommUtilPlugin.dll`, `RaceCastPlugin.dll`), and the
**HotPacket** wire protocol itself. The services are closed; the port's servers speak the port's own protocol
(`docs/MULTIPLAYER.md`). The port's Internet list (step 4) finds its servers in BitTorrent's DHT, without any service of
its own, and makes the Hosting Test with another node of the port. Since 1 December 2026 a server behind a router that
lets nobody in is reached by a rendezvous in the DHT itself and hole punching (no third player, no relay), in IPv4 and in
IPv6, and the launcher gives the copy's program its rule in Windows' firewall (`docs/MULTIPLAYER.md`, "Step 4: the
rendezvous", "Step 4: IPv6", "Step 4: Windows' firewall"): the game's matchmaker had none of it (its servers were
reachable or not, its firewall test said which). The lobby chat's pages (`MPLOBBY_MINI_CHAT`, `MPLOBBY_CHAT`, the
`… IRC` monitors) are left out with the buttons that open them; since 2 December 2026 a page's own button that opens
one (`JOIN FAILURE PAGE`'s Back, §3.5) opens the page without the chat, `MPLOBBY`.

---

## 17. Uncertainties

(Read since, 1 December 2026: no simulated end on the network and a car's status outside a race on every machine, §8.6;
the race's start and race control on the network, §8.9; the administrator's commands, §4.3;
the AI path's bend, §11.2; the favourites' file, §1.3; the cars' garages, §8.10; Fixed Upgrades' class package, §9.4; the
rules page's server options, §3.4; Edit Grid, §3.6; the penalty mass, §4.3; passengers and hot swaps, §6.2; Forced
Driving View and Must Be Stopped, §8.7; class 3 subtypes 23, 37 to 39, §9.1; the setups sent and fixed, class 5 subtype
39, §6.3.)

1. Which messages the transport guarantees, and whether it compresses them (§1.1).
2. The count of nodes in a client's rate formula, and the 104 bytes a state (§10.2).
3. The direction of the client's "hold back" rule (§10.2) and the cars ×16 (§10.4).
4. The short car state's content (§9.2) and class 3 subtypes 23, 32–36, 43, 45, class 5 40–43 (§9.1).
5. The sums' algorithm (§13.2) and the meaning of the EXE value (§13.3).
6. What a client does when refused a slot in the race (§8.3), and the "stored in the garage" case (§8.8).
7. The exact sequence of the dedicated server's automatic advance (§8.6).
8. Who produces the standings on a client (§8.5): the server's class 3 subtype 5 is applied; whether a client also
   ranks the cars itself was not followed.
9. Resolved (1 December 2026, §8.10): each machine searches every car's garage itself, at the car's load and again at a
   race's start in multiplayer; nothing travels. Not followed: the exact order in which a joining client's records
   reach it (M: the server's list's order).
10. Which order the list's sort flag gives (§3.2): the plugin's (`NetCommUtilPlugin.dll`), not the executable's.

---

## 18. Landmarks

`sub_447130` (`Multiplayer.ini`), `sub_52B200` (open a session), `sub_525E70` / `sub_5378D0` (join), `sub_4C1CD0` (join
page), `sub_5224C0` (join failures), `sub_52C6E0` (ready), `sub_531170` (system messages), `sub_528AA0` (system texts,
votes), `sub_52DD70` (slash commands), `sub_520CD0` (vote issues), `sub_527D50` / `sub_5259A0` (server information),
`sub_521B40` / `sub_530560` / `sub_530820` (vehicle records, joins), `sub_52A480` (leave), `sub_52A0F0` / `sub_52D0C0`
(sums and check), `sub_52B900` / `sub_4814A0` (client's send), `sub_534600` / `sub_533C00` / `sub_533E20` /
`sub_5345C0` / `sub_534580` (server's relay), `sub_533760` / `sub_5337D0` (rates), `sub_534490` (connection types),
`sub_52A1C0` (clock), `sub_5C0B30` (extrapolation), `sub_524DA0` (springs), `sub_523CB0` (silent client),
`sub_61AC30` / `sub_61F2C0` (transport's keep-alive), `sub_51F720` / `sub_51FDB0` / `sub_51F0D0` (file transfer),
`sub_5246C0` / `sub_52EEC0` (bans), `sub_525F40` (command line), `sub_488900` / `sub_48B200` / `sub_48B630` (the steward's two
halves), `sub_489470` (the race's loading), `sub_4844A0` / `sub_484560` / `sub_484450` (the lights' launch and the phase
change on the network), `sub_469940` (a car's scoring record on a client), `sub_491C60` (the events' dispatcher),
`sub_464AE0` (a phase change's placings), `sub_529880` (a session change), `sub_5BFC60` / `sub_593FE0` (the path for
the extrapolation), `sub_48A810` (`/throwyellow`), `sub_4673F0` / `sub_4678E0` (a penalty given, taken off),
`sub_585940` (Fixed Upgrades' class package, §9.4), `sub_480190` / `sub_480D90` / `sub_482E80` / `sub_45F700` /
`sub_4647E0` (the garages, §8.10), `sub_5A7BD0` (a remote car's pass: the track only, §11.5), `sub_4DD520` / `sub_4DD640`
(the rules page's server options, §3.4), `sub_447EE0` / `sub_447F90` (`Multiplayer.ini` written and read), `sub_4C1390` /
`sub_4C1330` / `sub_4CEA30` / `sub_4CEAD0` / `sub_4C1550` / `sub_4C3430` (Edit Grid, §3.6), `sub_526630` / `sub_572E80` /
`sub_5A1630` (the penalty mass, §4.3), `sub_52D580` / `sub_52AE90` / `sub_528430` / `sub_528A10` / `sub_528670` /
`sub_5278B0` / `sub_532CE0` (passengers and swaps, §6.2), `sub_43B6A0` / `sub_43C3C0` / `sub_4BD440` (Forced Driving View
and Must Be Stopped, §8.7), `sub_535950` / `sub_4C2300` / `sub_4DE380` / `sub_4DE470` / `sub_535BD0` / `sub_4DDBE0` /
`sub_538AC0` (the list's update, Refresh, the page's activation, Stop, the sorts, its drawing, the concurrent queries,
§3.2, §10.5), `sub_532800` / `sub_5217C0` / `sub_527AC0` (the server's receive loop, a node's slot, §12.1),
`sub_529A30` (the Hosting Test, §3.3), `sub_526750` / `sub_524280` / `sub_5B9130` / `sub_529D70` / `sub_526AE0` /
`sub_52C3D0` / `sub_5BAB50` (the setups sent, relayed, their folder and its emptying, the fixed setup sent, forgotten,
"<Fixed Setup>", §6.3).

`rFactor Dedicated.exe` (its own landmarks): `sub_50CA70` (the loop), `sub_509F60` / `sub_509700` / `sub_502300` (the
states and the queued commands), `sub_502810` / `sub_501120` / `sub_5010A0` (the automatic advance, a session's end, the
sessions kept), `sub_503C60` (the next event), `sub_4FF720` / `sub_500060` / `sub_502480` (the circuit list's file),
`sub_4FA270` (a join: `Minimum AI`), `sub_50A210` (the commands), `sub_500870` / `sub_5005C0` / `sub_508EE0` (a vote
called, cast, ticked), `sub_4FF210` (`/admin`), `sub_502990` (the window), `sub_50BA80` (the event page),
`sub_4FBBB0` / `sub_4FD250` / `sub_4EF1F0` / `sub_4F3C40` (a received car's owner, a node's slot, the silent client, the
mismatches, §12.2).
