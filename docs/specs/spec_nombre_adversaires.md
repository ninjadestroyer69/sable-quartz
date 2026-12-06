# Clean-room specification — Number of cars of a session, grid and pit places (rFactor 1)

Source: `rFactor.exe` 1.255, read in the working copy `p1_trans/rf.i64` (decompilation read for the
behaviour only; nothing is copied). The `sub_XXXXXX`, `dword_XXXXXX` and offsets `+0xNNNN` are verification
**landmarks**, not things to reproduce. Game files checked: the rFm of `<rFactor>\rFm`,
the installed AIW (`GameData\Locations`), the VEH of `NationalStockCar`. Written on 15 November 2026.

Degree of certainty: **H** (read in the code and checked on the files), **M** (read, but one step deduced from the use),
**B** (assumed).

Related notes, not repeated: `spec_menus_seance_options.md` (§6.2, C13: the spinner's bound; Add AI §2.6),
`spec_reglages.md` (§0 the table of the options, §1 `Starting Pos`, E.3 the championship), `spec_menus_avant_piste.md` (§6.3
the list of the possible opponents, NO_OPPONENTS), `spec_placement.md` (§2.1 the AIW, §3.9 the pit of a car),
`spec_formation.md` (§2.1 `[GRID]`, `[TELEPORT]`), `spec_safetycar.md` (slot 104), `spec_replay.md` (105
slots), `spec_perf.md` §3 (cars drawn), `spec_modeles_voiture.md` §6.4.4 (pit boxes).

---

## 0. What to remember

1. **The game has 105 vehicle slots**: 0 to 103 for the field (the player and up to **103 opponents**),
   104 for the safety car. Nothing else bounds the number of cars of a single-player session: neither the circuit, nor
   the number of installed vehicles. **H**
2. **The number of opponents is the mode's option `Opponents`** (PLR, 0 to 103, 9 by default in quick race, Grand
   Prix and championship), which the spinner AI DRIVERS sets from 0 to **`Max Opponents` of the rFm (19 without the key)**. In
   championship, the season's spinner goes from `Min Championship Opponents` (2 without the key) to `Max Opponents`. Add AI
   adds a car as long as the field, player included, is below **min(`Max Opponents` + 1, 104)**. **H** (the
   comparison of Add AI: **M**)
3. **The draw of the opponents has no cap of its own**: it draws as many as it is asked for among the vehicles
   of the filter, taking again the least drawn (duplicates as soon as there are more opponents than vehicles). Without
   a vehicle that passes the filter: no opponent (and the page NO_OPPONENTS in the menus). **H**
4. **A circuit never has "too few places"**: the AIW's grid table has at least 104 cells (`startinggrid`
   raised to 104) and a cell that the file does not give is **extrapolated** in its column from the last two
   cells given; the pits are at least 52 and their garages at least 3 (`pitspots`, `garagespots`). **H**
5. **Garages**: each car first tries the garage of its pit (the group `PitGroup` of its VEH in the
   `PitGroupOrder` of the rFm), as many places as the group declares, in the order 0, 2, 1; then all the pits in
   order, in three rounds; **when no defined garage is free any more, the car has neither pit nor garage (−1) and
   it is placed on garage 0 of pit 0, on top of the one that is there**; its stall is then that of pit 0. **H**

---

## 1. The vehicle slots of the exe (the absolute maximum)

| Table | Size | Landmark | Certainty |
|---|---|---|---|
| Vehicle objects of the field | **104** objects of 24,392 bytes, one contiguous array (0 to 103) | `DynMan::Init` (`sub_4612F0`) walks the objects up to the end of the array; a full array (104) is handled separately; Add AI (`sub_4D8E70`) looks for the first free object in the same array | **H** |
| Safety car | one more object, **slot 104**, grid number 104, pit 51, garage 0 | `sub_4612F0`, `sub_4709A0` (`spec_safetycar.md`) | **H** |
| List of the vehicles in the session | one pointer per vehicle, counter `Value` | `dword_756A78`; Add AI increments the counter | **H** |
| Local copy of the vehicle names of Add AI | 105 entries | `sub_4D8E70` | **H** |
| Replay | 105 slots (0 to 104) | `spec_replay.md` | **H** |
| Detached parts of the cars | 105 × 4 wheels, × 2 wings, × 12 pieces | `spec_circuits.md` §5 | **H** |
| Cars drawn | `Max Visible Vehicles` from 6 to 105 | `spec_perf.md` §3 | **H** |
| Records of the steward | 104 × 120 bytes | `unk_74B708` (`spec_tick.md`) | **H** (content not identified) |
| Options `Opponents` | 0 to 103 | §2.1 | **H** |

Consequence: **103 opponents at most** and **104 cars** on the track with the player, plus the safety car.

---

## 2. Where the number of opponents comes from

### 2.1 The option `Opponents` of the PLR

- One value per game mode (saved with the mode's other options, `sub_453AB0`, key `Opponents`): bounds
  **0 to 103**, default **9** for the modes quick race, Grand Prix and championship, 0 for the others. **H** (already in
  `spec_reglages.md` §0.)
- It is the number of opponents that the loading of the weekend has drawn (`sub_471FE0` → `sub_471B20`, §2.5). **M**
  (the caller that passes the value was not read again; the port already does it this way).
- `Basic Rules` 1 and 2 (Casual, Strict) set `Opponents` back to 9 (`spec_menus_seance_options.md` §6.1). **H**

### 2.2 The spinner AI DRIVERS (`APP_SPINBOX_GAMEOPT_OPPONENTS`)

- Upper bound: **`Max Opponents` of the rFm**, **19** when the key is missing; lower bound 0; step of 1 (`sub_4E4420`). **H**
- An arrow writes the new value into **the three single-player modes** (quick race, Grand Prix, championship), then
  sets `Basic Rules` back to 0 (Custom). The option's setter bounds in addition to 0..103. **H**
- Nothing else reduces the bound: neither the circuit, nor the number of installed vehicles, nor the machine. **H**
- Installed rFm: AE86CLUB 29, ANY_DEV_ONLY 59, Lienz2006 62, **NSCRS06 63**, OWChallenge06 21 (and 23 in its
  seasons), Panoz 23, RALLYWORLD4 98, SRGrandPrix05 19.

### 2.3 The championship (`APP_SPINBOX_CH_NUMOPPONENTS`)

- The spinner of the championship's options page goes from **`Min Championship Opponents`** (2 without the key) to **`Max
  Opponents`** (19 without the key), bounding the current value within this interval at each click (`sub_4D9BA0`). **H**
- The value is the CHAMP `Opponents`, copied into the season at its creation; the season then draws its opponents and
  gives them their grid places, the player being the last (`spec_reglages.md` E.3). **H**
- The key read is the key `Max Opponents` that the configuration search of the rFm returns (`sub_5BE880`); whether a
  `Season` block that has its own key `Max Opponents` (OWChallenge06) replaces it during the championship is **not established**
  (**B**).

### 2.4 Add AI (button of the monitor, single-player modes 1 to 3)

- Bound of the button object (field +0x124) set at its creation: **`Max Opponents` + 1**, **20** without the key, then
  brought down to **104** at most (`sub_4C2170`). **H**
- The button acts only if the number of vehicles of the session is below this bound (`sub_4C2150`; the field compared and
  the player counted: **M**, `spec_menus_seance_options.md` §12.4). In other words, at most `Max Opponents` opponents
  (and 103 at most).
- A click draws **one** opponent (§2.5 with n = 1) with the current filter, loads it into the **first free vehicle
  object** of the array of 104, adds it to the session and places it in its garage (`sub_4D8E70`, `sub_480D90`); failure:
  "Could not generate AI opponent with filter …". **H**

### 2.5 The draw (`GenerateOpponents`, `sub_471B20`)

- Inputs: n (the number wanted), the filter, the vehicles already taken (the player; in Add AI, the whole session). **H**
- Each allowed vehicle has a count; those of the player's class start higher; each draw chooses at random
  (`rand`) among the **lowest** counts, then increases the count of the vehicle drawn; `Max Vehicles Per Class` of the rFm
  penalises heavily (+1024 per excess) a vehicle whose class has reached its cap. **H** (detail of the draw
  outside this note.)
- **No cap on n**: with more opponents than vehicles, vehicles come back (NSCRS06: 34 VEH, 63
  opponents). **H**
- No vehicle passes the filter: "No vehicles exist that satisfy filter passed to GenerateOpponents", 0
  opponent; on the menus' side, LOAD CIRCUIT opens NO_OPPONENTS (`spec_menus_avant_piste.md` §6.3). **H**

### 2.6 Test day, private practice

- Practice mode (test day): the mode's `Opponents` (0 by default, `spec_reglages.md` §0). **M**
- `Private Test Day` = 1: in a test day, the player drives alone (`spec_reglages.md` §1, seen from `Starting Pos`). **M**
  The port has no test-day session in a weekend: not applicable here.

### 2.7 Outside this note

The multiplayer (`Max Opponents` also read by `sub_52C3D0`, "Could not generate multiplayer AI opponent …") and the
grid of a weekend with qualifying (`spec_reglages.md` §1).

---

## 3. The places of the circuit

### 3.1 The header of the AIW (`[Features]`, read by `sub_41CFE0`)

| Key | Role | Floor applied at the reading | All the installed AIW |
|---|---|---|---|
| `startinggrid` | size of the grid table | **104** (a smaller value is raised to 104) | 104 |
| `pitspots` | number of pits | **52** when the key is there | 52 |
| `garagespots` | garages per pit | **3** when the key is there | 3 |
| `auxspots` | `[AUX]` slots | **8** when the key is there | 8 |
| `pitlanes` | pit lanes | — | 1 |

**H.** The places the file gives are far fewer than these sizes. Counted on the installed AIW, with
the game's validity test (`sub_41B980`: x, z or one of the angles non-zero); the ovals write three garages per
pit but only the first is defined (the places 1 and 2 are (0; y; 0) without an angle):

| Circuit | `[GRID]` cells | Stalls | Valid garages (`GarPos` lines) |
|---|---|---|---|
| Brianza_JR (and Brianza_Full…) | 56 | 27 | 54 (54) |
| Barcelona_GP | 24 | 15 | 45 (45) |
| Toban_Short | 23 | 23 | 54 (69) |
| S_Heights_Long | 22 | 22 | 66 (66) |
| Joesville_Speedway | 102 | 15 | 45 (45) |
| Jacksonville500, Orchard_Lake_Oval | 102 | 43 | **43** (129) |
| Nuer_EuropeanGP, Nuer_Sprint | 33 | 33 | 33 (99) |

### 3.2 The grid (`sub_41B4E0`)

- The table has `startinggrid` cells (at least 104), stored **by `GridIndex`**; a cell that the file does not give
  stays entirely zero (position and angles). **H**
- A car's cell is its **grid number − 1** (the number goes from 1 to 104; `sub_482DF0`). **H**
- **Zero cell**: the same column is walked back two by two (i − 2, i − 4…) up to the first non-zero cell j.
  - If j ≥ 2 and the cell j − 2 is not zero: **position = Pⱼ + (Pⱼ − Pⱼ₋₂) × (i − j) / 2**, orientation of the cell
    j; the column goes on with the spacing of the last two cells given.
  - Otherwise (fewer than two cells given in the column): the position and the orientation of **cell 0**. **H**
- A non-zero cell is taken as it is, in `[ALTGRID]` when the alternative grid is active (a track option,
  outside this note). **H**
- Consequence: **all the cars of the field have a cell**, even beyond the cells the AIW gives (Barcelona_GP:
  24 cells written, 40 cars lined up on 20 rows, the last 16 extrapolated).

### 3.3 Pits and garages (`sub_483220`, `sub_480190`, `sub_482E80`, `sub_41B840`, `sub_41B8C0`)

**Pit groups** (`PitGroupOrder` of the rFm, `sub_483220`): one line `PitGroup = <cars that share the pit>,
<name of the group>` per pit, **52 groups at most** ("Cannot handle number of teams in PitGroupOrder" beyond), the
number **from 1 to 3** ("Number sharing pit out of range" otherwise, the line is ignored), order reversed by
`ReversePitOrder`. The number of a pit without a group: that of the first group; **2** when the rFm has no group.
**H**

**Pit of a car** (`sub_480190`): in a race with `PitOrderByQualifying`, its grid place − 1 (bounded to 0..51);
otherwise the index of its `PitGroup` in the list, **the number of its slot modulo 15** if the group is not in it.
**H** (`spec_placement.md` §3.9.)

**Garage of a car** (`sub_480190`), in this order:
1. **Its pit** (if its stall and its garage 0 are defined): the places 0, 2, 1 in this order, **as many as the
   group's number** (1: place 0; 2: places 0 and 2; 3: all three). An undefined place with a number
   below 3 writes "tried to assign invalid garage location" and opens the three places. A place is taken if another
   car of the session already has this pit and this place. **H**
2. **All the pits, 0 to 51, in three rounds** (only the pits whose stall is defined): in the first round,
   the places of the number of each pit (as in point 1); in the second, the next place (the second or the
   third of the order 0, 2, 1); in the third, what remains. The first defined and free place wins. **H**
3. **Nothing free**: pit = −1, garage = −1. **H**

**Placing**: a garage or a stall is read by pit and place in bounded tables (`sub_41B8C0`: index = pit +
place × `pitspots`, brought back into the table; `sub_41B840`: pit brought back to 0..`pitspots` − 1). A car without a pit
(−1) is therefore placed **on garage 0 of pit 0** (negative index brought back to 0), whether another car is there or not, and
its stall is **that of pit 0**. At each new placing in the garage, a car without a pit does the search again
(`sub_482E80`): it takes a place freed in the meantime. **H**

A car without a pit counts as "pit −1" for everything that compares the pits (the pit teammates,
`spec_stands.md`; the occupation of the boxes, `spec_modeles_voiture.md` §6.4.4: no pit is occupied by it).
**M** (deduced from the comparisons of indices.)

### 3.4 Fewer places than cars: what the game does

- **Grid**: never short (§3.2); the cells beyond those of the AIW are extrapolated.
- **Garages**: the places of the other pits first (§3.3 point 2); then the cars in excess **pile up on
  garage 0 of pit 0**. Examples: NSCRS06 with 63 opponents (64 cars) on its ovals Jacksonville500 and
  Orchard_Lake_Oval (43 garages): 21 cars without a garage; at Brianza_JR (54 garages): 10. A race session
  starts from the grid: only the practice sessions and the qualifying place the cars in the garage, but the pit
  also gives the stall of the stops in the race.
- **Stalls**: one stall per pit, shared by the cars of its group (up to 3); a car without a pit
  stops at the stall of pit 0.

---

## 4. The port (rfvita)

### 4.1 Before (f17b490)

- `ai.c` cuts the field at **12** AIs (`AI_MAX`); `apps_ai_count` already applies `Max Opponents`; the spinner is bounded
  to `Max Opponents` (19 without the key); Add AI stops at 12.
- Bounded per-car tables: `AI_MAX` 12 (`ai.c`: field, memory of an opponent, formation queues, neighbours,
  rivals, passes ahead), `RIVAL_MAX` 13 and a mask of 32 neighbours (`physics.c`), `REACT_MAX` 16, `SEV_CARS` 17,
  `RaceStanding st[16]`, `Field field[16]`, `g_rank[16]` (`race.c`, `hud.c`, `main.c`, `apps.c`), `RP_CARS` 64 and
  `RP_FIELD` 64 (replays), `VIS_MAX` 64 (cars drawn), `AI_SLOTS_RES` 32 and `RES_CARS` 48 (results), 64 entries
  of the weekend (`g_wk_gone`, `g_grid_of`, 64-bit mask of the cells), `DEF_MAX` and `AI_VEH_MAX` 16 (distinct
  vehicles), `BODY_MODELS` 16 (distinct models), `PHYS_WAKE_MAX` 16 (wake), `LIVERY_SETS` 48 (liveries), the 64
  events of the effects taken per step (the rest lost).
- Grid: cells read in the order of the file, `GridIndex` ignored, no extrapolation; a car without a cell starts from
  its garage, or is not created.
- Garages: its pit (0, 2, 1, the three places), then an empty pit that is not the player's, then the first
  free place; nothing: the car is parked on the stall of its pit (practice) or is not created (race without a cell).

### 4.2 What is ported (15 November 2026)

Detail: `docs/PORTING.md`, "Number of opponents (the game's rule)".
- The exe's maximum in `common.h` (`GAME_FIELD_MAX` 104, `GAME_OPPONENTS_MAX` 103, `GAME_SLOTS` 105); no per-car table
  below these numbers, the large ones allocated for the session.
- The number: the mode's `Opponents` brought down to `Max Opponents` of the rFm (19 without the key) and to the port choice
  `~Max Opponents` (Vita 12; PC 0, the game's rule); the spinner AI DRIVERS bounded the same way; Add AI at the game's bound
  (§2.4) and at the capacity of the session.
- The grid (§3.2): table of at least 104 cells, `GridIndex`, extrapolated cells.
- The garage when none is left (§3.3 point 3 and the placing): pit −1, garage 0 of pit 0, stall of pit 0.

### 4.3 Differences that remained, ported on 15 November 2026 (evening)

The search for the garage (§3.3 points 1 and 2, §6.1, §6.2), the lower bound of the championship (§2.3, §6.3), the comparison
of Add AI (§2.4, §6.4) and the alternative grid `[ALTGRID]` (§6.5): see §6 and `docs/PORTING.md`, "Garages,
championship, Add AI and alternative grid (the game's rule)".

## 5. Uncertainties

1. **Add AI**: resolved (§6.4, **H**).
2. **`Max Opponents` of a `Season` block**: the configuration search reads the block of the current season first
   (§6.3, **M**); which season is "current" outside the championship is not established (**B**).
3. **A PLR `Opponents` value above `Max Opponents`** (a profile carried from one mod to another): the game does not
   bring it down at the reading (no bound other than 0..103 was found on this path); the port brings it down to
   `Max Opponents` at the loading (`apps_ai_count`), as before this work. **B**
4. **Placing a car without a pit when garage 0 of pit 0 is not defined**: the table returns a zero cell
   (the origin of the world); no installed AIW is in this case.
5. A car's pit **modulo 15** when its group is missing: the constant is read, its reason is not.

---

## 6. Additions read on 15 November 2026 (evening): garages, championship, Add AI, `[ALTGRID]`

Read in the same copy (`p1_trans/rf.i64`), decompilation read for the behaviour only.

### 6.1 The search for the garage (`sub_480190`), in detail

- **The other cars**: a place is taken when another car of the **list of the vehicles of the session**
  (`dword_756A78`, counter `Value`) has this pit **and** this place. The car that searches writes its pit and
  place fields during the search, but it is excluded from the comparison. A car without a pit (−1) takes nothing. **H**
- The safety car is not in this list (it is loaded into a separate list, `dword_756C18`, with
  pit 51, place 0 and grid number 104, `sub_4612F0`): it takes no place. **H**
- **Its pit first**, only if the stall (`sub_41B840`) **and** garage 0 (`sub_41B8C0`) of this pit are
  defined (`sub_41B980`: x or z of the position, or one of the three angles, non-zero). The places tried are the first n
  of the order 0, 2, 1, n being the pit's number (`sub_4835F0`). An undefined place, if n < 3, has
  "tried to assign invalid garage location" written and brings n to 3 (the next places of the order are then tried). **H**
- **Then three rounds over the pits 0 to 51**, each only if its stall is defined (garage 0 is no longer required);
  n the pit's number (bounded to 3), n₁ = min(n + 1, 3): in round 0 the places of order 0 to n − 1, in round 1 those from n to
  n₁ − 1, in round 2 those from n₁ to 2. The first defined and free place wins. **H**
- **The number of a pit** (`sub_4835F0`): that of the line of the `PitGroupOrder` at this rank of the table; a rank beyond
  the groups takes rank 0 of the table (the last group of the file when the order is reversed); 2 without any
  group. **H**
- **The table of the groups** (`sub_483220`): the lines of `PitGroupOrder` in the order of the file; a line is kept
  only if the number (integer reading of the start of the value) goes from 1 to 3, a comma follows and a non-empty name comes
  after it (spaces and tabs skipped); 52 at most. A line ruled out takes no rank: the pits of the
  following groups move up. Installed example: `AE86CLUB.rfm` has 9 lines at 4, 6 or 8 (Group7, 9, 14, 15, 16, 18, 23,
  28, 30): the game keeps 33 groups. **H**
- **`ReversePitOrder`** (`sub_476CD0`, same function): the table is reversed when the key is found and its value
  is not "False" (ignoring case): "0" reverses it too. **H** for the comparison; the file where the key is
  looked for (GDB or rFm, scope of `sub_476C70(nullptr)`): **M**. No installed file has the key.
- **The car's pit**: the first rank of the table whose name is its `PitGroup` (comparison ignoring case);
  without an equal name, the slot's number modulo 15; in a race with `PitOrderByQualifying` (session of type 7 and
  the steward's flag), its grid number − 1 bounded to 0..51. **H**

### 6.2 When the search takes place: once per weekend

- The pit and the place of a car go back to −1 only at the **loading** of the vehicle (`sub_480B90`) and at its
  **unloading** (`sub_481980`, which Boot calls, `sub_4D8BF0`, which also removes the car from the list). **H**
- The search is done **on demand**: at each placing of the car (`sub_480D90` calls the placings on the grid,
  stall and garage), the stall (`sub_482E30`) and the garage (`sub_482E80`) do it **if the pit is < 0**. A car
  therefore keeps its garage and its stall from one session to the next; a car without a pit does the search again at each placing
  and takes a place freed in the meantime (by a Boot). **H**
- In single player, the vehicles are loaded at the start of the weekend (`DynMan::Init`, `sub_4612F0`, called by the initialisation
  of the game, `sub_463B40`, which also reads the steward's rules) and by Add AI (`sub_4D8E70`); nothing reloads them
  between two sessions. **H** for the calls; that `sub_463B40` is the entry of a weekend (and not the start of the
  program): **M**.
- Consequence: `PitOrderByQualifying` changes a car's pit only if its search takes place in a race
  session (a weekend that starts with the race, a car without a pit that searches again). In multiplayer, the
  switch to the race does the search again for all the cars, in the order of the list (`sub_4647E0`): outside the port.
  **H**
- The order of the searches is that of the first placings: the session's list, in the order of the slots (the player,
  slot 0, then the opponents). **M** (the order of the list and of the placings at the start of the session is deduced).

### 6.3 The championship (`sub_4D9BA0`, `sub_4727F0`, `sub_5BE880`)

- `sub_4D9BA0` is a virtual method of the spinner `APP_SpinBox_CH_NumOpponents` (class `sub_4D9B50`, value tied to
  the championship's option `Opponents`, `dword_7562D8`): it reads again `Max Opponents` (19 without the key) and `Min Championship
  Opponents` (2 without the key), brings the value **first to the minimum** (if it is below), otherwise to the maximum, writes it
  into the option (whose setter bounds to 0..103) and displays it. **H**; that it is called at the display and at each
  click (and not at the click only): **M**.
- The creation of the season (`sub_4727F0`) copies the option as it is (no bound of its own) and draws as many
  opponents. CREATE SEASON being on the spinner's page, the season starts from the bounded value. **H** for the copy,
  **M** for the sequence.
- `sub_5BE880` (the search for the keys `Max Opponents` and `Min Championship Opponents`) looks first in the `Season`
  block whose value is the name taken from the path `dword_75288C` (name of the file without extension), then in the rFm. The
  decompiler does not show which node each search walks: **M**. Installed files: `AE86CLUB` and `Lienz2006`
  have `Min Championship Opponents = 5` in their season (3 at the root for Lienz2006); `OWChallenge06` has `Max Opponents
  = 23` in the seasons Trainer1 and Trainer2 (21 at the root).

### 6.4 Add AI (`sub_4C2150`, `sub_4C2170`)

- `sub_4C2150`: the button acts when the session is **not a race** and `Value` (the number of vehicles of the
  session's list) is **strictly below** the bound (field +0x124 = min(`Max Opponents` + 1, 104), 20 without the key).
  `Value` counts the player (he is in the list); the safety car is not in it; a Boot decrements it. **H**

### 6.5 The alternative grid `[ALTGRID]`

- **Reading** (`sub_41CFE0`, `sub_41A960`): a second table of `startinggrid` cells, allocated with the grid, filled
  by the section `[ALTGRID]` like `[GRID]` (`GridIndex`, `Pos`, `Ori`); for both grids, a `GridIndex` beyond
  103 is left aside. **H**
- **Choice** (`sub_41B4E0`): a cell that `[GRID]` does not give is extrapolated **from `[GRID]`** (§3.2), without looking at
  `[ALTGRID]`; a cell that `[GRID]` gives is taken in `[ALTGRID]`, **as it is (even zero)**, when the flag of
  the AIW (+0x1EC) is not zero. **H**
- **The flag** is set at each start of a session (`sub_41E420`) from the steward's "start location" (+0x108,
  `dword_9D4B78`), which the setting up of a race session (`sub_489470`) resets to 0 then reads in the key of the type of
  start: `StandingStartLoc` (type 0), `FormationStandingStartloc` (1) or `RollingStartLoc` (2, and 4 which is brought back to it),
  GDB then rFm, integer number. **H**
- **The AI**: at the reset of an AI (`sub_4304B0`, the one that also draws the two oscillation numbers), its path
  (the two branch fields +0x5988 / +0x598C) equals this start location in a race session (or without a current
  waypoint), otherwise the branch of its current waypoint. The location is therefore a branch number of the AIW: 1, the pit
  lane. **H** for the assignment; its use to choose the waypoints: **M**.
- **The exit at red**: the pit exit is red (state 2) from the setting up of a race (`sub_489470`) and
  turns green with the race (`sub_488900`); "Exiting Pits Under Red" (`sub_560490`) is examined only at the crossing of
  `XPITOUT` by a car marked "in the pits" (byte +2032 of its pit object): a car placed on its cell
  is not. **H** for the condition, **M** for the meaning of the byte. No AI is held at the exit (the hold
  of the AI at the exit light is an adaptation of the port, `spec_tick.md`).
- `sub_46A390` (reset of the standings of a car): in a race, location 0 and standing start → a field +0x10 at 2,
  otherwise 0; meaning not identified.
- **Installed files**: `Jacksonville500`, `Orchard_Lake_Oval` (`FormationAndStart=2`, `RollingStartLoc=1`) and
  `Joesville_Speedway` (`RollingStartLoc = 1`) have an `[ALTGRID]` of 102 cells (two files in the pit lane, on
  either side of the line of branch 1 at Jacksonville500, flat where the track's grid follows the banking); the 34
  other installed AIW have the header `[ALTGRID]` without a cell and no non-zero start location (`Essington_Long`:
  `RollingStartLoc = 0`). The default start of these ovals is therefore **rolling, from the pit lane**.

## 8. Group names of more than 31 characters (16 November 2026, third pass) [H]

(Note of 22 November 2026: there is no §7, the sections go from §6 to §8; the number is kept, the code and the docs may cite §8.)

`sub_483220` keeps the name of each line of `PitGroupOrder` in an allocated string (`sub_60CE50`), copied from the value of the document's node, itself read in 255 characters at most (`sub_60D920`, buffers of 256). The name compared (`sub_480190`, `_stricmp`) is the copy of the VEH's `PitGroup` in the slot (+23746), **63 characters at most** (`sub_47F690`); the VEH keeps it in 64 bytes (+0xB8, `sub_47D9D0`). A group of 32 to 63 characters is therefore recognised; beyond 63, never. The limit of 31 was that of the port (`rfm.h`, an array of 32): raised to 64 characters (a longer name cannot equal the slot's copy of 63).
