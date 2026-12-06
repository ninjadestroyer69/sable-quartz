# Clean-room specification — Small systems of the game (rFactor 1.255): work item 14 of the inventory

Read in the exe on 16 November 2026, copies `p2_3` and `p2_3b` (outputs `s01.txt` to `s23.txt`, `t01.txt` to
`t04.txt`), behaviour only. The `sub_…`, addresses and offsets are only landmarks; nothing is copied.
Certainty: **H** read directly; **M** deduced with a good confidence; **B** hypothesis.

The PLR's options are objects stored in a block that starts at `0x7525D8`; the value of an option is at +0x14
from its object. An option read "by address" therefore has its address = `0x7525D8` + offset of the object + 0x14.

---

## 1. `ArcadeSupport` (PLR, group "Miscellaneous") — H

- **Key**: integer from 0 to 255, default 0 (object +0x4214, value `dword_756800`), comment "implements a number of
  arcade-like features such as disabling the ability to false start". The PLR writes it and reads it back like the other
  options; nothing else writes it (`spec_annexes_physique` §8.3 said "written nowhere": true for the code, false for
  the PLR, which writes it by its offset).
- **Three readers, and only three** (references to the address):
  1. **Physics of the player** (`sub_57BE30`, at each step of the full model). The game keeps a "holding mode" per
     car (+0x284): 0 nothing, 1 brake held (the pedal held at loading until a gear goes in, and the
     launch control armed), 3 brake **and** clutch held fully. With `ArcadeSupport` ≠ 0: at each step, a mode 3
     falls back to 0, then, in a **race** with a standing start (type 0 or 1: without or with a formation lap), during the
     phases 0, 2 and 4 (before the race, grid cinematic, lights) and during the 0.33 s that follow the green (phase
     5), the mode becomes 3. Mode 3 holds the brake and the clutch fully whatever the aids: the player cannot
     leave before the green ("no false start"). The mode being single, a mode 1 (pedal held since the
     loading) replaced by 3 does not come back: at 0.33 s after the green, nothing is held any more.
  2. **Steward, formation phase** (`sub_48B200`, race, phase 3): the upkeep of the formation queues
     (`sub_486690`: every second, removal of the cars that left their queue, recomputation of the car to follow
     `sub_481D70` and announcement to the player `sub_482490`) is **not** done when `ArcadeSupport` ≠ 0 **and** the start is
     rolling (type 2). The queues stay those of their construction. The upkeep of the queues during a caution
     (`sub_48A3B0`) does not depend on the key.
  3. **Finish of the local player's car** (`sub_4BD950`, the chequered flag): if `ArcadeSupport` is **1**
     exactly, `sub_539AF0(0)`: the hardware plugins are switched off, with the messages of the command "Toggle use of
     hardware plugins" ("Hardware Plugins Enabled" removed, "Hardware Plugins Disabled" shown).
- **Nothing else**: neither the options, nor the HUD, nor the AI read the key (the name "options" of the inventory meant
  `sub_4BD950`, which is the finish).

## 2. Learning mode of the AI (`Autocalibrate AI Mode`) — H (read again on 16 November 2026, evening, copy `p2_3`)

- **Key**: integer from 0 to 3, default 0 (object +0x33D4, value `dword_7559C0`), "When in a test day with 1 AI, AI will
  attempt to perfect his driving line, and save his knowledge for future use". Three readers, which only look at
  "≠ 0": the values 1, 2 and 3 do the same thing.
  1. **Talent** (`sub_428B90`, each AI, at its start-up): with the key ≠ 0 (or the flag +0x5F0C of the vehicle), the
     function jumps **to its end** (`loc_4292AF`), in any session: neither the reading of the driver in the RCD (`Speed`…), nor
     the path "driver absent from the RCD" (`loc_429190`, which mixes `AIRange`, the PLR's scales and `SeasonRaces`). The AI
     keeps the values set before: those of an AI without a talent block (M: set by the constructor and
     `sub_430000`).
  2. **Stop plan of a test day** (`sub_42B940`, session 0): with the key ≠ 0, `N = 0` (+0x59A8) and the lap
     of the first stop (+0x59B0) = 999,999 (`spec_stands` §3.2: "never comes in by plan"; Corrected on 22 November 2026: this cited §2.4, which does not exist), for each AI, **without
     the draws** of the ordinary plan (3 + `rand() & 1` stops, `rand() % 5`); the rest (fuel load from the
     first stop, bounded by the tank) is the same.
  3. **Start of the learning** (`sub_430FC0`, at the AI's first pass in phase 5 of the test day, that is
     as soon as it opens): with the key ≠ 0, exactly two vehicles in the session (`Value`) and the AI of index 1 of the
     list of vehicles (+0x3EF8: the only AI, the player being index 0): tolerance (+0x3E88) = 0; chat
     message "Track learning started.  Stay out of my way, human."; `sub_41C150(1)`: message centre, level 3,
     "Learning mode Activated", and learning flag of the AIW's base (`byte_74B4B8`); then the exit from the
     garage (`sub_427C50`, like the ordinary test day). Without these conditions: the ordinary test day (exit from the
     garage or placing on the track). `sub_41C150(1)` with another number of cars would give "Learning mode requires only 1
     AI be present and testing" (no caller allows it).
- **The flag** is global (AIW's base): it falls at the successful end; nothing else sets it back to 0 (a session
  left during the learning leaves it set, M; the port sets it back to 0 at each session, see the manual).
- **During the learning** (flag set), for all the AIs of the session (there is only one):
  - **line** (`sub_421FF0`, 0x422400): at the aimed point, in line mode 8 and on the main path (point +0x1B8 = 0),
    the latitude of the line receives the learnt lateral offset **of the waypoint** (+8) instead of the
    car's table. **Where, precisely** (read again on 17 November 2026, copy `p2_4`, H): the latitude of the line λ_L (+0x573C) is
    redone at each step by the aiming slot (`sub_42C020`) and bounded there to the road band [−wl' ; wr'] of the
    aimed point (`spec_steer` §3.3); the bounds of the step (`sub_427F30`), the pack and the braking walk read it
    **without** the learnt offset; `sub_421FF0` first does the whole step of the offset o₁ (+0x3EA0: bounded target, off-road
    band, pushes) with λ_L without it, then only (0x4223EE to 0x42243B) adds the learnt offset (or that
    of the file) to λ_L, in place and **without any bound**, and λ_A = λ_L + o₁ (then the pushes of 0.1 m towards R_min /
    R_max, the states 25, 24 and 17, the imposed latitude, the error window 0). The learnt offset therefore goes beyond
    the road band; λ_L keeps it until the slot of the next step. It is what brings the car onto the dry
    line where that line leaves the band (road − 1.5 m): at Brianza_JR, exit of the corner of points 140 to 152 (line
    at −3.81 m from the centre, edge of the band at −2.63 m) and long corner of points 335 to 380 (line at −3.1 to −3.7 m, edge
    at −3.48 m). The port added it before the road's bound: the lateral correction stayed without effect there, the error
    of the lap rose again (see below, "Convergence");
  - **speed** (`sub_429D50`, 0x42A850 for the start point of the braking walk, 0x42AD20 for each following
    point): in mode 8 and on the main path, the limit of the point (cornering speed × pace) receives the learnt speed
    offset of the point (+0xC, m/s) instead of the table, **before** the removal of U² (U = +0x3E7C);
  - no weaving (`A_w·sin(t/P)`, `spec_steer` §3.3, 0x423030); no driving errors (`sub_42D0F0`);
  - the chat centre passes what the player types to the AIs (`sub_4C3BB0`, `sub_4BD200`); "status" → "I am
    currently hoping for %0.2f meters" (the tolerance); "finish" → "next lap will be my last" and tolerance 10⁷
    (`sub_423430`).
- **Two inputs of the car, resolved** (`sub_4318C0` 0x431A75, `sub_426D90` 0x42728D, `spec_hdvkeys`: controller = physics
  object − 4): +0x299C and +0x2B84 of the controller are **u**, the tyre's usage rate (+0x2998 of the physics,
  F requested / Fmax), of the **front left and front right** wheels; their simple mean is also what `sub_4318C0`
  stores in +0x3E7C (the U of the walk). +0x3EE8 (double) is the **cumulated curvature up to the aimed point**: at each
  braking walk (each step of the controller), a sum (+0x3ED8) is reset to 0 with +0x3EE8 before the walk (whether it
  takes place or not); at each following point of the walk, while |sum| < 0.25, sum −= κ of the point (`sub_4215B0`:
  the mean of the curvatures of the point, of its previous one and of its next one; 0.8 at the stall's point and at the end of a
  branch); when the walk passes through the aimed point (+0x5684[+0x581C]), +0x3EE8 = sum. Its sign is therefore the opposite of
  that of the curvature: negative in a corner of positive curvature.
- **The learning step** (`sub_424860`, called by `sub_425CC0` at 0x426799 at each new waypoint reached
  by the AI of index 1, point on the main path): inputs λ (the latitude of the car relative to the line E of the
  point, +0x5744), the point P (P⁻ its previous one, +0x194; P⁺ its next one, +0x198), a "first call" flag. State of the car: λ₋ (+0x5748),
  the side of the last corner σ (+0x574C: −1, 0, +1), an "out of the corner" flag h (+0x5750), the number n of points
  in a row at more than 0.5 m (+0x5754), a deadline τ (+0x5758, ∞ without), the controller's clock t (+0x5838), the error of the
  lap ε (+0x3E84). Write a = mean of u of the front wheels, c = +0x3EE8, Δ(P) the learnt lateral offset, V(P) the
  learnt speed offset.
  1. λ' = 2λ − λ₋ at the first call (λ extended by one point), λ' = λ in the recursive call.
  2. Arming: if the corner reversed (σ < 0 and c ≥ 0.015, or σ > 0 and c ≤ −0.015), "armed" = false, and h = 0 if
     |λ'| > 0.5; otherwise "armed" = (h ≠ 0). Then σ = −1 if c < −0.015, +1 if c > 0.015 (unchanged between the two).
     (h goes to 1 when the car has held its line for one second, step 4.)
  3. Error: |λ| ≤ 0.5 → n = 0; otherwise n += 1, τ = ∞ and ε += |λ| − 0.5. Factor f = 1 − 0.1·min(n, 10), power
     q = 1, smoothing w = 0.75.
  4. **Good latitude** (|λ'| ≤ 0.15 at the first call): if a < 0.8, and c < 0 and λ < 0.1, or c > 0 and λ > −0.1:
     V(P⁻) += 0.25·(0.8 − a). Then the deadline: if t > τ, h = 1, σ = 0, τ = ∞; otherwise if τ = ∞, τ = t + 1. Keep λ₋ = λ
     and smooth (6).
  5. Otherwise, if "armed" is false: no correction; smooth (6), and λ₋ = λ at the first call.
     Otherwise (armed):
     - **a > 1** (front tyres beyond the limit): V(P) = min(V(P), 0); if V(P) < −4 or |Δ(P)| > 1, q = 0.3 and, from
       P, step **back** from point to point while |Δ| > 0.1 (at most 50 steps) to a point Q: V(Q) −= min(a − 1, 1), then Q, Q⁻ and Q⁺
       are smoothed in speed (0.75 of their value + 0.25 of the mean of the three). Then, if c < 0 and λ > 0, or c > 0 and
       λ < 0: V(P) −= (a − 1)·q·f;
     - **a ≤ 1**: at the first call, if a < 0.8 and c < 0 and λ < 0, or c > 0 and λ > 0: V(P⁻) += 0.25·(0.8 − a).
     Then, if |λ₋| < |λ'| or in the recursive call, the **lateral correction**: with x = λ'·f (f doubled if Δ(P) has the
     same sign as λ'), a bound q:
     - λ' ≤ 0: Δ(P) > 6 → recursive call on P⁻ with λ' (not a first call); Δ(P) > 4 → Δ(P) −= min(0.1x, q),
       Δ(P⁻) −= min(0.15x, q); Δ(P) > 2 → Δ(P) −= min(0.1x, q), Δ(P⁻) −= min(0.1x, q); otherwise Δ(P) −= min(0.2x, q)
       (x is signed: the bound q only holds back the positive corrections);
     - λ' > 0: symmetrical (Δ(P) < −6 → recursive; < −4; < −2; otherwise);
     otherwise (|λ₋| ≥ |λ'| at the first call) no lateral correction. Keep λ₋ = λ at the first call.
  6. **Smoothing** of the three points: Δ and V of P⁻, P, P⁺ become 0.75 of their value + 0.25 of the mean of the three
     (mean computed before), V bounded to 15 m/s (no lower bound).
  The values are floats of the AIW's waypoints (zero at the reading of the AIW, `sub_431CC0`): they
  survive from one session to the next as long as the AIW stays loaded, and a new learning starts again from what the
  previous session left, not from the file.
- **At each lap** of the AI of index 1 (`sub_4316E0`, learning in progress, two vehicles): if ε ≥ the tolerance:
  "I can do better. Off by %0.2f meters" (ε), tolerance + 0.02, ε = 0; otherwise `sub_41C150(0)`: "Learning mode
  Deactivated" (level 3), the file is written, the flag falls, then "Track Learning successful at %0.2f meters"
  (ε, which is not reset to 0).
- **Language** (read on 27 November 2026): these two lines and the replies to "status" and "finish" ("I am currently
  hoping for %0.2f meters", "next lap will be my last", `sub_423430`) are printed with the exe's English format and
  posted through the chat (`sub_530350` → `sub_52F560`), which looks nothing up in the dictionary: English in every
  language. "Track learning started.  Stay out of my way, human." (`00431122`) and the centre's "Learning mode ..."
  (`sub_41C150`) are looked up.
- **Convergence** (17 November 2026, test of the port on PC, `testday autocal opponents=1 track=Brianza_JR`, OW Challenge):
  with the learnt offset added as above, the error of the lap goes down from 18.5 m to 0.13 m in 13 laps (15.7; 13.6;
  10.9; 8.3; 6.6; 5.2; 3.9; 2.9; 2.0; 1.2; 0.61; 0.13), under the tolerance of 0.24 m: "Learning mode
  Deactivated", file written, "Track Learning successful at 0.13 meters". Before (offset bounded to the road): 18.6 m
  then a floor of 14.9 m at the 6th lap and a rise to 29 m at the 39th, never a stop. The value of u had nothing
  to do with it: the measure per point (mean u of the front wheels, cumulated curvature, λ, offsets) showed two regions where λ did not
  move despite offsets of −1.6 to −2.5 m, exactly those where the line leaves the band; u of the port is
  that of the game (`sub_592B30`: |slip| / (max(|v| ; 13)·peak), the +0x54 of the AI wheel, +0x2998 of the physics for
  wheel 0).
- **Chat messages** (`sub_530350(text, 1, driver name)` → `sub_52F560`): off the network, the name given is not
  used: the line is "<player's name>: <text>" (`sub_453E60`, `sub_4B4970`, M for the exact form of the
  prefix), shown in the message centre at **level 0**, added to the results' stream (`<Chat et=…>`, `sub_4BD200`) and
  to the replay. It is also passed to the command reader of each car driven by the AI (`sub_4BD200` →
  `sub_423430`), if the line does not start with that driver's name: during the learning, "status" and "finish"
  (above); then, if the line contains the driver's name, nothing visible; otherwise the draws `rand() % (k + 20)` (k,
  +0x5A40, zero at the start, M) and, if it is 0, `rand() % Value`; if that is 0, k += 20 and `rand() % 4` when the line has
  neither "!" nor "?". The answers ("Lag.", "Dude!!!", "right on"…) are **sent nowhere** (`sub_60CE50`
  is only a copy). With the learning (two cars, the line starts with the player's name): 1 to 3 draws per
  message for the AI.
- **Prefix** (read again on 17 November 2026, H): `sub_4B4930` writes `"%s: "` with the name (empty without a name): the player's name
  (`sub_453E60`: 63 characters at most) then the text (127 at most), the line cut at 127 characters.
- **The chat box off the network** (read again on 17 November 2026, H): nothing hides it off the network. Each line that goes through
  `sub_4BD200` (results' stream `Chat`, then the boxes, then the AIs) is added to **all** the boxes
  `APP_SELBOX_MULTIPLAYERCHAT` (linked list `dword_AB9178`, one per widget of the OSC): cut at the width of the box
  (`sub_508DE0`: a piece of 255 characters at most loses its last characters up to and including a space, word by word,
  as long as it is too wide; a word wider than the box makes the cut fall afterwards at any character; the spaces that
  follow a piece are skipped), its last line chosen (`sub_504F80`) and shown if the automatic scrolling is on
  (`dword_74FC68`, −1 at the start; the button `APP_TOGGLEAUTOSCROLLCHATBOX`, Caption2 "Autoscroll" / Caption3 "No
  Autoscroll"); without it, the first line shown stays. Colour: with `Colorcode Chat` (`Multiplayer.ini` of the profile,
  `byte_74FC8C`, 1 by default), that of the vehicle whose current driver's name starts the line (`sub_4BB3B0`: the table of
  132 dark colours made at the first call, red, green and blue in steps of 0x11 up to 0x55, r² + g² + b² ≤ 30, black
  excluded, the entry 17 (slot + 1) mod 132), opaque black without a recognised driver; without the option, the font's colour.
  Then, for each box, the system sound 4 (`options\chatMessageIn.wav` of the `SoundDir`, absent from the installation). The game
  off the network puts only the lines of the learning there (and what the player types during the learning).
- **The three words of the career** (`sub_4C3BB0`, the chat's entry box, H): before the sending, a text equal to
  `ISI_SKIDMORE` adds to the credits their third + 5 (at least 1), `ISI_SKENDERBEU` to the experience its quarter + 10 (at least 1),
  `ISI_BABYFACTORY` 2,000,000,000 to both (bounded to the largest integer) then buys each vehicle of the mod whose classes
  contain neither `AI_ONLY` nor `PACECAR` (case ignored, `sub_60DBF0`; `sub_474570`). Such a word is not sent on the network;
  during the learning it is, like any line.
- **Input** (`sub_4C3BB0`): the text typed in the monitor's chat box (`TEXTINPUT_MULTI_CHATINPUT`, on
  `MONITORPAGE` as on the network's pages) is sent (`sub_530350(text, flag, 0)`) off the network only
  during the learning.
- **The file** (`sub_41BF90`): path of the VEH of the car of index 1 (+0x5D10 of `dword_756A7C`), file name
  removed (`sub_41A500`), + the name of the scene's file without folder (`sub_41A530` of the track's path, extension
  included if the path has one, M) + `.ini`: `size=<number of waypoints>`, then for each point
  `lat=(<index>,<lateral offset %.3f>,<speed offset %.3f>)`, then an empty line. The game writes it **in
  the installation**, only with two vehicles.
- **The reading** (`sub_430000` → `sub_476440` → `sub_424F90`, each AI at its start-up, in any session, with or
  without the key): the same name looked for from the folder of the AI's VEH going up to `VehiclesDir` (rule of the
  files of a VEH, `spec_shared` §1); `size=` allocates two tables (lateral, speed) set to 0, each `lat=(i,a,b)`
  with 0 ≤ i < size fills them; outside the learning, the racing line (mode 8) adds `a` to the aimed point of index < size
  and the walk adds `b` to the points of index < size (main path). No file is installed.
- `wp_cheat` / `wp_test_speed` of the AIW: the same float of the point (+0x1C0), never read again (`spec_ai_physics` §7):
  the mode does not write them, its file is the `.ini` above.

## 3. `Always Rebuild HAT` and the ground's cache — H

- **Key**: boolean, default 0 (object +0x2AE4, value `byte_7550D0`), "Build HAT database everytime tracks are loaded
  (for development purposes)". A single reader: `sub_5572A0`, the loading of a track's ground.
- **The game's cache** (`sub_5572A0`): file `<LogDir>HAT\<scene name without extension>.hat`. The ground is
  rebuilt (then the file rewritten, after creation of the folder) if the key is 1; otherwise if the date of the scene is not older than that of the `.hat`; otherwise if that of the TDF is not either; otherwise if the reading fails (header "Ver 0.14 …", checksum of the scene, `spec_sol_hat` §3.7).
  Otherwise the ground is read back from the file.
- **What the player sees**: the ground read back is the one the game would build (the file has neither the surfaces, which are
  redone at the reading, nor anything other than the nodes and the tree). The key changes only the loading time, and
  the taking into account of a scene modified without a change of date or of checksum.

## 4. Additional seasons `*.aos` (`sub_464F90`, called by the rFm loader `sub_4654D0`) — H, M for the order

- **Files**: `*.aos` in `GamesDir` (the folder of the rFm), **without the subfolders** (M: same list call as
  for the `vehicleconfig*.ini` of a scene's folder), in the order of the list (M: alphabetical order of the system).
- **Form**: a tree like the rFm. At the root, only two keys are allowed:
  - `RFM = <name>`: the file is for this mod when `<name>` is equal, case ignored, to the `Mod Name` of the loaded rFm (63
    characters at most), or, without `Mod Name`, to the name of the rFm file without folder or extension;
  - `SEASON = <name>` followed by its block `{ … }`: the season.
  Any other key at the root rejects the file. A second `SEASON` rejects it too, with the trace "There can be only
  one season per AOS file (%s and %s found ...)" (the first name, then the second). A season of the mod that already has this
  name (case ignored) rejects it, with the trace "Trying to add season %s but it already exists".
- **File taken** (for this mod and not rejected): it is read again **in the rFm's tree**: its block becomes one more
  season, after the rFm's seasons (and after those of the `.aos` read before it). The game adds to this block a key
  `SeasonSum` (a checksum of the file); when a season is chosen, `sub_4654D0` reads `SeasonSum` back into
  `dword_752A24` (−99 without) — a value read nowhere else than by the network: **without effect offline**.
- **No `.aos` is installed.**

## 5. Checks of the catalogue (`setup.cpp`, `game.cpp`) — H

### 5.1 Scenes (`sub_47CAF0`, `sub_47BA20`)

- The game lists the `*.scn` of `TracksDir`, subfolders included; **a track is a scene**. For each scene, in
  the order of the list:
  1. the file name (with `.scn`) has more than **23** characters: "ATTENTION: Skipping scene because the filename %s
     exceeds the maximum length by %d character(s)"; the scene is left out;
  2. the test "matches an existing scene" compares the name **with** `.scn` to the names of the kept tracks **without** their
     extension: it never succeeds;
  3. the GDB is the scene's path, extension removed, plus `.gdb`. If it exists, and if the rFm has a `Track Filter`,
     the GDB's `Filter Properties` must pass it, otherwise the scene is left out without a word. An **absent** GDB gives an
     empty tree: the filter is not looked at and the scene is taken;
  4. the name without folder or extension (63 characters at most) of a track already taken (case ignored): the scene is
     left out **without a word** (the first wins);
  5. taken: if the GDB cannot be read, trace "WARNING: Unable to find track-specific gdb file for: %s.scn" (the path
     of the scene without extension); the track stays in the list, without GDB data.
- A GDB without its scene is not a track. The installation: 37 scenes, 37 matched GDB, no name too long, no
  duplicate.

### 5.2 Vehicles (`sub_47E8E0`) — reminder

Name of the VEH (with `.veh`) of more than 23 characters, or equal (case ignored) to that of a VEH already taken: left out, with the
traces "… exceeds the maximum length by %d character(s)" and "… matches an existing vehicle". Already ported
(`content.c`, `accept_vehicles`).

### 5.3 Names of rFm and of season (`sub_4654D0`) — H

At the loading of an rFm: file name without extension of more than 19 characters: trace "RFM filename "%s" too long
for multiplayer transfer, allowed 19 characters excluding path and extension"; season name of more than 19
characters: "Season name "%s" for RFM "%s" too long for multiplayer transfer…". **These are only traces** (trace
level ≥ 1): the mod and the season stay usable, online as offline; the limit plays only for the
network's transfer, absent from the port.

## 6. Keys without a reader — H

| Key | Where the game stores it | Proof |
|---|---|---|
| `Track Markers` (PLR) | object +0x8A4, value `0x752E90` | registered by the PLR's constructor (code not disassembled by IDA near `0x4549C0`); no reference to `0x752E90`, neither as an address nor in the binary's bytes; no access by displacement `+0x8B8`; the neighbouring value `byte_752E78` is `Hold Clutch On Start` (+0x88C), read by the physics |
| `Display Track Stats` (PLR) | object +0x2C30, value `0x75521C` | no reference (address, bytes, displacement `+0x2C44`) |
| `DelayPitCrewLoad` (AIW) | base of the AI +0x60 (`0x74B500`) | written by the AIW's reader (`sub_41CFE0`) and the default (`sub_41FE10`); no reference to `0x74B500`; no reading of an integer `[reg+60h]` in the module of the base (0x41A–0x420) nor in that of the pit crew (0x55C–0x564) |
| `Softness` (TBC) | a local variable of `sub_584160` | read into the stack and never read again |
| `AICornerReductionBase`, `AISens` | — | these strings are not in the exe |
| `Sink` (TDF) | block of the material | **alive**: the HAT ground subtracts it (`spec_sol_hat` §3.4), already ported |

## 7. Files and mods

### 7.1 JPEG — H (measured)

The game loads its pictures through D3DX9 (`d3dx9_30.dll`: `D3DXGetImageInfoFromFileInMemory`,
`D3DXLoadSurfaceFromFileInMemory`), whose decoder is IJG libjpeg **6b** ("6b 27-Mar-1998" in the DLL). Test
of the DLL of this machine (local script `d3dxjpg.py`, a D3D9 device and a surface `D3DPOOL_SCRATCH`): a
**progressive** JPEG is read (same pixels, to the bit, as the sequential one of the same coefficients; `GameData\Nations\European_mini.jpg`,
the only progressive one installed, is read); a **lossless** JPEG (SOF3) and an **arithmetic** JPEG (SOF9) are refused from
the header (`D3DXERR_INVALIDDATA`), as the message table of libjpeg 6b says ("Unsupported JPEG process",
"Sorry, there are legal restrictions on arithmetic coding"). Precision of 12 bits: refused (libjpeg 8 bits).

### 7.2 Reading of the scene files (GEN and SCN: `sub_5E0AF0`, `sub_5DFD30`, `sub_5DE5A0`, `sub_5DD7A0`) — H

- Each line: the last character (the line break) removed, then a final `\r`; the leading blanks (spaces and
  tabs); the comment from the first `//` (inside quotes or not); the trailing **spaces** (not the
  tabs). Empty: a line with nothing. Last character `}`: **closing line**, nothing else is read on it. Otherwise a
  line of keys.
- A car's GEN is not read as its file holds it: `sub_58C300` (`vehgfx.cpp`) first writes a copy (the race model's
  `VehGen<n>.scn`, from `sub_47FF90`; the showroom's `tmpvehicle.scn`, after `vview.scn`, from `sub_4E8190`), each line
  read by `sub_60FD90` and normalized by `sub_60AE60` (leading and trailing blanks off, tabs included: `isspace`; the
  comment from a `//` outside quotes off; the blanks inside parentheses off; capitals outside quotes; a line that was
  only a comment not written), its tokens replaced (`spec_modeles_voiture.md` §3.1); the rule above reads that copy. In
  a car's GEN a `}` followed by a tab is therefore a closing line, and a `//` that a token writes or that quotes held
  cuts the line. The tracks' scenes are read as their files hold them: the tab stays there. **H**
- A block opens **at its line**: at the root `Instance=`, `Light=`, `View=`, `Group=`, `ReflectionMapper=`; in an
  instance `Instance=`, `Light=`, `Projector=`. Its lines are read up to the first closing line, which closes it.
  A line `{` is a line of keys without a known key: it does nothing. The braces are therefore not counted.
- Consequences on the installation: `R4\leona7\leona7.gen` (`Instance=LFTIRE` without `{`): the wheel is an instance of
  `SLOT` like the others, and the final `}` closes `SLOT`. The cars' GENs that end a block with `}` and a tab (a survey
  of the trees under both rules, every upgrade type at level 0, 2 December 2026): the stock game, none of its 308 VEH;
  SSTR, 28 of its 1,394 VEH (14 of them with their `WHEEL` instance under an instance the cockpit's view does not walk:
  the four Nissan 370Z, under the head lamp `HlightDS`; the three Mazda RX-8 2011, the three Subaru WRX GDC and the four
  Toyota Supra MK4, under `DEBRIS2`); RallyWorld, 23 (`KARTCROSS\SMC_AC_Upgrades.gen`, under the helmet `Helmet`;
  `N3\Ford Focus ST\FOCUS_ST.gen`, under `DEBRIS9`). Until 2 December 2026 the port read them with the scenes' rule
  and kept the following instances as children. No track's scene reads differently (the 2,792 GEN and SCN of
  16 November 2026).
- An instance whose `VisGroups` are not loaded: its lines are skipped up to the first closing line, its
  own `Instance=` lines included.
- The keys of the `Instance=` line itself are not read (the instance's reader starts from the next line):
  no installed file has any.

### 7.3 VEH without a model — H

- At the scan (`sub_47E8E0` → `sub_47D9D0`, `sub_478080`), each `MASFile` of the GEN is looked for going up from the
  GEN's folder: the 8 VEH of RallyWorld (`KARTCROSS\Hunflex\hunflex2`, `R4\Evo8N_06` to `_10`, `Samur\Samur`,
  `Samur\Safetycar_FiaGT`) pass, and the series "All Tracks and Vehicles" accepts them.
- At the loading, the GEN looks for its MAS through its `SearchPath` (written for the `VehiclesDir` of RallyWorld):
  `sub_5CFB00` does not find them, "Could not locate MAS file %s" (`sub_5C92B0` stores the text of the error, nothing
  stops), `sub_5D0470` returns −1 ("Error opening MAS file") and the MAS is left out. The car enters the session without a
  mesh: invisible, without generated feelers (no racing model to make them), as in the port.


### 7.4 Escaping of the results' XML (`sub_4846D0`) — H

- A string without `&`, `<`, `>`, `"`, `'` nor a byte ≥ 0x80 is written as it is. Otherwise, in a buffer of the game:
  `&` → `&amp;`, `<` → `&lt;`, `>` → `&gt;`, `"` → `&quot;`, `'` → `&apos;`, and each byte ≥ 0x80 (the Latin-1 of the
  files) becomes its two UTF-8 bytes; the writing stops as soon as the place in the buffer exceeds 504.
- **Escaped**: `PlayerFile`, `Mod`, `Season`, `TrackVenue`, `TrackCourse`, `TrackEvent` (`sub_4871F0`); `Name`,
  `VehName`, `CarType`, `CarClass`, `TeamName`, the name of a `<Swap>` (`sub_48C600`); the text of each line of the stream
  (`sub_486760`: `<%s et="%.1f">%s</%s>`, buffer of 0x1FF), for example the quotes of the `DriverChange` become
  `&quot;`. **Written as they are**: `Setting`, `VehFile`, `CarNumber`, `VehiclesAllowed`, `FinishStatus`,
  `DNFReason`, the words of `ControlAndAids`, the numbers.

### 7.5 `NumDriverChanges`, `PenaltyMass`, `<Swap>` (`sub_48C600`) — H, M for the driver of a lap

- `<Name>` is the name of the driver **at the wheel** (the car's current name), not the first one.
- `<NumDriverChanges>`: the car's counter (+0x5C10), increased at each driver change (`sub_47F770`,
  which also writes the `DriverChange` event of the stream), reset to 0 at the start of a session; written after `isPlayer` if it
  is > 0.
- `<PenaltyMass>%.1f` (car +0x3DC4), written after `FinishStatus` / `DNFReason` if it is > 0: this field is
  written only by `sub_526630`, in the network's code. **Offline it is always 0**: the tag is never written.
- `<Swap startLap="a" endLap="b">name</Swap>` (without an end of line), after `ControlAndAids`: only if the driver at the
  wheel is not the first of the car's list, or if a lap was done by another than the first; then,
  for each run of laps of the same driver (the driver's number is kept in the lap's record, bits 0 to 6
  of the byte +17), closed at the change and at the last lap, the name of that driver. The driver of a lap is that of the
  moment the lap ends at the line (M).

## 8. Tools and tests (of the port)

- `objtest.c` (local test of the free objects, lost): replaced by the PC smoke (`walldrive` hits a cone at
  Brianza_JR: `co=` and `ob=` in the `simlog`, compared to the byte at each change).
- `m4test` (mode 4 of the weather on a file): becomes `tools/wxcheck.c`, with the port's `weather.c`.
- `wxtest` (laws of the sun and of the fog copied from `track.c`): a copy does not check the code; these laws are
  those of the work items of the sky and of the lighting, checked by their lines of the journal.
- Word `introshots` on PC: done by step D2 of the PC (`PORTING_PC`: "introshots: fade 0->2 in 0.25 s, …", four
  frames of the fade written).
- Track pieces: screenshots while driving (PC, Brianza_JR, `walldrive`, `cmd=Pause@20`) with and without pieces (word
  `nopieces` of `autotest.txt`): 0 pixels different; 23,205 track triangles out of 81,020 left out by the pieces
  in the view (9,550 in the mirror).
- GL error 0x500 of Vita3K (16 November 2026, evening): **it came from the port**. Test word `glcheck` (the GL error of each entry of the vitaGL rendering): `glPixelStorei(GL_UNPACK_ALIGNMENT, 1)`, which vitaGL refuses (`GL_INVALID_ENUM`: only `GL_UNPACK_ROW_LENGTH` is known), before each texture and each target; one per frame when the GPU's memory is full (the shadow target of the piece requested again at each frame). Call removed; no error any more in the heavy case (the port's manual).

## 9. Kiosk mode `[AUTOLAUNCH]` (`config.cpp`; `sub_495250`, `sub_4941E0`, `sub_5BCB80` to `sub_5BD100`) — H (read again on 16 November 2026, evening, copy `p2_3`)

- **Reading** (`sub_495250`, section `[AUTOLAUNCH]` of `Config.ini`, keys case ignored): `Mode=` a name among six (compared
  case ignored; unknown: 0): 0 (none), 1 `QuickRace`, 2 `Replay`, 3 `MultiServer`, 4 `MultiClient`, 5 `Movie`;
  `LaunchTime=` (integer, seconds, stored as a float); `VCRCycle=` (boolean); `VCRFile=` (name); `IPAddress=` (read, stored
  nowhere: `sub_5BCC10` only makes a local copy). The writing of `Config.ini` by the game (`sub_4941E0`, only
  for an installation in `Program Files`) always writes `[AUTOLAUNCH]` with `Mode=` and `LaunchTime=`.
  - `VCRCycle=1` (`sub_5BD100`) draws up a list of the files of a pattern of the replays' folder (`sub_5BCF90` for each);
    nothing reads that list again. `VCRFile=` not empty: at the launch, `sub_45F240` stores the name in the configuration of the
    game and recounts the field (`sub_45C070`); no replay is opened. Modes 2, 3 and 4 have only that: they
    mark the kiosk "launched" without changing page (H: `sub_5BCC50`). The game therefore has only two visible modes.
- **At the main menu** (`sub_5BCE00`, at each frame of the interface: loop of the menus `sub_4BBA90` and loop of the
  session `sub_4BD440`): mode ≠ 0, no page or the page `MAIN MENU`, game state 2 (the menus): if the mouse and the
  keyboard (position of the mouse, its buttons, the state of the keyboard: five words) have not changed since the previous frame, the
  inactivity counter advances by the real time of the frame bounded to 0.5 s, otherwise it starts again from 0; at `LaunchTime` or more:
  launch (`sub_5BCC50`), counter at 0. Another page resets the counter to 0.
- **Launch** (`sub_5BCC50`): `VCRFile` (above); mode 1: the game saves then sets "no car of the local
  player" (`dword_756A54` = 1, which `sub_45F660` translates into `byte_73476D` = 0), saves then sets the game mode Quick Race
  (2), arms the director from 1 to 15 s (`spec_cameras` §7.2), sets `CURNT Race Length` = 0.05 (the table of the race
  lengths per mode, +0x3A40 of the PLR's object, element 0; **not restored** on the return), saves then sets the network state of
  the interface (`dword_AB1CC0`) to 2, then the departure towards the session (`sub_4BC330`: loading, page `MONITORPAGE`);
  mode 5: the page `DEMO_PAGE` (in `UI.OSC`: a full-screen click area that goes back to the previous page, a
  Bink animation `demobink.bik`, absent from the installation, and the text "Not available in trial."); in all cases
  the kiosk is marked "launched" (+20) and "session seen" (+21) at 0.
- **In a session** (state 5, kiosk launched): at each frame `sub_54ACD0(−1)` (the fade of the menus' music); at the
  first frame (+21) `sub_5BCD10`: mode 1: director rearmed from 1 to 15 s, channel of the TV overlays: idle
  module 1 (`sub_516D30(1)`: the module that the channel takes back, nothing visible in this version, `spec_hud` §14.7), black
  bands of the instant replay closed in 3 s (`sub_4338B0(3)` on the bands' object: from 0 to 1, like the return to the
  monitor of `No AI Control` 0 which does it in 0.5 s), and if the music's volume (`flt_754030`) is > 0: the music
  of the menus starts (`sub_54AC60`) and rises in 3 s (`sub_54AE40(3)`).
- **Return** (`sub_5BCF50`): called in the loop of the session by the **Esc key** (read again on 17 November 2026, H:
  `word_AB26D0` is the queue of the keyboard's key codes of the frame, `dword_AB26CC` their number, the same that the
  text boxes read; code 1 is Esc, the one that opens the Esc box outside the kiosk; no other key, nor the mouse,
  nor a pad: the queue is that of the keyboard alone, `spec_pc_video` 9.15), read as long as `dword_AB1CC0 & 3` (hence the
  value 2 set at the launch), and by the automatic return to the monitor (`sub_4BCF20` → `sub_4BCE50`, `No AI Control` 0:
  when the vehicle of the pointer "player's vehicle" `dword_756A6C` has finished (+15652 at 1 or 3) and the TV channel is empty
  (`dword_AB9928` == −1); without a player, `sub_4612F0` sets this pointer on the first slot of type 0 and, finding
  none, on slot 0 (`sub_45F6C0(0)`): the first car drawn, in slot 0, H): state 6, the session left (`sub_4BC7C0(1)`, results included,
  then `sub_4BC9E0`), page `MAIN MENU` (modes 1 and 2), then, if the kiosk was launched: mode 1: network state, "no
  car of the player" and game mode restored, director disarmed (`byte_74EF77` = 0), bands reopened in 0.1 s
  (`sub_437960`), music stopped if its volume is > 0; mode 2: network state restored. The inactivity counter starts again
  from 0 (`sub_5BCB70`) at the next entry into the loop of the menus.
- **`Max Vehicles`** (read again on 17 November 2026, H): `sub_45C070` sets the field `Value` = opponents of the mode + (1 with the local
  player) then, if it is at least 1, bounds it to the key `Max Vehicles` of the GDB's event block (`sub_476CD0` without a section:
  `sub_476C70(0)` takes the block of the current race under `SeasonRaces`), 104 without the key; otherwise 1. A key of 0 or less
  leaves a field of 0. No installed GDB has the key.
- **The replay of a session without a player** (H): the recorder updates the player's slot of its header
  (+0x1C18) only with a player (`sub_450060`): without a player, it keeps that of the last session that had one (0 at the first,
  the object being at zero); the cars are in the slots where the draw put them, from 0, without a player entry;
  at the opening, a slot without an entry becomes the first that has one (`sub_44C3B0`).
- **The session without a car of the local player** (`byte_73476D` = 0, ~90 readers in the exe, H for the pattern): everywhere,
  "the player's car" is taken as null (`byte_73476D ? dword_756A6C : 0`) or the code that concerns it is skipped:
  - **field** (`sub_45C070`): `Value` = opponents of the mode (`QUICK Opponents`) **without** the +1 of the player, bounded to 1 and
    to `Max Vehicles`; `sub_472580` then draws as many AIs, placed from slot 0 (no slot of the
    player), no car is reserved for the player (`sub_47FD30` not called);
  - **grid and pits**: no grid cell and no garage for the player; the starting order is that of the AIs;
  - **steward, flags, messages to the player** (`sub_461870`, `sub_482490`, `sub_485020`, `sub_485410`, `sub_4863B0`,
    `sub_488900`…): nothing; **cameras** (`sub_439DD0`, `sub_43C3C0`, `sub_43B6A0`): the starting view and the commands
    look at the cars of the field; **HUD and monitor** (`sub_4B8CC0`, `sub_4B9E70`, `sub_4BA220`, `sub_4BAE20`,
    `sub_4CC8E0`, `sub_4CC970`, `sub_4C6FE0`, `sub_4D8370`, `sub_4DBF60`): neither times, nor place, nor info of the player, no
    button to take the car; **career and money** (`sub_4711E0`, `sub_471260`, `sub_472050`, `sub_4721B0`,
    `sub_472320`): nothing; **results**: the field alone; **network**: not applicable.
- No installed `Config.ini` has an `[AUTOLAUNCH]` block.
