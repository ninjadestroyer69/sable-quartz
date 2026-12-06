# Clean-room specification — Championship: season, weekend, points, standings, end of season (rFactor 1.255)

15 November 2026. Behaviour note for rfvita (Vita and PC). It describes, in words, the whole cycle of one of the game's
championship seasons: creation, preparation and start of a weekend, what each session carries to the season, the return to the
menus, the standings, the end of the season and the saves, then compares with the port. The draw of the opponents itself
(`sub_471B20`, "GenerateOpponents") is the subject of another note: it only says how the season calls it.

**Sources.**
- `rFactor.exe` 1.255, private copy `menus3_idaA\rf.i64` (queries `c01` to `c52`). Read for the behaviour
  only. The `sub_XXXXXX`, `dword_XXXXXX` and offsets are **landmarks**; no listing is reproduced.
- Interface: `UIData\UI.OSC` (extraction `menus3_tools\osc.json`, 12 layers, 158 pages), `UIData\*.mas` (search for
  font names).
- Series: the eight `rFm\*.rfm` (blocks `Season`, `SceneOrder`, `SeasonScoringInfo`, `EntryFee`…), the 37 event blocks
  of the `GameData\Locations\**\*.gdb` (names only; none contains a points section).
- Player: `UserData\xfg\xfg.PLR`, the six `UserData\xfg\*.cch` (no `[CAREERSEASON]` block: no championship started).
- Related notes, not copied: `spec_menus_avant_piste.md` §1.3 and §5 (career pages), `spec_reglages.md` part E
  (§1 grid and Starting Pos, §3 season block of the `.cch` and its 26 settings, creation of the season), `spec_nombre_adversaires.md`
  §6.3 (bounds of the championship AI DRIVERS spinner), `spec_pc_video.md` §9.15 (videos), `spec_menus_seance_options.md`
  §2.6 (Finish Session, Next Session, LEAVE TRACK), §2.8 (list of the session standings), §3 (results file).
- Port (read only): worktree `agent-af99cf5c2519431d2`, `game/career.c`, `career.h`, `apps.c`, `results.c`,
  `race.c`, `movie.c`, `main.c`; `docs/PORTING.md`.

**Confidence.** **H**: seen in the exe or in the files. **M**: deduced (adjacency, data, role of a field), not seen
in full. **B**: low.

**Vocabulary.**
- *Season*: an object of 45,512 bytes of the career (a `[CAREERSEASON]` block). *Entry*: a driver line of the
  season, `[PLAYER]` or `[OPPONENTnn]` (436 bytes; 103 opponent entries from +8, the player's entry at
  +44916).
- *Slot*: one of the 104 vehicle slots of the session (`dword_756A58`, stride 24,392 bytes).
- *Place*: the car's place in the session standings (field +15648 of the vehicle, 1 = first).
- *Current race*: `CurrentRace` (0 = first race). *Weekend session*: `RaceSession` (1–4 practice 1 to 4,
  5 qualifying, 6 warm-up, 7 race; same numbering as the game's sessions).
- *"Season then rFm" search*: the key search described in §3.6 (`sub_5BE880`).

---

## 0. What to remember

1. **The season keeps its opponents.** At the creation (CREATE SEASON), the game draws N opponents once (N = championship option
   `Opponents`, that of the AI DRIVERS spinner) in the season's `Vehicle Filter` and writes them
   (`[OPPONENT00]`…: driver of the VEH, path of the VEH, starting place = rank of the draw). Each weekend reloads **these**
   cars and these drivers; nothing is drawn again afterwards. The player is the last entry of the starting grid
   (N) and occupies slot N. **H**
2. **The weekend resumes where it was left**: `RaceSession` follows the session (Next Session advances it, skipped sessions
   included); LOAD CIRCUIT starts the weekend at this session. Leaving during practice or qualifying carries nothing to the
   season; the qualifying is carried at the passage qualifying → warm-up. **H**
3. **Leaving a championship race finishes it.** LEAVE TRACK (or the "Yes" of the confirmation of a change of mode)
   simulates the end of the race if a car is still running, carries the results to the season, goes to the next race,
   plays the videos, saves PLR and `.cch`, then opens **CAREER_PAGE_ONE** (and not MAIN MENU). **H**
4. **Points**: place p → the p-th line of `SeasonScoringInfo` (the order counts, the names of the keys do not), only if the
   car completed at least 60 % (`Min Lap Percentage`) of the leader's laps (corrected by the speed of its category);
   disqualified → 0; bonus `OtherScoringInfo` (`MostLapsLead`, `AnyLapsLead`, `FastestLap`, `PolePosition` in qualifying).
   Sections looked up in the event's GDB, then the current `Season` block, then the root of the rFm (**not**
   `DefaultScoring`). The eight installed rFm have only `SeasonScoringInfo` at the root (10-8-6-5-4-3-2-1; NSCRS06
   500…20 over 18 places; ANY_DEV_ONLY 8-5-3-2-1), no `OtherScoringInfo`. **H**
5. **After the race**: place and points of the race in `FinishPositionNN` / `FinishPointsNN` (NN = race), total
   `SeasonPoints`, `CurrentGridPosition` reset to `OriginalGridPosition`, then `PointsPosition` = number of active
   entries that have **strictly** more points (0 = leading, ties shared). After the qualifying: pole → `PolesTaken`
   + 1 and pole points, `CurrentGridPosition` = qualifying place − 1. **H**
6. **End of season**: status 3 when `CurrentRace` reaches the number of lines of the `SceneOrder`. If the player has
   nobody ahead of him (ties included), `TotalChampionships` + 1 and `windrivers.bik`. Reward of money and
   experience (`ChampMoneyMult`, `ChampExpMult`). `AbortedSeasons` is **never** increased by this exe. **H**
7. **Drivers' standings** (CAREER_PAGE_ONE and CAREER NEXT RACE STANDINGS, same lines): "Name ⇥ Team ⇥ Points"
   (team = `Team=` of the VEH; points as `%.1f` without ".0", with the thousands separator ","), one line per entry,
   sorted by decreasing points **according to the integer part read up to the comma** (oddity: at 1,000 points and
   more, "1,480" sorts as 1). Ties: order of insertion (player first, then opponents in the order of the
   slots). No header, no selectable line. **H**
8. **SEASONSTATUS**: "N/A" without a season, "Not Started" (race 0 and session 1), "k / n Races Completed",
   "Finished". **NEXT RACE** is **hidden** unless the current season has status 2; it prepares the race (track and cars
   of the season) before opening CAREER_NEXT_RACE. **H**
9. **Absent pages**: `CH_POSTRACEDRIVERSTANDINGS`, `CHAMPIONSHIP MAIN`, `CH_RESUME` do not exist in `UI.OSC`; the
   widgets that open them (`APP_Button_CH_Advance*`, `APP_Button_PostRaceNavigation`, the championship variant of
   `APP_Button_TeamDriver`) cannot be reached in a championship with this OSC. `POST RACE MONITOR` is never opened
   (neither the exe nor the OSC names it). Nothing to port from these paths. **H**
10. **Saves**: the `.cch` (and the PLR) is written at each exit from a championship session (after the race
    handling) and at the general saves of the profile; neither CREATE SEASON, nor Resume, nor NEXT RACE, nor Next Session
    writes. **H**
11. **The port** plays no calendar: season created without opponents, AIs drawn again at each weekend from the pool,
    nothing carried to the season, `CurrentRace` never advanced, LEAVE TRACK → MAIN MENU, standings absent, `Points` of the
    results at 0, end-of-race videos not connected (§8).

---

## 1. Creation of a season

### 1.1 Sequence (H)

CAREER_SEASON_SELECT → Create → CAREER_VEHICLE_SELECT (CONTINUE keeps the car, `dword_73C280`) →
CAREER_OPTIONS_SELECT → **CREATE SEASON** (`APP_BUTTON_CH_NEWSEASON`): the class action (`sub_4CF5D0`) calls
`sub_472BE0`(name of the season chosen in the list, `dword_75288C`; identifier of the car kept), then the OSC opens
CAREER_PAGE_ONE. The warnings (CAREER_NO_VEHICLE_FOR_SEASON, CAREER_OVERWRITE_SEASON_WARNING) are made before, by
Create (`sub_4EC550`, spec_menus_avant_piste §5.2).

### 1.2 `sub_472BE0`: the season in the career (H)

1. Among the career's seasons, **the first** that has the same name (without case) **and** status 2 is removed from
   the list and destroyed (`sub_470350`, with freeing). It is counted nowhere (no `AbortedSeasons`). The
   finished seasons (status 3) of the same name stay.
2. The owned car of the given identifier is looked up in the career's `[VEHICLE]` (`sub_46F7B0`); its path
   (`File=`) becomes the player's `VehFile`. The game does not check that it exists (the port must refuse cleanly).
3. A new season is built (`sub_470D60`: empty name, 103 empty entries, status 0, `CurrentRace` −1,
   `RaceSession` 1, `RaceOver` 0, the 26 settings at their registration defaults, spec_reglages E.3), then filled
   (`sub_4727F0`, §1.3).
4. It is **added at the end** of the list of seasons (`sub_4714C0`).
5. **Entry fee**: among the `Season` children of the rFm's root, the one whose value is the name (without case);
   its key `EntryFee` (integer) is **taken from the credits** (`Money`, saturated at −2,147,483,648; "credits changed" flag
   set). No test of funds here: it is the list of seasons that forbids "Insufficient Funds". No `EntryFee` or no
   block: nothing.
6. `CurSeasIndex` = rank of the new season in the list (the last).
7. **Nothing is written to disk** (the `.cch` will be at the next save, §7).

### 1.3 `sub_4727F0`: the season's fields and the draw (H unless stated)

- Name; `PlayerVehicleID` = identifier; `SeasonStatus` = 2; `CurrentRace` = 0 (`RaceSession` stays 1, `RaceOver` 0).
- All the entries (player and 103 opponents) are reset (`sub_46D8D0`, values of §1.4).
- **Player**: `Name` = name of the PLR's player (`dword_7526F4`, truncated to 31 characters; M: it is the profile's name, the
  PLR of `xfg` has no name key); `VehFile` = path of the car (point 2 above); `RCDFile` stays empty;
  `OriginalGridPosition` = `CurrentGridPosition` = **N**; `ControlType` = 0; `Active` = 1.
- **N** = championship option `Opponents` (`dword_7562D8`), copied without a bound: it is the value that the AI
  DRIVERS spinner of CAREER_OPTIONS_SELECT has already bounded to [`Min Championship Opponents`; `Max Opponents`]
  (spec_nombre_adversaires §6.3).
- **Filter of the draw**: the key `Vehicle Filter` looked up in the current `Season` block then at the root of the rFm (the
  first found wins). If none exists: a string of the PLR (`dword_75674C`, M: `CHAMP Allowed Vehicles`) followed
  by a space (B: case never met, the eight installed rFm have a root `Vehicle Filter`).
- **Draw**: `sub_471FE0` → `sub_471B20`(N, one "player's" car = the player's path, filter). Detail in the note
  on the draw. Without a car that passes the filter: journal message "No vehicles exist that satisfy filter passed to
  GenerateOpponents", no opponent.
- **Opponents**: for k from 0 to N−1, the k-th car of the drawn list (already sorted by the draw, spec_reglages E.1:
  `QualifyingAbility` + noise) fills entry k: `Name` = driver of the VEH (key `Driver`, the first driver, field
  +0xF8 of the vehicle's record), `VehFile` = path of the VEH as the vehicle list keeps it (field +0; M: same
  form as the `File=` of the `[VEHICLE]`, relative to the game's folder), `RCDFile` = "", `OriginalGridPosition` =
  `CurrentGridPosition` = k, `ControlType` = 1, `Active` = 1. If fewer than N cars are drawn, the remaining entries
  stay inactive.

### 1.4 The fields of an entry (H)

| Key of the `.cch` | Field | Reset (`sub_46D8D0`) | Player created | Opponent k created |
|---|---|---|---|---|
| `Name` | +0, string | (unchanged; empty in a new season) | name of the player | `Driver` of the VEH |
| `VehFile` | +8, string | same | path of the owned car | path of the VEH |
| `RCDFile` | +16, string | same | "" | "" |
| `FinishPositionNN` | +24, 48 integers | −1 | −1 | −1 |
| `FinishPointsNN` | +216, 48 floats | −1.0 | −1.0 | −1.0 |
| `SeasonPoints` | +408, float | 0 | 0 | 0 |
| `PointsPosition` | +412 | 0 | 0 | 0 |
| `PolesTaken` | +416 | 0 | 0 | 0 |
| `OriginalGridPosition` | +420 | **not reset** (not initialised in a new season; the port will set 0) | N | k |
| `CurrentGridPosition` | +424 | 0 | N | k |
| `ControlType` | +428 | −1 | 0 (player) | 1 (AI) |
| `Active` | +432, byte | 0 | 1 | 1 |

`OriginalGridPosition` also serves as the **slot number** of the car in the session (§2.4, §3.3). `RCDFile` is
filled by no path read (M: reserved).

### 1.5 Format of the `[PLAYER]` / `[OPPONENTnn]` blocks (H)

**Writing** (`sub_46D730`, called by the season writer `sub_46DFD0` after the 26 settings):
1. the header line: `[PLAYER]` always; then, for each **active** opponent entry in the order of the
   slots 0 to 102, `[OPPONENT` + number of the **slot** on at least two digits (`%2.2d`: 00…99, then
   100, 101, 102) + `]`. The inactive entries are not written (gaps in the numbering are possible);
2. `Name="…"`, `VehFile="…"`, `RCDFile="…"` (quotes, raw value);
3. for n = 0, 1, … as long as `FinishPosition[n]` ≥ 0 and n < 48: `FinishPosition%2.2d=%d` then `FinishPoints%2.2d=%s`;
   the first negative position stops the list;
4. `SeasonPoints=%s`, `PointsPosition=%d`, `PolesTaken=%d`, `OriginalGridPosition=%d`, `CurrentGridPosition=%d`,
   `ControlType=%d`, `Active=%d` (0 or 1);
5. a blank line. After the last entry, the season writer adds the blank line that closes the
   `[CAREERSEASON]` block (spec_reglages E.3).

**Numbers as `%s`** (`sub_5BD740` without a separator): rounded to one decimal (`%.1f`), then ".0" removed: 10 → `10`,
12.5 → `12.5`, 0 → `0`, −1 → `-1`. Line endings CR LF like the whole `.cch`.

**Reading** (`sub_46D490`, called by the season reader `sub_46DB00`): `[PLAYER]` → the player's entry;
`[OPPONENT` followed by a number → **the entry of that number** (no bound in the game: the port will ignore a number > 102).
Lines read up to the block's blank line. Keys without case (M on the mechanism: the reader compares names in
capitals): `NAME`, `VEHFILE`, `RCDFILE` (strings); `FINISHPOSITION` followed by a number n ≤ 47 (integer);
`FINISHPOINTS` + n ≤ 47 (float); `SEASONPOINTS` (float); `POINTSPOSITION`, `POLESTAKEN`, `ORIGINALGRIDPOSITION`,
`CURRENTGRIDPOSITION`, `CONTROLTYPE` (integers); `ACTIVE` (integer, ≠ 0 → active). Absent key: the construction
value stays (table of §1.4).

### 1.6 Example at the creation (check values, H for the form, M for the names)

Career `Panoz.cch` (credits 2,900, `GTS_11` owned, `ID=1`), season "Panoz Racing Series" (`EntryFee = 2500`,
`Vehicle Filter = |Esperante EspGTS`, `Max Opponents` 23 root, `Min Championship Opponents` 5 root), AI
DRIVERS spinner at 9: credits 400 after CREATE SEASON, `CurSeasIndex=0`, and in the block:

```
[PLAYER]
Name="xfg"
VehFile="GAMEDATA\VEHICLES\PANOZ\ESPGTS\MENDEZRACING\GTS_11.VEH"
RCDFile=""
SeasonPoints=0
PointsPosition=0
PolesTaken=0
OriginalGridPosition=9
CurrentGridPosition=9
ControlType=0
Active=1

[OPPONENT00]
Name="<Driver of the 1st VEH drawn>"
VehFile="<its path>"
RCDFile=""
SeasonPoints=0
PointsPosition=0
PolesTaken=0
OriginalGridPosition=0
CurrentGridPosition=0
ControlType=1
Active=1

… [OPPONENT01] to [OPPONENT08] …
(final blank line of the season block)
```

No `FinishPosition` line before the first race.

### 1.7 Resume, Create on a season in progress, Change Season (H)

- **Resume** (`APP_BUTTON_CH_SELECTSEASONRESUME`, `sub_4EC550` type 124): `CurSeasIndex` = the first season of the name
  chosen with status 2. No writing.
- **Create** on a name that has a season with status 2: CAREER_OVERWRITE_SEASON_WARNING; if the player goes on to
  CREATE SEASON, the old one is simply removed (§1.2), without a counter.
- **Change Season** (CAREER_PAGE_ONE): `Do_Page` CAREER_SEASON_SELECT only (OSC).
- A **finished** season stays in the career (status 3); it is no longer "In Progress" in the list; a new
  season of the same name is added beside it. The list of seasons of a career has no cap.

---

## 2. Start of a championship weekend

### 2.1 NEXT RACE (`APP_BUTTON_CH_RESUMESEASON` of CAREER_PAGE_ONE) (H)

- **Visibility** (`sub_4CF600`, update method at each frame): **hidden** (method +0x24, "hide",
  spec_menus_seance_options §1) if there is no current season or if its status is not 2. A finished season therefore keeps
  CAREER_PAGE_ONE without NEXT RACE.
- **Click** (`sub_4C1890` → `sub_4BB5A0`): prepares the current race (`sub_471120` → `sub_470F30`, §2.2), then
  selects again the event according to the PLR's event name (`dword_752758`, which the preparation has just set); then
  the OSC opens CAREER_NEXT_RACE, which therefore shows the track of the current race (picture `thmb.tga`, `track.uit`,
  `APP_TEXTVALUE_CURRENTTRACK`).

### 2.2 Preparing the race (`sub_470F30`, called by `sub_471120` with the current season) (H unless stated)

1. **Season of the rFm**: `sub_4654D0`(current rFm, name of the season, save): same rFm → nothing is reloaded; the name
   of the season becomes the current season of the searches (`dword_75288C`, M: "season" step of spec_reglages E.4).
2. **Event** (`sub_46E350`(`CurrentRace`)): the section `SceneOrder` is looked up "season then rFm" (§3.6); its line
   number `CurrentRace` (0 = first line) gives an **event name**, looked up without case among the event blocks
   of the GDBs read for the rFm (internal section `SeasonRaces`). Not found: journal message "Could not find %s as
   referenced in RFM/season file", then **the first line of the `SceneOrder` that exists** is taken instead
   (`CurrentRace` does not change). Line absent (`CurrentRace` ≥ number of lines) or no `SceneOrder`: nothing is
   chosen. Otherwise the event becomes the current track (`sub_476A10`) and the PLR's scene strings are set
   (`sub_476900`: `Scene File` = path + `.SCN`, `Scene Description` = event name, `AI Database File` = path +
   `.AIW`). The season also keeps a record of the event (+45356: name, path, `QualifyLaps`, `QualifyTime`, `RaceLaps`,
   `RaceTime` read in the GDB, −1 without a key, and the player's place at this race if it was already run); no widget
   of the installed OSC reads it (M).
3. **Player's car**: the owned car with the same path as his `VehFile` (without case) provides its upgrades;
   the player's `ControlType` forced to 0.
4. **Each active entry** (`sub_46D930`, player then the 103 opponents, whose `ControlType` is forced to 1):
   slot = `OriginalGridPosition`; the VEH is found by its path (the full path, else the file name
   alone, without case) and loaded into the slot (upgrades for the player); driver name of the slot =
   `Name`; path of the VEH = `VehFile`; **grid place = `CurrentGridPosition` + 1**; control = `ControlType`.
5. The slots after the last one (from "number of active opponents + 1" to 102) are emptied (control −1). The game
   assumes that there is no gap in the active opponents.
6. CURNT race laps and time recomputed for the chosen track (`sub_459370`, spec_reglages E.2).
7. The PLR's vehicle becomes the season's `VehFile` (`sub_453EB0`: `Vehicle File`, team, original driver, skin
   of the owned car).

The opponents are therefore **always those of the season** (same VEH, same driver name); their talent is read again from the
driver's `.rcd` file as in the other modes (M).

### 2.3 LOAD CIRCUIT in a championship (`APP_BUTTON_CIRCUITSELECT`, `sub_4E3B50` → `sub_4BCB60`) (H)

On CAREER_NEXT_RACE and CAREER NEXT RACE STANDINGS.
1. Right to drive the PLR's vehicle (that of the season after NEXT RACE): refusal → "You are not allowed to drive
   the current vehicle", nothing else.
2. Session set to 1 (`sub_4647E0(1)`), replay flag reset, devices read again if needed.
3. Mode 4: **no** list of possible opponents nor NO_OPPONENTS; `sub_4BCB60`:
   - `sub_459AA0(4)`: CHAMP settings (those of the season) copied to CURNT, `CHAMP Allowed Vehicles` included;
   - state 1 (loading of the track);
   - preparation of the race (§2.2, a second time);
   - `byte_756C24` = 1: **vehicle list already fixed** (no generation of opponents, no `Starting Pos`,
     spec_reglages E.1);
   - session = the season's `RaceSession` (`sub_4647E0`).
4. `Championship.bik` when leaving for the track if the session is the race (spec_pc_video §9.15).

### 2.4 Grid and slots (H unless stated)

- **Slots**: opponent of entry k → slot k; player → slot N (the last). (In the other
  modes the player is slot 0, M.) The order of the slots is that of the ties in several computations
  (§3.5, §5.1).
- **First race**: grid places = opponents 1…N in the order of the draw, player N+1.
- **Practice**: reclassification by car number at the passages to 2, 3, 4 or to the qualifying (spec_reglages E.1);
  it is also what happens if the weekend resumes in qualifying (passage 1 → 5).
- **Qualifying → warm-up**: in a championship, each car takes its qualifying place as its grid place and its best
  lap as its grid time (spec_reglages E.1); the season also notes `CurrentGridPosition` = place − 1 (§3.3).
- **Warm-up → race**: grid renumbered 1…N+1.
- **After the race**: `CurrentGridPosition` = `OriginalGridPosition` for all the entries: the next weekend starts
  again from the order of the draw, player last.
- **Resuming in warm-up** (`RaceSession` 6): no reclassification at the passage 1 → 6; the grid is that of the qualifying
  noted in the season (M: path of the grid at the loading not followed beyond `sub_46D930`).

### 2.5 Sessions of the weekend and `RaceSession` (H)

- The weekend starts at `RaceSession` (1 for a new race).
- **Next Session** (`sub_4BCA80`) in a championship: from practice 1, goes to practice 2 if `Run Practice2`, else to
  practice 3 if `Run Practice3`, else to practice 4 if `Run Practice4`, else to the qualifying; from 2: 3 / 4 / qualifying;
  from 3: 4 / qualifying; from 4: qualifying; qualifying → warm-up; warm-up → race. **Each skipped session advances
  `RaceSession` by one notch** (`sub_472E30`), then the transition itself by one notch: `RaceSession` follows the number of the
  session. Qualifying and warm-up are not skipped in a championship (M: the boxes `Run Qualify` / `Run Warmup` are not
  read on this path; spec_menus_seance_options §2.6). *(Corrected on 16 November: H; `Run Qualify` is indeed read by the
  Next Session button itself, `sub_4D8AC0`, but only to decide to simulate the end of the qualifying; `Run Practice1`
  and `Run Warmup` are never read in a championship; §13 No. 11.)*
- **Advancing** (`sub_472E30`): sessions 1 to 6 → session + 1 and `RaceOver` = 0; session 7 → the race is carried to the season
  if it is not yet (§3.2), then `sub_46E7E0`: if `RaceOver` is 1, `CurrentRace` + 1, status 3 if
  `CurrentRace` ≥ number of lines of the `SceneOrder`, `RaceSession` = 1, `RaceOver` = 0.
- **`RaceOver`**: set to 1 when a session is carried to the season, reset to 0 at the first advance that follows. All the
  paths found advance just after: it is 0 at each save (M: no other path found).

### 2.6 Leaving before the race, resuming (H)

- **LEAVE TRACK** (`APP_BUTTON_BACKTOMAIN`, `sub_4DDB30` type 116): `sub_4BDA30` (§4.1); in mode 4, the page
  **CAREER_PAGE_ONE** and "Reset Main Nav Menu", and the button returns −1: the OSC's `Do_Page MAIN MENU` does not happen.
  Outside a championship: MAIN MENU by the OSC.
- In practice, qualifying or warm-up: nothing is carried (except the qualifying already carried at the passage qualifying → warm-up); `RaceSession`
  is saved; the next LOAD CIRCUIT starts the weekend again **at this session** (practice or qualifying restarted from zero;
  warm-up with the noted qualifying grid).
- **Confirmation of a change of mode** (codes 6, 7, 8, 10, 11, 13 with a session loaded → CHAMPIONSHIP START NEW
  SEASON WANING → Yes = "Run delayed Action"): `sub_4BDA30` once (same handling as LEAVE TRACK, race
  included), then the page of the new mode.
- **Code 9** ("Check, then goto championship") with a session loaded: nothing.
- **Codes 14 and 15** with a session loaded: after confirmation, `sub_4BDA30` is called **twice** (once by
  "Run delayed Action", once in the case 14/15); in a championship race, the second call would carry the
  results again onto the next race. Not reachable with this OSC (code 15: only the pages of the replay studio,
  mode 6; code 14: no widget). The port must do the handling **only once**.
- **Esc in the car** → monitor (`sub_4BC7C0`): nothing on the season. Leaving the car during the race (retirement,
  `sub_4BD440`) gives at once the career race reward (§6.3) if the mid-session flag is set (M).

### 2.7 Paths of the game dead with this OSC (H)

- **`APP_Button_TeamDriver`** (class 139, `sub_4D8710`): in mode 4, `sub_4BD8B0`(name of the current season): session 1,
  **creation of a new season** with the car of identifier 0 (`sub_472BE0`), preparation, video of the track,
  then page `CH_RESUME` (absent). The OSC has this button only on the four CLIENT TEAM SELECT pages of the multiplayer
  (mode 5): never in a championship.
- **`APP_Button_CH_AdvanceTrackIntro`** (129: refreshes the pre-race standings 59 and 61),
  **`…AdvancePreRaceDriverStandings`** (130: nothing), **`…AdvancePreRaceConstructorStandings`** (131: start of the
  weekend, `sub_4BCB60`), **`…AdvancePostRaceMonitor`** (132: post-race handling `sub_4BCBC0`),
  **`…AdvancePostRaceDriverStandings`** (133: `winconstructors.bik`, `sub_4BCD20`),
  **`…AdvancePostRaceConstructorStandings`** (134: next race and track video; season finished →
  `Championship.bik` **without** looking at `Play Movies`, then page `CHAMPIONSHIP MAIN`, `sub_4C1900`): none in the OSC.
- **`APP_Button_PostRaceNavigation`** (213, `sub_4D91B0`): mode 4 → `sub_4BCBC0` then page
  `CH_POSTRACEDRIVERSTANDINGS`; mode 5 → network grid; else MAIN MENU and state 3. It is only on `POST RACE MONITOR`,
  a page that no `Do_Page` nor any string of the exe opens.
- A navigation button (class built by `sub_4EDB70`, M: `APP_Button_MainP…`, absent from the OSC,
  `sub_4D84F0`): mode 4 → `CHAMPIONSHIP MAIN`.
- `APP_Selbox_ChampPlayerSeasonSummary` (67, §5.6), the lists 60, 61, 62 and 69 (§5.2): absent from the OSC.
- Opening an absent page (`sub_514950`) does nothing: the current page stays.

---

## 3. End of a championship session: what is carried to the season

### 3.1 Who calls what (H)

- **Qualifying**: at the passage qualifying → warm-up (`sub_4647E0`, all the sources: Next Session, ~~automatic chaining~~
  *corrected on 16 November: there is no automatic chaining of the sessions offline, §13 No. 11*),
  `sub_4596C0`: if the mid-session flag (`byte_9D4B82`) is set, career qualifying reward (`sub_472050`,
  §6.3) then, in mode 4, `sub_472A10`(current season).
- **Race**: `sub_4BCBC0` (§4.2) → `sub_4596C0`: the same with the race reward (`sub_4721B0`); then
  `sub_472E30` carries the race **if it is not yet carried**: the race is therefore always carried, even without the flag.
- Outside a championship, `sub_4596C0` is called at the closing of the session (`DynMan::Post`, `sub_462CE0`, only if the
  mode is not 4): rewards only.
- **Mid-session flag** `byte_9D4B82` (byte +0x112 of the session object `unk_9D4A70`): reset to 0 at the setting up
  of the session; set to 1 (`sub_483BC0`) at the crossing of the line by a car whose completed laps reach
  (lap limit + 1) ÷ 2 (integer division); with an "endless" limit (0x7FFFFFFF) the computation overflows and the first
  crossing is enough. **H** for the mechanism; ~~its other effect (draws on tables of the track) is not studied (**B**).~~
  ~~Consequence (M): a qualifying left by Next Session before anybody did half of the laps (the end is~~
  ~~simulated without crossings of the line) is not carried to the season (no pole, `CurrentGridPosition` unchanged).~~
  *Corrected on 16 November (H): the flag is also set at the end of any simulation of the end of a session (`sub_46CC50`),
  at the normal end of a session (phase 8) and, in a race, at half of the time; Next Session in qualifying simulates the end
  when `Run Qualify` is 1, so the qualifying is then always carried; the "other effect" is an
  anti-tampering penalty of the exe, irrelevant for the port (§13 No. 5).*

### 3.2 `sub_472A10` (H)

Only if `RaceOver` is 0:
1. the player's entry (even inactive), then each **active** opponent entry: `sub_46F260`(current race);
2. if `RaceSession` is 7 (race): `PointsPosition` of each active entry (§3.4); then, if `CurrentRace` + 1 ≥
   number of races, end-of-season reward (`sub_472320`, §6.2);
3. `RaceOver` = 1.

### 3.3 `sub_46F260`: one entry (H)

The entry's car is that of the **slot `OriginalGridPosition`**; its place = field +15648.
- **Qualifying** (session 5): `CurrentGridPosition` = place − 1; place 1 → `PolesTaken` + 1; `SeasonPoints` += points of the
  car (§3.5: `PolePosition` for the pole, nothing else). The pole is **not** noted in `FinishPoints`.
- **Race** (session 7): `FinishPosition[course]` = place; `FinishPoints[course]` = points; `SeasonPoints` += points;
  `CurrentGridPosition` = `OriginalGridPosition`.
- Other sessions: nothing.
- `course` = `CurrentRace` (0 = first); the arrays have 48 cells, the game does not bound: the port will ignore a race
  ≥ 48. A retired or disqualified car still has its place (that of the end-of-session standings).

### 3.4 `PointsPosition` (H)

For each active entry (player included): the **number of other active entries that have strictly more
`SeasonPoints`**. 0 = leading; two tied entries have the same value. Computed only after a race: the pole points
change `SeasonPoints` without changing `PointsPosition` before the next race. The summary widget (absent) shows it
+ 1 (§5.6).

### 3.5 Points of a car (`sub_46EAA0`(car, class place)) (H unless stated)

The second parameter is −1 for the season and for the `<Points>` of the results; it is the place in the class for
`<ClassPoints>` (M on the value passed, H on the call). The function does not look at the game mode.

**In a race (session 7)**:
1. **Disqualified** car (status +15652 = 3): **0**, nothing else.
2. **Place points**: if the completed laps (+15608) reach the minimum below **and** if `SeasonScoringInfo` is
   found: the line number (place − 1) of the section (the order of the lines counts, **the names of the keys are ignored**:
   NSCRS06 has `NinthPlace` then `Place10`…), its value read as a float. No line at that rank (place beyond the list):
   0. (A place 0 or negative would give the first line: case never seen.) With a class parameter ≠ −1, it is the
   class place that is used.
3. **Lap minimum** (`sub_46EA10`): percentage = `Min Lap Percentage` (search §3.6, default 60) ÷ 100; L = laps
   completed by the leading car (`sub_483F60(0)`, M); if the speed index of the car (+14332, ~~M: speed of its
   category~~ *corrected on 16 November: value proper to the vehicle computed by the physics, maximum of a curve of the
   engine, M: maximum power, §13 No. 9*) is smaller than that of the leading car, L × √(its own ÷ the leader's); minimum = integer part of
   L × percentage, at least 1.
4. **`OtherScoringInfo` bonuses** (if the section is found; they do **not** depend on the lap minimum, a retired car
   can have them):
   - `MostLapsLead` (value ≠ 0): the car that led the most laps (laps marked "leading" among its completed
     laps, M on the mark); tie → the first in the order of the session's cars; **if nobody led,
     the first car of the list wins** (count 0 > −1, an oddity to keep); + the value to that car;
   - `AnyLapsLead`: + the value if the car led at least one of its completed laps;
   - `FastestLap`: + the value if the car has a best lap > 0 and no car has a best lap > 0
     strictly smaller (with a class parameter: only the cars of the same class).

**In qualifying (session 5)**: place (or class place) = 1 → `PolePosition` of `OtherScoringInfo`; else 0.
**Other sessions**: 0.

### 3.6 Where the sections are looked up (`sub_5BE880`) (H)

In this order, the first found wins, as a **direct** child only:
1. the event block of the **current track** in the GDBs (section `SeasonRaces`);
2. the `Season = <current season>` block of the rFm (name = last element of `dword_75288C` without extension; the first
   `Season` child of the root whose value is that name, without case);
3. the **root** of the rFm.

**Not** `DefaultScoring` (unlike the race laps and times, spec_reglages E.2). Same search for
`SceneOrder`, `Min Lap Percentage`, `SeasonScoringInfo`, `OtherScoringInfo`, `Max Opponents`, `Min Championship
Opponents`, `BaseCreditMult` and the money and experience multipliers (`sub_4738D0`).

### 3.7 Installed values (H)

| rFm | `SeasonScoringInfo` (root, in order) | Seasons and `SceneOrder` (races) |
|---|---|---|
| AE86CLUB | 10 8 6 5 4 3 2 1 | AE86 CLUB: Mills_Short, Toban_Short, S_Heights_short (3) |
| ANY_DEV_ONLY | 8 5 3 2 1 0 0 0 | no season |
| Lienz2006 | 10 8 6 5 4 3 2 1 | LienzFestival2006: Lienz_InnerCity, Lienz_Foothills, Lienz_MiniGP, Lienz_GP, Lienz_24H, Lienz_RHC (6) |
| NSCRS06 | 500 480 460 440 400 340 280 220 200 180 160 140 120 100 80 60 40 20 (18 places) | NSCS2006: Jacksonville500, Joesville_Speedway, Orchard_Lake_Oval, Jacksonville500, Essington_Long, Joesville_Speedway (6) |
| OWChallenge06 | 10 8 6 5 4 3 2 1 | Trainer1 (3), Trainer2 (6, `EntryFee` 2500), Factor 3 (8, 45000), Formula IS 2006 (11, 50000) |
| Panoz | 10 8 6 5 4 3 2 1 | Panoz Racing Series: Montreal_GP, Nuer_Sprint, Orchard_Lake_RC, Toban_Long, S_Heights_Long, Lienz_MiniGP (6, 2500); GT2 Trophy (6, 15000) |
| RALLYWORLD4 | 10 8 6 5 4 3 2 1 | no season, no `SceneOrder` |
| SRGrandPrix05 | 10 8 6 5 4 3 2 1 | 8 seasons (3 to 7 races), Howston Pro `EntryFee` 50000 |

No `OtherScoringInfo`, no `Min Lap Percentage` (60 %), no GDB with these sections: with the installed files,
**no pole point nor bonus**, and the places beyond the list are worth 0. All the names of the `SceneOrder` exist
as installed event blocks (checked on the 37 GDBs); whether they are in `SeasonRaces` depends on the track filter of the
rFm (M). No installed season races Brianza_JR (Panoz GT2 Trophy races Brianza_ItalianGP).

---

## 4. Return to the menus after the race

### 4.1 `sub_4BDA30`: exit from a session (H)

Called by LEAVE TRACK, by "Run delayed Action" and (twice) by the codes 14 and 15 (§2.6).
1. Session loaded: unload request (state 3, `dword_73E5A0`) and pause lifted. The real unloading (closing of
   the session, results file, `Steward::Post`) happens afterwards, outside this function.
2. **Mode 4**:
   - if the session is the **race**: (a) if a car has not finished (status +15652 = 0), **simulation of the end of the
     race** (`sub_4C0F30`, like Finish Session, spec_menus_seance_options §2.6), even if the start has not yet been
     given (M on what the simulation does before the start), then the first car still not finished is marked finished
     (`sub_4845E0`); (b) `sub_4BCBC0` (§4.2); (c) `sub_4BCD20` (§4.3); (d) `sub_4BD900` (§4.4);
   - whatever the session: **save of the PLR and of the `.cch`** (`sub_45C3B0`).
3. Mode 5: end of the multiplayer; mode 6 (replay): back to mode 1.

### 4.2 `sub_4BCBC0`: post-race handling (H)

1. `sub_4596C0`: race rewards and race carried to the season (§3.1).
2. Results file written (`sub_48C600`; ~~it is also written at the unloading, M on the second file~~ *corrected on
   16 November: the unloading calls `sub_48C600` again but writes nothing more, the session being already written; one file
   per session, §13 No. 8*).
3. `winRace.bik` if the player has a car, finished **first** and `Play Movies` = 1.
4. `sub_472E30`: race carried if needed, `CurrentRace` + 1, status 3 after the last, `RaceSession` = 1 (§2.5).
5. `sub_471260`: career statistics of the race (§6.4); in a championship they are made only here
   (`Steward::Post` skips them in mode 4).
6. Season **finished** (status 3): if the player's `PointsPosition` is 0 (ties included): `TotalChampionships` + 1
   (`dword_756A30`) and `windrivers.bik` (`Play Movies`). Season **in progress**: the next race is prepared at
   once (`sub_471120`, §2.2: track and cars).
7. State 3.

### 4.3 `sub_4BCD20` (H)

Season finished, position of the player's constructor (§5.2, `sub_46E670` on the team of the player's entry) = 1 (ties
included) and `Play Movies` = 1 → `winconstructors.bik`.

### 4.4 `sub_4BD900`: next race (H)

With the new `CurrentRace`: the event is chosen (§2.2 point 2) and `MovieDir` + name of the track + `.bik` plays
(`sub_4BCDD0`, `Play Movies`; exact name: spec_pc_video §9.15, B on the extension). After the last race there is no
line: no track, no video.

### 4.5 Videos, order (H)

`winRace.bik` → `windrivers.bik` → `winconstructors.bik` → `<next track>.bik`, then, at the next start towards a
race, `Championship.bik`. All follow `MovieDir` (`ConfigOverrides` of the rFm); **none is installed**: nothing
plays, without a fade or a wait (spec_pc_video §9.15).

### 4.6 The next page (H)

- **CAREER_PAGE_ONE**, by LEAVE TRACK (`sub_4DDB30`, mode 4), with "Reset Main Nav Menu". It shows: SEASONSTATUS
  "k / n Races Completed" or "Finished" (§5.4), the drivers' standings refreshed at the opening of the page (§5.1),
  NEXT RACE (hidden if the season is finished), Change Season.
- The current track is already that of the next race (§4.2 point 6, §4.4); NEXT RACE prepares it again.
- `dword_73E5A0` = 3 is not a page: it is the "unload the session" state of the menu loop (`sub_4EF050`
  replaces it by 5 on the return to the menus). The pages `CH_POSTRACEDRIVERSTANDINGS`, `CHAMPIONSHIP MAIN`, `CH_RESUME`
  do not exist in `UI.OSC` and their triggers cannot be reached (§2.7).

---

## 5. Standings and widgets

### 5.1 List of the drivers (`sub_4E6A60(1)`) (H unless stated)

Classes that fill it (method +0x5C, called when the page is shown, M): `APP_UNIQUE_SELBOX_CH_PRERACEDRIVERSTANDINGS`
(59, CAREER_PAGE_ONE), `APP_SELBOX_CH_DRIVERSTANDINGS` (68, CAREER NEXT RACE STANDINGS) and the post-race variant 60
(absent). **Same lines everywhere.**
1. The list is emptied; without a current season it stays empty.
2. One line per entry i = 0 … A, where A = number of active opponents: i = 0 the player, then the opponents of the
   slots 0 … A−1 (without an `Active` test in this range).
3. Text: `Name` ⇥ team ⇥ points (tabs; columns of the OSC `Caption2` "1 175 425").
   - **Team** = `Team=` of the entry's VEH (field +0x78 of the record; VEH found by its path, else its file
     name), truncated to 31 characters; VEH not found → empty.
   - **Points** = `SeasonPoints` as `%.1f`, ".0" removed, **with the thousands separator ","** (`1,480`, `1,234.5`).
4. A line whose text already exists (without case) is not added (two drivers with the same name, same team and same
   points: a single line).
5. Line identifier −3; the list is not a choice list (M: the initialisation method of the class makes it
   not selectable).
6. Before the sort, the **first line** (the player's) gets the line icon `FTIM14REDOUTLINED.BMP` (field +0x130
   of the line, the one spec_menus_seance_options §2.8 calls icon); **sort**: at each round the line whose
   3rd column read as an integer (`atol`) is the largest is taken (the first on a tie): decreasing order, stable;
   then the **first line after the sort** gets `FTIM14BLKOUTLINED.BMP`. Neither of these two files is installed
   (`UIfont.mas` has only eight members): nothing visible (M).
7. **Oddity of the sort**: `atol` stops at the thousands comma: "1,480" is worth 1 and goes behind "980". With
   NSCRS06 (500 points for the win) this happens from the third race. To reproduce (exactness of the game).
8. Ties: order of insertion (player first, then increasing slots); no place number shown.
9. No header line: the titles are gizmos of the OSC ("RACE SEASON CURRENT STANDINGS, ETC", "STANDINGS").
10. Number of lines: N + 1 (20 for 19 opponents); the list scrolls like any list (spec_pc_video §9.8.3).

### 5.2 Constructors (`sub_4E6A60(0)`, `sub_46E5E0`, `sub_46E670`) (H)

- **Points of a team** (`sub_46E5E0`(team)): sum of the `SeasonPoints` of the entries 0 … A (player then opponents)
  whose team name **contains** the given name (substring, without case: "Team A" also counts "Team A2").
- **List** (classes 61, 62, 69, absent from the OSC): one line "team ⇥ team points" per entry (points without a
  separator), a line already present is not repeated; same icons and same sort as §5.1 on the 2nd column.
- **Position of the constructor** (`sub_46E670`(team)): 1 + number of **other** distinct teams (exact name, without case)
  whose team points are strictly greater. Ties → same position. Used for `winconstructors.bik` and the
  summary (§5.6).

### 5.3 Widgets of the installed OSC (H)

| Page | Widget | Behaviour |
|---|---|---|
| CAREER_PAGE_ONE | `APP_TEXTVALUE_SEASONSTATUS` | §5.4 |
| | `APP_UNIQUE_SELBOX_CH_PRERACEDRIVERSTANDINGS` (220,380, 522×138, `Caption2` "1 175 425") | drivers, §5.1 |
| | Change Season (`GENERIC_BUTTON_NORMAL`) | CAREER_SEASON_SELECT |
| | `APP_BUTTON_CH_RESUMESEASON` "NEXT RACE" | §2.1, then CAREER_NEXT_RACE |
| CAREER_NEXT_RACE | `APP_TEXTVALUE_CURRENTTRACK` | §5.5 |
| | `APP_PICTURE_TRACKDEPENDENT` `thmb.tga`, `APP_SELBOX_TRACKDESCRIPTION` `track.uit` | of the current track |
| | STANDINGS → CAREER NEXT RACE STANDINGS; `APP_BUTTON_CIRCUITSELECT` "LOAD CIRCUIT" | §2.3 |
| CAREER NEXT RACE STANDINGS | `APP_SELBOX_CH_DRIVERSTANDINGS` (220,395, 522×137, `Caption2` "1 175 425") | drivers, §5.1 |
| | CIRCUIT → CAREER_NEXT_RACE; `APP_TEXTVALUE_CURRENTTRACK`; LOAD CIRCUIT | |
| POST RACE MONITOR (QUICKRACE layer) | `APP_UNIQUE_SELBOX_POSTRACEGRID`, `APP_BUTTON_POSTRACENAVIGATION` | page never opened (§2.7) |

### 5.4 `APP_TEXTVALUE_SEASONSTATUS` (`sub_4C8EB0`) (H)

Starting text "N/A" (translated). Current season with status 1 or 2 and number of races (lines of the `SceneOrder` found
by the search §3.6 with the current season) > 0: if `CurrentRace` ≤ 0 **and** `RaceSession` = 1 → "Not Started";
else "`%d / %d %s`" = (`CurrentRace`, number of races, "Races Completed" translated), for example "0 / 6 Races
Completed" after practice sessions left, "2 / 6 Races Completed". Status 3 → "Finished". No season, status 0 or
no `SceneOrder` → "N/A". (Correction of spec_menus_avant_piste §5.4: "N/A", not an empty string.)

### 5.5 `APP_TEXTVALUE_CURRENTTRACK`, NEXT RACE, LOAD CIRCUIT (H)

- `APP_TEXTVALUE_CURRENTTRACK` (`sub_4C9430`): the key `TrackName` of the current track's GDB (`sub_476D40`), in
  capitals, translated if the dictionary knows it. In a championship: the event set by NEXT RACE or by the
  post-race preparation. No rule proper to the championship.
- NEXT RACE: §2.1. LOAD CIRCUIT: §2.3.

### 5.6 Widgets of the game absent from the OSC (H, for the record)

- `APP_Selbox_ChampPlayerSeasonSummary` (67, `sub_4CE540`): four lines "label ⇥ value" (labels taken from the
  widget): name of the player; "place/points" (`PointsPosition` + 1 / `SeasonPoints`); "position/points" of the
  constructor; `TrackName` of the next event. Season not at status 2: "-" everywhere.
- Constructor lists 61, 62, 69 and post-race list 60; `APP_Button_SeasonPreview` (video `MovieDir` + caption);
  the `Advance*` buttons (§2.7). Nothing to port.

---

## 6. End of season and career

### 6.1 Status and title (H)

Status 3 when `CurrentRace` + 1 reaches the number of races (§2.5); `TotalChampionships` + 1 if the player has
nobody ahead of him (§4.2). No unlocking of a car or of a season by the championship itself: the seasons and cars
are unlocked by the experience (`MinExperience`, prices and thresholds of the cars), which the rewards below increase.

### 6.2 End-of-season reward (`sub_472320`, at the moment the last race is carried) (H unless stated)

If the player has a car: P = the player's `SeasonPoints`; for each active opponent: more points than P →
"not champion" (nothing added); as many → half of its **strength** and "tied" (if not already "not champion");
fewer → its whole strength. Strength = `sub_4713E0` of the car of the slot `OriginalGridPosition`. S = sum;
V = √(number of races) × S × (512 sole champion, 256 tied, 128 otherwise). Then `Experience` += rounding(`ChampExpMult`
× V) and `Money` += rounding(`ChampMoneyMult` × V) (`sub_46EEA0`; rounding by the x87 instruction, current mode;
multipliers = key × `BaseCreditMult`, read at the initialisation of the career by `sub_4738D0`, search §3.6, 1.0
without a key).

### 6.3 Race and qualifying rewards (also in a championship) (M on the meaning of the fields, H on the computations)

Group of multipliers according to the mode (`sub_4712D0`): 2 and 3 "Single", **4 "Career"**, 5 "Multi", 1 and 6 nothing;
each group adds `Experience` += rounding(Exp multiplier × value) and `Money` += rounding(Money multiplier ×
value).
- **Race** (`sub_4721B0`): if the player's car is valid and a + b > 0 (a = +23576, b = +23572: ~~M, share of the
  distance under the player's control and under the AI's control~~ *corrected on 16 November, H: time in seconds spent above
  1 m/s under the control of the local player (a) and under any other control (b), §13 No. 9*), r = a ÷ (a + b). S = 0.01 + sum of the strengths of the cars
  classified behind the player; C = 0.1 + their number. "Win" W = r × S × (128 if the player won, else 32) →
  `WinCareer…`; "points" = points of the player ÷ C × S × r × 192 → `PointsCareer…`.
- **Qualifying** (`sub_472050`): S = sum of the strengths of the cars qualified behind; F = sum of 1/(number of cars)
  for those that have a best lap > 0; value = pole ? S × r × 32 : S × F × r × 8 → `PoleCareer…`.
- **Strength** of a car (`sub_4713E0`): a = current `AI Driver Strength` in % ÷ 100 (1.0 if the car's control,
  +8116, is 2, M: remote human); f = 1 + (a − 1) ÷ (1 − `dword_755614` × 0.005) (~~M: setting not identified~~
  *identified on 16 November, H: lower bound, 70, of the setting `CURNT AI Driver Strength`, so f = 1 + (a − 1) ÷ 0.65;
  §13 No. 9*);
  × (speed index of the car ÷ that of the player)³ (+14332, M); capped at 1.5 if the car's status
  (+15652) is 0, 2 or 3.

### 6.4 Counters of `[CAREER]` touched (H unless stated)

- `TotalChampionships` (§4.2).
- After each championship race (`sub_471260`, except in replay playback): `AvgFinishPosition` = (old ×
  (n − 1) + place) ÷ n with n = `TotalRaces` (M: already counted for this race), bounded to [1; 104]; `TotalWins` + 1 if
  place 1; `TotalPointsScored` += points of the player (modes 3 and 4 only).
- `Experience`, `Money`: §6.2, §6.3.
- `TotalLaps` (`sub_474690`, at the closing of a session) and the others (`TotalRaces`, `TotalRacesWithAI`, `TotalPoles`,
  `TotalLapRecords`, `AvgStartPosition`, `AvgRaceDistance`, `AvgOpponentStrength`): kept elsewhere, not followed here.
- **`AbortedSeasons`**: read, written, set to 0 at the creation of a career, **never increased** (no write of +0xE8
  in the career module 0x46D000–0x476000, no direct reference to the global; **H** within this scope, **B**
  elsewhere).

### 6.5 Seasons removed (H)

- **Sale of a car** (Sell Car, `sub_4CEF70` type 121): if a season with status ≠ 3 has as the player's `VehFile` the
  path of the car sold (without case) → CAREER_VEHICLE_IN_ACTIVE_SEASON. **OK** (`APP_BUTTON_CAREER_SELLVEHICLEFORCE`,
  type 122): each of these seasons is **removed from the career** (`sub_471110` → `sub_470350`), then the sale. No
  status 3, no counter.
- `APP_Button_Career_AbortCurrentSeason` (type 123, absent from the OSC): removes the current season.
- After a removal, `CurSeasIndex` is not corrected: it can designate another season or none at all (M on the effect).

---

## 7. Saves (H)

- **PLR and `.cch` together** (`sub_45C3B0` → `sub_4599B0` → writer `sub_474F20`): at **each exit from a championship
  session** (`sub_4BDA30`, after the race handling); at the general saves of the profile (exit from the menus
  `sub_4ED5E0`, entry of the player file `sub_45F290` / `sub_45F470`, code 23 unused by the OSC; M on the exact moment
  of each). Just before the writing, the 26 CHAMP settings go into the current season (spec_reglages E.3).
- **`.cch` alone**: change of profile (`sub_4EB2B0`), change of rFm with save (`sub_4654D0`).
- **No writing**: CREATE SEASON, Resume, NEXT RACE, LOAD CIRCUIT, Next Session (the advance of `RaceSession` stays in
  memory until the exit from the session).
- The race's results file (`<Points>` / `<ClassPoints>` = §3.5) is independent.

---

## 8. The port today (reading of the worktree, nothing changed)

| Point | Game | Port | State |
|---|---|---|---|
| Season created (`career_create_season`) | §1.2–1.4: name, vehicle, status 2, race 0, N opponents drawn, full `[PLAYER]` | `[PLAYER]` without `RCDFile` nor `SeasonPoints`; **no `[OPPONENTnn]`**; blocks kept as text (`rest`) | wrong |
| Model of the entries | 104 entries read and written field by field (§1.5) | raw text kept, no field read | absent |
| Cap | list of seasons without a cap | `CAREER_SEASONS` 16 | partial |
| Opponents of a weekend | entries of the season, same VEH and drivers at each race (§2.2) | `pool_fill` + `ai_nth`: the first N cars of the pool of the `Vehicle Filter` (catalogue order), redone at each weekend, cap `ai_opponents_max` | wrong |
| Slots, grid | opponent k → slot k, player slot N; grid `CurrentGridPosition` + 1 | player slot 0, last on the grid (`grid_slot = field − 1`) | partial |
| Player's car | `VehFile` of the season, imposed on the PLR (§2.2 point 7) | the car chosen in the menu | wrong |
| Event | `SceneOrder` by the search §3.6, event name without case, fallback to the first existing line | `season_race_pick`: `SceneOrder` of the season else of the rFm, by `stem`, without fallback nor message | partial |
| Resuming the weekend | session = `RaceSession` | always from the first session | absent |
| Next Session | advances `RaceSession` (skipped sessions included); qualifying and warm-up always run | `RaceSession` never touched; boxes of the PLR applied also in a championship | wrong |
| Qualifying carried | §3.3 (pole, `PolesTaken`, `CurrentGridPosition`) | nothing | absent |
| Race carried | §3.3–3.4, `CurrentRace` + 1, status 3 | nothing; `CurrentRace` stays 0, the season never ends | absent |
| Points | §3.5, also `<Points>` / `<ClassPoints>` of the results | `Points`/`ClassPoints` always 0 (`results.c`) | absent |
| LEAVE TRACK in a race | simulation if a car is still running, even before the start | simulation only after the green (`g_green`, `race_unload`) | partial |
| Page after LEAVE TRACK | CAREER_PAGE_ONE (mode 4) | MAIN MENU | wrong |
| Save at the exit | PLR + `.cch` | `.cch` written at changes of options and at the creation, not at the exit | partial |
| Videos | §4.5 | `movie_championship_race` / `movie_championship_track` never called; `movie_championship_start` connected | partial |
| SEASONSTATUS | §5.4 ("N/A", condition `RaceSession` = 1) | empty string without a season, "Not Started" as soon as `CurrentRace` ≤ 0 | partial |
| NEXT RACE | hidden except status 2; prepares the race | never hidden; chooses the track | partial |
| Standings | §5.1 | no line | absent |
| End of season | `TotalChampionships`, rewards | nothing | absent |
| Money/experience rewards | §6.2–6.3 | none (credits only by purchases and sales) | absent |
| `[CAREER]` counters | §6.4 | kept as read | absent |
| Forced sale | seasons **removed**, no counter | status 3 and `AbortedSeasons` + 1 (`career_abort_seasons_using`) | wrong |
| Seasons "in progress" of a car | `VehFile` of the player compared with the path, status ≠ 3 | `PlayerVehicleID` compared | partial |

---

## 9. Changes for the porting agent (advised order)

Each step is checked on several installed series; nothing is tuned on a particular car.

1. **`career.c` — season model.** `CareerSeason` gets the player's entry and 103 opponent entries (all the
   fields of §1.4, identical constructor and reset) and the list without a cap (or a wide cap). Reading
   §1.5 (`[OPPONENTnn]` → entry nn, ignored beyond 102; keys without case; `FinishPosition`/`FinishPoints` up to
   47). Writing §1.5 byte for byte (order of the keys, `%2.2d`, numbers "`%.1f` without .0", only the active
   opponents, a blank line after each entry, final blank line). Drop the raw text `rest`. Test: read and
   write again a `.cch` of the game with a season → identical.
2. **`career.c`, `apps.c` — creation (§1.2–1.3).** Remove the first season with status 2 of the same name; N = value of the
   spinner; filter = `Vehicle Filter` season then root; connect the draw of the dedicated note (`sub_471B20`, one
   "player" car); fill the entries k (driver `Driver` of the VEH, path of the VEH, grid k, control 1, active); player
   (profile name truncated to 31, path of the owned car, grid N, control 0); `EntryFee` of the `Season` block;
   `CurSeasIndex` = last. No writing to disk here (the port writes today: to remove to match the game,
   the exit from the session will write).
3. **`apps.c`, `main.c` — preparing the race (§2.1–2.3).** A single "prepare" function called by NEXT RACE, by LOAD
   CIRCUIT and after a race that is not the last: event by the search §3.6 (GDB, `Season` block, root; line
   `CurrentRace`; fallback and message), scene of the PLR, player's car = `VehFile` of the season, AI field = active
   entries (VEH and driver name), slots k / N, grid `CurrentGridPosition` + 1. LOAD CIRCUIT in mode 4: no
   pool, starting session = `RaceSession`. NEXT RACE hidden except status 2.
4. **`main.c` (monitor) — sessions (§2.5).** Next Session in a championship: advance `RaceSession` for each skipped session
   and for the transition; do not skip qualifying nor warm-up; at the passage qualifying → warm-up, carry the qualifying (§3.3) if the
   mid-session flag is set (reproduce it: first crossing by a car at (limit + 1) ÷ 2 laps; without a limit,
   first crossing).
5. **New module (`season.c` or in `career.c`) — points (§3.5).** A single "points of a car" function
   (session, place, class place, laps, lap minimum, status, laps led, best laps), also used by
   `results.c` for `<Points>` (−1) and `<ClassPoints>` (class place). Search of the sections §3.6 (not
   `DefaultScoring`). Lines of `SeasonScoringInfo` by rank. Keep the oddities (`MostLapsLead` without a leader).
6. **`main.c`, `race.c` — exit from a session (§4.1–4.4).** Exact order: simulation if a car is running (even before the
   green), carry the race (§3.2–3.4), results, `winRace`, advance (`CurrentRace`, status 3, `RaceSession` 1),
   statistics, title + `windrivers`, else prepare the next one; `winconstructors`; next event + track
   video; save PLR + `.cch` (also after practice); page CAREER_PAGE_ONE and "Reset Main Nav Menu".
   Only once per exit (§2.6).
7. **`apps.c` — widgets (§5).** List of the drivers (text, separators, removal of duplicates, stable `atol` sort, icons without a visible
   effect), the same lines for 59 and 68, refreshed at the opening of the page; SEASONSTATUS (§5.4); CURRENTTRACK
   (`TrackName` in capitals).
8. **`movie.c` — videos (§4.5)**: connect `movie_championship_race` and `movie_championship_track` at point 6;
   no video installed, so nothing to see, only not to block.
9. **`career.c` — forced sale (§6.5)**: remove the seasons (no status 3, no `AbortedSeasons`), compare the
   player's `VehFile` with the path of the car.
10. **Career (§6.2–6.4, low priority)**: money and experience rewards, `TotalChampionships`, `TotalWins`,
    `AvgFinishPosition`, `TotalPointsScored`. Depends on indices of the game still **M** (+14332, +23572/+23576).

**Advised tests** (Vita3K and PC): SRGrandPrix05 "Hammer Mixed Class Series" (Hammer car owned, 5 races,
Min Championship Opponents 5) or Panoz "Panoz Racing Series" (fee 2500: credits 2,900 → 400): CREATE SEASON →
`.cch` after the first exit from a session with N `[OPPONENTnn]`; LOAD CIRCUIT, Next Session up to the race, LEAVE
TRACK at the start → race simulated, `FinishPosition00`, `SeasonPoints` 10/8/6…, `PointsPosition`, `CurrentRace=1`,
`RaceSession=1`, page CAREER_PAGE_ONE "1 / 5 Races Completed"; leaving during the qualifying → `RaceSession=5`,
resuming in qualifying; five races → "Finished", NEXT RACE hidden. NSCRS06 for the sort beyond 1,000 points.

---

## 10. Check values (files of the player)

- The six `.cch` of `xfg`: `CurSeasIndex=0`, `AbortedSeasons=0`, `TotalChampionships=0`, no `[CAREERSEASON]`.
  `RALLYWORLD4.cch` has `TotalRaces=1`, `TotalPoles=1`, `AvgFinishPosition=5.000000` (one race outside a championship).
- `xfg.PLR`: `Play Movies="1"` (the videos would play if they existed), `CHAMP Allowed Vehicles="|2005|AType|MType|SRGP|ZR|ZType"`,
  no player name key (M: name = profile `xfg`).
- Default of the championship option `Opponents`: 9 (spec_reglages E.0), bounded per season: SRGrandPrix05 [5; 19],
  OWChallenge06 Trainer1/Trainer2 [5; 23], NSCRS06 [5; 63], Panoz [5; 23], Lienz2006 [5; 62], AE86CLUB [5; 29].
- Points: SRGP, 1st 10, 8th 1, 9th and beyond 0; NSCRS06 1st 500, 18th 20, 19th 0 (two wins: "1,000" in the list,
  sorted as 1).
- Number of races: AE86 CLUB 3, LienzFestival2006 6, NSCS2006 6 (Jacksonville500 and Joesville_Speedway twice),
  Trainer1 3, Formula IS 2006 11, Panoz Racing Series 6, Hammer Mixed 5, Howston Pro 7 (Essington_Long twice).

---

## 11. Uncertainties

1. Method +0x5C of the lists = "the page is shown": deduced from `sub_513D80` (call to each gizmo when a page
   flag is set); the exact moment at which this flag is set was not read.
2. Reading of the entry keys without case: the reader compares names in capitals; the conversion of the line to capitals
   (`sub_60AE60`) was not read.
3. Exact form of the opponents' `VehFile` (path of the vehicle list: case, relative base): assumed to be that
   of the `File=` of the `[VEHICLE]`.
4. Name of the player (`dword_7526F4`) = name of the profile: no key in the PLR, so deduced.
5. Meaning of the mid-session flag (`byte_9D4B82`) and of its other effect (`sub_483BC0`); hence the case "qualifying not carried".
6. Grid when the weekend resumes in warm-up or in a race: followed up to the fields of the slot, not up to the
   placing of the cars on the grid at the loading.
7. What the simulation of the end of the race does when the start has not been given (LEAVE TRACK before the green).
8. Value passed for `<ClassPoints>` (place in the class); second results file written at the unloading.
9. Vehicle fields +14332 (speed index), +23572 / +23576 (shares of distance), +8116 = 2; `dword_755614`; the
   "lap led" of the lap lists (byte +16); `sub_483F60(0)` = leading car.
10. `dword_75674C` (start of the filter when neither the season nor the rFm has a `Vehicle Filter`) = `CHAMP Allowed Vehicles`?
11. Qualifying and warm-up always run in a championship: read on the path of Next Session, not on the automatic
    chaining of the sessions.
12. `AbortedSeasons`: no write found in the career module; the rest of the exe was not swept
    (write through a pointer possible, B).
13. Effect of a `CurSeasIndex` not corrected after the removal of a season (forced sale).
14. Presence of the events of a `SceneOrder` in `SeasonRaces` according to the track filter of the rFm.
15. `sub_4EDB70` = class `APP_Button_MainP…` (index 136 assumed).

## 12. Landmarks

Season: object of `0xB1C8` bytes, entries +8 (103 × 436) and +44916 (player), `PlayerVehicleID` +45352, event record
+45356, status +45392, `CurrentRace` +45396, `RaceSession` +45400, `RaceOver` +45404, 26 settings +45408…; career
`unk_756934` (seasons +0, cars +40, `Experience` +120, `Money` +124, `CurSeasIndex` +228 = `dword_756A18`,
`AbortedSeasons` +232, `TotalChampionships` +252 = `dword_756A30`, multipliers +132…+224); `sub_4CCF20` (season by
rank), `sub_46E5C0` / `sub_46E590` (entry, number of active ones).

Creation: `sub_4CF5D0`, `sub_472BE0`, `sub_470D60`, `sub_4727F0`, `sub_46D8D0`, `sub_46F240`, `sub_471FE0` →
`sub_471B20`, `sub_46F130`, `sub_46F7B0`, `sub_4714C0`, `sub_470350`, `sub_46EDE0` (credits), `sub_46EDB0` (experience).

Format: `sub_46D490` / `sub_46D730` (entries), `sub_46DB00` / `sub_46DFD0` (season), `sub_46F310` / `sub_475150`
(`[CAREER]`), `sub_5BD740` (numbers), `sub_5BD6C0` (thousands).

Weekend: `sub_4C1890` → `sub_4BB5A0` (NEXT RACE), `sub_4CF600` (visibility), `sub_471120` → `sub_470F30` (prepare),
`sub_46E350` / `sub_46E330` (`SceneOrder`), `sub_476C70` (`SeasonRaces`), `sub_476A10` / `sub_476900` (track and scene of the
PLR), `sub_46D930` (entry → slot), `sub_453EB0` (vehicle of the PLR), `sub_4E3B50` (LOAD CIRCUIT), `sub_4BCB60`
(start), `sub_459AA0`, `sub_4647E0` (transitions), `sub_4BCA80` (Next Session), `sub_472E30` / `sub_46E7E0` (advance).

Sessions carried: `sub_4596C0`, `sub_472A10`, `sub_46F260`, `sub_46EAA0` (points), `sub_46EA10` (lap minimum),
`sub_5BE880` / `sub_5BE730` / `sub_5BD840` (search), `byte_9D4B82` / `sub_483BC0` (mid-session), `sub_462CE0`
(`DynMan::Post`), `sub_48C600` (results `<Points>`).

Exit: `sub_4DDB30` (LEAVE TRACK, type 116), `sub_4BE390` (codes 9, 14, 15, 16), `sub_4BDA30`, `sub_484620`,
`sub_4C0F30`, `sub_4845E0`, `sub_4BCBC0`, `sub_4BCD20`, `sub_4BD900`, `sub_4BCDD0`, `sub_45C3B0` (save),
`sub_4EF050` (states `dword_73E5A0`).

Standings and texts: `sub_4E6A60`, `sub_4E9790` (+0x5C), `sub_4E8950`, `sub_46DA30` (team, VEH +0x78),
`sub_46E5E0`, `sub_46E670`, `sub_5050E0` (sort), `sub_4FE470`, `sub_4FE4E0` (icon +0x130), `sub_4C8EB0`
(SEASONSTATUS), `sub_4C9430` / `sub_476D40` (CURRENTTRACK), `sub_4CE540` (summary), `sub_513D80`.

End of season and career: `sub_472320`, `sub_46EEA0`, `sub_4721B0`, `sub_472050`, `sub_4712D0`, `sub_4713E0`,
`sub_471260`, `sub_470120`, `sub_474690`, `sub_4738D0`, `sub_474A00`, `sub_4CEF70` (types 121–123), `sub_4710E0`,
`sub_471110`, `sub_4EC550` (Resume, Create).

Classes (table `off_73C5F0`, index = type; jump table of the factory at 0x4FBBF4, `sub_4F0170`; beware, IDA's
"case n" labels there are index − 1): 59–62 unique standings lists (`sub_4ED2B0`, `off_6CA368`), 67
summary (`sub_4ED830`), 68–69 standings lists, 123 AbortCurrentSeason, 128 ResumeSeason (`off_6CBB08`: +0x9C
`sub_4C1890`, +0xB0 `sub_4CF600`), 129–134 `CH_Advance*`, 138 CircuitSelect (`off_6C9580`, `sub_4E3B50`), 139–140
TeamDriver(Client) (`off_6BAFD8`, `sub_4D8710`, `sub_4BD8B0`), 212 SeasonPreview, 213 PostRaceNavigation (`off_6C9918`,
`sub_4D91B0`), 677 SeasonStatus (`sub_4C8E80`), 715 CurrentTrack (`off_6CEBE8`).

Survey scripts (the session's scratch folder, outside the repository): `champ_tools\pages.py` (pages of the OSC),
`champ_tools\rfm_dump.py` (seasons and points of the rFm), `champ_tools\gdb_names.py` (event blocks of the GDBs).

---

## 13. Uncertainties resolved (16 November 2026)

**Sources.** Private copy `menus3_idaC\rf.i64` (queries `o1` to `o34`), read for the behaviour only;
`Config.ini`, `UserData\xfg\Panoz.cch` and `xfg.PLR`, the eight `rFm\*.rfm`, the 37 GDBs of `GameData\Locations`,
`UI.OSC` through `menus3_tools\osc.json`. Survey scripts (scratch, outside the repository): `champ13\trackfilter.py` (track
filter applied to the `SceneOrder`), `champ13\oscfind.py` and `champ13\oscdopage.py` (widgets and links of the OSC). The
statements of §2.5, §3.1, §3.5, §4.2 and §6.3 that these readings contradict are corrected in place (text struck through then
"corrected on 16 November"). Nothing else was removed.

### No. 1 — Method +0x5C of the gizmos: "the page has just opened" (H)

- Opening a page always goes through `sub_514840`: the OSC's `Do_Page` action calls it through `sub_514950` (which does
  **nothing** if the name is not a page of the OSC, which confirms the last point of §2.7) and the code calls it likewise
  (for example CAREER_PAGE_ONE after LEAVE TRACK). The page becomes the page of the display stack (+0x44, `sub_511660`),
  the history is pushed (eight entries at most, the oldest falls off), then the byte +0x38 of the display stack is
  set to 1 (`sub_5116F0`). It is **even if the requested page is already the page shown**.
- At the next frame of the menus (`sub_514710`, which works only in the states 0, 3 and 5 of `dword_73E5A0`, or
  `sub_514200`), `sub_513D80` sees the byte: it calls +0x5C on each gizmo of the list +0x40 of the stack, then on
  each gizmo of the page (`sub_513780`), and resets the byte to 0.
- So +0x5C is called **only once per opening of a page, at the first frame that follows the opening**; a
  `Do_Page` to the current page calls it again. For CAREER_PAGE_ONE: the list of the drivers (59, `sub_4E9790` →
  `sub_4E6A60(1)`) is recomputed at each opening, return from the track included. SEASONSTATUS and NEXT RACE do not depend
  on it: they are updated at each frame (method +0xB0).

### No. 2 — Reading of the entry keys of the `.cch` (H)

`sub_60AE60` normalises the line read before any comparison:
- leading spaces skipped, trailing spaces removed, CR and LF removed;
- **outside quotes**: everything goes to capitals; the spaces between parentheses are removed (the others stay);
  `//` cuts the line (comment);
- **between quotes**: nothing is touched (case and spaces kept); the quotes themselves stay;
- code returned: useful line, blank line, line ending with `}`, line of comment only; the entry reader
  (`sub_46D490`) stops at the first blank line (or blank after normalisation) and skips `}` and the comments.

Comparison of the keys (`sub_60B1B0`, `sub_60B3B0`, `sub_60B4C0`): the text before the first `=` is compared **without
case and whole** with `NAME`, `VEHFILE`…; a space before `=` therefore prevents the reading (the game writes none). The
strings take the text up to the next quote (`Name="xfg"` → `xfg`, case kept; a value without quotes
would be read back in capitals); buffer of 128 bytes without a bound in the game (the port will bound it). Integers: `(n)` or `n`.
`FINISHPOSITION` / `FINISHPOINTS` are looked up **anywhere** in the line; the number that follows (read up to the first
non-digit, ≤ 47) is used to rebuild the key with at least two digits (`FINISHPOSITION05`), which must then equal the
text before `=`: `FinishPosition5=3` is not read, `FinishPosition05=3` is.

### No. 3 — Exact form of the opponents' `VehFile` (H)

The field +0 of the record of a vehicle of the global list (`dword_9D42EC`, built by `sub_47E8E0`) is
`VehiclesDir` + relative path found by the `*.veh` search, **all in capitals** (`_strupr`), separators `\`.
`VehiclesDir` is `GAMEDATA\VEHICLES\` (`Config.ini`; global `dword_AAD6F8`, the same prefix serves to load
`rFHUD.mas`, which is indeed in `GameData\Vehicles`). Two files with the same path (without case) make only one record.
It is exactly the form of the `File=` of the `[VEHICLE]` (these come from the same list): for example
`GAMEDATA\VEHICLES\PANOZ\ESPGTS\MENDEZRACING\GTS_11.VEH` in `Panoz.cch`. The port will therefore write for each opponent the
path relative to the game's folder, in capitals, with `\`.

### No. 4 — Name of the player `dword_7526F4` (H)

It is the text pointer of the string +0x11C of the player object `unk_7525D8`. `sub_453DC0` fills it at the loading of the
PLR (`sub_45C070`) and at each save (`sub_45C3B0`): path of the PLR file (string +0x1C, decoded from the sequences
`+~XX`), part after the last `\`, then suffix `.PLR` removed if it ends the string (without case). For
`UserData\xfg\xfg.PLR`: `xfg`. No key of the PLR is involved. The season keeps only 31 characters of it (§1.3).

### No. 5 — Mid-session flag `byte_9D4B82`, `sub_483BC0`, "qualifying not carried" (H)

**Setting of the flag** (reset to 0 at the setting up of each session), in one of these cases, the first that happens:
1. crossing of the line (`sub_46A5C0`) by any car, AI included, whose completed laps reach
   (lap limit of the session + 1) shifted one bit to the right (with the "endless" limit the result is negative: the
   first crossing is enough);
2. in a race only, after the green (phases 5 to 7), when the session clock reaches half of (start time +
   end time) (`sub_488900`);
3. at the normal end of a session: passage to phase 8 of the race, and, for the sessions 1 to 6, when the clock reaches
   the end time (`sub_488900`);
4. at the end of **any** simulation of the end of a session (`sub_46CC50`, called last by `sub_471630`, No. 7).

**Other effect of `sub_483BC0`**: at the first setting only, if the byte `byte_AB8AE5` is 0, physics
constants of the local player's car (globals copied from its physics when he takes control of it,
`sub_59F670`) are degraded at random. `byte_AB8AE5` (+0x11 of `unk_AB8AD4`) is set to 1 at start-up (`sub_4BB9B0`)
when the size of the launched exe is between 1,700,001 and 5,624,287 bytes; the installed exe is 3,223,552
bytes. It is an anti-tampering penalty of the exe, inactive with the original exe (M: a second check,
`sub_4BD3B0`, was not followed to the end): **nothing to port**.

**Qualifying carried or not.** Next Session in qualifying (`sub_4D8AC0`) first simulates the end of the session **if `Run Qualify`
is 1** (the value of the installed PLR): case 4 sets the flag, then the passage 5 → 6 carries the qualifying (pole,
`PolesTaken`, `CurrentGridPosition`). The qualifying is therefore **not** carried only if: `Run Qualify` = 0 **and** Next
Session is clicked before a car has done half of the laps and before the end time; or if one leaves the
qualifying by LEAVE TRACK (no passage 5 → 6) or by Restart Weekend (No. 11). Even when not carried, the grid of the warm-up and
of the race comes from the standings of the qualifying (passage 5 → 6, forced in a championship, §2.4); only the season is not
updated (a later resumption of the weekend would start again from the order of the draw).

### No. 6 — Grid when the weekend resumes in warm-up or in a race (H)

LOAD CIRCUIT sets the session to 1 (`sub_4647E0(1)`, which also resets the session records of the slots), prepares the
race (`sub_46D930` for each active entry: place **and** grid place of the slot = `CurrentGridPosition`
+ 1), then goes to `RaceSession`:
- **1 → 5** (resuming in qualifying): reclassification by car number (`sub_46CE70`, §2.4);
- **1 → 6** (resuming in warm-up): no handling: grid = `CurrentGridPosition` + 1;
- **1 → 7** (resuming in a race): no handling either: the grid stays `CurrentGridPosition` + 1, **without** the
  renumbering of the passage 6 → 7;
- **6 → 7** (warm-up run): ascending sort of the grid places (tie: the lowest slot first), then
  renumbering 1…N+1.

Physical placing: in a race, the car takes the grid cell of rank (grid place − 1) (`sub_482DF0` →
`sub_41B4E0`, called among others at the change of phase `sub_464AE0`), except a start from the pits; its garage is the
same rank bounded to [0; 51] when the byte `byte_9D4B58` is set (`sub_480190`). H for the use of the grid place, M
for the exact moment of the placing. So: qualifying carried → order of the qualifying; qualifying not carried or weekend that never went through the qualifying → order of the
draw, opponents 1…N then the player N+1. The values being all distinct, there is neither gap nor duplicate.

### No. 7 — Simulation of the end of the race before the green (LEAVE TRACK) (H unless stated)

`sub_4BDA30` in a race: if a car still has status 0 (`sub_484620`), `sub_4C0F30(0)`:
- initialisation (`sub_470760`): simulated time = session clock; time limit = end time − start time of
  the session (compared as it is with the session clock); lap limit = that of the race; **each car starts again from a lap begun at zero**, whatever
  its position on the track;
- step after step: each car **except that of the local player** (`sub_47FC20`), not finished, not retired nor
  disqualified, with completed laps < limit, gets a drawn lap time (`sub_46CA10`, M on the model); when
  its accumulated time exceeds it: either an incident drawn according to the failure settings (`sub_470650`, retirement with a
  drawn reason; M on its conditions), or one more lap (lap time, best lap, total time); at the lap limit it is
  finished;
- in a race the loop stops **as soon as a car finishes** (the winner) or at the time limit; `sub_46CC50`
  then gives one more lap to each car that had a lap begun, marks **finished all the cars still at
  status 0, player included**, and sets the mid-session flag (No. 5); the session goes to phase 8.
- The simulation **does not look at the phase**: before the green, all the AI cars have 0 laps and the whole race
  is simulated for them; the player, never simulated, is marked finished with his real laps (0). He is classified behind
  any car that has at least one lap (M on the exact order against an AI retired at 0 laps), scores no point
  (lap minimum, §3.5) and his race is carried like the others (place, `FinishPosition`, `PointsPosition`…).
  Places, times and laps of the AI cars: those of the simulation, as for Finish Session.
- `sub_4845E0` afterwards (first car still at status 0 marked finished) normally finds nothing more.

### No. 8 — `<ClassPoints>` and second results file (H)

- `<Points>` = points of the car with the parameter −1 (overall place); `<ClassPoints>` = the **same value as
  `<ClassPosition>`** passed as the class place (`sub_48C600`). A car whose identifier is 255 has
  `<ClassPosition>-1` and neither `<Points>` nor `<ClassPoints>` (case never met).
- Files: each setting up of a session opens the results stream (`sub_487730`, `<Stream>`, byte "session to
  write" +0x113 of the session object at 1). `sub_48C600` writes the session only if this byte is 1, then resets it to 0
  and, if `Multi-session Results` is 0 (default), closes and writes the file (`sub_48B6D0`):
  `<LogDir>Results\YYYY_MM_DD_HH_MM_SS-RR<S>.xml` (M: folder `dword_AAD720` = `LogDir`, `USERDATA\LOG\`; RR = draw
  0–99; S = `ST`, `S1`…`S4`, `SQ`, `SW`, `SR` according to the session, nothing if `Multi-session Results` is 1; no file if
  the session clock ≤ 5 s; the oldest files beyond `Number Race Results` are deleted, M on the count).
- In a championship: the end of each session left by Next Session writes its file (`sub_4647E0` → `sub_463490`
  when the game state is 4 or 5, M on the meaning of these states); the race is written by `sub_4BCBC0`; the unloading
  (`Steward::Post`, `sub_48D5C0`) calls `sub_48C600` again, which writes **nothing more** (byte at 0), then `sub_48B6D0`, which
  no longer finds an open stream (M: closing by a virtual method). **A single file per session**, no duplicate of
  the race. A session left by LEAVE TRACK outside a race is written at the unloading.

### No. 9 — Vehicle fields and other landmarks (H unless stated)

- **+14332**: proper to each vehicle, computed by the physics (`sub_598D90`, physics object = slot + 4): the
  maximum, over 128 points spread from 0 to a bound of the engine, of the full-throttle power divided by the mass (H,
  `spec_carriere`, correction of §2.4: maximum power-to-weight ratio). It is
  not a category value (correction in §3.5). In the season it serves only the lap minimum (√ of the ratio) and
  the strength of the cars (cube of the ratio).
- **+23576 / +23572**: at each call of `sub_4625A0` (M: eight times per second), if the square of the speed exceeds 1
  (more than 1 m/s), 0.125 s is added to +23576 when the control of the slot is 0 (local player), to +23572
  otherwise; a counter per driver (+0x5B3C + 64 × driver) gets the same time. Reset with the car. So r =
  share of the **time driven** by the player himself (correction in §6.3).
- **+8116** = control of the slot, set by `sub_59F670` (from `ControlType` in a championship): −1 empty, 0
  local player, 1 AI, 2 remote human (the results file writes `<isPlayer>1</isPlayer>` for 2); strength a = 1.0
  for 2.
- **`dword_755614`**: lower bound (70) of the setting `CURNT AI Driver Strength` (bounds 70–120, default 95; the current
  value is `dword_75560C`): f = 1 + (a − 1) ÷ 0.65.
- **"Lap led"**: each recorded lap (record of 24 bytes; +12 lap time) gets in +16, at the crossing of the
  line, the **place of the car at that instant** (`sub_46A5C0`, `sub_483FF0`); "led" = place 1. The bonuses count
  the completed laps, bounded to the number of records.
- **`sub_483F60(0)`**: returns the slot of the car in **first place** (table of places of the session
  object); if this slot is empty, that of the second place. `L` = completed laps of this car.

### No. 10 — `dword_75674C` = `CHAMP Allowed Vehicles` (H)

The seven settings `… Allowed Vehicles` (prefixes `CURNT`, `PRACT`, `QUICK`, `GPRIX`, `CHAMP`, `MULTI`, `RPLAY`, in this
order) are records of 36 bytes from +0x40D0 of `unk_7525D8`, value at +0x14: the fifth (`CHAMP`) has its
value at `unk_7525D8` + 0x4174 = `dword_75674C`. Exact fallback of the draw filter (§1.3): `CHAMP Allowed Vehicles`,
a space, then the value `Vehicle Filter` read at the root of the rFm (empty in this case since none was found);
the `Vehicle Filter` of the season or of the root, if it exists, replaces the whole. With the installed PLR:
`|2005|AType|MType|SRGP|ZR|ZType ` (case never reached with the installed rFm).

### No. 11 — Chaining of the sessions and `Run …` boxes in a championship (H)

- **Offline, no session chains on by itself.** `sub_4647E0` is called only by LOAD CIRCUIT (1 then
  `RaceSession`), Next Session (`sub_4D8AC0` → `sub_4BCA80`), Restart Weekend / Restart Race (below), TeamDriver
  (dead, §2.7), the replay and the multiplayer; the setting up of a session (`sub_48BD00`) chooses a session according to the mode
  but chooses none in mode 4. The "automatic advance" of the update of the Next Session button
  (`sub_4E3D20`) applies only to a **multiplayer server** (N seconds after the end) and, **outside a championship** (mode ≠
  4), to skip by default the sessions whose `Run …` box is unticked. In a championship, qualifying and warm-up are therefore
  always run.
- Next Session is visible in the modes 3 and 4 (and on a server), during the sessions 1 to 6 only.
- The six boxes are single (section `[ Race Conditions ]` of the PLR, no `CHAMP` copy). In a championship:
  `Run Practice1` and `Run Warmup` **ignored** (the weekend starts from `RaceSession`, 1 for a new race; the warm-up
  is always reached); `Run Practice2/3/4` read by Next Session to skip practice sessions (`RaceSession` advances all the
  same, §2.5); `Run Qualify` read by Next Session in qualifying to simulate the end of the qualifying or not (No. 5) — at the passage
  5 → 6 it would also give the qualifying grid, which the championship forces anyway.
- **Restart Weekend / Restart Race** (classes 150 and 151, `APP_Button_Multiplayer_Restart_Event` / `…_Race`, target 1 and
  7, click `sub_4C21D0`, update `sub_4C2260`) are on the page MONITOR MAXIMIZED, opened by "RACE SETTINGS" of the
  monitor. They are **visible offline** (the bit 0 of `dword_9C8148`, which is 3 offline, is the condition):
  Restart Race during the race, Restart Weekend during any session. Offline, Restart Race in a race closes the
  session (results file, career laps) and starts it again (M: restart through `byte_AB8AE7`); Restart Weekend goes back to practice 1 through
  `sub_4647E0(1)` **without touching `RaceSession`**. Consequence in the game: `RaceSession` keeps the old value and Next
  Session then advances it from there; if it was 7 (Restart Weekend during the race), the first Next
  Session carries the "race" to the season with the standings of the moment, goes to the next race (`CurrentRace` + 1,
  `RaceSession` 1). A real oddity, reachable in a championship; to reproduce as it is or to report (porting
  choice).

### No. 12 — `AbortedSeasons` in the whole exe (H)

Sweep of all the code (functions and code outside functions): no reference to the global `0x756A1C` (neither xref nor binary
pattern); all the references to the career `unk_756934` pass the object as `this` to a function of the career
module or to `sub_4CCF20`; the only writes at +0xE8 of these functions are the reset to 0 at the initialisation
(`sub_4738D0`) and the reading of the file (`sub_474A00`); no `inc`/`add`/`sub` instruction on +0xE8 anywhere.
**`AbortedSeasons` is never increased.**

### No. 13 — `CurSeasIndex` not corrected after a removal (H)

`sub_4CCF20(i)` returns the i-th season of the list, or nothing if i < 0 or i ≥ number of seasons. The removal
(`sub_470350`) unlinks the season and decrements the count without touching `CurSeasIndex`. So, for a season removed at
rank r and a current index c: r > c → nothing changes; r ≤ c → the index designates the season that followed the old
current one (r < c) or the removed season (r = c), **or none at all** if it was the last. Another season can thus
become current without having been chosen (finished: "Finished", NEXT RACE hidden; in progress: NEXT RACE prepares it).
Without a current season: SEASONSTATUS "N/A", NEXT RACE hidden, list of the drivers empty, Next Session and LEAVE TRACK
no longer have a season to update. The index is written as it is in the `.cch` and read back as it is; Resume and CREATE
SEASON reset it. Same effect for `APP_Button_Career_AbortCurrentSeason` (absent from the OSC).

### No. 14 — Are the events of the `SceneOrder` in `SeasonRaces`? (H)

`sub_47BA20`, called for each scene found, loads the neighbouring GDB; if it has a key `Filter Properties`, this is
compared with the `Track Filter` of the rFm's root (`*` without a key) by `sub_477AB0`; refusal → the track enters **neither** the
list of tracks **nor** `SeasonRaces`. Otherwise (or without `Filter Properties`) the track is added once (file
name without case) and the content of the GDB is stored under the node `SeasonRaces`; `sub_476C70` then looks up the event
name there.

Filter (`sub_477AB0`, the same function as the vehicle filter): words of the filter separated by space, comma,
tab; `|` or `OR:` (default) puts the following words into "or", `&` or `AND:` into "and", `!` or `NOT:` into
"except"; a word of the filter equal to a property (without case) **or** equal to `*` is satisfied. Accepted if (an "or" word
is satisfied, or else, failing that, there are "and" words and all are) and no "except" word is. A `*`
in the properties of a GDB is only a word like any other.

Result with the installed files (`trackfilter.py`): a single GDB refused, `S_Heights_Short` for OWChallenge06
(`Track Filter = OWChallenge`, properties `RoadCourse 2005 SRGrandPrix`). **All the events of the `SceneOrder` of
all the installed seasons are in `SeasonRaces`**: no "Could not find" message. Only the `SceneOrder` lists
of the root have absent names (OWChallenge06: `S_Heights_short`; Panoz: `CIS_GP`, `Euro_GP`,
`Malaysian_GP`, `Texas_Shootout`, without a GDB); no installed season uses them.

### No. 15 — `sub_4EDB70` (H)

Class **`APP_Button_MainPageNav`**, index **136** of `off_73C5F0` (the factory `sub_4F0170` compares the OSC's name with
`off_73C5F0[i]` then jumps through the same entry i of its jump table; case at 0x4F27A2). Method table `off_6CC010`,
click +0x9C = `sub_4D84F0` (mode 4 → `CHAMPIONSHIP MAIN`). Absent from the installed OSC: nothing to port.

### Complements for the season cycle

- **CAREER_PAGE_ONE at the opening**: see No. 1 (the list of the drivers is recomputed at each opening, once).
- **Videos**: order and conditions of §4.2 to §4.5 not contradicted by the day's readings; nothing to add.
- **List of the drivers, two drivers with the same text**: not read again this day; §5.1 point 4 unchanged.
- **For the port** (reminder of the new points): mid-session flag with its four causes; simulation of the end of the
  qualifying by Next Session only if `Run Qualify`; `Run Practice1` and `Run Warmup` without effect in a championship;
  Restart Weekend that does not touch `RaceSession`; one results file per session; `VehFile` in capitals relative
  to the game; reading of the `.cch` (values between quotes kept as they are, whole keys without case);
  `CurSeasIndex` never corrected; no anti-tampering penalty to reproduce.

### Landmarks added

Pages: `sub_514840` (open a page), `sub_514950` (by name), `sub_5116F0`, `sub_513D80`, `sub_513780`, `sub_514710`,
`sub_514200`. Reading: `sub_60AE60`, `sub_60B1B0`, `sub_60B3B0`, `sub_60B4C0`. Vehicles: `sub_47E8E0`, `dword_AAD6F8`
(`VehiclesDir`), `dword_9D42EC`. Player: `sub_453DC0`, `sub_45C070`, object `unk_7525D8` (+0x11C name, +0x40D0 `Allowed
Vehicles`, +0x3020 `AI Driver Strength`, +0xAAC `Run Practice1`… +0xB24 `Run Warmup`, records of 24 bytes, value at
+0x14). Mid-session: `sub_46A5C0` (line), `sub_488900` (phases), `sub_46CC50`, `byte_AB8AE5`, `sub_4BB9B0`, `sub_4BD3B0`,
`sub_59F670`. Sessions: `sub_4D8AC0` (click of Next Session), `sub_4E3D20` (its update), `sub_4C21D0` / `sub_4C2260` /
`sub_4ECF60` (Restart, `off_6C9638`), `dword_9C8148`. Grid: `sub_46D930`, `sub_4682F0`, `sub_468300`, `sub_480190`,
`sub_482DF0`. Simulation: `sub_4C0F30`, `sub_470760`, `sub_471630`, `sub_470650`, `sub_46CC50`, `sub_47FC20`,
`sub_484620`, `sub_4845E0`. Results: `sub_487730`, `sub_48C600`, `sub_48B6D0`, `sub_463490`, `sub_48D5C0`,
`byte_755504` (`Multi-session Results`). Fields: `sub_598D90` (+14332), `sub_4625A0` (+23572 / +23576),
`sub_483FF0`, `sub_483F60`. Seasons: `sub_4CCF20`, `sub_470350`. Tracks: `sub_47BA20`, `sub_477AB0`, `sub_476C70`.
Class 136: `sub_4EDB70`, `off_6CC010`, `sub_4D84F0`.
