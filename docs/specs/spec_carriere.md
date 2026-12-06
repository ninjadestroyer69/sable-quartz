# Clean-room specification — Career: multipliers, earnings, totals of the `.cch`, draw of the opponents (rFactor 1.255)

16 November 2026. Behaviour note for rfvita (Vita and PC). It describes what a profile's career earns and counts
(credits, experience, totals of `[CAREER]`, track statistics, odometer of the cars) and the draw of the opponents
(`sub_471B20`, "GenerateOpponents") in all modes, then compares with the port and gives a porting plan. It complements
`spec_championnat.md` (§6 above all, whose **M** it resolves) without copying it.

**Sources.**
- `rFactor.exe` 1.255, private copy `menus3_idaB\rf.i64` (queries `o01` to `o22`). Read for the behaviour
  only. The `sub_XXXXXX`, `dword_XXXXXX` and offsets are **landmarks**; no listing is reproduced.
- Series: the eight `rFm\*.rfm` (credit and experience keys, root and `Season` blocks); the `GameData\Locations\**\*.gdb`
  (none has a multiplier, nor `Max Vehicles Per Class`, nor `Max Vehicles`); `GameData\Talent\*.rcd` (21 files,
  key `QualifyingAbility`).
- Player: `UserData\xfg\xfg.PLR` (`Settings Type=3`, `QUICK Race Length=0.50000`, `Run Qualify=1`, `Private Test Day=1`,
  `Starting Pos=0`, `QUICK AI Driver Strength=95`), the six `UserData\xfg\*.cch`.
- Related notes, not copied: `spec_championnat.md` (§3.1 mid-session flag, §3.5 points, §3.6 search, §6),
  `spec_reglages.md` part E (E.0 options per mode, E.1 `Starting Pos` and grid, E.3 season block),
  `spec_menus_avant_piste.md` (§4.1 paths, §4.2 right to drive, §6.3 POSSIBLE OPPONENTS), `spec_nombre_adversaires.md`
  (§2), `spec_penalites.md` (§2.4–2.5 fines and disqualifications), `spec_menus_seance_options.md` (§2.6 and §2.9 Restart
  Race), `spec_speed.md` §3.1 (C_L′), `spec_cameras.md` §5 and `spec_controle_ia.md` (control type).
- Port (read only): worktree `agent-a524a12215707a227`, `game/career.c`, `career.h`, `apps.c` (`pool_fill`,
  `ai_nth`, `champ_rfm_season`, `open_mod`, purchases and sales), `ai.c` (talents, Add AI), `race.h`, `results.h`,
  `particles.c` (shared table), `gamerand.h`, `content.c`.

**Confidence.** **H**: seen in the exe or in the files. **M**: deduced (adjacency, data, role of a field), not seen in
full. **B**: low.

**Vocabulary.**
- *Career*: the profile's career object (`unk_756934`), one per rFm (`<rFm>.cch`).
- *Mode*: the value of `Settings Type` (`dword_755B88`): 1 test day (Test Day, PLR prefix `PRACT`), 2 quick
  race (`QUICK`), 3 Grand Prix weekend (`GPRIX`), 4 championship (`CHAMP`), 5 multiplayer (`MULTI`), 6 replay (`RPLAY`).
- *Session*: 0 test day, 1–4 practice, 5 qualifying, 6 warm-up, 7 race.
- *CURNT value* of an option per mode: the current copy, that of the current mode (`spec_reglages` E.0).
- *Field*: the number of cars of the session, player included (`Value`, `dword_756A70`).
- Fields of a car: place +15648, grid +15640, laps completed +15608, best lap of the session +15724, finish
  status +15652 (0 racing, 1 finished, 2 retired, 3 disqualified), control type +8116 (−1 empty, 0 local player, 1 AI,
  2 remote, 3 replay), P/W +14332 (§2.4: the maximum power-to-weight ratio, W/kg, §10; Corrected on 22 November 2026: this said C_L′), path of the VEH +23824.
- *The game's rounding*: §2.1.

---

## 0. What to remember

1. **24 multipliers** (12 "Exp" / "Money" pairs) = (value of the key, else 1.0) × `BaseCreditMult`, looked up in
   the GDB block of the current event, then the `Season` block of the current season, then the root of the rFm. **H**
2. **They are read only when the career loads** (loading of the profile, change of rFm), never at each race
   nor when a season is chosen. The `Season` block used is that of the current season **at that moment**: the
   installed season `BaseCreditMult` (Panoz 4 and 20, OWChallenge06 10, 75 and 100) only apply after a reload of
   the career with that current season (in practice: restart the game). **H**
3. **Session earnings**: race → `Win…` and `Points…`, qualifying → `Pole…`, with the mode's group: quick race and Grand
   Prix "Single", championship "Career", multiplayer "Multi", test day and replay **nothing**. Given at the end of the
   session if the mid-session flag is set. **H**
4. **Formulas** (r = share of the time driven under the player's control; F = strength of a car, §2.4): race
   W = r × (0.01 + ΣF behind) × (128 winner, else 32); points P = pts × (0.01 + ΣF behind) × r × 192 ÷ (0.1 +
   number behind); qualifying: pole r × ΣF behind × 32, else r × ΣF behind × (share of the cars behind that have a
   time) × 8. **H**
5. **Strength** F = (1 + (a − 1) ÷ 0.65) × (P/W of the car ÷ P/W of the player)³ (P/W: +14332, §10), a = current `AI Driver Strength` ÷ 100
   (1 for a remote human), capped at 1.5 except for a finished car. The 0.65 comes from the option's **minimum** (70).
   **H**
6. **Other flows**: each timed lap of the player brings 0.15 × the reference time of the AIW's lap (× `LapExp…`,
   `LapMoney…`), **in all modes**; a fine takes away `FineMoneyMult` × amount; a disqualification takes away
   `FineMoneyMult` × 2 % of max(credits; 5,000); `FineExpMult` is never read. **H**
7. **Rounding and bounds**: value as a float then x87 conversion (to nearest, even on a tie); additions saturated at
   2,147,483,647 / −2,147,483,648. **H** (rounding mode at run time: **M**, §8)
8. **`[CAREER]`**: 22 keys in a fixed order. At the **start** of a race: `TotalRaces`, `AvgStartPosition`,
   `TotalRacesWithAI` and `AvgOpponentStrength` (if `Opponents` > 0), `AvgRaceDistance`, `TotalPoles` (grid 1, Grand Prix and
   championship). At the **finish**: `AvgFinishPosition`, `TotalWins`, `TotalPointsScored` (Grand Prix and championship). At
   each **end of session**: `TotalLaps` and `[PLAYERTRACKSTAT]`. `TotalLapRecords` and `AbortedSeasons` never change.
   Nothing during a replay. **H**
9. **`[VEHICLE]`**: `MetersDriven` += distance of the player's car when the weekend unloads; `MoneySpent` = purchase
   price, + price of the upgrades bought, − their price on sale; the `ID` of a bought car is the **smallest
   free integer**. **H**
10. **Draw**: candidates = vehicles of the filter plus "!NO_AI", without an unlock test, sorted by `Description` without case;
    each draw takes at random (the game's `rand()`) among the **least drawn** candidates (the player's car starts with
    2 or 3 draws ahead); then ascending sort by `QualifyingAbility` + noise ±0.2 (1.0 without a talent), ties
    **reversed**. Same draw in test day, quick race, Grand Prix (at each loading of a weekend), Add AI and at the
    creation of a season. More opponents than vehicles: they come back in turn. **H**
11. **The port** has no multiplier, no earning, no update of the totals, of `[PLAYERTRACKSTAT]` and of `MetersDriven`; the
    fines are only shown; its opponents are the first N of the pool in the catalogue's order (in a
    loop), without chance, without weight, without sort (§5).

---

## 1. Multipliers (`sub_4738D0`)

### 1.1 What `sub_4738D0` does: reset of the career object (H)

In this order:
1. The lists are emptied: seasons, track statistics, and the two vehicle lists (+40 and +60, §3.7).
   `AIRealism` = −1.0, `SinglePlayerAIStrength` = `MultiPlayerAIStrength` = −1.
2. `DriveAnyUnlocked` (root of the rFm): "no", "false", "0" → 0; **"all"** or "2" → 2; any other value, or no
   key → 1. (Correction of `spec_menus_avant_piste` §4.2: the second string is "all", not "yes".)
3. `Experience` = `StartingExperience`, `Money` = `StartingMoney` (integers, `atol`; 0 without a key; root of the rFm, **M** on the
   node: the search is a direct child of an implicit node, the root in all installed rFm); "credits
   changed" flag = 0.
4. B = `BaseCreditMult` (search of §1.3; 1.0 without a key).
5. The 24 keys of §1.2, each: (value `atof`, else 1.0) × B, stored as a 32-bit float.
6. `CurSeasIndex` = 0, `AbortedSeasons` = 0, all totals and averages of `[CAREER]` = 0.

The `.cch` is read just after (§1.4) and replaces what it holds (experience, credits, totals…). The multipliers, for their part,
are **not** in the `.cch`.

A key present but empty (`atof("")` = 0) gives a multiplier **0**; an absent key gives 1.0 × B.

### 1.2 The keys, in reading order (H)

| Key | Field | Used for |
|---|---|---|
| `BaseCreditMult` | (local) | factor of all the others |
| `LapMoneyMult`, `LapExpMult` | +136, +132 | laps (§2.8) |
| `FineMoneyMult`, `FineExpMult` | +144, +140 | fines (§2.9); **`FineExpMult` is read by nothing** |
| `ChampMoneyMult`, `ChampExpMult` | +152, +148 | end of season (§2.7) |
| `PoleSingleMoneyMult`, `PoleSingleExpMult` | +160, +156 | qualifying, modes 2 and 3 |
| `PoleCareerMoneyMult`, `PoleCareerExpMult` | +168, +164 | qualifying, mode 4 |
| `PoleMultiMoneyMult`, `PoleMultiExpMult` | +176, +172 | qualifying, mode 5 |
| `WinSingleMoneyMult`, `WinSingleExpMult` | +184, +180 | race, modes 2 and 3 |
| `WinCareerMoneyMult`, `WinCareerExpMult` | +192, +188 | race, mode 4 |
| `WinMultiMoneyMult`, `WinMultiExpMult` | +200, +196 | race, mode 5 |
| `PointsSingleMoneyMult`, `PointsSingleExpMult` | +208, +204 | points, modes 2 and 3 |
| `PointsCareerMoneyMult`, `PointsCareerExpMult` | +216, +212 | points, mode 4 |
| `PointsMultiMoneyMult`, `PointsMultiExpMult` | +224, +220 | points, mode 5 |

In each pair, the "Exp" is stored before the "Money" and it is the experience that is credited first (§2.1).

### 1.3 Where a key is looked up (`sub_5BE880`) (H)

The search of `spec_championnat` §3.6, case-insensitive, direct children only, the first found wins:
1. the event block of the **current track** in the GDBs (internal section `SeasonRaces`);
2. the `Season = <name>` block of the rFm, where name = last element of the current season (`dword_75288C`, the `Season` string of the
   PLR) without extension;
3. the **root** of the rFm.

No `DefaultScoring`. No installed GDB has these keys: only steps 2 and 3 count with the installed files.

### 1.4 When (H)

`sub_4738D0` is called only by:
- `sub_459960` (**loading of the career**: reset, then reading of the `.cch`, `sub_4755C0`), itself called by:
  - `sub_45C070`, the **loading of the profile** (start of the game, change of profile): the rFm and the season of the PLR are
    set first (`sub_4577B0` → `sub_4654D0`), then `sub_459960` is called **a second time**: the season is therefore
    that of the PLR's `Season`;
  - `sub_4654D0`, when the **rFm file** really **changes** (spinner RACING SERIES of the profile, multiplayer…): the career is
    loaded **before** the new season is set, so with the previous season name (normally absent from the
    new rFm → values of the root);
- `sub_4EB2B0`, the **creation of a profile**.

Nothing reads them again afterwards: not CREATE SEASON, not Resume, not the choice of a season in CAREER_SEASON_SELECT, not NEXT RACE
(`sub_4654D0` with the same rFm reloads nothing, `spec_championnat` §2.2), not the start of a weekend, not a race. The
current track at the moment of loading (that of the menu) provides step 1.

**Consequence** (H by the call chain): a Panoz player who creates "Panoz Racing Series" and races at once earns
with the values of the root (× 1). After quitting then restarting the game (the PLR keeps `Season="Panoz Racing Series"`),
**all** multipliers are × 4, in all modes (quick race included), until the next loading of the
career with another season. The port must reproduce this rule (§6, step 3), not read the season at each race.

### 1.5 Installed values (H)

The 24 multipliers are 1.0 at the root in the eight rFm, except `FineExpMult` = 0.0 (no effect, §1.2).
`BaseCreditMult` root 1.0 everywhere, and in `Season` blocks:

| rFm | Season `BaseCreditMult` | `StartingMoney` | `StartingExperience` | `DriveAnyUnlocked` |
|---|---|---|---|---|
| AE86CLUB | — | 100,000 | 0 | (absent → 1) |
| ANY_DEV_ONLY | — | 5,000,000 | (absent → 0) | 1 |
| Lienz2006 | — | 5,000 | 0 | 2 |
| NSCRS06 | — | 500 | 0 | 0 |
| OWChallenge06 | Trainer2 10.0; Factor 3 75.0; Formula IS 2006 100.0 | 1,250 | (absent → 0) | 0 |
| Panoz | Panoz Racing Series 4.0; GT2 Trophy 20.0 | 3,000 | 0 | 0 |
| RALLYWORLD4 | — | 33,331,250 | (absent → 0) | 0 |
| SRGrandPrix05 | — | 500 | 0 | 0 |

---

## 2. Money and experience earnings

### 2.1 Common bricks (H unless stated)

- **Adding experience** (`sub_46EDB0`) or **credits** (`sub_46EDE0`) of an integer d: signed 32-bit addition,
  **saturated** (d ≥ 0 and overflow → 2,147,483,647; d < 0 and overflow → −2,147,483,648). The credits also set the
  "credits changed" flag (+128), even for d = 0.
- **Conversion** (`sub_433340`): a 32-bit float converted to an integer by the x87 integer store instruction, with the
  current rounding mode: to nearest, **even** on a tie (13.5 → 14; 12.5 → 12). A value outside the range
  of 32-bit integers gives −2,147,483,648 (the x87's "indefinite" value): a gigantic earning would become a loss (case
  unreachable, to keep as it is). Rounding mode at run time: **M** (§8).
- **Crediting a pair** (Exp and Money multipliers, value v): `Experience` += conversion(multExp × v), then `Money` +=
  conversion(multMoney × v); each product is made then stored as a 32-bit float before the conversion.
- **Group of the mode** (`sub_4712D0`, for `Win…`, `Points…`, `Pole…`): mode 2 or 3 → "Single" pair; 4 → "Career";
  5 → "Multi"; other (0, 1 test day, 6 replay) → **nothing**.

### 2.2 Share driven by the player r (H)

Each car has two counters: a (+23576) and b (+23572). The world loop (`sub_4625A0`), at each of its passes,
for each car whose speed exceeds 1 m/s (|v|² > 1), adds **0.125** to a if the car's control type
is 0 (local player), else to b. Both are reset to 0 at the start of **each session** (`sub_47F840`, called by the
session restart `sub_461680` ← `Game::Restart`, and by the setting up of a car `sub_480B90`).

r = a ÷ (a + b) for the player's car: 1 if he drove it all, less if he handed over to the AI (Toggle AI Control,
`spec_controle_ia.md`). If a + b = 0 (the player never drove faster than 1 m/s): **no earning** from race or qualifying.
(Correction of `spec_championnat` §6.3: these are not shares of distance but driving times.)

### 2.3 Valid car (H)

`sub_47FC20`: there is a player car and the car designated as the player's is indeed that of the player's
slot (same identifier). The race, qualifying and end-of-season earnings require it.

### 2.4 Strength of a car (`sub_4713E0`) (H unless stated)

1. a = **CURNT** `AI Driver Strength` (integer, %) × 0.01; if the car's control type is **2** (remote human,
   multiplayer), a = 1.
2. f = 1 + (a − 1) ÷ (1 − m × 0.005), where m is the **minimum** of the option `AI Driver Strength` ("min" field of the
   CURNT entry, `dword_755614`, registered with default 95, minimum 70, maximum 120): m = 70, so **f = 1 + (a − 1) ÷ 0.65**.
3. q = P/W(car) ÷ P/W(player) if a player car exists and its P/W > 0, else q = 1. **Corrected on 22 November 2026**: +14332 is the car's maximum
   **power-to-weight ratio**, fixed for a car and its setup (§10, "Correction of §2.4"; `spec_championnat` §13 No. 9); what
   follows is the first reading, kept as history: "C_L′ (+14332) is the **effective downforce coefficient** recomputed by the physics at each pass (base value of the car, reduced in a
   wake; writes in `sub_593820` and `sub_5A1630`, `spec_speed.md` §3.1; it is the "F" of `spec_peloton.md`). The
   value **of the moment** of the computation is read. Same model, outside a wake: q = 1."
4. F = f × q³; if the car's finish status is 0, 2 or 3 and F > 1.5: F = 1.5. A **finished** car (status 1)
   is not capped.

f according to the option: 70 → 0.538; 80 → 0.692; 90 → 0.846; 95 → 0.923; 100 → 1; 110 → 1.154; 120 → 1.308.

The AIs therefore **all** have the same strength for the same model: the driver's talent does not enter into it.

### 2.5 Race (`sub_4721B0`) (H)

Conditions: valid player car, a + b > 0. Let p be the player's place.
1. For each other car of the field whose place is **greater** than p (classified behind, whatever its
   status): S += F(car), n += 1. Starts: S = 0.01; then C = 0.1 + n.
2. **Win**: W = r × S × 128 if p = 1, else r × S × 32 → `Win…` pair of the group.
3. **Points**: P = pts × S × r × 192 ÷ C, where pts = points of the player in this race (`spec_championnat` §3.5, computed
   the same in all modes: `SeasonScoringInfo` looked up GDB → `Season` → root; 0 under the lap minimum of 60 %,
   0 if disqualified) → `Points…` pair of the group.
4. W then P, even when zero.

### 2.6 Qualifying (`sub_472050`) (H)

Same conditions. For each car classified behind the player: S += F; if it has a best lap > 0, Fq += 1 ÷ field
(number of cars of the session, player included). Starts S = 0, Fq = 0. Pole (p = 1): V = S × r × 32; else
V = S × Fq × r × 8 → `Pole…` pair of the group.

### 2.7 End of season (`sub_472320`) (H)

`spec_championnat` §6.2: V = √(number of races) × S × (512 sole champion, 256 tied, 128 otherwise), S = strengths of the
active opponents with fewer points (half with equal points), strength = §2.4 of the car of the slot
`OriginalGridPosition` at the moment of the computation. Then the pair `ChampExpMult` / `ChampMoneyMult` (§2.1, without a mode group).
Computed when the **last** race is carried to the season (`sub_472A10`), whether the mid-session flag is set or not
(the race is always carried, `spec_championnat` §3.1).

### 2.8 Laps (`sub_46EE20`, from the crossing of the line `sub_46A5C0`) (H unless stated)

At each lap completed by a car of **control type 0** (local player), if the lap counts (field +0x78 of the lap
record non-zero, **M** on its exact meaning), if its time is > 0 (timed lap: the out lap from the pits has none)
and if the **reference time of the lap** T (AIW object +0x1B8, `flt_74B658`, estimate of the AI's lap, `spec_penalites.md`,
`spec_freins_moteur.md`) is > 0: v = 0.15 × T, pair `LapExpMult` / `LapMoneyMult` (§2.1). **No test of mode or of
session**: test day, practice, qualifying, warm-up, race, multiplayer.

### 2.9 Fines and disqualifications (H)

- **Fine** of amount X (`sub_467030`, called by the penalties, `spec_penalites.md` §2.5; only if the car's finish
  status is 0, there is a reason and the car belongs to the local player): `Money` += conversion(−`FineMoneyMult` ×
  X); D = credits before − credits after; if D > 0: message "Fined D Credits: reason" (D with thousands separators)
  and D is added to the fines total of the car's record. Example: "Speeding In Pitlane" outside a race, X = 100 + 50k.
- **Disqualification** (`sub_467D60`): finish status = 3 (nothing if it already is); for the local player with a reason:
  X = 0.02 × max(credits; 5,000), same debit, message "Disqualified: reason (-D credits)". (Resolves the uncertainty of
  `spec_penalites.md`: the deduction is real.)
- `FineExpMult` is never read: the experience never goes down.

### 2.10 Purchases and sales (reminder, H)

- **Entry fee** of a season: `spec_championnat` §1.2.
- **Purchase of a car** (`sub_474570`): purchase test (`sub_46F830`), `Money` −= `BaseVehiclePrice` of the VEH, new
  owned car with `MoneySpent` = that price and **`ID` = the smallest integer ≥ 0 that no car of the two lists
  uses** (after the sale of `ID` 1 among 0, 1, 2, the next purchase takes 1 again).
- **Purchase of an upgrade** (`sub_46FBB0`): `Money` −= price, `MoneySpent` += price; any level of a type, its whole price, an `Incremental` type's in order; the level is then owned and installed (`spec_physique_inventaire` §3.4).
- **Sale of an upgrade** (`sub_46FC20`): `MoneySpent` **−=** price (integer), `Money` += conversion(price × the type's
  `ResaleValue`, 0.5 when the file gives none) (§2.1; `spec_physique_inventaire` §3.4: the field +32 of the type, read
  on 30 November 2026).
- **Sale of a car**: `spec_menus_avant_piste` §4.3.
- **Starting cars** (`sub_474BE0`, at the **first write** of a new career, when the `.cch` does not exist):
  for each `StartingVehicle` key of the root, the words (separators ",", space, tab) get ".veh" if they
  do not have it; only those remain that name **exactly** (without case) the file of a known vehicle; if any remain,
  a draw `rand() % count` chooses the car, bought **free of charge** (credits and experience raised to the maximum during
  the purchase then given back), `MoneySpent` = 0, `FreeVehicle` = 1; the first line drawn becomes the PLR's car and
  `SinglePlayerVehicle` (continued: `spec_menus_avant_piste`).
- An entry widget has hidden codes that change credits and experience (`sub_4C3BB0`): out of scope.

### 2.11 Who gives what, and when (H unless stated)

`sub_4596C0` ("session earnings"): if the mid-session flag is set (`byte_9D4B82`, `spec_championnat` §3.1; reset to 0
at each start of session by `Steward::Restart`): session 5 → qualifying (§2.6); session 7 → race (§2.5); other → nothing;
then, in mode 4, the session is carried to the season.

| Moment | Path | What is given |
|---|---|---|
| Passage qualifying → warm-up (Next Session or chaining), **all modes** | `sub_4647E0` → `sub_4596C0` | qualifying |
| Closing of the weekend outside a championship (LEAVE TRACK, quit) | `DynMan::Post` (`sub_462CE0`, mode ≠ 4) → `sub_4596C0` | the current session: qualifying (5) or race (7) |
| End of a championship race (LEAVE TRACK, change of mode) | `sub_4BCBC0` → `sub_4596C0` | race, then end of season if last race (§2.7) |
| **Restart Race** (button of the monitor, car exit menu, command, Esc before the green) | flag `byte_AB8AE7`, then end of the real-time loop `sub_4BD440` | in a race: **race** if the mid-session flag is set, then the places take the grid number again |
| Timed lap of the player | `sub_46A5C0` → `sub_46EE20` | laps (§2.8) |
| Penalty, disqualification | `sub_467030`, `sub_467D60` | debit (§2.9) |

Consequences:
- A Restart Race after mid-race pays the abandoned race, then the restarted race pays again at its end
  (an oddity to keep).
- Leaving a weekend in practice or in warm-up: no session earning. Leaving during a qualifying: the qualifying is paid at the
  closing if the flag is set.
- In quick race or Grand Prix, leaving in the middle of a race pays the race **with the places of the moment** (no simulation
  of the end outside a championship), if someone reached mid-race.

### 2.12 Worked examples (H for the formulas; floats rounded like the game)

Quick race (mode 2, "Single" pair), 10 cars, same model outside a wake (q = 1), the player drove it all (r = 1),
`SeasonScoringInfo` 10-8-6-5-4-3-2-1, multipliers 1.0:

| Case | AI strength | S | C | W | P | Total (experience and credits, each) |
|---|---|---|---|---|---|---|
| 3rd (6 points) | 1.0 (option 100) | 7.01 | 7.1 | 224.32 → **224** | 6 × 7.01 × 192 ÷ 7.1 = 1,137.40 → **1,137** | 1,361 |
| 1st (10 points) | 1.0 | 9.01 | 9.1 | 1,153.28 → **1,153** | 1,901.01 → **1,901** | 3,054 |
| 3rd | 0.923 (option 95) | 6.4715 | 7.1 | 207.09 → **207** | 1,050.03 → **1,050** | 1,257 |
| 1st | 0.923 | 8.3177 | 9.1 | 1,064.66 → **1,065** | 1,754.94 → **1,755** | 2,820 |
| last, 0 points | — | 0.01 | 0.1 | 0.32 → 0 | 0 | 0 |

Qualifying of the same 10 cars (all timed): 3rd, option 100: S = 7, Fq = 0.7, V = 7 × 0.7 × 8 = 39.2 → **39**;
pole: V = 9 × 32 = **288**; with the option 95: 36.18 → **36** and 265.85 → **266**.

Panoz championship (mode 4, "Career" pair), career loaded with "Panoz Racing Series" current (B = 4): each value
above × 4 before the conversion (3rd at 100 %: W = 897.28 → 897, P = 4,549.59 → 4,550). End of a season of 6 races,
sole champion ahead of 9 opponents of strength 1: V = √6 × 9 × 512 = 11,287.25 → **11,287** (× `ChampMult` × B).

Laps: T = 90 s → v = 13.5 → **14** experience and 14 credits per timed lap (multipliers 1).

Fine of 100 and disqualification with 2,900 credits: −100 each (2 % of 5,000).

---

## 3. `[CAREER]` and other blocks of the `.cch`

### 3.1 Writing (`sub_474F20` → `sub_46F310`) (H)

Header line of the game's text files, `[CAREER]`, then **exactly** these 22 keys in this order (no blank line
after):

| # | Key | Format | Field |
|---|---|---|---|
| 1 | `Experience` | `%d` | +120 |
| 2 | `Money` | `%d` | +124 |
| 3 | `CurSeasIndex` | `%d` | +228 |
| 4 | `SinglePlayerVehicle` | `"%s"` | +80 |
| 5 | `SinglePlayerFilter` | `"%s"` | +88 |
| 6 | `MultiPlayerFilter` | `"%s"` | +96 |
| 7 | `AIRealism` | `%.4f` | +104 |
| 8 | `SinglePlayerAIStrength` | `%d` | +108 |
| 9 | `MultiPlayerAIStrength` | `%d` | +112 |
| 10 | `AbortedSeasons` | `%d` | +232 |
| 11 | `TotalLaps` | `%d` | +236 |
| 12 | `TotalRaces` | `%d` | +240 |
| 13 | `TotalRacesWithAI` | `%d` | +244 |
| 14 | `TotalPointsScored` | the game's number (`%.1f` without ".0", `spec_championnat` §1.5) | +248 (float) |
| 15 | `TotalChampionships` | `%d` | +252 |
| 16 | `TotalWins` | `%d` | +256 |
| 17 | `TotalPoles` | `%d` | +260 |
| 18 | `TotalLapRecords` | `%d` | +264 |
| 19 | `AvgStartPosition` | `%f` | +268 |
| 20 | `AvgFinishPosition` | `%f` | +272 |
| 21 | `AvgRaceDistance` | `%f` | +276 |
| 22 | `AvgOpponentStrength` | `%f` | +280 |

Then the `[VEHICLE]` of the list +40 then of the list +60 (§3.7), the `[CAREERSEASON]` (`spec_championnat` §1.5,
`spec_reglages` E.3), the `[PLAYERTRACKSTAT]` (§3.6), and a final blank line. Line endings CR LF.

A key of `[CAREER]` that is unknown is not read back, so not written again: the game loses it at the next save.

### 3.2 Reading (`sub_475150`) (H)

Keys compared without case (the reader compares names in capitals); integers read as integers, `TotalPointsScored` and
`AIRealism` as floats, the four averages by `atof`. Absent key: the value of the reset (§1.1). The sections
`[VEHICLE]`, `[CAREERSEASON]`, `[PLAYERTRACKSTAT]` have their own readers.

### 3.3 Each key: when and how it changes (H unless stated)

| Key | New career | Changes… |
|---|---|---|
| `Experience` | `StartingExperience` | §2 (earnings), never downwards |
| `Money` | `StartingMoney` | §2 (earnings, fines, purchases, sales, entry fee) |
| `CurSeasIndex` | 0 | `spec_championnat` |
| `SinglePlayerVehicle`, filters | starting car, filters | menus (`spec_menus_avant_piste`) |
| `AIRealism`, `…AIStrength` | −1 at the reset | copied from the PLR at the save (`spec_reglages` E.3; **M**, not followed here) |
| `AbortedSeasons` | 0 | **never** (no reference to its field nor to its address outside reset, reading, writing) |
| `TotalLaps` | 0 | end of each session (§3.6) |
| `TotalRaces` | 0 | start of a race (§3.4) |
| `TotalRacesWithAI` | 0 | start of a race if CURNT `Opponents` > 0 (§3.4) |
| `TotalPointsScored` | 0 | finish of a race, modes 3 and 4 (§3.5) |
| `TotalChampionships` | 0 | end of a season won (`spec_championnat` §4.2) |
| `TotalWins` | 0 | finish, place 1, all modes (§3.5) |
| `TotalPoles` | 0 | start of a race, grid 1, modes 3 and 4 (§3.4) |
| `TotalLapRecords` | 0 | **never** (only the display reads it) |
| `AvgStartPosition` | 0 | start (§3.4) |
| `AvgFinishPosition` | 0 | finish (§3.5) |
| `AvgRaceDistance` | 0 | start (§3.4) |
| `AvgOpponentStrength` | 0 | start if `Opponents` > 0 (§3.4) |

Exclusions common to §3.4–3.6: there must be a player car, and **no replay playback** (`dword_7508EC` ≠ 2, set to 2
by the loading of a replay).

### 3.4 Start of a race (`sub_4711E0`, called by `Steward::Restart` `sub_489470` at the start of each session) (H)

Only if the session that starts is the **race** (7). g = grid number of the player (+15640) at that moment.
1. `TotalRaces` += 1; n = new value.
2. `AvgStartPosition` (A): n = 1 → A = g (without a bound); n ≥ 2 → A = ((n − 1) × A + g) ÷ n, then bounded to [1; 104].
   (n = 0: nothing.)
3. If **CURNT** `Opponents` > 0 (the option, not the real number of AIs on track): k = `TotalRacesWithAI`; `TotalRacesWithAI` =
   k + 1 (if k + 1 = 0 by overflow: 1); `AvgOpponentStrength` = (k × old + s) ÷ (k + 1), s = CURNT `AI Driver Strength`
   (%), then bounded to [70; 120].
4. `AvgRaceDistance` (A), x = 100 × CURNT `Race Length` (fraction of the reference distance, whatever `Race Finish
   Criteria`): n ≥ 2 → ((n − 1) × A + x) ÷ n; **n = 1 → A + x** (the old value is not multiplied by 0: with a
   new career A = 0, so x); then bounded to [1; 200]. (n ≤ 0: division by n, infinite or negative, then bound.)
5. `TotalPoles` += 1 if the mode is 3 or 4 and g = 1.

A **Restart Race** starts the race session again by the same path (`Game::Restart` → `Steward::Restart`): the restarted
race counts one more start (**M** on the exact path of the restart, H on the fact that every start of session goes
through this function).

### 3.5 Finish of a race (`sub_471260`) (H)

Called by `Steward::Post` (`sub_48D5C0`, unloading of the weekend) **if the mode is not 4**, and by the championship
handling `sub_4BCBC0`. Only if the session is the race at the moment of the call. p = place of the player.
1. `AvgFinishPosition` (A), n = `TotalRaces` (already increased at the start): n ≥ 2 → ((n − 1) × A + p) ÷ n; **n = 1 → A + p**;
   n ≤ 0 → division by zero (infinite), so 104 after the bound; then bounded to [1; 104].
2. `TotalWins` += 1 if p = 1.
3. Mode 3 or 4: `TotalPointsScored` += points of the player (`spec_championnat` §3.5, float value).

Outside a championship, leaving in practice or in qualifying counts nothing; leaving in a race counts the place of the moment. A Restart
Race counts no finish (`Steward::Post` does not happen).

### 3.6 `TotalLaps` and `[PLAYERTRACKSTAT]` (`sub_474690`) (H unless stated)

**When**: at the closing of each session — passage to the next session (`sub_4647E0` → `sub_463490`), Restart Race and
Esc before the green (`sub_463490` by `sub_4C21D0`, `sub_482F60`, `sub_4BD440`, `sub_4BC7C0`), and unloading of the weekend
(`Steward::Post`). `sub_463490` acts only in the game states 4 and 5 (`dword_9C8144`, **M**: real time) and also writes the
results file. A session is counted only once. Player car, no replay.

**What changes** (L = laps completed by the player in the session, +15608; t = his best lap of the session, +15724):
1. The block of the **current track** (landmark `dword_9D5C64`, **M** on the string compared) is looked up; absent, it is created from
   the track's record: `TrackName` = name of the event (in capitals in the player's files: `LIENZ_RHC`,
   `BRIANZA_JR`), `TrackFile` = path without extension (`GAMEDATA\LOCATIONS\LIENZ\LIENZ_RHC\LIENZ_RHC`). No track: go
   to point 4.
2. The class records updated, created if needed (laps 0, time −1): **`*`**, then the **class as configured**
   of the owned car (upgrades installed; rule of `spec_menus_avant_piste` §4.3, `upgrades_class` of the port;
   `Hammer6`, `GTS`, `rtSchool`, `AE86 Levin N2` with the player), if it is not empty.
3. For each: laps += L; if t > 0: best = t if the best is ≤ 0 or greater; in qualifying (5), same rule for
   the qualifying; in a race (7), same rule for the race.
4. `TotalLaps` += L (even without a track).

A record therefore exists as soon as a session was closed on the track, even with 0 laps.

**Writing**: `[PLAYERTRACKSTAT]`, `TrackName=<name>` and `TrackFile=<path>` (without quotes), then one line
`ClassRecord="<class>",<laps>,<best>,<qualifying>,<race>` per record (times as `%.4f`, −1.0000 without a time), in the order
of creation; no blank line between the blocks.

**Reading** (`sub_4734E0`): `Trackname`, `TrackFile`; old keys `TotalNumLaps` (integer ≥ 0 → laps of `*`) and
`BestLapTime` (> 0 → best of `*`), record `*` created if needed; `ClassRecord`: class between quotes then
",integer,float,float,float" (four values required, else the line is ignored). A block whose track already
exists is thrown away.

### 3.7 `[VEHICLE]` (H unless stated)

Format (`sub_46D2F0`): `ID=%d`, `File="%s"`, `Skin="%s"`, `MetersDriven=%d`, `MoneySpent=%d`, `FreeVehicle=%d` (0 or 1),
`Seat=(%.3f,%.3f)`, `Mirror=(%.3f,%.3f)`, `UpgradeList:`, one line per upgrade, a blank line.

- **`MetersDriven`**: at the unloading of the weekend (`DynMan::Post`, `sub_481980` for each car), for the player's
  (valid) car: the owned car with the same VEH path gets + conversion(distance covered during the weekend,
  +15568), first bounded to [0; 20,000,000]; unsigned addition, an overflow gives 4,294,967,295 (written "-1").
  **M** on the unit (metres according to the name) and on the reset of +15568 (per loading of a car).
- **`MoneySpent`**, **`ID`**, **`FreeVehicle`**: §2.10.
- Two car lists (+40, +60) are written one after the other; the second is not identified (**M**), the free
  `ID` is looked up in both.

### 3.8 Display (H unless stated)

- BASICPROFILEPAGE, `APP_UNIQUE_DISPLAY_TRACKSTATS`: `[PLAYERTRACKSTAT]` (`spec_menus_avant_piste` §3.4, already ported).
- Two widgets of the exe show the totals (`sub_4E2E40`: "Experience (Laps): ", "Starts: ", "Avg. Starting
  Position: ", "Avg. Finish Position: " as `%.1f`, "Pole Positions: ", "Points: ", "Wins: ", "Lap Records: ",
  "Drivers Champiionships: " [sic]; `sub_4C0610`: the same list with `AvgRaceDistance` and `AvgOpponentStrength` and without
  `TotalLapRecords`). Their classes are linked to no gizmo of the installed `UI.OSC` (**M**: class name not established;
  no widget name of the OSC suggests these totals). Nothing to draw in the port.

### 3.9 Check on the player's files (H)

`RALLYWORLD4.cch` (one race in Grand Prix, `Settings Type=3`): `TotalRaces=1`, `TotalRacesWithAI=1`, `AvgStartPosition=1`
and `TotalPoles=1` (started first in mode 3), `AvgRaceDistance=50` (= 100 × `QUICK Race Length` 0.5), `AvgOpponentStrength=95`,
`AvgFinishPosition=5`, `TotalWins=0`, `TotalPointsScored=0` (5th but under 60 % of the laps), `TotalLaps=1`; `Money`
= 33,331,250 − 100 (a fine of 100, for example "Speeding In Pitlane"); `Experience=0` (no timed lap,
best times −1, and nobody at mid-race). `Panoz.cch`: 3,000 − 100 (fine, or disqualification at 2 % of 5,000). The
other careers have `TotalRaces=0` and `TotalLaps` equal to the laps of the `ClassRecord="*"`.

---

## 4. Draw of the opponents (`sub_471B20`, "GenerateOpponents")

### 4.1 Callers (H)

| Caller | When | N | Vehicles "already taken" | Filter |
|---|---|---|---|---|
| `sub_472580` (from `DynMan::Init` `sub_4612F0`) | loading of **each** weekend: test day, quick race, Grand Prix (not in a championship nor in a replay: list already fixed, `byte_756C24`) | field − 1 (player) | the PLR's car (`Vehicle File`, `String1`) | opponent filter (`sub_457AE0(0)`, `spec_menus_avant_piste` §6.3) |
| `sub_4727F0` (CREATE SEASON) | once, at the creation of the season | CHAMP `Opponents` | the owned car of the season | `Vehicle Filter` season then root (`spec_championnat` §1.3) |
| `sub_4D8E70` (Add AI, modes 1 to 3) | one click | 1 | **all** the cars of the session | opponent filter |
| `sub_52FF90` | multiplayer | — | — | out of scope |

- Test day with `Private Test Day` = 1: field = 1, **no draw** (`sub_472580`).
- Field: `spec_nombre_adversaires` §2. At the loading of the profile, it is the mode's `Opponents` + 1, bounded to
  [1; `Max Vehicles` of the track's GDB, 104 without a key] (`sub_45C070`); no installed GDB has this key (complements
  `spec_nombre_adversaires`, **M** on the other writes of the field).
- After the draw (quick race…): the opponent of rank k (after the sort, from 0) goes to slot k + 1 (player at 0),
  AI control type; then the grid without qualifying (`Starting Pos`, `spec_reglages` E.1). Add AI: the first free
  slot. Championship: the entry k (`spec_championnat` §1.3).

### 4.2 The candidates (`sub_47C580`, mode 1) (H unless stated)

1. The filter gets "!NO_AI" (option 1); **no unlock test** nor ownership test; no team filter.
2. For each vehicle of the rFm's vehicle database, in the order of the database: if its classes (field +952 if it is
   filled, else `Classes` of the VEH, whose words the game sorts in alphabetical order without case at reading; **M** on what
   fills +952) pass the filter (grammar `sub_477AB0`, `spec_menus_avant_piste` §6.3; **M** on the space before
   "!NO_AI"), the vehicle is a candidate.
3. The candidates are **sorted by the `Description`** of the VEH (field +504; without a key: "#" + `Number` (4 characters at most) +
   space + `Team` (50 at most)) by a merge sort on a list, comparison **without case**; on a tie it is the
   **right** element that goes first (two equal `Description` come out in the reverse order of the database).
4. No candidate: journal message "No vehicles exist that satisfy filter passed to GenerateOpponents", **0**
   opponents (and NO_OPPONENTS in the menus).

### 4.3 Starting weights and caps per class (H)

- Each candidate has a **weight** (twice its number of draws), 0 at the start. For each "already taken" vehicle whose
  path is that of the candidate (without case): + 2, and + 1 more if this path is also the PLR's `Vehicle File`.
  - Quick race: the player's car starts at **3** (2 + 1).
  - Championship: the season's car starts at 3 if it is also the PLR's car, else 2.
  - Add AI: each car on track adds 2 (3 for the player's); a car absent from the track goes first.
  (Correction of `spec_nombre_adversaires` §2.5: it is the **same vehicle** that starts higher, not its class.)
- **`Max Vehicles Per Class`** is looked up as a **child of the GDB block of the current event** (not in the rFm: correction
  of `spec_nombre_adversaires` §2.5); each of its children "class = maximum" gives a counter, initialised with the
  already taken vehicles of that class (class = whole word in `Classes`, comparison without case; taken vehicle not found:
  message "Could not find vehicle data for player"). No installed file has this section.

### 4.4 The N draws (H)

For each of the N draws:
1. Caps: for each candidate and each capped class whose counter exceeds the maximum **strictly** (excess
   e = counter − maximum), if the candidate is of that class, its weight rises by steps of 1,024 to at least e × 1,024
   (a cap of 2 therefore lets **3** cars of the class be drawn before penalising, an oddity to keep).
2. m = smallest weight; c = number of candidates of weight m; i = **the game's** `rand()` % c; the i-th candidate of weight m,
   in the order of §4.2, is drawn.
3. Its weight += 2; each class counter it belongs to += 1.
4. A line {vehicle, sort key (§4.5)} is added at the end of the list.

`rand()` is that of the game's C library (`gamerand.h`, seed set when the mod loads); it also serves
`Starting Pos` = 0 and the starting cars (§2.10).

The draw returns N as soon as there is at least one candidate.

### 4.5 Sort key (`sub_46CD80`) (H)

Driver = the `Driver` of the VEH (`Driver1` replaces it if it exists; field +248, `spec_championnat` §1.3). In the talent
database (`.rcd` files: one block per driver name), the block of that name (without case) and its key `QualifyingAbility`
("average position in qualifying"):
- found: key = `QualifyingAbility` + u × 0.4 − 0.2, u = next value of the **shared table** of 256 values
  `rand()/32767` (one-byte counter, that of the effects: `particles_u` of the port);
- driver empty or not found: key = **1.0**, without drawing from the table.

The 21 `.rcd` of `GameData\Talent` are the drivers of the original series; the cars of mods without a talent all have 1.0.

### 4.6 Final sort (`sub_471480` → `sub_4703F0`) (H)

**Ascending** merge sort of the list (first half = integer part of n/2 elements); on a tie, the **right** element
goes first. Consequence: with equal keys, the order is **the reverse of the order of the draw** (all cars without a talent:
the quick race grid without qualifying is the draw reversed). Rank 0 = smallest key = best qualifier.

### 4.7 Fewer vehicles than N (H)

No cap on N. The weights rise by 2 per draw: each vehicle comes back **in turn**, the order of each round
being drawn at random. Example, quick race, 5 candidates including the player's car P (weight 3), N = 9: 1st round = the 4
others in a random order (weight 2); 2nd round = the 4 others again (weight 4); the 9th draw takes **P** (alone at weight
3). With N = 4: the 4 others, never P. With a starting weight of 2 (championship with another car in the PLR), P enters
the 2nd round on a par with the others.

### 4.8 What the port does (reading, H)

`apps.c`: `pool_fill` makes the pool of the rFm's vehicles that pass `rfm_admits` and the filter + "!NO_AI", **in
the catalogue's order**; `ai_nth(k)` returns `pool[k % size]`; `apps_ai_count` gives N. So: no chance, no weight,
the player's car treated like the others, no sort by `Description` nor by talent, no cap per class; the
first N of the pool (in a loop beyond), redone at each weekend but identical; Add AI (`ai.c`) takes
`ai_nth(N)`, the next one; championship: same pool (the season's `Vehicle Filter`), no draw at the creation. The name
of the AI is the catalogue's label (`apps_ai_info`, "#number driver" according to `content.c`), not `Driver1`/`Driver`;
`QualifyingAbility` is read nowhere (`ai.c` reads other keys of the `.rcd`).

---

## 5. Differences of the port

Corrected on 22 November 2026: this table is the port of 13 November 2026, before the porting; the career was ported on 16 November 2026
(manual "Championship and career (the game's rule)"; `race.c` gives each car's P/W through `ai_power_weight`). Kept as history.

| Point | Game | Port | State |
|---|---|---|---|
| Multipliers | §1: 24 keys × `BaseCreditMult`, search GDB → `Season` → root | no key read (`rfm.c`) | absent |
| Moment of reading | loading of the career (profile, change of rFm) | — | absent |
| `DriveAnyUnlocked` | "all" or "2" → 2 | `atoi` (`rfm.c`), "all" → 0 | wrong |
| Rounding | x87 conversion to nearest even | `round_money` = floor(x + 0.5) for the sales | partial |
| Saturation of credits and experience | §2.1 | direct additions | partial |
| Race and qualifying earnings | §2.5–2.6, §2.11 | none | absent |
| r (time under the player's control) | §2.2 | no counter | absent |
| Strength | §2.4 (option, minimum 70, (P/W)³, cap) | —; P/W per car not exposed | absent |
| End of season | §2.7 | none | absent |
| Lap earning | §2.8 | none | absent |
| Fines, disqualifications | `FineMoneyMult` debit | message only (`race.c`, own texts, `spec_penalites`) | partial |
| Restart Race | pays the race if mid-race | — | absent |
| `[CAREER]` at writing | 22 keys, fixed order and formats, unknown keys lost | lines kept as read (fields for 7 keys), missing keys added in the game's order | partial |
| Totals at the start | §3.4 | never changed | absent |
| Totals at the finish | §3.5 | never changed | absent |
| `TotalLaps`, `[PLAYERTRACKSTAT]` | §3.6 | text kept as it is, read for the display (`career_track_stats`, `stats_text`), never updated | partial |
| `MetersDriven` | §3.7 | read, never increased | absent |
| `MoneySpent` at the sale of an upgrade | − price | − price (`career_sell_upgrade`) | ok |
| `ID` of a bought car | smallest free integer | largest + 1 (`add_owned`) | wrong |
| Starting cars | draw among the words that name a VEH | draw among all the words (`grant_starting_vehicles`) | partial |
| Candidates of the draw | filter + "!NO_AI", without unlock, `Description` order | `car_in_pool` (+ `rfm_admits`), catalogue order | partial |
| Draw | weights, `rand()`, caps per class | `pool[k % size]` | wrong |
| Player's car | penalised (weight 2 or 3) | like the others | wrong |
| Sort | `QualifyingAbility` + noise, ties reversed | none | absent |
| Name of the AI driver | `Driver1`, else `Driver` | catalogue label | wrong (**M** on the effect in `ai.c`) |
| Add AI | draw N = 1, the whole session "taken" | next of the pool | wrong |
| Championship | single draw at the creation | none (`spec_championnat` §8) | absent |
| `Max Vehicles Per Class` | child of the GDB block | — | absent (no effect with the installed files) |
| Display of the totals | widgets absent from the OSC | — | ok |

---

## 6. Porting plan (advised order)

Common code only (`game`), no per-car table smaller than 104, every one of the game's `rand()` through `gamerand.h`,
no case per series. Each step is checked on several installed rFm.

1. **`career.h` / `career.c` — model.** `Career` gets as fields the 22 keys of `[CAREER]` (including `total_points` and the
   four averages as `float`), the 24 multipliers (`float mult[24]`, order of §1.2) and the "credits changed" flag.
   Writing of `[CAREER]` **from the fields**, in the order and formats of §3.1 (`%.4f`, `%f`, the game's number for
   `TotalPointsScored`); drop `lines` (the game loses the unknown keys). `[PLAYERTRACKSTAT]` as a structure: list of
   tracks {name, file, records {class, laps, best, qualifying, race}} allocated on demand; reader and writer of
   §3.6 (old keys, duplicate block thrown away); `career_track_stats` reads the structure. Test: read and write again each of the
   six `.cch` of the player → identical to the byte.
2. **`career.c` — bricks.** `career_add_exp(int)`, `career_add_money(int)` saturated (§2.1); `career_round(float)` = rounding
   to nearest even (`lrintf` in the default mode), −2,147,483,648 out of bounds; `career_pay(pair, float v)` (Exp
   then Money); `career_group(mode)` (§2.1). All the port's changes of credits (purchases, sales, entry fee)
   go through `career_add_money`.
3. **`rfm.c`, `career.c` — multipliers.** A key search function "GDB of the event → `Season` block → root"
   shared with the championship (`spec_championnat` §3.6); `career_load_mults(rfm, season name, track)` = §1.1 (with
   `DriveAnyUnlocked` "all"). Called **only** where the game reloads the career: `career_open` at the loading of the
   profile (season = the PLR's `Season`), in `open_mod` when the rFm changes (season = the **previous** name), and at the creation
   of a profile. Read nothing again at the choice of a season. The port therefore keeps the PLR's `Season` like the game.
4. **`race.c` — session data.** Expose, without changing anything in the simulation: per car the place, the finish status, the
   best lap of the session, the laps, the grid, the control type, the P/W of §10 (Corrected on 22 November 2026: this said the current C_L′;
   today `phys_power_weight` and `ai_power_weight`), the two counters of §2.2 (0.125 per pass of the world loop at more than
   1 m/s, reset to 0 at the start of a session), the weekend distance of the player's car, the mid-session flag
   (`spec_championnat` §3.1), and the reference time of the AIW's lap (`ai.c`). Cost: a few additions per car and
   per pass (`prof:` line unchanged).
5. **New `reward.c` (common list of `cmake/sources.cmake`) — earnings.** `reward_force(car)` (§2.4), `reward_race()`
   (§2.5), `reward_qual()` (§2.6), `reward_season()` (§2.7, `spec_championnat`), `reward_lap(t, T)` (§2.8),
   `reward_fine(X)`, `reward_dq()` (§2.9). Connections of §2.11: passage qualifying → warm-up (all modes), closing of the
   weekend outside a championship, championship handling, Restart Race (earning then places = grid), crossing of the line,
   penalties (with the game's texts, `spec_penalites`). The port has no multiplayer: group 5 never reached; test
   day: lap earnings only.
6. **`race.c`, `career.c` — totals.** At the start of a race session: §3.4; at the end of a race (closing outside a
   championship, championship handling): §3.5; at each closing of a session (transition, restart, unloading):
   §3.6; at the unloading of the weekend: `MetersDriven` (§3.7). No replay (`race_replay_mode_on`), a player car.
   Saving of the `.cch` at the game's moments (`spec_championnat` §7).
7. **`career.c` — purchases.** `ID` = smallest free integer; sale of an upgrade: `MoneySpent` −= price; starting cars:
   draw among the words that name an existing VEH (§2.10); the game's rounding in the resale prices.
8. **`apps.c` (or new `opponents.c`) — draw.** Replace `pool_fill` / `ai_nth` by `opponents_draw(n, taken[],
   n_taken, filter, out[])` = §4.2–4.6: candidates in the order of the port's vehicle database, sorted by `Description`
   (default "#Number Team") without case with the game's tie rule, weights (+2 / +3), class caps read in the GDB
   block, `game_rand() % c`, key `QualifyingAbility` + `particles_u()` × 0.4 − 0.2 (1.0 without a talent), the game's merge sort.
   Tables allocated at the size of the catalogue. Calls: loading of each weekend outside a championship and outside a replay (N =
   field − 1, taken = the player's car, +1 if it is the PLR's `Vehicle File`, always the case in quick race), private test
   day without a draw, Add AI (N = 1, taken = all the cars on track), CREATE SEASON (`spec_championnat` §9
   step 2). The result fixes the slot k + 1 of the opponent of rank k (`ai.c` reads `apps_ai_file`, `apps_ai_info` on
   this table) and the grid order without qualifying (`spec_reglages` E.1). The Vita's cap `~Max Opponents` (`port.h`)
   applies **after** the game's draw; the PC draws exactly like the game.
9. **`ai.c`, `content.c` — driver and talents.** Name of the AI = `Driver1` else `Driver` of the VEH; a function
   `talent_find(name)` (reading of the `.rcd` already done in `apply_talent`) that also returns `QualifyingAbility`.
10. **Tests** (Vita3K, Brianza_JR): quick race on Brianza_JR with OWChallenge06 (`rtSchool`) or SRGrandPrix05
    (Hammer): after a race, check `TotalRaces`, `AvgStartPosition`, `AvgRaceDistance` (= 100 × `Race Length`),
    `AvgOpponentStrength`, `TotalLaps`, the block `BRIANZA_JR`, `MetersDriven`, `Experience` / `Money` = earnings of §2.12
    recomputed from the results file; journal of the draw (fixed seed of `autotest.txt`): same list of VEH and same
    grid order for an equal seed, the player's car absent as long as N ≤ candidates − 1.

---

## 7. Check values

- Strength factor according to the option: §2.4. Examples of earnings: §2.12.
- Averages after two races (new career): grids 1 then 5 → `AvgStartPosition` = 3; finishes 5 then 2 →
  `AvgFinishPosition` = 3.5; `Race Length` 0.5 then 1.0 → `AvgRaceDistance` = 75; strength 95 then 100 →
  `AvgOpponentStrength` = 97.5.
- Draw, quick race, 5 candidates including the player's car, N = 9: each other car twice, the player's
  once (the last drawn).
- `.cch` of the player: §3.9.

---

## 8. Uncertainties

1. **x87 rounding mode at run time**: the exe never calls `_controlfp` and does not create the Direct3D
   device itself (no `CreateDevice` string in the exe); the mode is the one the rendering library leaves (Direct3D 9
   without `FPU_PRESERVE`: 24-bit precision, rounding to nearest). The exe alone cannot tell; to check in game on
   a value ending in .5 (reference time of 90 s: 13.5 → 14 expected).
2. Exact meaning of the field +0x78 of the lap record ("the lap counts") for the lap earning (§2.8).
3. Unit and reset of the distance +15568 (`MetersDriven`, §3.7).
4. String that identifies the track of a `[PLAYERTRACKSTAT]` block (`dword_9D5C64`: name or path of the current track).
5. Content of the field +952 (replacement classes) and space before "!NO_AI" in the filter (§4.2).
6. Order of the vehicle database (order of the folder walk): counts only for two equal `Description`.
7. Exact path of the restart of a race (Restart Race) up to `Steward::Restart` (one more start counted, §3.4).
8. Second car list of the career (+60) and node of the keys `StartingMoney` / `DriveAnyUnlocked` (root assumed).
9. Classes of the two widgets of totals (§3.8).
10. Writes of the field other than the loading of the profile (`spec_nombre_adversaires`).
11. Multiplayer (`sub_52FF90`, "Multi" pair): out of scope.

---

## 9. Landmarks

Career `unk_756934`: seasons +0, track statistics +20, cars +40 and +60, `SinglePlayerVehicle` +80, filters +88
and +96, `AIRealism` +104, AI strengths +108/+112, `DriveAnyUnlocked` +116, `Experience` +120, `Money` +124, credits changed
+128, multipliers +132…+224, `CurSeasIndex` +228, `AbortedSeasons` +232, totals +236…+264, averages +268…+280.
Options: `Settings Type` `dword_755B88`, `AI Driver Strength` CURNT value `dword_75560C` / minimum `dword_755614`,
`Opponents` CURNT `dword_756248`, `Race Length` CURNT `flt_75602C`, `Vehicle File` `String1` (0x7527FC), season
`dword_75288C`, field `Value` (0x756A70), cars `dword_756A78`, player car `dword_756A6C` / `dword_756A68`,
presence `byte_73476D`, replay `dword_7508EC`, session `*dword_9C814C`, state `dword_9C8144`.

Multipliers: `sub_4738D0`, `sub_474A00` (constructor), `sub_459960`, `sub_45C070`, `sub_4577B0`, `sub_4654D0`,
`sub_4EB2B0`, `sub_5BE880` / `sub_5BE730` / `sub_476C70`, `sub_60D3A0`.

Earnings: `sub_433340` (conversion), `sub_46EDB0` / `sub_46EDE0` (additions), `sub_4712D0` (group), `sub_471380` / `sub_4713A0` /
`sub_4713C0` (Pole, Win, Points), `sub_4713E0` (strength), `sub_4721B0` (race), `sub_472050` (qualifying), `sub_472320` /
`sub_46EEA0` (season), `sub_46EE20` / `sub_46A5C0` (laps, `flt_74B658`), `sub_46EE70` / `sub_467030` / `sub_467D60`
(fines), `sub_4596C0`, `sub_4647E0`, `sub_462CE0`, `sub_4BCBC0`, `sub_4BD440` (`byte_AB8AE7`), `sub_4BC7C0`,
`sub_482F60`, `sub_4C21D0`, `sub_47FC20` (valid car), counters +23572/+23576 (`sub_4625A0`, `sub_47F840`), P/W +14332 (called C_L′ before §10)
(`sub_593820`, `sub_5A1630`).

Totals: `sub_46F310` (writing `[CAREER]`), `sub_475150` (reading), `sub_474F20`, `sub_489470` (`Steward::Restart`) →
`sub_4711E0` → `sub_4700A0` / `sub_470240` / `sub_4701B0`; `sub_48D5C0` (`Steward::Post`) → `sub_471260` → `sub_470120`;
`sub_463490` → `sub_474690` / `sub_473F60` / `sub_478CA0`; `sub_4734E0` (reading `[PLAYERTRACKSTAT]`); `sub_46D2F0`
(`[VEHICLE]`); `sub_481980` (`MetersDriven`); `sub_474570`, `sub_46FBB0`, `sub_46FC20`, `sub_4731D0`, `sub_474BE0`
(purchases, sales, starting cars); display `sub_4E2E40`, `sub_4C0610`.

Draw: `sub_471FE0` → `sub_471B20`; `sub_472580` (from `sub_4612F0`), `sub_4727F0`, `sub_4D8E70`, `sub_52FF90`;
candidates `sub_47C580` (database `unk_9D4308`, filtered list `dword_9D4354`), sort `sub_479930` / `sub_479600` / `sub_4779E0`;
VEH record `sub_47D9D0` (+0 path, +112 `Number`, +120 `Team`, +248 `Driver`, +504 `Description`, +696 `Classes`, +1208
`BaseVehiclePrice`, +1212 `UnlockExperience`); class `sub_46CE10`; key `sub_46CD80` (`QualifyingAbility`, table
`flt_B23C54` / `dword_B23C50`); sort `sub_471480` / `sub_4703F0` / `sub_46EF10`; list `sub_46F130` / `sub_46F170`; grid
`sub_470B20`.

---

## 10. Uncertainties resolved (16 November 2026, afternoon)

**Sources.** Private copies `menus3_idaB\rf.i64` (queries `b1`, `b2`) and `menus3_idaC\rf.i64`
(`c1`, `c2`), read for the behaviour only.

### No. 1 of §8 — Rounding mode of the x87 (H)

- No code of the exe changes the x87 control word for good: each `fldcw` outside the C library is
  taken in a "save (`fnstcw`) / set / restore" pair around a local conversion; the control functions
  of the C library (landmarks 0x65B8D7, 0x65B954) are called only by the library itself.
- Correction: the exe creates the Direct3D object itself (`Direct3DCreate9` imported, called by `sub_5EEFE0`). Direct3D 9 without
  `D3DCREATE_FPU_PRESERVE` sets single precision **and rounding to nearest**; with this flag, the C library's starting
  control word (rounding to nearest) stays. The flags passed to `CreateDevice` (so the precision,
  24 or 53 bits) were not read: no effect on the rounding.
- `sub_433340` is the direct conversion of the 32-bit float to an integer under this mode.
- **Rule**: rounding to nearest, **even on a tie** (13.5 → 14; 12.5 → 12), as §2.1 said.

### Correction of §2.4 — the field +14332 is not the C_L′ (H)

Its only writer is the physics function that remakes the engine and downforce tables at the preparation of the car
(`sub_598D90`, physics object = slot + 4, field +0x37F8): it stores there the maximum, over 128 points spread from 0 to
the engine's bound (+12668 of the physics object), of the product rpm × torque at full throttle (`sub_597450`) × a factor of
the object (+10460). It is therefore the car's **maximum power** (as `spec_championnat` §13 No. 9 says), fixed for
a car and its setup, the same for two cars with the same engine. **Precision (16 November 2026)**: the torque is taken
at full throttle, limited rpm (setting × step + base, +0x317C) and intake air of 62.5428 m/s; the factor +10460 is
1 / (mass + 0.5 + penalty of the aids + 0.74 × fuel): +14332 is the maximum **power-to-weight ratio** (W/kg). It is 0
before the first preparation; remade at the loading (`sub_5A71A0`), at the preparation of the player's car
(`sub_59D750`) and at the rebuilds of tables. Port: `phys_power_weight` (`physics.c`), `ai_power_weight` (`ai.c`). Readers: the strength (`sub_4713E0`, cube of the
ratio), the lap minimum (`sub_46EA10`, square root of the ratio when the car is less powerful than the first) and
`sub_42D9D0` (comparisons between cars, not followed). The writes of `sub_593820` / `sub_5A1630` cited in §2.4 aim at
another field.

### §2.8 — earning of a lap (H)

`sub_46EE20`(v) credits `Experience` with the conversion of `LapExpMult` × v, then `Money` with that of `LapMoneyMult` × v
(bricks of §2.1) and returns the experience earned. The meaning of the field +0x78 of the lap record ("the lap counts") stays
**M** (not read).
