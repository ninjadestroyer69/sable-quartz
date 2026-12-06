# Clean-room specification: menus before the track: main menu, profile, cars, career, circuits (rFactor 1.255)

13 November 2026. Behaviour note for rfvita. It describes what the game's pages do before the loading of a
session, in words, and compares them with the port page by page. The session and options pages (monitor, garage, replay,
options, controls) are dealt with by another note.

**Sources.**
- `rFactor.exe` 1.255, private copy `p1_trans/rf.i64` (the previous copy answered "Database is empty":
  replaced on 13 November by a new copy of the master, the old one kept as `rf_empty_old.i64`). Read for the
  behaviour only. The `sub_XXXXXX`, `dword_XXXXXX` and offsets are **landmarks**. No listing is reproduced.
- Interface: `UIData/UI.OSC` (12 layers, 158 pages), `UIData/*.uit`, `UIData/credits.txt` and `UIData/<rFm>CREDITS.txt`,
  read without modification.
- Player files: `UserData/xfg/xfg.PLR`, `UserData/xfg/*.cch` (5 careers), `UserData/KnownRFMs.ini`, `Config.ini`,
  `rFm/*.rfm`, `rFm/*.tga`, `GameData/Vehicles/**` (VEH, team pictures), `GameData/Vehicles/Vview.scn`,
  `GameData/Locations/**` (`*Thmb.tga`), `GameData/Nations`, `GameData/Helmets`.
- Port (read only): `game/main.c` (navigation, `run_code`, `go_page`, `goto_mode`), `menu.c`, `osc.c`, `ui.c`,
  `apps.c` (lists, spinners, buttons), `career.c`, `content.c`, `settings.c`, `rfm.c`, `spin.c` (showroom), `race.c`.

**Related specs, not copied.**
- `menu_audit.md`: values, PLR keys, bounds and defaults of all the settings (spinners and sliders). This note
  does not repeat them; it refers to its tables.
- `spec_reglages.md` part E: championship options in the season block of the `.cch`, CREATE SEASON, `ConfigOverrides`.
- `spec_modeles_voiture.md` §6.4: list of the skins (VEHICLE_PAGE_SKINS, FIRST_VEHICLE_SKINS_LISTBOX) and showroom.
  The catalogue of the cars without the cap of 400 VEH is being ported by another agent: cited, not redone.
- `spec_garage_moniteur.md`, `spec_replay.md`: session pages (out of scope).

**Confidence.** **H**: seen in the exe or in the files. **M**: deduced (adjacency, data, name of the widgets), not seen
in full in the exe.

**Vocabulary.** "Dead page": page present in the OSC but that no action of the OSC or of the exe opens. For a
dead page, the state "ok" means that the port does not open it either; there is nothing to connect.

---

## 0. What to remember

Corrected on 22 November 2026: the sentences "The port …", "Missing from the port" of this section and the "Port" and "State" columns of §1 to §7 describe the port of 13 November 2026 **before** its porting, done the same day: manual "Menus: navigation (13 November 2026, `spec_menus_avant_piste.md` §1, §2 and §8.2–8.3; `spec_menus_seance_options.md` §1 and §11 C1–C2, C12)" and "Menus before the track: profiles, career, cars, tracks (13 November 2026, `spec_menus_avant_piste.md` §2 to §6, §8.4 to §8.12)", which give the port's state and its remaining differences. For example the `.cch` paths are now relative to the game's root, prefix included (`career.c` `career_relative_file`, `career_full_path`; manual chapter 8, "Player"). They are kept as the history of the plan.

1. **The car paths of the `.cch` are relative to the game's root** (`File="GAMEDATA\VEHICLES\HAMMER\SRGP\...\RFACTOR_20.VEH"`,
   `SinglePlayerVehicle="GAMEDATA\VEHICLES\..."`). The port writes and compares them **relative to `GameData/Vehicles`**:
   no owned car of a career of the real game is recognised, and the career's car is not taken back (§4.1). **H**
2. **Right to drive** (`DriveAnyUnlocked` of the rFm: 0 own, 1 unlock, 2 all; absent = 1): LOAD CIRCUIT refuses
   a car not allowed with "You are not allowed to drive the current vehicle", and the return to the menu brings the
   car back to an allowed car ("Reverted to owned vehicle"…). NSCRS06, Panoz and RALLYWORLD4 are 0. Missing from the port. **H**
3. **NO_OPPONENTS**: LOAD CIRCUIT (outside a championship) builds the list of the possible opponents; empty → popup
   NO_OPPONENTS, no loading. Missing from the port. **H**
4. **Opponent filter** = `SinglePlayerFilter` of the career's `.cch` (e.g. OWChallenge06: `"rF3"`, SRGrandPrix05:
   `"Hammer6"`) + `!NO_AI`. The port takes the terms of the rFm's filter, all ticked, without saving: in an OWC quick race
   the port makes Formula IS, Academy Racer and rF3 race where the player's game puts only rF3 (§6.3). **H** (filter), **M** (list of the boxes)
5. **Profiles**: the game lists `UserData\**\*.PLR`, opens FIRST_PROFILE_PAGE if there is none, creates a profile
   (unique name without case, otherwise PROFILE EXISTS PAGE), changes profile through the drop-down list. The port takes the first folder
   and can neither create, nor delete, nor change profile; its Create/Delete pages open but do nothing (§3). **H**
6. **Popups ("Modal" layer)**: the OSC places their widgets **relative to the origin `Pos-w-h` of the page**
   (188,277 for the small ones), over the page one comes from. The port draws the popup alone, on a black background, with
   the widgets at the raw coordinates (often negative, so off screen). `Do_Last_Page` (Cancel button) is not read:
   Cancel is inert (§1.1). **M** (origin), **H** (the rest)
7. **A button can cancel its page**: the widget's own action comes before `Do_Page` and can cancel it (LOAD CIRCUIT,
   Create of a season, Sell Car, Accept of a profile). The port always chains `Do_Page`. **H**
8. **Greyed buttons**: Buy/Sell/Install, Resume, Create, Accept of an empty profile are greyed when the action is
   impossible. The port greys nothing and answers with a message. **H**
9. **Championship**: RACE SEASON goes to CAREER_PAGE_ONE if there is a current season, otherwise CAREER_SEASON_SELECT; with a
   session loaded, it does nothing (no confirmation). The list of the seasons has three columns (name, "In Progress" /
   "Available" / "Need A Vehicle: …" / "Insufficient Funds" / "Locked", entry fee) and only the seasons
   "In Progress" or "Available" can be chosen (§5). **H**
10. **Exit**: EXIT opens the credits page; EXIT on this page quits. The port quits on START from any
    menu and EXIT never quits (§2). **H**
11. **Showroom**: the car shows `purchased`, `locked` or `not_purchased` according to the career. The port always shows
    `purchased` (§4.2). **H**
12. **Dead pages**: 20 of the 58 pages of this note are never opened (weather, PROFILE_TEAM, VEHICLE DEV ONLY…), and 3
    are not applicable on the Vita (demo, video export, multiplayer). Nothing to connect (§1.5).

---

## 1. Common mechanics of the pages

### 1.1 Layers, origin of the pages, popups

| Point | Game | Port | State |
|---|---|---|---|
| Origin of the widgets | Each page has `Pos-w-h=(x,y,w,h)`. The positions of the widgets are read **relative to (x,y)**: R_FACTOR_DELETE_PROFILE (188,277) puts "Delete Player?" (202,24) at (390,301), in the centre of the screen. **M** (consistency of all the popups; the loader was not read) | `menu.c` keeps (x,y) in `Page` but `main.c` draws and tests the widgets at the raw positions. The full pages (0,0) do not change; the popups at (188,277) have their widgets off screen or badly placed. | wrong |
| "Modal" layer (POPUPS) | The modal page is drawn **over** the page one comes from (background `BlankButton0000.bmp` 424×46 only). **M** | The popup replaces the page: black background, band 424×46. | wrong |
| `Do_Last_Page=X` | Back to the previous page (Cancel, GENERIC_BOUNCER). **H** (OSC; landmark `Do_Last_Page` read by the loader) | `menu.c` reads only `Do_Page` and `Run_Code`: the button is not "actionable", it does nothing. | missing |
| Several `Do_Page` | Executed in order: the last one wins (CIRCUIT: `MAIN MENU` then `SELECTCIRCUITPAGE`). **H** | `go_page` tries from the last to the first, stops at the first found: same result when the last one exists. | ok |
| The widget's own action | Called before the `Do_Page` (slot +0x74 of the buttons' virtual table); a return of −1 **cancels** the change of page. **H** (`sub_4EB2B0`, `sub_4EC550`, `sub_4CEF70`, `sub_4E3B50`, `sub_4DDB30`) | `apps_button` returns nothing; `Do_Page` always followed. | wrong |
| Greyed button | Regular update (slot +0x88) that calls "disable" according to the state: see §3.3, §4.4, §5.3. **H** | Nothing greyed. | missing |
| `GENERIC_BOUNCER` | Invisible full-page area that brings back to the previous page on a click (`Do_Last_Page`). **M** | Ignored. | missing |
| Bink banners `APP_PICTURE_TEAMTHEMEMAINBINK` (`RFM\ANY_DEV_ONLY.bik`) | Play `GamesDir\<rFm without extension>.bik` if it exists (OWChallenge06, SRGrandPrix05). **H** for the rule of the name (`sub_4C7220`; variant `_logo.bik`: `sub_4C7090`), **M** for the link to the widget | Skipped (`skip_gizmo`). | ok: **not applicable on the Vita** (no Bink); show nothing, like the game without a `.bik` |

### 1.2 `Run_Code` codes

Table of the exe (index = case number of the dispatcher `sub_4BE390`, strings at 0x7349C0 + 0x80·i). **H**

| i | Code | Used by the OSC | Port |
|---|---|---|---|
| 0–4 | Set Gamemode Practice / Quickrace / Grandprix / Championship / Multiplayer | no | — |
| 5 | Shut Down Multiplayer | no | — |
| 6, 7, 8 | Check, then goto practice / quickrace / grandprix | navbar (practice, grandprix) | yes (§1.3) |
| 9 | Check, then goto championship | navbar | wrong (§1.3) |
| 10–12 | Check, then goto multiplayer join / create / settings | navbar Connect | message (§2.1) |
| 13 | Check, then goto replay | navbar, menus | yes |
| 14 | Check, then exit game | no | the port quits the application |
| 15 | Check, then goto Main | 3 buttons out of scope | yes |
| 16 | Run delayed Action | CHAMPIONSHIP START NEW SEASON WANING | yes |
| 17, 18 | Setup for new player / for player edit: shows or hides the widgets named `ADD PROFILE TEXT BOX` and `TEXT NAME` | no (and these names do not exist in the OSC) | — |
| 19–21 | Select Menu One/Two/Three (unfolds the navbar) | buttons LVL1–3 | yes (`branch_of`) |
| 22 | Reset Main Nav Menu (folds the navbar of MAIN MENU) | 10 buttons | yes |
| 23 | Save Profile (writes the PLR) | no | — |
| 24, 25, 26 | Move control to options / to realtime; Go to realtime skip monitor | controls pages | other note |
| 27–32 | Multi Filter add / remove / add all / remove all / invert all / default | OPPONENT INFORMATION (add all, remove all, invert all) | yes, on the wrong list (§6.3) |
| 33 | Add Profile Release | no | — |
| 34 | Add Server Release | no | — |
| 35 | Bounce Back to Main | no | — |
| 36 | Initiate multiplayer Join | no | message |
| 37 | Toggle Credits | EXIT GAME | missing (the text of the code shows in the status line) |

### 1.3 Game modes and change from one mode to another (`sub_4BE390`)

The game's numbers: 1 practice ("TESTING"), 2 quick race, 3 weekend ("RACE WEEKEND"), 4 championship, 5 multiplayer,
6 replay. **H** The port numbers practice = 2 (`MODE_PRACTICE`): without a visible effect as long as these numbers stay internal;
to be fixed if a setting "per mode" must read the game's number (menu_audit §1).

"Loaded session" = state 5 of the game (`dword_9C8144`). Current mode = `dword_755B88`.

| Code | No session | Session loaded, same mode | Session loaded, other mode | Port |
|---|---|---|---|---|
| goto practice | mode 1, SELECTCIRCUITPAGE | MONITORPAGE | confirmation (code kept 6) | ok (number 2) |
| goto quickrace | mode 2, SELECTCIRCUITPAGE | MONITORPAGE | confirmation (7) | treated as grandprix (mode 3): unused by the OSC |
| goto grandprix | mode 3, SELECTCIRCUITPAGE | MONITORPAGE | confirmation (8) | ok |
| goto championship | mode 4; **CAREER_PAGE_ONE** if the career has a current season (`CurSeasIndex` valid), otherwise CAREER_SEASON_SELECT | **nothing** | **nothing** | wrong: always CAREER_SEASON_SELECT; confirmation if a session is loaded |
| goto replay | mode 6, REPLAY MINIMIZED | REPLAY STUDIO PAGE | confirmation (13) | ok |
| exit game | page EXIT GAME | confirmation (14) then EXIT GAME | same | the port quits the application |
| goto Main | MAIN MENU | confirmation if changes are not saved (`byte_AEDFD4`), otherwise unloads and MAIN MENU | same | unloads without confirmation |
| Run delayed Action | — | unloads the session (`sub_4BDA30`) then: 6/7/8 → mode 1/2/3 + SELECTCIRCUITPAGE; 13 → mode 6 + REPLAY MINIMIZED; 14 → EXIT GAME; 15 → MAIN MENU | | ok except 9, 14 |

The modes 2, 4, 5, 6 answer "Not Available In Demo" in a demo version; the full version never shows
it. **H**

### 1.4 Vita buttons (addition of the port)

| Button | Port today | Expected (the game's behaviour, not applicable on the Vita: mouse and Esc) |
|---|---|---|
| Cross / touch | click | ok |
| Circle | back to MAIN MENU **and unloads the session** without confirmation | equivalent of code 15 "Check, then goto Main": confirmation if changes are not saved |
| START | **quits the application** from any menu | open EXIT GAME (button EXIT); quit only from EXIT GAME (§2.2) |

### 1.5 Dead pages (no entry in the OSC or in the exe)

UNSUPPORTED_FEATURE, PROFILE_TEAM, PROFILE_VEHICLE, PROFILE ADD PAGE 3, PROFILE ADD PAGE 4, DELETE PROFILE (layer MAIN),
POPUP_ADDPROFILE_FORCED (its Accept aims at `SELECT SEASON`, a page that does not exist), FIRST_PROFILE_RACING_SERIES,
FIRST_VEHICLE-PAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY (chain that starts only from
FIRST_PROFILE_RACING_SERIES), OWNED_VEHICLE_PAGE, FILTER VEHILES (empty), VEHICLE DEV ONLY, CIRCUIT INFORMATION STATISTICS
(empty), TRACK INFORMATION, CIRCUIT_WEATHER, CIRCUIT_WEATHER_QUAL, CIRCUIT_WEATHER_WARMUP, CICUIT_WEATHER_RACE (the four
cite only one another). Dead links: `PROFILE_RACING_SERIES_FILTERS` (invisible button of PROFILE_RACING_SERIES and
FIRST_PROFILE_RACING_SERIES_LISTBOX), `SELECT SEASON`. **H**

Not applicable except in special cases: DEMO_PAGE (demo only, `sub_5BCC50`), RF PROGRESS BAR (AVI export of the studio,
`sub_545C80`), NO_PLAYER_CARS_PAGE (multiplayer, `sub_4E3B50`).

---

## 2. Main menu and exit

### 2.1 MAIN MENU and widgets of the MAIN layer (common to all the pages of the layer)

| Widget (caption) | Game | Port | State |
|---|---|---|---|
| `APP_PICTURE_MAINPAGEVEHICLEDISPLAY` (`USERDATA\tmpvehicle.scn`) | Showroom of the current car: the game rewrites `Vview.scn` as `SaveDir\tmpvehicle.scn`, loads the car (upgrades installed on the owned car, current skin on the 22 slots, the profile's helmet), settles the wheels, then **deletes** the file. Landmark `sub_4E8190`. **H** | `spin_draw`: car chosen in the showroom, without a temporary file. | partial (overlays, §4.2; skin: spec_modeles_voiture §6.4) |
| `APP_NAVBAR_VERTICAL` (Customize / Control / Connect) | Three branches, tabs PLAYER→BASICPROFILEPAGE, SETTINGS→BASIC PAGE, VEHICLE→VEHICLE_PAGE; TESTING, RACE WEEKEND, RACE SEASON, REPLAY FRIDGE (codes 6, 8, 9, 13); JOIN, CREATE, SETTINGS (codes 10–12). | Read and animated (`read_navbar`, `navbar_place`); codes of §1.3. | ok except RACE SEASON (§1.3) |
| Connect → JOIN / CREATE / SETTINGS | Mode 5, MPLOBBY_MINI_CHAT / MULTIPLAYER_CREATEGAME / MPSETTINGS (confirmation if a session of another mode). **H** | Status line "Multiplayer is not available on PS Vita". | ok: **not applicable on the Vita** (the message is enough; keep the branch unfoldable) |
| `APP_BUTTON_SMART` LVL1–3 | Unfold a branch (codes 19–21). | ok | ok |
| `APP_BUTTON_EXITGAME` ("EXIT") | Type 115: if the current page is EXIT GAME → quit; otherwise → page EXIT GAME. Landmark `sub_4DDB30`. **H** | `Do_Page=EXIT GAME` only: opens the page, never quits. | wrong |
| `APP_TEXTVALUE_PROFILENAME` | Name of the current profile. | `g_player` (name of the folder). | ok |
| `APP_TEXTVALUE_CAREERCREDITS` | Credits of the career (current rFm) with a thousands separator. When the sum changes (same profile, same rFm), the figure **scrolls** towards the new value (step = Δ × time factor × 0.2857, at least 1 credit; factor: **M**, no doubt the frame duration) and the message "Credits earned: N" or "Credits spent: N" is shown. Landmark `sub_4D28F0`. **H** | Direct value, without scrolling or message. | partial |
| `APP_TEXTVALUE_GAMEVERSION` ("1.185") + "VERSION:" | Version of the executable (1.255 here). **M** (text of the OSC = example value) | Shows the OSC's caption "1.185". | wrong |
| `APP_PICTURE_GAMEICONDISPLAY` (165×165) | `GamesDir\<rFm without extension>.tga` (e.g. `RFM\NSCRS06.tga`, 165×165); picture absent → `DFCarIcon.bmp`. Landmark `sub_4C6870`, `sub_4C69A0`. **H** | Nothing (the `.bik` caption is set aside). | missing |
| `APP_TEXTVALUE_GAMEMESSAGE` | Line of the game's messages (`sub_4CCDF0`). | `g_msg` / status line. | ok |
| `GENERIC_TOOLTIPGIZMO` | Tooltip at the bottom. | `hover_tooltip`. | ok |
| `KnownRFMs.ini` (at start-up) | The game compares the `*.rfm` of `GamesDir` with `SaveDir\KnownRFMs.ini`; if it finds new ones, it rewrites the file and, if it is not the very first installation, **switches to the first new rFm**. Landmark `sub_45BD50`. **H** | Missing. | missing (8 known rFm = 8 installed here: no effect on this installation) |

State of the page: **partial**.

### 2.2 EXIT GAME

| Widget | Game | Port | State |
|---|---|---|---|
| `APP_ANIMATION_CREDITS` (`isilogo`) | Scrolling of `OptionsDir\credits.txt`; lines `<GRAPHIK>` (picture, taken in `uilogo.mas`), `<TITEL>`, `<UNTERTITEL>`, text; a line `<your name here>` is replaced by the name of a profile drawn at random among the `*.PLR`. Landmarks `sub_4E2830`, `sub_4E2320`. **H** | Nothing. | missing |
| "More Credits" (`Toggle Credits`) | Increments a counter; not zero → credits of the mod: name of the rFm file without extension + `credits.txt` (`UIData\NSCRS06CREDITS.txt`). **H** (exact switch between the two: **M**) | Unknown code: its text shows in the status line. | missing |
| EXIT (layer) | Quits the game from this page. | Does not quit (§2.1). | wrong |

State: **wrong**.

### 2.3 DEMO_PAGE, UNSUPPORTED_FEATURE, RF PROGRESS BAR

| Page | Game | Port | State |
|---|---|---|---|
| DEMO_PAGE | Demo mode of the trial version (`sub_5BCC50`, state 5): "Not available in trial.", film `demobink.bik`. | never opened | ok (not applicable) |
| UNSUPPORTED_FEATURE | dead | never opened | ok |
| RF PROGRESS BAR | AVI export of the replay studio (audio and video bars, "Press and hold X key to cancel"), `sub_545C80`. | never opened | ok: **not applicable on the Vita** (no video export) |

---

## 3. Profiles

### 3.1 Files and current profile

- A profile = `SaveDir\<name>\<name>.PLR` (`SaveDir=USERDATA\`). List of the profiles: **recursive** search of `*.PLR`
  under `SaveDir` (`sub_4E5700`, pattern of the class built by `sub_4E8B70`). **H**
- Start-up (`sub_4EA230`): empty list → `FIRST_PROFILE_PAGE` ("first launch" flag); otherwise loading of the
  current profile (`sub_45F290`). **H**
- Current profile (`sub_45F290`): the name given by the command line `+profile "<name>"` (`sub_453FB0`); otherwise, or if
  this PLR cannot be read, **the first `*.PLR` found under `SaveDir`** (order of the finder in mode 2), skipping
  `DedicatedServer\DedicatedServer.plr`. The loaded PLR is rewritten at once (`sub_45C3B0`). **H**; meaning of the sort "mode 2": **M**
- During the game, the profile chosen in the drop-down list stays the current one (the name is kept in memory); from one
  run of the game to the next, without `+profile`, it is again the first of the list. **M**
- The PLR carries in `[ DRIVER ]`: `Vehicle File` (path relative to the game's root), `Team`, `Original Driver`,
  `Nationality`, `Birth Date`, `Location`, `Game Description` (current rFm), `Season`, `Helmet`, `Unique ID`; in
  `[ SCENE ]`: `Scene File` (last circuit), `Scene Description`, `AI Database File`; in `[ Graphic Options ]`:
  `Player Livery`. Landmark: registration of the keys near 0x454170–0x4542DD. **H**

**Port.** `pick_profile` (`apps.c`) takes the **first folder** of `UserData` that contains `<folder>.plr` (order of the
Vita's file system), reads its `Game Description`, then replaces it with that of `UserData/<player>/rfvita.ini`
(file of the port's own, written at each change of series). No `FIRST_PROFILE_PAGE`, no creation, no
list. The port never rewrites the PLR (choice of menu_audit §3): `Vehicle File`, `Team`, `Scene File`,
`Game Description` of the PLR are neither read (except `Game Description`) nor written; `Helmet`, `Nationality` go into
`rfvita_options.ini`.

### 3.2 Creation of a profile (`sub_4EB2B0`, buttons `APP_UNIQUE_BUTTON_ADDPROFILE` and `APP_BUTTON_ADDPROFILE`) **H**

1. Name read in the field `TEXTINPUT_NEWPROFILENAME`. Empty → action cancelled (one stays on the page); the button is greyed
   as long as the field is empty (`sub_4C1810`).
2. Name already present (comparison **without case** with the list) → message "Profile already exists", page
   PROFILE EXISTS PAGE, action cancelled (`sub_4D0B20`).
3. Otherwise: creation of the folder `SaveDir\<name>\`, reset to the defaults of the player's data (`sub_4599B0`), reset
   of the career from the rFm (`sub_4738D0`: `DriveAnyUnlocked`, `StartingExperience`, `StartingMoney`,
   multipliers `BaseCreditMult`, `LapMoneyMult`…), new name, reloading of the cars, writing of the PLR,
   reloading of the profile. Then the next page of the OSC.
4. `TEXTINPUT_BIRTHDATE` and `TEXTINPUT_LOCATION` fill `Birth Date` and `Location` (optional fields).

**On the Vita**: typing on the keyboard is **not applicable**; the port must open the system keyboard (IME dialog of the
Vita) when a field `TEXTINPUT_*` is pressed, and show the typed text in the box.

### 3.3 Change, delete

- **Drop-down list** `APP_DROPDOWNSPINBOX_PLAYERPROFILE` ("SELECT PROFILE"): one entry per PLR, text = name of the
  file without path or extension, **put in capitals** (`sub_4E5700`); arrows = next / previous entry **in a
  loop** (`sub_4DE7C0`); change → refresh of the page and loading of this PLR. **H** for the list and the
  loop; **M** for the loading chain (class method `sub_4C55D0` → `sub_45F240`, call via `sub_4D0AC0` not
  read) and for the capitals (the display function was not followed)
- **Deletion** (`APP_BUTTON_DELETEPROFILE` of R_FACTOR_DELETE_PROFILE): the handler was not found. Expected
  : deletion of the current profile then loading of another profile, FIRST_PROFILE_PAGE if none is left. **M**
- `Save Profile` (code 23) exists but no page uses it; the game writes the PLR at the loading, at the creation, on
  going into a session and at the exit (callers of `sub_45C3B0`). **H**

### 3.4 BASICPROFILEPAGE

| Widget (caption) | Game | Port | State |
|---|---|---|---|
| `APP_DROPDOWNSPINBOX_PLAYERPROFILE` (SELECT PROFILE) | §3.3; the value is the current profile's name as stored, case kept (`sub_4C5530`, entry +0xC4), the dropped list's entries in capitals (`sub_4E5700`). **H**, real game "xfg" (21 November 2026) | Shows `g_player`, arrows without effect. | missing |
| `APP_SPINBOX_PROFILE_SERIES` (RACING SERIES) | Scrolls through the rFm (same list as §3.6); change = new current rFm (`Game Description` of the PLR, career `<rFm>.cch`, `ConfigOverrides`). **M** (link widget–function) | `open_mod` in a loop, `rfvita.ini` written. | ok (written outside the PLR) |
| `APP_SPINBOX_PROFILE_TEAM` (TEAM) | Scrolls through the teams of the rFm. **M** | "Team" rows of the tree, in a loop. | ok **M** |
| `APP_SPINBOX_PROFILE_VEHICLE` (VEHICLE) | Scrolls through the cars. **M** Shows the vehicle record's description (+504: `Description`, else "#" + `Number` + space + `Team`; `sub_4D5590`). **H**, real game "Academy Racer #12" | All the visible cars in a loop. | partial **M** (perhaps limited to the team in the game) |
| `APP_SPINBOX_PROFILE_HELMET` (HELMET) | Helmets of `HelmetsDir`; writes `Helmet`. | Sorted list of the `.dds` of `HelmetsDir`; `rfvita_options.ini`. | ok (menu_audit §4) |
| `APP_SPINBOX_PROFILE_NATIONALITY` (NATIONALITY) | Fixed table of about 120 adjectives in the exe (menu_audit §4); writes `Nationality`. | 55 flags of `GameData\Nations` without `_mini`. | partial (menu_audit) |
| `TEXTINPUT_BIRTHDATE`, `TEXTINPUT_LOCATION` | Entry of `Birth Date`, `Location`. | Nothing. | missing (IME, §3.2) |
| Create (→ PROFILE ADD) | §3.2 | Opens the popup (badly placed, §1.1). | wrong (see PROFILE ADD) |
| Delete (→ R_FACTOR_DELETE_PROFILE) | §3.3 | Opens the popup. | wrong |
| "Advanced" buttons (series, team, vehicle, helmet, nationality) | → PROFILE_RACING_SERIES, VEHICLE_PAGE, VEHICLE_PAGE, PROFILE_HELMET, PROFILE_NATIONALITY | `Do_Page` | ok |
| `APP_UNIQUE_DISPLAY_TRACKSTATS` (STATISTICS, columns `10 90 190 250 330 410 490`) | Statistics of the current career (`[PLAYERTRACKSTAT]` of the `.cch`), landmark `sub_4CDBF0`: for each circuit, a line "Circuit: <name>", a header line "-Class- -Laps- -Best- -Qualifying- -Race-" (first column empty), then one line per `ClassRecord`: class ("* OVERALL *" for `*`), laps with a thousands separator, best lap, qualifying, race in `m:ss.sss` (seconds on 6 characters, 3 decimals) or `-:--.---` if ≤ 0; an empty line between circuits. **H** The name is the `SettingsFolder` of the rFm's GDB block of that name (`sub_476CD0` on `SeasonRaces`), else its `TrackName`, else the career's name as written ("Brianza_JR", "Jacksonville"). Before filling, the tracks are sorted by name and each track's records by class (`sub_472010` → `sub_4715B0`, merge sort `sub_470570` / `sub_46EFC0`, `_stricmp` < 0 takes the left entry). Lines 14 units apart (a select box: `sub_508C20`, `sub_5021C0`). **H**, real game 21 November 2026 | Nothing. | missing |
| `APP_PICTURE_TEAMTHEMEMAINBACKGROUND` (`static_car_side`), headers | the class draws only `<Manufacturer>MainBK.jpg` / `DFMainBk.jpg`, never `carside0000.tga` (`spec_pages_osc` §1.4): nothing on this page | nothing since 21 November 2026 (drew the car outline) | ok |

State: **partial**.

### 3.5 PROFILE_HELMET, PROFILE_NATIONALITY

| Page | Widget | Game | Port | State |
|---|---|---|---|---|
| PROFILE_HELMET | `APP_SELBOX_HELMETLIST` | List of the helmets; choice = `Helmet` of the profile, helmet of the showroom. **M** | Not recognised (`list_kind`): empty box. | missing |
| | `APP_SELBOX_HELMETDESCRIPTION` (`vehtemp.ini`) | Description of the helmet. Content not established. **M** | Nothing. | missing |
| | Return (Button_return) | → BASICPROFILEPAGE | ok | ok |
| PROFILE_NATIONALITY | `APP_SELBOX_NATIONALITYLIST` | List of the nationalities (same table as the spinner). **M** | Nothing. | missing |
| | `APP_PICTURE_FLAGICONDISPLAY` | Flag `OptionsFlags\<Nationality>.jpg`. **M** | Nothing. | missing |

States: **missing** for both pages.

### 3.6 PROFILE_RACING_SERIES

| Widget | Game | Port | State |
|---|---|---|---|
| `APP_SELBOX_SERIESLIST` | One rFm per row: all the `*.RFM` of `GamesDir`, **recursive**, order of the finder (mode 0), label `Mod Name`, otherwise `Game Name`. ANY_DEV_ONLY appears in it. Landmark `sub_479C60`. **H** (exact order: **M**, alphabetical without case expected) | `rfm_scan`: folder `rFm` alone, enumeration order of the Vita, label `Mod Name` otherwise name of the file. | partial |
| `APP_SELBOX_RFMDESCRIPTION` (`rfm.uit`) | Template: `Name: <Mod Name >`, `Opponents: <Max Opponents >`, `Cash: <StartingMoney >`. | `expand_template` | ok |
| `APP_PICTURE_GAMEEXAMPLEDISPLAY` (620×310) | `GamesDir\<rFm without extension>_logo.tga` (620×300 on NSCRS06); fallback `DFCarIcon.bmp`. Landmark `sub_4C6870`. **H** | Nothing. | missing |
| Invisible button → `PROFILE_RACING_SERIES_FILTERS` | page that does not exist: without effect | `go_page` puts the name in the status line | wrong (minor: show nothing) |

State: **partial**.

### 3.7 Profile popups

| Page | Widgets and game | Port | State |
|---|---|---|---|
| PROFILE ADD (popup 188,277) | Fields name, birth date, location; Back → BASICPROFILEPAGE; Accept (`APP_UNIQUE_BUTTON_ADDPROFILE`, target of the Enter key `EnterTarget`): §3.2, then PROFILE ADD PAGE 2. | Popup badly placed, no field, Accept changes page without creating anything. | wrong |
| PROFILE ADD PAGE 2 | List of the series + description + logo; Accept → MAIN MENU. | List and description work, logo missing, badly placed. | partial |
| PROFILE ADD PAGE 3, 4 | dead | — | ok |
| PROFILE EXISTS PAGE | "This Player Already Exists" / "(and is pretty good!)", Back → BASICPROFILEPAGE. Opened by §3.2 point 2. | never opened | missing |
| R_FACTOR_DELETE_PROFILE | "Delete Player?", Back, Accept (`APP_BUTTON_DELETEPROFILE`) → BASICPROFILEPAGE. | Accept deletes nothing. | wrong |
| DELETE PROFILE (layer MAIN), POPUP_ADDPROFILE_FORCED | dead | — | ok |

### 3.8 First launch (layer FIRST_TIME_PLAYER)

Live chain, opened by the exe when no PLR exists (`sub_4EA230`, `sub_4EF050` which also puts the focus on the
name entry): **H**

1. **FIRST_PROFILE_PAGE**: name (required), birth date and location (optional), spinners series / team /
   car / helmet / nationality; Accept (`APP_BUTTON_ADDPROFILE`, §3.2) → FIRST_PROFILE_RACING_SERIES_LISTBOX.
2. **FIRST_PROFILE_RACING_SERIES_LISTBOX**: list of the series, description `rfm.uit`, logo; Accept →
   FIRST_TIME_VEHICLE_PAGE_LISTBOX.
3. **FIRST_TIME_VEHICLE_PAGE_LISTBOX**: showroom, tree of the teams, `APP_SELBOX_VEHICLELIST`, photo `drvr.tga`; tabs
   INFORMATION (→ FIRST_VEHICLE_PAGE_INFORMATION_LISTBOX, `vehicle.uit` and `team.uit`) and SKINS
   (→ FIRST_VEHICLE_SKINS_LISTBOX, spec_modeles_voiture §6.4); Accept (on the three) → FIRST_PROFILE_HELMET_LISTBOX.
4. **FIRST_PROFILE_HELMET_LISTBOX**: list and description of the helmets, picture `helmet.tga`; Accept →
   FIRST_PROFILE_NATIONALITY_LISTBOX.
5. **FIRST_PROFILE_NATIONALITY_LISTBOX**: list of the nationalities, flag; Accept → MAIN MENU.

The layer also has the rFm's icon (`APP_PICTURE_GAMEICONDISPLAY`). FIRST_PROFILE_RACING_SERIES, FIRST_VEHICLE-PAGE,
FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY are dead (§1.5).

**Port**: none of these pages is ever opened; without a PLR the port runs with the player "Player" and its defaults.
States: 7 pages **missing**, 4 dead pages **ok**.

---

## 4. Cars

### 4.1 Car paths in the `.cch` and the PLR **H**

- `[VEHICLE] File="GAMEDATA\VEHICLES\HAMMER\SRGP\IMAGESPACE_RACING\RFACTOR_20.VEH"` and
  `[CAREER] SinglePlayerVehicle="GAMEDATA\VEHICLES\..."`: path **relative to the game's root**, prefix `GAMEDATA\VEHICLES\`
  included, in capitals in all the player's `.cch`. Same form for `Vehicle File` of the PLR.
- The port (`career.c` `relative_file`, `apps.c` `remember_vehicle` / `select_saved_vehicle`) writes and compares a path
  relative to `<root>/GameData/Vehicles` **without** this prefix: `career_owned` finds no car of the careers of the
  real game, `select_saved_vehicle` does not find the car again (`<root>/GameData/Vehicles/GAMEDATA\VEHICLES\...`), and a
  `.cch` rewritten by the port is no longer readable as it is by the game on the PC.
- Fix: path relative to the game's root, separator `\`, comparison without case; at the writing, keep the game's
  form (capitals, prefix). The cars of `VehiclesDir` of a `ConfigOverrides` keep their real path.

### 4.2 Right to drive, showroom, messages **H**

- `DriveAnyUnlocked` (`sub_4738D0`): "no", "false", "0" → 0; "2" (and another string, no doubt "yes":
  **M**) → 2; any other value, or key absent → 1. Test (`sub_471150`): 0 = owned car; 1 = unlocked
  car (experience ≥ `UnlockExperience`); 2 = always.
- LOAD CIRCUIT refuses a car not allowed: message "You are not allowed to drive the current vehicle", no
  loading (`sub_4E3B50`).
- On the return to the menus (`sub_4E86D0`), if the car is not allowed, the game takes back the first owned car;
  message "Reverted to owned vehicle", "Reverted to unlocked vehicle" or "Reverted to previous vehicle" according to the
  mode. **H** for the texts and the choice of the car; **M** for the exact moment (flag raised at the entry into the menus,
  state 2) and the condition for showing the message.
- Showroom (`sub_4D6980`): instances `purchased`, `locked`, `not_purchased` of `Vview.scn` (looked for in capitals
  by the game, written in lower case in the scene: search without case, **M**).
  Owned → `purchased` alone; not owned and unlocked → `not_purchased` alone; locked → `locked` alone.
  On a change of car, if experience is lacking: message "Additional experience points needed: N".
- Port: `rfm.c` reads `DriveAnyUnlocked` as an integer (`atoi`) and nobody uses it; `spin.c` sets aside `locked.gmt` and
  `not_purchased.gmt` and always shows `purchased`; the lack of experience is added at the bottom of the car's
  description instead of a message.

### 4.3 VEHICLE_PAGE

| Widget (caption) | Game | Port | State |
|---|---|---|---|
| `APP_PICTURE_VEHICLEDISPLAY` | Showroom §4.2. | `spin_draw`, always `purchased`. | partial |
| `APP_TEXTVALUE_CARCLASS` | Owned car: "Class as configured:" + class resulting from the installed upgrades (`sub_476190` on the upgrade list of the owned car). Not owned: "Vehicle not owned". Landmark `sub_4C9310`. **H** (rule of the class: **M**) | "Class as configured:" + `AIUpgradeClass` of the VEH or the team, owned or not. | wrong |
| `APP_SELBOX_VEHICLETREELIST` (TEAM SELECT) | Tree `Category`, leaves = teams, "owned" colour. | `build_vehicle_tree` (catalogue: other agent). | ok **M** |
| `APP_UNIQUE_SELBOX_VEHICLEFILELIST` (VEHICLE SELECT, columns `1 170`) | Cars of the team, one line each: the VEH's `Description`, a tab, the car's price (the vehicle record's +0x4B8, the price the purchase compares with the money) with a comma every three digits (`sub_4D2270`, class 55; `sub_5BD6C0`): "Academy Racer #04   18,500". The `_MP` class (56) puts the ranking state there instead (`sub_534FD0`). Lines of 14 units (§9.8.3 of `spec_pc_video`): 9 visible. At each opening of the page the list is filled again and the current car's line chosen **without moving the list** (`sub_4D24D0`, `sub_505070` with 0, `sub_504F80`). **H** (21 November 2026; seen in the real game) | The same since 21 November 2026; greyed if locked, green if owned (port). | ok |
| Sell Car (`APP_BUTTON_CAREER_SELLVEHICLE`) | Greyed if the sale is impossible (`sub_46E860`). Car entered in a season not abandoned (status ≠ 3) → page CAREER_VEHICLE_IN_ACTIVE_SEASON, sale cancelled; otherwise sale (`sub_4731D0`). **H** | Direct sale, the game's price. | partial |
| Buy Car (`…_BUYVEHICLE`) | Greyed if the purchase is impossible (already owned, funds, lock: `sub_46F830` in test mode); purchase with the messages "You already own this vehicle", "Insufficient funds to purchase vehicle", "Vehicle is locked". **H** | Same messages, never greyed. | partial |
| Show Owned / Show All + "(All Teams Displayed)" | Filter of the owned teams (`dword_AB917C`). Each toggle shows its `Caption2` while on and its `Caption3` while off (`sub_4FD9D0`), through the dictionary when drawn (the real game in French: "Achetées", "(toutes les équipes)"), centred on its rectangle, the 4 × 4 one of the label included. **H** for the captions, observation for the translation (21 November 2026) | `APP_TOGGLESHOWONLYOWNED` | ok |
| `APP_PICTURE_TEAMPARENTDIRECTORYDEPENDENT` (`logo.tga`) | Picture `<parent folder of the VEH's folder>\<name of this folder>logo.tga` (e.g. `Centennial\Centenniallogo.tga` for NSC06_01, `SRGP\SRGPlogo.tga` for the Hammer). **M** (rule drawn from the 10 installed files) | Nothing. | missing |
| `APP_PICTURE_TEAMTHEMEDDISPLAY` (`team.tga`, `number.tga`) | `<VEH folder>\<VEH name><caption>` (e.g. `rfactor_20team.tga`, `rfactor_20number.tga`); nothing if absent. **M** | Nothing. | missing |
| Tabs INFORMATION / SKINS / UPGRADES, Return | `Do_Page` | ok | ok |

State: **partial**.

### 4.4 VEHICLE_PAGE_INFORMATION

| Widget | Game | Port | State |
|---|---|---|---|
| `APP_SELBOX_VEHICLEDESCRIPTION` (`vehicle.uit`) | Template: description, engine, manufacturer, driver, odometer, credits spent, resale price, power, torque, mass. | `expand_template` (`odometer`, `moneyspent`, `sellingprice` computed); adds the lack of experience at the end of the text. | partial (move the lack of experience into a message, §4.2) |
| `APP_SELBOX_VEHICLEDESCRIPTION` (`team.uit`) | Full name, year, headquarters, titles. | same | ok |
| CARCLASS, pictures, showroom | §4.3 | §4.3 | partial |

State: **partial**.

### 4.5 VEHICLE_PAGE_PARTS (upgrades)

| Widget | Game | Port | State |
|---|---|---|---|
| `APP_SELBOX_UPGRADETREELIST` | Tree type → levels; suffix of the level: nothing, "(owned)" or "(installed)", each followed by " *" when it is the level the showroom's car is drawn with (the list at `unk_B1DB5C`: the installed levels when the page is set up, a picked level or class then); "CLASS PACKAGES" first when the file has more than two types and more than one class, its classes as leaves (`spec_physique_inventaire` §3.4). **H** | The same (`apps.c` `build_upgrades`, `g_up_prev`, 30 November 2026); the port's folders open and close. | ok |
| `APP_SELBOX_UPGRADEDESCRIPTION` | "Price: <price>", empty line, "Description: <text>", empty line, "Prerequisite: …", "Minimum Class: …", each heading only if it exists; the prerequisite of an `Incremental` type's level above 1 is the level below it; a class's price is the levels it would buy, its description the game's own sentence (`sub_4E1420`). Landmark `sub_4CC710`. **H** | The same (30 November 2026). | ok |
| Sell Upgrade / Buy Upgrade / Install | Greyed according to the game's tests (`sub_46E880`, `sub_46FA70`, `sub_46E910`; CLASS PACKAGES: `sub_46FE10`, `sub_46FC90`, `sub_46FEF0`); the rules: `spec_physique_inventaire` §3.4 (any level bought directly, an `Incremental` type's in order; its whole price; bought means installed; a sale at the type's `ResaleValue`, the installed level then the highest still owned; a class's levels bought, sold or installed together). **H** | The game's tests and actions (`career_upgrade_test`, `career_buy_upgrade`, `career_sell_upgrade`, `career_install_upgrade`; `career_package_test`, `career_package_action`, 30 November 2026). | ok |

State: **ok** (30 November 2026).

### 4.6 VEHICLE_PAGE_SKINS

List, selector and description of the skins: `spec_modeles_voiture.md` §6.4 (being ported by another agent). The
rest of the page (showroom, CARCLASS, pictures) follows §4.3. State: **partial** (in progress).

### 4.7 Other car pages

| Page | Game | Port | State |
|---|---|---|---|
| OWNED_VEHICLE_PAGE, FILTER VEHILES, VEHICLE DEV ONLY | dead | — | ok |
| NO_PLAYER_CARS_PAGE | Multiplayer only (no playable car for the server's filter, `sub_4E3B50` mode 5). | — | ok (not applicable on the Vita) |
| CAREER_VEHICLE_IN_ACTIVE_SEASON | §5.6 | — | — |

---

## 5. Career and championship

### 5.1 Entry

RACE SEASON → §1.3: CAREER_PAGE_ONE if the career has a current season, otherwise CAREER_SEASON_SELECT. The five `.cch`
of the player have `CurSeasIndex=0` and no `[CAREERSEASON]` block: the game opens CAREER_SEASON_SELECT. **H**

### 5.2 CAREER_SEASON_SELECT

| Widget | Game | Port | State |
|---|---|---|---|
| `APP_SELBOX_SEASONLIST` (columns `0 200 350`) | One row per `Season` of the rFm (`sub_4EC820`): col. 1 = `FullSeasonName` otherwise name; col. 2 = **"In Progress"** if the career has a season of this name with status 2; otherwise, experience < `MinExperience` → **"Locked"**; otherwise credits < `EntryFee` → **"Insufficient Funds"** and col. 3 "Entry Fee: <amount>"; otherwise an owned car is suitable (filter of the season; composition of the list `sub_4EC320`: **M**) → **"Available"** and, if there is an entry fee, col. 3 "Entry Fee: <amount>"; otherwise **"Need A Vehicle: <Vehicle Filter of the season>"**. Only the rows "In Progress" and "Available" can be chosen (identifier = season name). **H** | Name alone, greyed if experience is insufficient, all the rows can be chosen. | partial |
| Resume (`…_CH_SELECTSEASONRESUME`) | Greyed without an "In Progress" season of the chosen name (`sub_4CF510`). Makes the season of this name with status 2 current (`sub_4EC550`) → CAREER_PAGE_ONE. **H** | Makes it current, then CAREER_PAGE_ONE even without a season. | partial |
| Create (`…_CH_SELECTSEASONCREATE`) | Greyed without a chosen season. No owned car is suitable → CAREER_NO_VEHICLE_FOR_SEASON; a season of this name in progress → CAREER_OVERWRITE_SEASON_WARNING; otherwise → CAREER_VEHICLE_SELECT. **H** | Always CAREER_VEHICLE_SELECT. | partial |

State: **partial**.

### 5.3 CAREER_VEHICLE_SELECT, CAREER_OPTIONS_SELECT

| Page / widget | Game | Port | State |
|---|---|---|---|
| CAREER_VEHICLE_SELECT: `APP_SELBOX_SEASONVEHICLELIST` | **Owned** cars that pass the season's filter (list of `sub_4EC320`, the same that decides "Available"). **M** (exact composition) | All the visible cars of the rFm (`LIST_VEHICLES`). | wrong |
| CONTINUE (`APP_BUTTON_CH_SELECTVEHICLE`) | Keeps the season's car, → CAREER_OPTIONS_SELECT. **M** | Nothing kept; CREATE SEASON will take the menu's car. | wrong |
| Showroom, pictures | §4.3 | §4.3 | partial |
| CAREER_OPTIONS_SELECT: 11 settings | spec_reglages E.3, menu_audit §4 | done | ok |
| CREATE SEASON (`APP_BUTTON_CH_NEWSEASON`) | Creates the season with the kept car, debits the entry fee, draws the opponents; → CAREER_PAGE_ONE. **H** (spec_reglages E.3) | Season created with the menu's car, without a draw of opponents (blocks `[OPPONENTnn]` absent). | partial |

States: CAREER_VEHICLE_SELECT **wrong**, CAREER_OPTIONS_SELECT **partial**.

### 5.4 CAREER_PAGE_ONE, CAREER_NEXT_RACE, CAREER NEXT RACE STANDINGS

| Page / widget | Game | Port | State |
|---|---|---|---|
| CAREER_PAGE_ONE: `APP_TEXTVALUE_SEASONSTATUS` | According to the current season (`sub_4C8EB0`): status 1–2 and no race done yet → "Not Started"; otherwise "<done> / <total> Races Completed"; status 3 → "Finished"; empty without a season. **H** | Name of the season chosen in the list. | wrong |
| `APP_UNIQUE_SELBOX_CH_PRERACEDRIVERSTANDINGS` (columns `1 175 425`) | Drivers' standings before the race. | Nothing. | missing |
| Change Season / NEXT RACE (`…_CH_RESUMESEASON`) | → CAREER_SEASON_SELECT / CAREER_NEXT_RACE. | same (NEXT RACE redoes "resume"). | ok |
| CAREER_NEXT_RACE: circuit, `thmb.tga`, `track.uit` | Circuit of the **current race of the season**. **M** | Circuit chosen in SELECTCIRCUITPAGE. | wrong |
| LOAD CIRCUIT (championship) | Mode 4, loads the current race of the season (`sub_4BCB60`). **H** | Loads the menu's circuit. | wrong |
| CAREER NEXT RACE STANDINGS: `APP_SELBOX_CH_DRIVERSTANDINGS` | Drivers' standings of the season. | Nothing. | missing |

The season calendar is not played by the port (menu_audit §6): these pages depend on it. States: CAREER_PAGE_ONE
**wrong**, CAREER_NEXT_RACE **wrong**, CAREER NEXT RACE STANDINGS **missing**.

### 5.5 Season warnings

| Page | Game | Port | State |
|---|---|---|---|
| CAREER_NO_VEHICLE_FOR_SEASON | "Sorry, you do not own any vehicles / that can be raced this season.", OK → CAREER_SEASON_SELECT. Opened by Create (§5.2). | never opened | missing |
| CAREER_OVERWRITE_SEASON_WARNING | "warning: creating this season will abort / existing season in progress", OK → CAREER_VEHICLE_SELECT, Cancel → CAREER_SEASON_SELECT. | never opened; `career_create_season` throws away the season in progress without warning | missing |
| CAREER_VEHICLE_IN_ACTIVE_SEASON | Opened by Sell Car (§4.3). OK (`APP_BUTTON_CAREER_SELLVEHICLEFORCE`): each season not abandoned that uses the car is abandoned (`sub_471110`), then sale; → VEHICLE_PAGE. Cancel → VEHICLE_PAGE. **H** | never opened | missing |

### 5.6 CHAMPIONSHIP START NEW SEASON WANING (confirmation popup)

| Widget | Game | Port | State |
|---|---|---|---|
| Text "Are You Sure You want to Quit? Unsaved changes will be lost" | Page at (0,0): no offset. | shown | ok |
| Yes (`Run delayed Action`) | §1.3 | `run_code` | ok |
| Cancel (`Do_Last_Page`) | Back to the previous page. | inert (§1.1) | wrong |
| Triggers | Codes 6–8, 10, 11, 13, 14, 15 (§1.3); never 9. | `goto_mode` (championship included), replay | partial |

State: **partial**.

---

## 6. Circuits and event

### 6.1 SELECTCIRCUITPAGE

| Widget | Game | Port | State |
|---|---|---|---|
| `APP_SELBOX_TRACKTREELIST` | Tree `VenueName` → events. | `build_track_tree` | ok **M** |
| Circuit chosen at start-up | The circuit of `[ SCENE ] Scene File` of the PLR (Brianza_JR here). **M** | First sorted circuit. | partial |
| `APP_SELBOX_TRACKDESCRIPTION` (`track.uit`) | Template Track, Event, Venue, Location, Length, Type; without a template: VenueName, Location, Length, Track Record (`sub_4CBA40`). | `expand_template` | ok |
| `APP_PICTURE_TRACKDEPENDENT` (`thmb.tga`, `event.tga`) | `<GDB folder>\<GDB name><caption>`; 37 `*Thmb.tga` installed, no `*event.tga`. | `draw_track_picture` | ok |
| `APP_TEXTVALUE_CURRENTTRACK` | Name of the circuit in capitals. | same | ok |
| LOAD CIRCUIT | §6.4 | `APPS_REQ_LOAD_TRACK` without a check | partial |

State: **partial**.

### 6.2 CIRCUIT INFORMATION

| Widget | Game | Port | State |
|---|---|---|---|
| `APP_CHECKBOX_RUNPRACTICE1`, `RUNQUALIFY`, `RUNWARMUP` | menu_audit §4 (active in a weekend). | `check_locked` outside a weekend | ok |
| `APP_SPINBOX_RACECOND_WEATHER` (row PRACTICE) | `QUICK Weather` (menu_audit §4; effect: spec_meteo). | setting | ok (effect: other note) |
| CIRCUIT / OPPONENTS, LOAD CIRCUIT | `Do_Page`; §6.4 | | partial |

State: **partial**.

### 6.3 OPPONENT INFORMATION

| Widget | Game | Port | State |
|---|---|---|---|
| `APP_SELBOX_OPPONENTFILTER` ("FILTER", VEHICLE FILTERS) | Class boxes; ticked = classes present in the current opponent filter (`dword_7566BC`), taken from the **`SinglePlayerFilter` of the `.cch`** ("\|2006\|NSCRS\|StockCar" for NSCRS06) and rewritten with the career. A click on a row ticks or unticks the class (list widget, landmarks `sub_4E1780`–`sub_4E19F0`). List of the classes offered: one entry per class (counter `dword_9D4344`), **M**: classes of the cars that the rFm allows. **H** (key and writing), **M** (exact round trip, content of the list). The codes 27–28 (Multi Filter add / remove) serve the lists GOODLIST / BADLIST of the multiplayer. | Positive terms of the rFm's filter (or of the season's), all ticked at the start, nothing saved. | wrong |
| Select All / Select None / Invert | Codes 29–31: the current filter becomes all the classes, none, or the classes it did not contain (`sub_477AB0`); the list named `FILTER` is redrawn. **H** | `apps_ai_filter` on the port's list. | partial |
| `APP_SELBOX_OPPONENTLIST` (POSSIBLE OPPONENTS) | Cars whose `Classes` pass `SinglePlayerFilter` + "!NO_AI" (grammar OR/AND/NOT, `*`, without case), **without** an unlock test (`sub_47C580` mode 1). **H** | Cars that pass the rFm's filter, without `NO_AI` or `PACECAR`, and a ticked class. | wrong |

State: **wrong**.

### 6.4 LOAD CIRCUIT (`APP_BUTTON_CIRCUITSELECT`, `sub_4E3B50`) **H**

1. Car not allowed (§4.2) → message "You are not allowed to drive the current vehicle", nothing else.
2. Championship → current race of the season (§5.4).
3. Multiplayer → out of scope.
4. Otherwise: list of the possible opponents (§6.3); empty → NO_OPPONENTS; not empty → loading of the circuit.

Port: only "No circuit selected" / "No vehicle selected" exists.

### 6.5 Remaining pages

| Page | Game | Port | State |
|---|---|---|---|
| NO_OPPONENTS | "No Opponents Selected", click anywhere → previous page. | never opened | missing |
| TRACK INFORMATION, CIRCUIT INFORMATION STATISTICS | dead | — | ok |
| CIRCUIT_WEATHER, _QUAL, _WARMUP, CICUIT_WEATHER_RACE | dead; their sliders reuse the widgets of aids and AI with other captions (menu_audit §7). | — | ok |

---

## 7. Summary of the states (58 pages)

| State | Number | Pages |
|---|---|---|
| ok | 23 | all dead (20) or not applicable on the Vita (3: DEMO_PAGE, RF PROGRESS BAR, NO_PLAYER_CARS_PAGE): DEMO_PAGE, UNSUPPORTED_FEATURE, RF PROGRESS BAR, PROFILE_TEAM, PROFILE_VEHICLE, PROFILE ADD PAGE 3, PROFILE ADD PAGE 4, DELETE PROFILE, POPUP_ADDPROFILE_FORCED, FIRST_PROFILE_RACING_SERIES, FIRST_VEHICLE-PAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, OWNED_VEHICLE_PAGE, FILTER VEHILES, VEHICLE DEV ONLY, NO_PLAYER_CARS_PAGE, CIRCUIT INFORMATION STATISTICS, TRACK INFORMATION, CIRCUIT_WEATHER, CIRCUIT_WEATHER_QUAL, CIRCUIT_WEATHER_WARMUP, CICUIT_WEATHER_RACE |
| partial | 13 | MAIN MENU, BASICPROFILEPAGE, PROFILE_RACING_SERIES, PROFILE ADD PAGE 2, VEHICLE_PAGE, VEHICLE_PAGE_INFORMATION, VEHICLE_PAGE_PARTS, VEHICLE_PAGE_SKINS, CAREER_SEASON_SELECT, CAREER_OPTIONS_SELECT, CHAMPIONSHIP START NEW SEASON WANING, SELECTCIRCUITPAGE, CIRCUIT INFORMATION |
| missing | 15 | PROFILE_HELMET, PROFILE_NATIONALITY, PROFILE EXISTS PAGE, FIRST_PROFILE_PAGE, FIRST_PROFILE_RACING_SERIES_LISTBOX, FIRST_TIME_VEHICLE_PAGE_LISTBOX, FIRST_VEHICLE_PAGE_INFORMATION_LISTBOX, FIRST_VEHICLE_SKINS_LISTBOX, FIRST_PROFILE_HELMET_LISTBOX, FIRST_PROFILE_NATIONALITY_LISTBOX, CAREER NEXT RACE STANDINGS, CAREER_NO_VEHICLE_FOR_SEASON, CAREER_OVERWRITE_SEASON_WARNING, CAREER_VEHICLE_IN_ACTIVE_SEASON, NO_OPPONENTS |
| wrong | 7 | EXIT GAME, PROFILE ADD, R_FACTOR_DELETE_PROFILE, CAREER_VEHICLE_SELECT, CAREER_PAGE_ONE, CAREER_NEXT_RACE, OPPONENT INFORMATION |

---

## 8. Changes for the porting agent (advised order)

Each step is checked on all the installed series, never on a particular car.

1. **`career.c`, `apps.c`: paths of the `.cch` (§4.1).** `relative_file`: path relative to the **game's root**
   (`GAMEDATA\VEHICLES\…`), `\`, comparison without case; keep the case read at the rewriting, capitals for a new
   entry. `select_saved_vehicle` / `remember_vehicle`: same base for `SinglePlayerVehicle`. Test: `SRGrandPrix05.cch`
   must give the Hammer #20 owned and chosen.
2. **`menu.c`, `main.c`: mechanics of the pages (§1.1).**
   - Add the page's origin `Pos-w-h` to the widgets (drawing, click test, hover, lists); check first with
     the agent of the session pages, whose garage and replay popups depend on the same computation.
   - Modal layer: keep the last non-modal page and draw it under the popup.
   - Read `Do_Last_Page` (back to the previous page) and `GENERIC_BOUNCER`.
   - `apps_button` returns "cancel" (−1): `go_page` is not executed.
   - Greyed state of the buttons: `apps_disabled(kind)` tested before the click and at the drawing ("disabled" frame of the attribute;
     number of the frame to be noted in `uibttn.mas`).
3. **`main.c`: exit and buttons (§1.4, §2).** START only opens EXIT GAME; `APP_BUTTON_EXITGAME` quits when the
   current page is EXIT GAME. Circle: code 15 (confirmation only if changes are not saved). RACE
   SEASON: CAREER_PAGE_ONE if there is a current season; nothing if a session is loaded. The game's mode numbers
   (practice = 1).
4. **`rfm.c`, `apps.c`: right to drive, LOAD CIRCUIT, NO_OPPONENTS (§4.2, §6.4).** `DriveAnyUnlocked` read like the game
   (absent = 1). Function "car allowed". LOAD CIRCUIT: refusal with a message; championship → race of the season;
   empty opponent list → NO_OPPONENTS. Return to the menus: "Reverted to …".
5. **`apps.c`, `career.c`: opponent filter (§6.3).** Read and write `SinglePlayerFilter` (keep the form
   `|class|class`); pool = `SinglePlayerFilter` + `!NO_AI`, without an unlock test; boxes = classes of the cars of the
   rFm, ticked if present in the filter; Select All / None / Invert rewrite the filter. `apps_ai_count` and `ai_nth`
   draw from this pool.
6. **New profile module (`profile.c`) + `apps.c`, `settings.c`, `main.c` (§3).** Recursive listing of the
   `*.PLR` of `UserData`, starting profile = first found (without `DedicatedServer`), FIRST_PROFILE_PAGE if none;
   creation (IME dialog of the Vita for the name, the date, the location; unique name without case → PROFILE EXISTS PAGE;
   folder, new PLR, career reset to the rFm's values); drop-down list in a loop; deletion after confirmation
   (behaviour **M**, §3.3); FIRST_* chain of §3.8. **Decision to be taken with the user**: write the keys
   `[ DRIVER ]` and `[ SCENE ]` of the PLR like the game (line-by-line editor that keeps the rest of the file), or go on
   keeping everything in `rfvita_options.ini` / `rfvita.ini`.
7. **`apps.c`: seasons (§5).** Columns and selectivity of the list; Resume / Create greyed and warnings
   (CAREER_NO_VEHICLE_FOR_SEASON, CAREER_OVERWRITE_SEASON_WARNING); list of the season's cars (owned ones that
   pass the filter) and CONTINUE that keeps it; the game's SEASONSTATUS. Standings and next race: after the
   season calendar (spec to be written).
8. **`apps.c`, `career.c`: cars (§4).** CARCLASS ("Vehicle not owned"); Sell Car → CAREER_VEHICLE_IN_ACTIVE_SEASON
   and forced sale that abandons the seasons; greyed Buy/Sell/Install; labels and description of the upgrades;
   message "Additional experience points needed: N" on a change of car.
9. **`spin.c`: showroom (§4.2).** Keep the three instances and show the one of the car's state.
10. **`apps.c`: profile (§3.4, §3.5).** Lists of the helmets and of the nationalities, flag, circuit statistics
    (`APP_UNIQUE_DISPLAY_TRACKSTATS`).
11. **`apps.c`, `ui.c`: pictures (§2.1, §3.6, §4.3).** `RFM\<rFm>.tga` (icon 165×165), `RFM\<rFm>_logo.tga` (series),
    `logo.tga` / `team.tga` / `number.tga` / `drvr.tga` / `helmet.tga` of the cars; fallback `DFCarIcon.bmp`. `ui_picture_file`
    already serves for `thmb.tga`.
12. **`apps.c`, `main.c`: finishing touches.** Version 1.255; scrolling of the career credits and messages; EXIT GAME:
    ISI credits then the mod's; `KnownRFMs.ini`; alphabetical order of the rFm (recursive reading of `GamesDir`); starting
    circuit = `Scene File` of the PLR.

---

## 9. Check values (the player's files)

- **Profiles**: a single PLR, `UserData\xfg\xfg.PLR` → the game starts on xfg, no FIRST_PROFILE_PAGE. `Game Description="NSCRS06.rfm"`,
  `Vehicle File="GAMEDATA\VEHICLES\NATIONALSTOCKCAR\SEASON_2006\CENTENNIAL\NSC06_01\NSC06_01.VEH"`, `Helmet="Black Ice Helmet"`,
  `Nationality="French"`, `Birth Date=""`, `Location=""`, `Scene File=…\Brianza_JR\Brianza_JR.SCN`.
- **KnownRFMs.ini**: 8 rFm, the 8 installed → no change of series at start-up.
- **Icon and logo**: `RFM\NSCRS06.tga` 165×165, `RFM\NSCRS06_logo.tga` 620×300; `RALLYWORLD4` has no 165×165 `.tga`
  (fallback icon `DFCarIcon.bmp`).
- **Right to drive**: NSCRS06 `DriveAnyUnlocked = 0`; `NSCRS06.cch` owns NSC06_01 (`FreeVehicle=1`) → only
  NSC06_01 can be driven; choose NSC06_8 then LOAD CIRCUIT → "You are not allowed to drive the current vehicle". Lienz2006
  = 2; ANY_DEV_ONLY = 1; AE86CLUB, OWChallenge06, SRGrandPrix05 without the key → 1.
- **Paths**: `SRGrandPrix05.cch` `File="GAMEDATA\VEHICLES\HAMMER\SRGP\IMAGESPACE_RACING\RFACTOR_20.VEH"`,
  `MoneySpent=20950` (= `BaseVehiclePrice` of the Hammer upgrades), `Money=211258`, `Experience=100008`.
- **Opponent filters** (`SinglePlayerFilter`): NSCRS06 `|2006|NSCRS|StockCar`; AE86CLUB
  `|AE86_N2|AE86_N2_C/SGC|AE86_N2_HotVersionCup|AE86_N2_Levin|AE86_N2_Trueno`; OWChallenge06 `rF3` (rF3 opponents
  only); RALLYWORLD4 `HC`; SRGrandPrix05 `Hammer6`. The Hammer_PC safety car has `Classes="2005 PaceCar NO_AI"`.
- **List of the seasons**:
  - NSCRS06, season NSCS2006 ("National Stock Car Series 2006", filter `NSCRS StockCar`): NSC06_01 owned → "Available".
  - OWChallenge06 (experience 0, 1,250 credits, `r_Trainer12` owned, classes `OWC 2005 AcademyRacer rTSchool`):
    "rFactor Trainer Series" (filter `&AcademyRacer&rtSchool`) → "Available"; "Advanced Trainer Series"
    (`MinExperience=500`) → "Locked"; "Factor 3 Ultimate Driver Challenge" and "Formula IS 2006 Championship" → "Locked".
  - SRGrandPrix05 (Hammer #20, classes `SRGP 2005 Hammer Hammer6`): Rhez Amateur Derby → "Need A Vehicle: GT3";
    Rhez Unlimited → "Need A Vehicle: GT2 GT1"; ZR Challenge → "… ZR"; ZR-Z Invitational → "… ZType";
    LoJ Reverse Derby → "… ZR Howston"; no row can be chosen. **M** (rule "Need A Vehicle" = no owned car
    that passes the filter)
- **Statistics of BASICPROFILEPAGE** (career NSCRS06): two circuits (ORCHARD_LAKE_OVAL, Brianza_JR), rows
  "* OVERALL *" and "NSCRS06", 2 laps, three times `-:--.---`. SRGrandPrix05: ORCHARD_LAKE_OVAL, "* OVERALL *" and
  "Hammer6", 3 laps, best lap `1:32.05x` (92.0525 s; last digit according to the rounding of the float).
- **Car pictures**: 10 `*logo.tga` (e.g. `Centennial\Centenniallogo.tga`, `Hammer\SRGP\SRGPlogo.tga`), 43
  `*number.tga`, 28 `*team.tga` (Hammer `rfactor_20number.tga`, `rfactor_20team.tga`; none for NSC06_01); no
  `*drvr.tga` nor `*helmet.tga` installed.
- **Circuits**: 37 `*Thmb.tga`, no `*event.tga`, no `*thmb.bmp` (TRACK INFORMATION is dead anyway).
- **Credits**: `UIData\credits.txt` (163 lines, starts with `<GRAPHIK> isilogo.bmp`); `UIData\NSCRS06CREDITS.txt`
  (pictures `kid01.jpg`…).

---

## 10. Uncertainties

1. Origin of the widgets of the modal pages (`Pos-w-h` added): deduced from all the popups; the OSC loader was not read.
2. Handler of `APP_BUTTON_DELETEPROFILE` not found: what is deleted (PLR alone, whole folder) and the profile
   loaded afterwards.
3. Meaning of the sort "mode 2" of the finder for the starting profile (name or date); order "mode 0" of the rFm.
4. Spinners of the profile (series, team, car): linked to the widgets by their name, functions not found; the spinner
   VEHICLE perhaps walks only the cars of the team.
5. List of the classes of OPPONENT INFORMATION (exact content of the table at `dword_9D4344`) and sort of the list of the
   possible opponents (`sub_479930`).
6. List of the season's cars (`sub_4EC320`): "owned ones that pass the season's filter" deduced from its use.
7. Content of `APP_SELBOX_HELMETDESCRIPTION` (`vehtemp.ini`); meaning of the "*" of the upgrade levels. (The second
   column of `APP_UNIQUE_SELBOX_VEHICLEFILELIST` is the car's price: §4.3, closed on 21 November 2026.)
8. Rule of `logo.tga` (parent folder) and `team.tga` / `number.tga` (name of the VEH): drawn from the installed files.
9. Exact string that gives `DriveAnyUnlocked = 2` besides "2".
10. Text of `APP_TEXTVALUE_GAMEVERSION` (1.255 expected, format not seen).
11. Starting circuit taken from `Scene File` of the PLR: not seen in the exe.
12. Exact ISI / mod switch of Toggle Credits.

## 11. Landmarks

Dispatcher of the codes `sub_4BE390` (table of the names at 0x7349C0, step 0x80); table of the widget types at 0x73C5F0 (type =
index, read at 0x4F0170); buttons EXIT / BackToMain / ToRealtime `sub_4DDB30`; LOAD CIRCUIT `sub_4E3B50`; seasons
`sub_4EC550` (Resume, Create), `sub_4EC820` (list), `sub_4CF510` (greyed), `sub_4C8EB0` (status); career
`sub_4CEF70` (buttons), `sub_4CF2A0` (greyed), `sub_471150` (right to drive), `sub_4738D0` (values of the rFm),
`sub_4E86D0` ("Reverted to"), `sub_4BCB60` (championship race); opponents `sub_47C580`, filter `sub_477AB0`;
profiles `sub_4EA230`, `sub_4EF050`, `sub_45F290`, `sub_45F470`, `sub_4EB2B0`, `sub_4D0B20`, `sub_4C1810`, `sub_4E5700`,
`sub_4E8B70`, `sub_4DE7C0`, `sub_4C55D0`, `sub_45C3B0`, `sub_453FB0`; showroom `sub_4E8190`, `sub_4D6980`; CARCLASS
`sub_4C9310`; upgrades `sub_4CC710`, labels near 0x4D3F9B; statistics `sub_4CDBF0`; credits `sub_4D28F0`,
`sub_4E2830`, `sub_4E2320`; pictures of the rFm `sub_4C6870`, `sub_4C69A0`, Bink `sub_4C7220`, `sub_4C7090`; rFm
`sub_479C60`, `sub_45BD50`; demo `sub_5BCC50`; export `sub_545C80`.

Survey scripts (the session's scratch folder, outside the repository): extraction of the pages and widgets of the OSC.
