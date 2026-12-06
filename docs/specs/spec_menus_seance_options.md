# Clean-room specification: session and options menus: monitor, garage, replay, options of the menu and in the race (rFactor 1.255)

13 November 2026. Behaviour note for rfvita. It deals with the **buttons, actions, navigations, lists, display conditions and written files** of the pages listed below. The **values** of the settings (PLR keys, bounds, defaults) are in `menu_audit.md` and `spec_reglages.md`; the vehicle settings in `spec_garage_moniteur.md`; the recorder and the `.Vcr` in `spec_replay.md`. This document does not repeat them.

Sources: `UIData\UI.OSC` (pages, gizmos, actions); the exe 1.255 in the private copy `p1_susp/rf.i64` (never the master); the player's files `UserData\xfg\xfg.PLR`, `UserData\xfg\Controller.ini`, `UserData\LOG\Results\*.xml`, `BatchTemplate*.ini`; the port read only (`game/apps.c`, `main.c`, `menu.c`, `osc.c`, `ui.c`, `garage.c`, `replay.c`, `controls.c`, `settings.c`, `race.c`, `hud.c`, state of 13 November in the evening). The `sub_XXXXXX`, `dword_XXXXXX` and addresses are **search landmarks**; no code of the exe is reproduced.

Confidence: **H** = read directly in the exe or in a file; **M** = deduced (order of the fields, use, cross-checking); the unresolved points are in §12.

Pages dealt with: monitor (`MONITORPAGE`, `MONITORPAGEIRC`, `MONITOR MAXIMIZED`, `MONITOR MAXIMIZED IRC`, `POST RACE MONITOR`, `TELEMETRY`, `TRACK MAP`, `CHAT_EXPANDED`); garage (`GARAGEPAGE`, `ADVANCEDGARAGEPAGE1`, `ADVANCEDGARAGEPAGE5`, `ADVANCED PAGE 6 (DAMPERS)`, `ADVANCED PAGE 7 GARAGE`, `BASIC GARAGE SETUPS`, `GARAGE FILE MANAGER`, `GARAGE_CONFIRM_LOSS CHANGES`, `DELETE GARAGE SETUP`, `GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION`, `GARAGE_SAVE_FILE_TEXT_INPUT`); replay (`REPLAY STUDIO PAGE`, `REPLAY STUDIO MAXIMIZED`, `RPLAY STUDIO 2`, `REPLAY MINIMIZED`, `REPLAY_FULLSCREEN`, `DELETE REPLAY`, `RENAME REPLAY`, `REPLAY OVERWRITE CONFIRM`, `REPLAY_SAVE_OVERWRITE_CONFIRMATION`); options of the menu (14 pages); options in the race (12 pages). Multiplayer out of scope.

---

## 0. What to remember

Corrected on 22 November 2026: the sentences "The port …" of this section, the summary of the states below and the "Port" and "State" columns of §2 to §9 describe the port of 13 November 2026 in the evening, **before** its porting: manual "Menus: commands, presets, garage, replay (13 November 2026, `spec_menus_seance_options.md` §4 to §7, §10.4, §10.5, §11 C5 to C8, C13)" and "Menus: session, results and leaving the car (13 November 2026, `spec_menus_seance_options.md` §2.6–§2.9, §3 and §11 C3, C4, C9; `spec_placement.md` §3.9; `spec_erreurs.md` §3.11)", which give the port's state (for example the 133 commands, the presets, the results files, the small menu of Esc); only the Assign row of §4.2 was updated (16 November 2026). They are kept as the history of the plan.

1. **Finish Session** does not go to the next session: it **simulates the rest of the session** (estimated laps of the AIs, retirements drawn at random) with a progress bar, then the session is finished. **Next Session** exists only in a Grand Prix and in a championship, outside the test day and outside the race. The port does the opposite (Finish = next session, Next always visible). (§2.6)
2. The button **RACE / DRIVE** is **hidden** when one can no longer drive (session finished, player finished or retired in the race, disqualified, lap limit of the qualifying). The port leaves it always active. (§2.6)
3. **Boot**, **Add AI**, **Restart Race**, **Restart Weekend** are buttons **active in single player** in the game (remove an AI, add an AI, restart the race, restart the weekend). The port draws them but they do nothing. (§2.6)
4. The game **writes an XML results file** per session (`UserData\LOG\Results\YYYY_MM_DD_hh_mm_ss-NN<session>.xml`) and a `BatchTemplate<session>.ini`, at each end of a session, next session and leaving of the track. The port writes nothing. (§3)
5. In the car, **Esc** opens (according to `Exit Confirmation`, 1 = race only at the player's) a **small menu**: "Exit To Monitor", "Restart Race", "Instant Replay", "Cancel". The port exits directly to the monitor. After the green of a race, leaving the car is a retirement; before the green, it **restarts the race** (under a condition not identified, M). (§2.9)
6. The **popup pages** (layer `POPUPS`) have their gizmos **relative to the origin of the page** (`Pos-w-h`), are shown **over** the previous page and close with `Do_Last_Page`. The port ignores the origin (dialogs shifted upwards) and ignores `Do_Last_Page`: `NAME CONTROLLER` and `REPLAY OVERWRITE CONFIRM` are dead ends. (§1.6)
7. A button click that returns **-1 cancels the OSC actions** of the gizmo (`Do_Page`, `Run_Code`). The port always executes them. (§1.2)
8. **Circle** in the port sends back to the main menu and **unloads the session** from any page, without confirmation or results. The game leaves the track only by **LEAVE TRACK** or by the codes "Check, then …" (with confirmation). (§1.7)
9. The game's controls menu lists **133 commands**; a press already used triggers "<key> is currently used for <command>." with a confirmation. The port lists 43 commands, without a check of duplicates, and the list of the **menu**'s page is not connected at all. The **presets** (`UserData\Controller\*.ini`, Load, Save under a name) are missing. (§6.3)
10. The **presets of the BASIC page** (Difficulty, Rules, Display, Audio, Controls) **rewrite the options** in the game, and any option changed by hand sets its preset back to "Custom". The port does neither. Values of Difficulty and Rules noted in §6.1.
11. Numbering of the game modes of the exe: **1 Practice**, 2 Quick Race, 3 Grand Prix, 4 Championship, 5 Multiplayer, 6 Replay. The port numbers Practice 2. The monitor's display rules depend on it (§1.5).

Summary of the 54 pages (states in the tables of §2 to §7, changes in §11): **30 ok** (among which 6 dead pages in the game), **13 partial**, **6 missing**, **3 wrong**, **2 not applicable** (IRC pages, network).

---

## 1. Common mechanics of the pages (exe)

### 1.1 Identifiers and classes of gizmos (H)

- Table of the names of gizmos `APP_*` at `0x73C5F0` (827 entries): the **identifier** of a gizmo is its **index** in this table (`APP_Animation_Credits` = 0). The factory (`0x4F0170`, jump table `0x4FBBF4`) creates for each identifier an object of a class of its own. Useful identifiers: `ToRealtime` 0x72, `ExitGame` 0x73, `BackToMain` 0x74, `BasicControlNav` 0x89, `PlayReplay` 0x8D, `ToDeleteReplay` 0x8E, `DeleteReplay` 0x8F, `FinishSession` 0x90, `NextSession` 0x91, `Multiplayer_Kick` 0x94, `Multiplayer_AddAI` 0x95, `Restart_Event` 0x96, `Restart_Race` 0x97, `OnlySetupPhase` 0xB5, `Garage_*` 0xB6–0xC0, `Replay*` 0xC1–0xD1, `PostRaceNavigation` 0xD5, `LoadController` 0xDB, `ControlConfigList` 0x1C, `ControlConfigListRT` 0x1D, `RaceGrid` 0x1F, `PostRaceGrid` 0x26, `ReplayFileList` 0x39, `RF_*` 0x306–0x339.
- Virtual methods noted (same role in all the button classes): **+0x24 = hide** (1 hidden, 0 visible), **+0x28 = enable**; **+0x9C = click**; **+0xB0 = update** called at each frame (it is the one that hides or shows the button). Texts: **+0xA4 = update of the text**. Spinners: **+0xA0 = refresh the display / apply**, **+0xB8 = step (±1)**.

### 1.2 Return of the click (H)

The click of a class returns 0 or -1. **0**: the OSC actions of the gizmo are executed afterwards (`Do_Page`, `Run_Code`, `Do_Last_Page`). **-1**: they are **skipped**. Examples: `BasicControlNav` returns -1 when it has itself opened `MONITORPAGE` (the `Do_Page="BASIC PAGE"` of the OSC does not apply); `ReplayRenameConfirm` returns -1 when it opens the overwrite confirmation; `Garage_SaveSetup` returns -1 when the file exists; `DeleteReplay` returns -1 if the deletion fails; `AddController` returns -1 if the name already exists.

### 1.3 `Run_Code` codes (H, table at `0x73AE78`, step of 128 bytes, search `sub_4BF500`, dispatcher `sub_4BE390`)

| No. | Code | Effect |
|---|---|---|
| 0–4 | Set Gamemode Practice … Multiplayer | game mode 1 to 5 |
| 6 | Check, then goto practice | off the track: mode 1, `SELECTCIRCUITPAGE`. On the track: same mode → `MONITORPAGE`, otherwise deferred action + page `CHAMPIONSHIP START NEW SEASON WANING` |
| 7 / 8 | … quickrace / grandprix | same, modes 2 / 3 |
| 9 | … championship | off the track: mode 4, `CAREER_PAGE_ONE` (career open) or `CAREER_SEASON_SELECT`; on the track: nothing |
| 13 | Check, then goto replay | off the track: mode 6, `REPLAY MINIMIZED`; on the track in mode 6: `REPLAY STUDIO PAGE`; otherwise confirmation |
| 14 | Check, then exit game | on the track: confirmation; otherwise `EXIT GAME` |
| 15 | Check, then goto Main | on the track: confirmation **only if the Replay Studio has unsaved changes** (`byte_AEDFD4`, meaning M), otherwise immediate leaving of the track + `MAIN MENU`; off the track: `MAIN MENU` |
| 16 | Run delayed Action | leaving of the track (`sub_4BDA30`), then the deferred action (No. 6, 7, 8, 13, 14, 15) |
| 19–21 | Select Menu One/Two/Three | navigation bar |
| 22 | Reset Main Nav Menu | folds the navigation bar of `MAIN MENU` |
| 23 | Save Profile | saves the PLR |
| 24 / 25 | Move control to options / to realtime | shows (24) or hides (25) the spinners AUDIO, DISPLAY, CONTROLS, DIFFICULTY, RULES and the gizmos LVL1–3, NAVBAR, EXIT BUTTON of the controls page |
| 26 | Go to realtime skip monitor | state 6 (drive without going through the monitor); unused by the OSC |
| 35 | Bounce Back to Main | leaving of the track, back to a remembered page |

`BasicControlNav` executes "Move control to options" first.

### 1.4 States of the interface loop (H, `dword_73E5A0`, loop `sub_4EF050`, real time `sub_4BD440`)

-1 quit; 1 load the track and open the monitor; **2 drive** (set by RACE/DRIVE, `sub_4C1860`); **3 leave the track** (`sub_4BDA30`); **4 next or restarted session** (set by Next Session, `sub_4D8AC0`, and by the restart flag); 5 stay in the interface; 6 → 2.

### 1.5 State variables used by the display conditions (H unless stated)

| Landmark | Meaning |
|---|---|
| `dword_755B88` | game mode: 0 none, **1 Practice**, 2 Quick Race, 3 Grand Prix, 4 Championship, 5 Multiplayer, 6 Replay |
| `dword_9C8144` | 2 = menus ("setup phase"), 5 = session loaded (at the monitor), 6 = in the car |
| `*dword_9C814C` | session type: 0 test day, 1–4 practice, 5 qualifying, 6 warm-up, 7 race |
| `dword_9C8150` | phase: ≥ 5 green flag given, 8 session finished |
| `dword_9C8148` bit 0 | session managed by this machine (single player or server; 3 in single player) (M) |
| `dbl_9D5C80`, `flt_9D4B24`, `flt_9D4B2C` | session clock, start, end |
| `dword_9D4B20`, `flt_9D4B30` | lap limit (0x7FFFFFFF = none), race duration (s) |
| vehicle `+8116` | control: -1 empty, 0 player, 1 AI, 2 remote, 3 replay |
| vehicle `+15608`, `+15648`, `+15652` | laps, place, **finish**: 0 racing, 1 finished, 2 retired, 3 disqualified |
| `byte_7530F8`… | `Run Practice1` `byte_753098`, `Practice2` `…B0`, `Practice3` `…C8`, `Practice4` `…E0`, `Qualify` `…F8`, `Warmup` `byte_753110` |

### 1.6 Popup pages (layer `POPUPS`) (H for the OSC, M for the rendering)

- `Pos-w-h=(188,277,424,46)` (or `(0,0,…)`) gives the **origin** of the page; the `Position` of its gizmos are **relative** to this origin and can be negative ("SAVE VEHICLE SETUP" at (317, −91) → (505, 186) on the screen; Accept at (352, 89) → (540, 366)).
- The surface `BlankButton0000.bmp` (424 × 46) is placed at the origin; the previous page stays drawn underneath (modal dialog).
- `Do_Last_Page="X"` goes back to the previous page; two `Do_Last_Page` go back two pages ("Yes" of `REPLAY OVERWRITE CONFIRM`).
- `EnterTarget` designates the button activated by Enter; `SimulateClick` gives the focus to an entry box at the opening.

### 1.7 The Vita's buttons on these pages (port choice, to be kept consistent)

The game is driven with the mouse and the keyboard; on the Vita:
- Cross or touch = click (already done); d-pad left/right = step of the spinners (already done).
- **Circle = Esc of the interface**: go back to the previous page (stack of the pages, like `Do_Last_Page`); on a popup page, its button Cancel/Back/No. **Never** unload the session (today `main.c` l. 1516–1523 does it).
- Start in the menu = open `EXIT GAME` (the game goes through this page, `sub_4DDB30` id 0x73), not quit the application (today `main.c` l. 1436–1438 quits).
- **Text entry** (`TEXTINPUT_*`): system keyboard of the Vita (IME dialog), the typed name replaces the box; the port today offers a numbered name without a keyboard (garage only).
- "Right click" of the monitor's list (lap times of a driver, §2.8): a **second press on the row already chosen** or Square.
- Enter on the monitor's picture (full screen, §2.4): Triangle is already taken (cameras); offer Select at the monitor or touching the picture.

---

## 2. Monitor

### 2.1 Navigation (OSC, H)

| From | Button | Goes to |
|---|---|---|
| layer `QUICKRACE LAYER` (all the pages of the monitor) | LEAVE TRACK (`APP_BUTTON_BACKTOMAIN`) | leaving of the track (§2.6), then `MAIN MENU` + Reset Main Nav Menu; in a championship `CAREER_PAGE_ONE` |
| same | RACE (`APP_BUTTON_TOREALTIME`) | in the car (§2.6) |
| `MONITORPAGE` | RACE SETTINGS / GARAGE / SETTINGS | `MONITOR MAXIMIZED` / `BASIC GARAGE SETUPS` / `BASIC_IN_GAME` |
| `MONITORPAGE` | picture (`APP_PICTURE_REPLAYDISPLAY`) | `CHAT_EXPANDED` |
| `MONITORPAGE` | CHAT / LOBBY CHAT | `MONITORPAGE` / `MONITORPAGEIRC` |
| `MONITOR MAXIMIZED` | MONITOR / GARAGE / **SETTINGS** | `MONITORPAGE` / `BASIC GARAGE SETUPS` / **`CONTROLS_MAPPING`** |
| `CHAT_EXPANDED` | picture or button | `MONITORPAGE` |
| garage (`ADVANCED GARAGE LAYER`) | MONITOR (`BasicControlNav`) | `MONITORPAGE` (the game skips the `Do_Page="BASIC PAGE"`, §1.2) |
| options in the race (`CONTROLS_IN_GAME`) | MONITOR (`BasicControlNav`, without an OSC action) | `MONITORPAGE` |

`BasicControlNav` (`sub_4D8540`): session loaded and mode 0–4 or 6 → `MONITORPAGE`, returns -1; outside a session → returns 0 (the OSC's `Do_Page`, `BASIC PAGE`, applies).

### 2.2 `MONITORPAGE`: **wrong**

| Gizmo (caption) | Game | Port | State |
|---|---|---|---|
| `APP_PICTURE_REPLAYDISPLAY` | picture of the watched car; click → `CHAT_EXPANDED`; replay keys = delayed (`spec_replay` §5.2) | live picture + 5 camera buttons of the port; click → `CHAT_EXPANDED` | ok (delay missing, see `spec_replay`) |
| RACE SETTINGS, GARAGE, SETTINGS | §2.1 | Do_Page | ok |
| `APP_TEXTVALUE_REPLAYCURRENTDRIVER` "(1) Habu" | "(n) name" of the watched car | "(ai+2) name" | partial (numbering not checked, §12) |
| `APP_BUTTON_REPLAYCHANGEVEHICLE` "Viewing:" | next car | `race_watch_next` | ok |
| `APP_BUTTON_FINISHSESSION` | §2.6: simulation of the end of the session, hidden according to rules | goes to the next session, always visible | **wrong** |
| `APP_BUTTON_NEXTSESSION` | §2.6: GP / championship, sessions 1–6 only | always visible; "No more sessions" | **wrong** |
| `APP_TEXTVALUE_CURRENTSESSION` | §2.7 | name in capitals | ok except "(PRIVATE)" |
| `APP_TEXTVALUE_CURRENTSESSIONTIME` | §2.7 | `h:mm:ss` or "Lap n/N" | partial |
| `APP_TEXTVALUE_INSTANTREPLAYSTATUS` | "*LIVE*" / "Tape Delay: n s" | "*LIVE*" | partial (delay missing) |
| `APP_UNIQUE_SELBOX_RACEGRID` | rows §2.8, grey icon, selection → lap times ("Right click to see lap times") | the game's rows, click = watched car; no icon nor view of the laps | partial |
| headers PLAYER, CLASS, LAPS, TIME, GAP | fixed text | fixed text | ok |
| `APP_TEXTVALUE_GRIDHEADINGTEAM` "TEAM" | "SECTORS" when a driver is chosen for his times, otherwise "TEAM" (`sub_4CA710`) | fixed "TEAM" | partial |
| `APP_BUTTON_MULTIPLAYER_KICK` "Boot" | **in single player** (modes 1–3): visible if a row is chosen; removes this car from the session except the player's (§2.6) | drawn, inert | **wrong** |
| `APP_BUTTON_MULTIPLAYER_ADDAI` "Add AI" | **in single player**: visible outside the race as long as the field is not full; adds an AI (§2.6) | drawn, inert | **wrong** |
| CHAT, LOBBY CHAT, `APP_SELBOX_MULTIPLAYERCHAT`, `TEXTINPUT_MULTI_CHATINPUT`, `APP_TOGGLEAUTOSCROLLCHATBOX` | network messaging | frames drawn, inert; LOBBY CHAT opens an IRC page | **not applicable on the Vita**: hide these gizmos (the areas stay empty) |

### 2.3 `MONITOR MAXIMIZED`: **wrong**

| Gizmo | Game | Port | State |
|---|---|---|---|
| picture, Viewing:, driver, *LIVE* | as §2.2 | same | ok / partial |
| `APP_TEXTVALUE_CURRENTVEHICLESETUP` | "Current:" of the garage (`spec_garage_moniteur` §5.6) | computed (`garage.c`) | ok |
| `APP_PICTURE_TRACKDEPENDENT` "mini.tga" | map of the track | `<stem>mini.tga` | ok |
| "Projected Conditions:", "Current Conditions:" (fixed texts) and `APP_TEXTVALUE_WEATHERPROJECTED`, `…CURRENT`, `…AMBIENTTEMP`, `…TRACKTEMP`, headers `…AMBIENTHEADER`, `…TRACKHEADER` | projected and current weather, temperatures of the air and of the track | the OSC's example text ("Sunny", "25 C.", "24 C.") | **wrong**: show the values of the port's weather (`spec_meteo.md`); exact labels not read again (§12) |
| `APP_BUTTON_MULTIPLAYER_RESTART_RACE` "Restart Race" | visible if the session is managed locally (bit 0) **and** in the race; restarts the race (§2.6) | inert | **wrong** |
| `APP_BUTTON_MULTIPLAYER_RESTART_EVENT` "Restart Weekend" | visible if bit 0 **and** outside the test day; sends back to practice 1 (§2.6) | inert | **wrong** |
| MONITOR, GARAGE, SETTINGS (→ `CONTROLS_MAPPING`) | §2.1 | Do_Page | ok |
| chat, autoscroll, LOBBY CHAT | network | inert | not applicable (hide) |

### 2.4 `CHAT_EXPANDED` (and `REPLAY_FULLSCREEN`): **partial**

Offline only the picture remains (`APP_PICTURE_REPLAYDISPLAY`, caption "MIN") and the return button, both towards `MONITORPAGE`. **Enter** on a picture with the caption "MIN" opens `REPLAY_FULLSCREEN` (layer `BLANK`, full-screen picture with the caption "MAX"); Enter on "MAX" goes back to the previous page; another key (`byte_AB1E97`) shows or hides the cursor and the interface (`sub_4D26F0`, H). The port handles only the click towards `MONITORPAGE`.

### 2.5 Dead pages and network pages

- **`POST RACE MONITOR`**, **`TELEMETRY`**, **`TRACK MAP`**: no `Do_Page` of the OSC leads to them (except `TELEMETRY` → `TRACK MAP`), and the exe opens none of them by its name (strings absent). In 1.255 they are **unreachable** (H for the OSC, M for the exe). If one got there: `APP_BUTTON_POSTRACENAVIGATION` "ACCEPT" (`sub_4D91B0`) opens `CH_POSTRACEDRIVERSTANDINGS` in a championship, otherwise leaves the track (state 3) towards `MAIN MENU`. The port does not open them: **ok**.
- **`MONITORPAGEIRC`**, **`MONITOR MAXIMIZED IRC`**: copies of the pages above with the messaging of the IRC lobby in place of the chat. **Not applicable** on the Vita: hide the LOBBY CHAT buttons that lead to them.
- Parts of `CHAT_EXPANDED` offline: see §2.4.

### 2.6 Session buttons (H)

**FINISH SESSION** (click `sub_4C1AE0`, update `sub_4D8A00`)
- Visible only in the modes **2, 3, 4** (never in Practice, mode 1) and:
  - outside the race: if time remains (end − clock > 0) **and** at least one car has not finished (`+15652` = 0);
  - in the race: only when **the player has finished** (finished, retired or disqualified), then the same two conditions.
- Click: **pauses the session** (`sub_4634E0(1)`; 0 starts it again); opens the progress page (`RF PROGRESS BAR`, M); **simulates** the end of the session (`sub_4C0F30`, not `sub_471630`): stop of any replay playback; the AIs are placed again (in the garage, M); at each step, the time of each car not finished advances; when it exceeds its **estimated lap time** (`sub_46CA10`, talent of the AI), a lap is counted, its time recorded (best lap updated, total race time), and a draw (`sub_470650`) can cause a **retirement** with a reason drawn at random (nine reasons); outside the race, each simulated timed lap adds **three** laps to the counter (read: three increments; meaning "out lap, flying lap, in lap" deduced, M) and is played only if the lap limit still allows it. Stop when all the cars have finished (race: lap limit reached or time elapsed; others: lap or time limit). Then clock = end + 1 s (outside the race), phase **8** (session finished), and the first car not finished is marked finished (M). **Does not change the session.**
- The same computation serves when leaving an unfinished championship race (§2.6 LEAVE TRACK) and before leaving a qualifying by Next Session.

**NEXT SESSION** (click `sub_4E3D10` → `sub_4D8AC0`, update `sub_4E3D20`)
- Visible in the modes **3 and 4** (Grand Prix, championship) and session **1 to 6** (not the test day, not the race).
- Outside a championship, at each frame: if the current session is not ticked (`Run Practice1…4`, `Run Qualify`, `Run Warmup`), the game itself does "next session" without simulation: the unticked sessions are skipped at once.
- Click: pauses the session; **in a ticked qualifying, first simulates the end of the qualifying** (like Finish Session) so that the grid has times; then chooses the next session (`sub_4BCA80`): practice 1 → practice 2 if ticked, otherwise 3, otherwise 4, otherwise qualifying; practice 2 → 3 / 4 / qualifying; 3 → 4 / qualifying; 4 → qualifying; qualifying → warm-up; warm-up → race; transition `sub_4647E0`; state 4. In a championship, each skipped practice goes through the update of the career (`sub_472E30`, M).
- The end of the session writes the results and the replay (§3, `sub_463490`).

**RACE / DRIVE** (`APP_BUTTON_TOREALTIME`, click `sub_4C1860` → state 2, returns -1; update `sub_4D8370`)
Hidden when: no session loaded; or all the cars have finished (except the flag `dword_752D58`, §12); or the player is disqualified; or in the **race** the player has finished (finished or retired); or in **qualifying** the player has done `lap limit − 1` laps or more; or the phase is 5 or 8 with the clock beyond the end of the session; or `byte_AB9C2C` (not identified). The port prepares the car (`tempGarage.svm`) then drives, without ever hiding.

**LEAVE TRACK** (`APP_BUTTON_BACKTOMAIN`, id 0x74, `sub_4DDB30` → `sub_4BDA30`)
Always visible. Click: state 3 (unloading), pause lifted; **championship in the race**: if not all the cars have finished, simulation of the end (like Finish Session), then post-race handling of the career (points, videos `winRace.bik` / `windrivers.bik` if `dword_755900`=1) and page `CAREER_PAGE_ONE` (returns -1); **replay**: mode set back to 1. At the unloading, `Steward::Post` (`sub_48D5C0`) **closes the session and writes the results** (§3). No confirmation.

**Boot** (`Multiplayer_Kick`, `sub_4D8BF0` / `sub_4D8DB0`) in modes 1–3: visible if a row of `RaceGrid` is chosen; click: if this car is not the player's, it is **removed** from the session (the count of cars drops by one; if it was the watched car, the camera goes to the first car present).

**Add AI** (`Multiplayer_AddAI`, `sub_4D8E70` / `sub_4D9110`) in modes 1–3: visible outside the race as long as the number of cars is under the object's bound (M); click: draws **one** opponent with the current opponent filter (`sub_471B20`, "Could not generate AI opponent with filter …" otherwise), loads it into the first free slot and places it in the pit or the garage (`sub_480D90`).

**Restart Race / Restart Weekend** (`sub_4C21D0` / `sub_4C2260`, argument 7 and 1): visible if bit 0 of `dword_9C8148` and respectively in the race / outside the test day. Restart Race: **end of the session** (results, replay) then restart flag (`byte_AB8AE7`): the race starts again (state 4). Restart Weekend: transition to practice 1 + flag.

### 2.7 Texts of the monitor (H)

- **Session** (`sub_4C94A0`): "TEST DAY", "PRACTICE 1" … "PRACTICE 4", "QUALIFYING" (+ " (PRIVATE)" if the qualifying is private), "WARMUP", "RACE" (translated).
- **Session time** (`sub_4C9790`):
  - test day: "-:--:--";
  - other sessions outside the race: "Paused" when paused (the French dictionary's "Suspendu"); otherwise time left r = end − clock + 1 in `h:mm:ss` ("%d:%.2d:%.2d") if the session has started (the clock past its start), "0:00:00" if r ≤ 0, and the default text "-:--:--" before the start or when r ≥ 1,920,000 s (read again on 27 November 2026, copy `p2_rg2`);
  - **a race never shows "Paused"**: its branch builds only the laps or the progress below, paused or not (read again on 27 November 2026);
  - race limited in laps: "m/N laps" with m = the largest number of laps of a car, or "N laps" before the first lap; limited in time (duration < 1,920,000 s) after the green: "a/b mins" (minutes elapsed / total), "a.a/b.b hours" beyond one hour; **both**: "p% complete", p = the larger of the two progressions;
  - "*" added if the time scale (`dbl_9D5C54`) ≠ 1.
- **Instant replay**: "*LIVE*" or "Tape Delay: n s" (`sub_4C96A0`).

### 2.8 List of the standings (`APP_UNIQUE_SELBOX_RACEGRID`, `sub_4E3860`, rows `sub_4E3400`) (H)

- Rows in the order of the places, empty cars (`+8116` = -1) excluded. Columns separated by tabs, positions `Caption2` "1 19 179 370 388 490 552 637": place, driver (name of the car's current driver), team, place in the class, class, laps (qualifying and race: "laps/limit", "--" without a limit, laps bounded to the limit except `dword_752D58`), time, gap. The time/gap texts are those of `spec_commissaire.md` (already ported).
- **Icon** of a row: `FTIM14GreyOutlined.bmp` for a car **disqualified**, or **retired in the race** (the time text then becomes the translated reason for retirement or "DQ"); the red and green icons exist but are not produced by this version.
- Narrow mode (reduced width): only place, driver, time (M on the trigger).
- **Driver chosen for his times** (the "right click"): the index of the row is remembered, the TEAM header becomes "SECTORS" and the list shows the laps of this driver; format of the rows not read again (§12).
- The port keeps 16 rows at most (`RaceStanding stand[16]`), enough with 12 AIs (`AI_MAX`).

### 2.9 Leaving the car (Esc in real time) (H, `sub_4BD440`, `sub_4BBF70`, `sub_4BB8D0`, `sub_4BB6D0`, `sub_4BC7C0`)

- `Exit Confirmation` (PLR, 0 none, **1 race only**, 2 always; player: 1).
- Without confirmation (0; 1 outside the race; 1 in the race when the player has already finished): direct return to the monitor.
- Otherwise the game **opens a small centred menu** (one row per choice, height according to the number of choices; the game pauses in single player) with, in this order:
  1. "Exit To Monitor" (always) → back to the monitor;
  2. ("Tow Unimplemented", never shown);
  3. "Restart Race": only in a **single-player race** and in phase 3 or 5 to 8 → end of the session (results, replay) and restart of the race;
  4. "Instant Replay": only if the recorder is running (mode 1, `spec_replay` §2) and off the network → instant replay flag (`byte_752593`);
  5. "Cancel" (always) → resume.
- **Back to the monitor** (`sub_4BC7C0`): in the **race after the green**, the player **retires** (retirement event, `sub_467C70`); in the race **before the green** (and single player, and flag `dword_7531F4` zero, not identified, §12), the session is **closed** (results, replay) and the race **starts again** (flag `byte_AB8AE7`); then the car is repaired in the garage, `Auto Monitor Replay` raises the instant replay flag at the monitor.
- Port: Start = `race_stop_drive` (retirement in the race after the green, otherwise back to the garage): no menu, no restart before the green. The choices of the menu are made on the Vita with the d-pad and Cross, Start = Cancel.
- The command **"Restart Race"** of the controller file (Select at the port): the port only sends the player back to the garage (`race.c`, `in->reset`). The game restarts the race (same path as choice 3) (M: direct path of the command not traced).

---

## 3. Results files (H, `sub_4871F0`, `sub_487730`, `sub_48C600`, `sub_48B6D0`, `sub_48D5C0`, `sub_463490`)

### 3.1 When

- At the **opening of the weekend**, the XML header is written into a memory file (`?|results.xml`); at each **start of a session**, its block (`<Practice1>`, `<Qualify>`, `<Race>`, `<TestDay>`, …) with date, `<Laps>`, `<Minutes>`, `<Stream>`; during the session, the events are added to the `<Stream>` (contacts "Incident", passings "Score", etc.).
- At each **end of a session** (`sub_463490`: Next Session, automatic transition, Restart Race, return to the monitor before the green of a race) and at the **unloading** (LEAVE TRACK, "Check, then …"): the block is closed (`</Stream>`, `<MostLapsCompleted>`, one `<Driver>` per car in the order of the places, `</Session>`), `BatchTemplate<suffix>.ini` is written, and if `Multi-session Results=0` (default, player: 0) **the file is written**; with 1, a single file per weekend, written at the unloading.
- Nothing is written if the session clock is ≤ 5 s.
- The replay of the session is closed at the same moment (`sub_452860`, already ported).

### 3.2 Name and rotation

- `<UserData>\LOG\Results\` + `YYYY_MM_DD_hh_mm_ss-NN<S>.xml`: date and time **of the writing**, `NN` = `rand() % 100` on two digits, `<S>` = `ST` test day, `S1`–`S4` practice, `SQ` qualifying, `SW` warm-up, `SR` race (`SN` unknown); without a suffix with `Multi-session Results=1`.
- Rotation: if the folder counts more than `Number Race Results` (player: 10) files `*.xml`, the files with a conforming name (`%d_%d_%d_%d_%d_%d-%d<S>`) and of the same suffix are sorted and the oldest deleted until `Number Race Results` − 1 are kept before the addition.
- `BatchTemplate<S>.ini`: three comment lines, then `/editgrid <place> <name>` per car in the order of the standings (disconnected ones included).

### 3.3 Format

The exact format is that of the player's files (§10.1), in this order: `<?xml …>`, DOCTYPE, `<rFactorXML version="1.0">`, `<RaceResults>`: `Setting` ("Practice", "Race Weekend", …), `ServerName` (network), `PlayerFile`, `DateTime` (Unix seconds on 64 bits), `TimeString`, `Mod`, `Season`, `TrackVenue`, `TrackCourse`, `TrackEvent`, `TrackLength` (`%.1f`), `GameVersion`, `Dedicated`, `ConnectionType`, `MOTD` (network), `RaceLaps`, `RaceTime`, `MechFailRate`, `DamageMult`, `FuelMult`, `TireMult`, `VehiclesAllowed`, `ParcFerme`, `FixedSetups`, `FreeSettings`, `FixedUpgrades`. Per session: `DateTime`, `TimeString`, `Laps` (2147483647 without a limit), `Minutes`, `<Stream>…</Stream>`, `MostLapsCompleted`, then per car: `Name`, `Connected`, `VehFile`, `UpgradeCode` (`%02x` ×4, space, ×4), `VehName`, `CarType`, `CarClass`, `CarNumber`, `TeamName`, `isPlayer`, `NumDriverChanges` (> 0), `GridPos` (race), `Position`, `ClassGridPos` (race), `ClassPosition` (-1 if out of the classification), `Points`, `ClassPoints`, `LapRankIncludingDiscos`, one line `<Lap num p et s1 s2 s3 fuel pit>time</Lap>` per lap (`et` "--.---" at lap 1, sectors and `pit="1"` if present, time "--.----" if missing), `BestLapTime` (if > 0), `FinishTime` (race, finished), `Laps`, `Pitstops`, `FinishStatus` ("None", "Finished Normally", "DNF", "DQ"), `DNFReason` (retirement), `PenaltyMass` (> 0), `ControlAndAids startLap endLap` ("PlayerControl", "AIControl", "MixedControl", followed by `,TC=n`, `,ABS=n`, `,Stability=n`, `,AutoShift=n`, `,Steering=n`, `,Braking=n`, `,Clutch`, `,Invulnerable`, `,Opposite`, `,SpinRecovery`, `,AutoPit`, `,AutoLift`, `,AutoBlip` according to the aids), `Swap` (driver changes).

On the Vita: `ux0:data/rfvita/UserData/LOG/Results/` (the LOG folder is from `Config.ini`, default `UserData\LOG\`). The stream in memory is small (a few kB); the writing is done at the end of the session, outside driving.

---

## 4. Garage: buttons, navigation, files

The content of the settings, the texts, the rules and the `.svm` format are in `spec_garage_moniteur.md` and already ported (`garage.c`). Here only what this document adds.

### 4.1 Navigation (OSC, H)

Layer `ADVANCED GARAGE LAYER`: MONITOR (`BasicControlNav` → `MONITORPAGE`), RACE (`TOREALTIME`), LEAVE TRACK; "RACE SETTINGS", "GARAGE", "SETTINGS", "NEW CIRCUIT" are **texts**, not buttons. Tabs at y = 65: BASIC → `ADVANCED PAGE 7 GARAGE`, SETUPS → `BASIC GARAGE SETUPS`, GENERAL → `ADVANCEDGARAGEPAGE5`, SUSPENSION → `ADVANCED PAGE 6 (DAMPERS)`, ADVANCED → `ADVANCEDGARAGEPAGE1`; the current tab is a black text.

### 4.2 Tables

| Page | Gizmo | Game | Port | State |
|---|---|---|---|---|
| `GARAGEPAGE`, `GARAGE FILE MANAGER` (layer `BASIC GARAGE LAYER`) | no gizmo of their own; layer: DRIVE, exit button | empty pages, reached only from `GARAGE_CONFIRM_LOSS CHANGES` | not opened | **ok** (dead) |
| `GARAGE_CONFIRM_LOSS CHANGES` | "VEHICLE SETUP", "Changes Will Be Lost!", ACCEPT (`Garage_NavigateToMonitor` → `MONITORPAGE`, returns -1), BACK (→ `GARAGEPAGE`) | no `Do_Page` nor string of the exe leads to it: dead | not opened | **ok** (dead) |
| `ADVANCEDGARAGEPAGE1`, `…5`, `ADVANCED PAGE 6 (DAMPERS)`, `ADVANCED PAGE 7 GARAGE` | tabs, spinners, sliders, temperatures, estimates, graph | `spec_garage_moniteur` | ported | **ok** (buttons and navigation) |
| `BASIC GARAGE SETUPS` | FOLDERS, SETUPS, All/Vehicle, Load, Defaults, "Current:", "Default:" | `spec_garage_moniteur` §5.2, §6 | ported | ok |
| same | Assign (`Garage_SetSetupAsDefault`) | writes `FavoriteAndFixedSetups.gal` | `FavoriteAndFixedSetups.gal` in the game's format (`spec_garage_moniteur` §6.7, 16 November 2026) | done |
| same | Save (`Do_Page` entry + `SimulateClick`) | §4.3 | entry page | partial |
| same | Delete (`Garage_ToDeleteSetup` → `DELETE GARAGE SETUP`) | hidden without a selection (M) | always active | partial |
| `DELETE GARAGE SETUP` | "Delete Vehicle Setup?", Accept (`Garage_DeleteSetup`), Cancel | deletes the chosen `.svm`, back to SETUPS | deletes; dialog shifted (§1.6) | **partial** |
| `GARAGE_SAVE_FILE_TEXT_INPUT` | "SAVE VEHICLE SETUP", "Enter Name", `TEXTINPUT_GARAGE_SAVEFILE`, Accept (`Garage_SaveSetup`), Cancel | keyboard entry; Accept hidden if the name is empty (`sub_4C2E20`); §4.3 | name offered, ←/→ changes the number; writes without confirming | **partial** |
| `GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION` | "Overwrite File?", Accept (`Garage_SaveSetupConfirmation`), Cancel | opened if the file exists; Accept writes | never shown | **missing** |

### 4.3 Save (H, `sub_4CFF50`, `sub_4CFFD0`)

Accept of the entry: path = chosen folder + name + `.svm`. If the file **exists**: opens `GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION` and returns -1 (one stays in the dialog). Otherwise: writes the `.svm` (`sub_5BA500`), reads the list again (`sub_5BB4F0`), returns 0 (→ `BASIC GARAGE SETUPS`). Accept of the confirmation: writes and reads again, → `BASIC GARAGE SETUPS`.

---

## 5. Replay: pages, buttons, files

Playback, speeds, recording: `spec_replay.md` (ported). Here the buttons of the pages and the files.

### 5.1 `REPLAY MINIMIZED` (layer `MAIN`): **partial**

| Gizmo | Game | Port | State |
|---|---|---|---|
| RECORD REPLAYS, REPLAY FIDELITY, RECORD HOT LAPS, INSTANT REPLAY | settings (`spec_replay` §1.1) | connected | ok |
| `APP_UNIQUE_SELBOX_REPLAYFILELIST` | the `*.Vcr` of `ReplayDir`, name without extension | same (sort without case) | ok |
| `APP_SELBOX_REPLAYDESCRIPTION` | description of the chosen file (the game's format not read again) | the port's text (track, series, session, cars, duration, size, driver) | partial |
| PLAY REPLAY (`PlayReplay`) | click: flag, returns 0 (the `Run_Code` "Check, then goto replay" applies); at the next frame, **in the menus only** (`dword_9C8144` = 2): opens `Path` + name + `.Vcr`, loads (`sub_44B550`), replay mode 2, game mode 6, state 1, page `REPLAY STUDIO PAGE`; hidden without a selection (`sub_4D8880`) | request, loading, studio | ok (hiding missing) |
| Delete (`ToDeleteReplay` → `DELETE REPLAY`) | hidden without a selection (`sub_4C1A80`) | always active | partial |
| Rename (`ReplayRenameSelect` → `RENAME REPLAY` + focus on the entry) | resets the overwrite flag | page opened, without entry | missing (§5.3) |

### 5.2 `DELETE REPLAY`: **partial**

"Delete Replay?", Accept (`DeleteReplay`, `sub_4CF660`): builds `Path` + chosen name + `.Vcr`, checks that it exists, **deletes** it, reads the list again, returns 0 (→ `REPLAY MINIMIZED`); -1 otherwise. Back → `REPLAY MINIMIZED`. Port: deletes and reads again; dialog shifted (§1.6).

### 5.3 `RENAME REPLAY` and `REPLAY OVERWRITE CONFIRM`: **missing**

`RENAME REPLAY`: "Enter New Name", `TEXTINPUT_RENAMEREPLAY`, Accept (`ReplayRenameConfirm`, `EnterTarget`), Back. Accept (`sub_4D0240`): old = `Path` + chosen + `.Vcr`, new = `Path` + typed name + `.Vcr`; if the two names differ (without case): if the new one **exists** and the overwrite flag is 0 → flag to 1, opens `REPLAY OVERWRITE CONFIRM`, returns -1; if it exists and the flag is 1 → deletes the existing one; then renames and reads the list again. Accept hidden if nothing is chosen or if the typed name is empty (`sub_4C3270`). `REPLAY OVERWRITE CONFIRM`: "OVERWRITE EXISTING FILE?", Yes = the same button (this time the overwriting goes through) then two `Do_Last_Page`, No = one `Do_Last_Page`.

### 5.4 Studio: `REPLAY STUDIO PAGE`, `RPLAY STUDIO 2`, `REPLAY STUDIO MAXIMIZED`: **partial**

| Gizmo | Game | Port | State |
|---|---|---|---|
| `APP_BUTTON_RF_PLAY`, `PLAYBACKWARD`, `PAUSE`, `FF`, `RR`, `SLOWFWD`, `SLOWBACK`, `TOSTART`, `TOEND` | `spec_replay` §6.3 | ported | ok |
| `APP_BUTTON_RF_NEXT` / `PREV` ("Next Clip", "Prev Clip") | next / previous clip | nothing | missing |
| `RF_CUT`, `RF_COPY`, `RF_DELETE`, `RF_MOVEBACKWARD`, `RF_MOVEFORWARD`, `RF_TIMELINE`, `RF_TIMELINE_POINTER` | editing of clips, timeline | nothing (frames drawn) | missing |
| `RF_ADDBOOKMARK`, `RF_REMOVEBOOKMARK`, `RF_REMOVEALLBOOKMARKS`, `RF_NEXTBOOKMARK`, `RF_PREVBOOKMARK` (`RPLAY STUDIO 2`) | bookmarks | nothing | missing |
| `APP_RF_SAVE_BUTTON` "Save", "Save As..." (→ `REPLAY_SAVE_OVERWRITE_CONFIRMATION`) | writes the studio block into the `.Vcr` (`sub_50CBB0`, `sub_50C930`) | nothing | missing |
| `APP_BUTTON_RF_EXPORT`, `APP_RF_FPS/RESOULTION/QUALITY_SPINBOX` | video export by Windows plug-ins | nothing | **not applicable on the Vita** (hide) |
| EDIT TOOLS / BOOKMARKS | switches between the two pages | Do_Page | ok |
| `APP_BUTTON_REPLAYMINIMIZE` "maximize" / "minimize" | switch (returns 0, `Do_Page` applies) | Do_Page | ok |
| EXIT REPLAY | "Reset Main Nav Menu" + "Check, then goto Main" (§1.3 No. 15; mode set back to 1) | unloading + `MAIN MENU` | ok (mode left at 6: without effect) |
| "SETTINGS" (`GENERIC_STATIC_PICTURE` with actions) | still picture: not clickable (M) | not clickable | ok |
| `APP_BUTTON_REPLAYCHANGEVEHICLE` "View" | next car | ported | ok |
| `APP_TEXT_RF_REPLAYTIME`, `…REPLAYCURRENTDRIVER`, `…SPEED`, `…RPM`, `…GEAR` | texts of the studio | ported | ok |
| `…REPLAYLAPNUMBER`, `…LAPTIME`, `…SECTORNUMBER`, `…SECTORTIME`, `…UPGRADECODE` | lap, time, sector, upgrade code | empty | partial |
| "Press Enter For Fullscreen" (MAXIMIZED) | Enter hides the studio's interface | nothing | missing |

`REPLAY_SAVE_OVERWRITE_CONFIRMATION` ("SAVE REPLAY", "Save As", `APP_RF_SAVEAS_TEXT`, Save = `APP_RF_SAVEAS_BUTTON`, Cancel → studio): **missing** (follows the studio).

### 5.5 `REPLAY_FULLSCREEN`: **missing**

See §2.4 (Enter on the picture "MIN"). The port never opens this page.

---

## 6. Options of the menu (layer `MAIN`)

The values, keys and effects are in `menu_audit.md` and `spec_reglages.md`. All the options pages carry the same left column: the **five preset spinners** (AUDIO, DISPLAY, CONTROLS, RULES, DIFFICULTY) and, next to them, five category buttons (Advanced difficulty / rules / controls / display / audio). The button of the **current** category brings back to `BASIC PAGE`; the others open their page. `APP_BUTTON_BASICCONTROLNAV` (183, 32) "Close advanced options" brings back to `BASIC PAGE` outside a session (§2.1).

### 6.1 Presets of `BASIC PAGE` (H, values of Difficulty and Rules; M for the assignment of two keys)

Common behaviour: the spinner changes its value **without going through "Custom"** with the arrows, then **applies** the preset (rewrites options of the PLR or of the controller); conversely, any option covered by a preset changed by hand sets this preset back to **0 = Custom** (e.g.: the step of AI DRIVERS (`sub_4E4420`) writes the number of opponents of the three single-player modes then sets `Basic Rules` back to 0; VISIBLE VEHICLES sets `Basic Display` back to 0) and refreshes the spinner of the page (`sub_4D63E0`).

**DIFFICULTY** (`Difficulty`, `sub_4DB8C0`, step `sub_4C4690` bounded to **1..5**, values `sub_457C80`):

| Key | Beginner (1) | Novice (2) | Intermediate (3) | Professional (4) | Veteran (5) |
|---|---|---|---|---|---|
| Steering Help | 3 | 2 | 1 | 0 | 0 |
| Opposite Lock | 1 | 1 | 0 | 0 | 0 |
| Brake Help | 2 | 1 | 0 | 0 | 0 |
| Stability Control | 2 | 2 | 1 | 0 | 0 |
| Spin Recovery | 1 | 1 | 0 | 0 | 0 |
| Invulnerability | 1 | 1 | 1 | 0 | 0 |
| Shift Mode | 3 | 3 | 3 | 3 | 0 |
| Auto Clutch | 1 | 1 | 1 | 1 | 1 |
| Throttle Control | 3 | 3 | 2 | 1 | 0 |
| Antilock Brakes | 2 | 2 | 2 | 1 | 0 |
| Autopit | 1 | 1 | 0 | 0 | 0 |
| Damage Multiplier (7 modes) | 25 | 25 | 50 | 75 | 100 |
| AI Driver Strength (7 modes) | 75 | 85 | 95 | 100 | 110 |
| AI Realism | 0.25 | 0.25 | 0.25 | 0.25 | 0.5 |

Landmarks of the aid keys: player objects `+0x628` (Steering Help) then every 0x24: Throttle Control, Brake Help, Antilock Brakes, Spin Recovery, Invulnerability, Autopit, Opposite Lock, Stability Control; Auto Clutch `+0x7A8`, Shift Mode `+0x7FC` (order of the PLR, object sizes integer 0x24 / boolean 0x18: M). Arrays per mode: Damage Multiplier `+0x2CB4`, AI Driver Strength `+0x3020` (7 × 0x24), AI Realism `+0x2FB4` (H). The port writes only the `QUICK` keys (and `MULTI`).

**RULES** (`Basic Rules`, `sub_4DADA0`, step `sub_4C4750` bounded to **1..2**, values `sub_458320`, single-player modes 1 to 3):

| Key | Casual (1) | Strict (2) |
|---|---|---|
| Fuel Consumption Multiplier | 0 (Off) | 1 |
| Tire Wear Multiplier | 0 (Off) | 1 |
| Failure Rate (M) | 0 | 2 |
| Flag Rules (M) | 1 | 2 |
| Race Length (modes 2–3) | 0.05 | 0.5 |
| Opponents | 9 | 9 |
| Starting Pos | 0 | 0 |
| Private Test Day | 1 | 1 |

The player's PLR (`Basic Rules=2`) has exactly the Strict values (§10.4).

**DISPLAY** (`Basic Display`, labels Custom, Basic, Normal, High, "Ultra", Auto, `sub_4DACA0` → `sub_458600`): rewrites a dozen graphics options (details, filters, shadows, number of visible cars…); a level beyond the capacity of the machine is greyed. Exact keys not assigned (§12); on the Vita the rendering is the port's own: **not applicable**, keep the label.

**AUDIO** (`Basic Audio`, Custom, Low, Medium, High): rewrites the sound options (not read again, §12).

**CONTROLS** (`Basic Controls` of the controller, `sub_4E4630` / `sub_4E4690`): labels "Custom", "Keyboard", then the **name of each DirectInput device** detected ("Controller 1", "Controller 2" by default); choosing a device loads `UserData\Controller\<device name>.ini` if it exists, otherwise makes the default bindings of this type of device (`sub_4A1FD0`) (special case of the G27 wheel). **On the Vita**: labels "Custom" and "PS Vita"; choosing "PS Vita" = **reset** the bindings to the port's defaults (`controls.c` `defaults()`).

### 6.2 Tables of the pages

| Page | Action gizmos (settings excluded) | Game | Port | State |
|---|---|---|---|---|
| `BASIC PAGE` | 5 preset spinners, 5 category buttons | §6.1; categories → pages | spinners saved without effect; free steps on 0..n (Custom can be chosen); categories ok | **partial** |
| `ADVANCED DIFFICULTY` | categories, Close | toggle to `BASIC PAGE` | ok | **ok** (return to Custom missing, §6.1) |
| `ADVANCED SOUND` | same | same | ok | **ok** |
| `ADVDISPLAYWORLDPAGE` | same; MOVIES placed off screen (y 658) | same | ok | **ok** |
| `ADVANCEDRULESPAGE` | same | same; step of AI DRIVERS bounded by `Max Opponents` of the rFm, **19** if absent (`sub_4E4420`) | bound 103 without the key | **ok** (bound, see C13) |
| `ADVANCED CONTROL 1` | tabs `APP_BUTTON_ONLYSETUPPHASE` MAPPINGS, RATES, FORCE FEEDBACK, CONTROLLER 2; Deadzone; lock box; test pictures | tabs visible only in the menus (`sub_4C2A10`) | ok; tests = raw commands | **ok** |
| `ADVANCED CONTROL 2` | same (CONTROLLER 1) | pad 2 | shown, without effect | **ok** (not applicable on the Vita) |
| `ADVANCED CONTROL1_DEADZONE` | Sensitivity, tabs, lock | → `ADVANCED CONTROL 1` | ok | **ok** |
| `CONTROL 2 DEADZONE` | same | pad 2 | without effect | **ok** (not applicable) |
| `ADVANCED CONTROLS MAPPING AND KEYBOARD` | `APP_UNIQUE_SELBOX_CONTROLCONFIGLIST`, PRESETS (`APP_DROPDOWNSPINBOX_CONTROLLERFILE`), Load (`LoadController`), Save (→ `NAME CONTROLLER`) | §6.3 | the list is **not recognised** (absent from `list_kind`): empty frame; PRESETS shows "PS Vita"; Load inert; Save opens a dialog with no way out | **missing** |
| `ADVANCED KEYBOARD` (tab RATES) | tabs | ok | ok | **ok** |
| `FORCEFEEDBACK` | tabs; type, effects, force | DirectInput force feedback | saved, without effect | **ok** (not applicable on the Vita: the console has no vibration motor; leave the settings shown and inert, do not remove them) |
| `NAME CONTROLLER` | `TEXTINPUT_NEWCONTROLLERNAME`, Ok (`AddController`), Cancel | §6.3 | Ok and Cancel do nothing (`Do_Last_Page`): dead end; Circle sends back to the main menu | **wrong** |
| `POPUP_CONTROL_SET` | `APP_TEXTVALUE_CONTROLCONFIGQUERY`, `…QUERYTWO` | §6.3 | no page; "Press a control..." in the row | **partial** |

### 6.3 Controls: list, detection, presets (H)

- **List** (`ControlConfigList`, and `ControlConfigListRT` in the race): one row per command of the game, **133 commands** (names of the controller file, §10.5), columns `Caption2` "10 200": translated name, then the binding. The port lists 43 commands and has connected only the "RT" list.
- **Detection** (`sub_4D7150`): a click on a row opens `POPUP_CONTROL_SET` with "Press key or controller (ESC to skip) - <command>" and waits for an input:
  - Esc: abandon, binding unchanged;
  - a **reserved** key: "Reserved Key", it waits again;
  - an input **already bound** to another command: second line "<input> is currently used for <command>.", followed by "Press <Enter> …"; Enter **confirms** (the new binding applies), any other input starts the waiting again;
  - otherwise the binding is taken; back to the original page.
  On the Vita: Start = Esc (the port does it), Cross = Enter to confirm a duplicate.
- **PRESETS** (`APP_DROPDOWNSPINBOX_CONTROLLERFILE`, `sub_4E8BB0`): the `*.ini` files of `UserData\Controller\` (8 at the player's). **Load** (`sub_4C31D0`) loads the chosen file as the current configuration (bindings, axes, rates, force feedback) and restarts the devices. **Save** → `NAME CONTROLLER`: **Ok** (`sub_4CEEB0`, hidden if the name is empty, `sub_4C15A0`) writes the current configuration into `UserData\Controller\<name>.ini` if this file does not exist (returns 0 → `Do_Last_Page`); otherwise message "Controller file already exists" and page `CONTROLLER EXISTS PAGE` (absent from this OSC: one stays on the dialog), returns -1.
- Current file: `Current Control File` of the PLR ("Controller" = `UserData\xfg\Controller.ini`).
- **On the Vita** (port choice to keep): bindings as `(1, code)` in `UserData/Controller/PS Vita.ini`, the PRESETS list the `*.ini` of `UserData/Controller` that follow this format of the port (at least "PS Vita"), Save writes a new `.ini` of the port, Load loads it. The PC files (keyboards, wheels) are **not** offered: their DirectInput codes have no equivalent (not applicable on the Vita). The commands that the Vita cannot serve (gears 1 to 7, network, free cameras, seat adjustment, plug-ins…) stay in the list, unbound. **The aid commands** ("Steering Help", "Opposite Lock", "Braking Help", "Stability Control", "Spin Recovery", "Invulnerability", "Auto Shifting", "Traction Control", "Anti-lock Brakes", "Auto Pit Lane", "Auto Clutch") **are not offered**: rule of the project, the aids are set only in the options.
- Command **"Time Acceleration"**: exists in the game's list; its effect was not traced (§12). Unbound by default.

---

## 7. Options in the race (layer `CONTROLS_IN_GAME`)

### 7.1 Differences with the menu's pages (H)

| Point | Menu | In the race |
|---|---|---|
| Layer, background | `MAIN`, `bk_main.bmp`, navigation bar | `CONTROLS_IN_GAME`, `BK_PRE_RACE.BMP`, top bar: MONITOR (`BasicControlNav`), RACE, LEAVE TRACK, name of the track |
| Access | BASIC PAGE and its categories | SETTINGS of the monitor → `BASIC_IN_GAME`; SETTINGS of `MONITOR MAXIMIZED` → `CONTROLS_MAPPING` |
| Tabs of the controls pages | `APP_BUTTON_ONLYSETUPPHASE` (visible only in the menus) | `GENERIC_BUTTON_NORMAL` (always) |
| List of the commands | `APP_UNIQUE_SELBOX_CONTROLCONFIGLIST` | `APP_UNIGUE_SELBOX_CONTROLCONFIGLISTRT` (class of its own, difference not read again) |
| Own button | — | "Quick Chat" → `MULTIPLAYER_QUICKCHAT` (network: **not applicable**, hide) |
| Button "Advanced rules" | opens `ADVANCEDRULESPAGE` | on `CONTROLLER_ONE`, `…_DEADZONE`, `CONTROLLER_TWO`, `…_DEADZONE`, `FORCEFEEDBACK_IN_GAME`, `RATES`: **no action** in the OSC |
| Pages absent | — | no profile, replay, championship page |
| Locks | — | no lock of the pages in the race's own found on the spinners seen (opponents, details, visible cars, private practice, presets) (M): the value changes, the effect follows the rule of each option (next loading for the details and the field) |

### 7.2 Tables

| Page | Action gizmos | Game | Port | State |
|---|---|---|---|---|
| `BASIC_IN_GAME` | 5 presets, categories → `DIFFICULTY_IN_GAME`, `RULES_IN_GAME`, `CONTROLS_MAPPING`, `DISPLAY_IN_GAME`, `SOUND_IN_GAME` | §6.1 | like `BASIC PAGE` | **partial** |
| `DIFFICULTY_IN_GAME` | categories (its own → `BASIC_IN_GAME`) | same as the menu | ok | **ok** |
| `DISPLAY_IN_GAME` | same | same | ok | **ok** |
| `SOUND_IN_GAME` | same | same | ok | **ok** |
| `RULES_IN_GAME` | same | same | ok | **ok** |
| `FORCEFEEDBACK_IN_GAME` | tabs MAPPINGS, RATES, CONTROLLER 1, CONTROLLER 2; "Advanced rules" dead | same | ok | **ok** (not applicable) |
| `CONTROLLER_ONE` | Deadzone, tabs, lock | same | ok | **ok** |
| `CONTROLLER_ONE_DEADZONE` | Sensitivity, tabs, lock | same | ok | **ok** |
| `CONTROLLER_TWO` | same (Deadzone as "Click") | same | without effect | **ok** (not applicable) |
| `CONTROLLER_TWO_DEADZONE` | same | same | without effect | **ok** (not applicable) |
| `CONTROLS_MAPPING` | RT list, PRESETS, Save (→ `NAME CONTROLLER` + focus), Load, Quick Chat, tabs | §6.3 | 43 commands, detection in the row without duplicates; PRESETS "PS Vita", Load inert, Save a dead end | **partial** |
| `RATES` | tabs | same | ok | **ok** |

---

## 8. What the port does beside the game (reminder, not to be removed)

- The five camera buttons on the monitor's picture and Triangle (`main.c`, documented in `PORTING.md` §12): addition of the port, keep.
- The studio's page shows the monitor's cameras: keep.

---

## 9. Cross-cutting differences of the port (reading of `game`)

| No. | Difference | Where |
|---|---|---|
| X1 | Popup pages drawn without the page's origin and in place of the previous page (dialogs "shifted upwards") | `main.c` drawing of the pages (l. 1723–1736), `menu.c` `read_page` |
| X2 | `Do_Last_Page`, `SimulateClick`, `EnterTarget` not read | `menu.c` `read_gizmo` |
| X3 | Return -1 of the click not handled: `apps_button` then `run_code` and `go_page` always executed | `main.c` l. 1571–1578 |
| X4 | Circle = `MAIN MENU` + `race_unload` from any page; Start in the menu quits the application | `main.c` l. 1436–1438, 1516–1523 |
| X5 | No results file | — |
| X6 | Game modes numbered Practice 2, Grand Prix 3; the exe: Practice 1, Quick Race 2 | `main.c` l. 884 (belongs to the agent of the pre-track path; this document depends on it) |
| X7 | Gizmos of the monitor shown with their OSC example text (weather) | `main.c` `draw_gizmo` → `wants_caption` |
| X8 | No text entry (`TEXTINPUT_*`) apart from the garage's numbered name | `apps.c` l. 2216, `garage.c` |

---

## 10. Check values (the player's files, read without modification)

### 10.1 Results `UserData\LOG\Results\2026_11_13_00_21_56-31S1.xml` (written at 00:21:56, identical modification date)

- Name: date and time of the writing, `-31` random, `S1` = practice 1.
- Header: `Setting` "Race Weekend", `PlayerFile` xfg, `DateTime` 1794525616 = `TimeString` "2026/11/13 00:20:16" (opening of the weekend), `Mod` NSCRS06.rfm, `Season` empty, `TrackVenue` "Autodromo Nazionale della Brianza", `TrackCourse` "Brianza Junior", `TrackEvent` "rTrainer Challenge", `TrackLength` 2418.1, `GameVersion` 1.255, `Dedicated` 0, `ConnectionType upload="64" download="64"` ISDN, `RaceLaps` 5, `RaceTime` 0, `MechFailRate` 2, `DamageMult` 50, `FuelMult` 1, `TireMult` 1, `VehiclesAllowed` "|2006|NSCRS|StockCar", `ParcFerme` 3, `FixedSetups` 0, `FreeSettings` 11, `FixedUpgrades` 0.
- Block `<Practice1>`: `TimeString` "2026/11/13 00:20:18", `Laps` 2147483647 (without a limit), `Minutes` 60; `<Stream>`: `<Incident et="19.8">xfg(0) reported contact (0.16) with Cone</Incident>` …, `<Score et="44.1">xfg(0) lap=0 point=1 t=-1.000 et=44.143</Score>` …; `MostLapsCompleted` 2.
- `<Driver>` of the player: `Name` xfg, `Connected` 1, `VehFile` NSC06_01.VEH, `UpgradeCode` "00000000 00000000", `VehName` "#01 rFactor", `CarType` Centennial, `CarClass` NSCRS06, `CarNumber` 01, `TeamName` "#01 rFactor Centennial", `isPlayer` 1, `Position` 1, `ClassPosition` 1, `Points` 0, `ClassPoints` 0, `LapRankIncludingDiscos` 1, `<Lap num="1" p="1" et="--.---" fuel="0.980">--.----</Lap>`, `<Lap num="2" p="1" et="83.3661" fuel="1.000">--.----</Lap>`, `Laps` 2, `Pitstops` 1, `FinishStatus` None, `<ControlAndAids startLap="1" endLap="2">PlayerControl</ControlAndAids>`. The AIs follow in the order of the places (`isPlayer` 0, no `<Lap>` when 0 laps).
- `2026_11_12_23_13_07-83ST.xml`: `Setting` "Practice", block `<TestDay>`, `Laps` 2147483647, `Minutes` 0, a single `<Driver>`.
- Six `*.xml` files for `Number Race Results`=10: no rotation yet.

### 10.2 `BatchTemplateS1.ini` (same date)

Three lines "// Server or administrator can run batch files …", "// This example is a template …", "// drivers who disconnected …", then `/editgrid 1 xfg` … `/editgrid 10 Andy Forsythe` (10 lines, order of the standings). `BatchTemplateST.ini`: the single line `/editgrid 1 xfg`.

### 10.3 PLR `xfg.PLR`

`Exit Confirmation="1"`, `Multi-session Results="0"`, `Number Race Results="10"`, `Disconnected Results="1"`, `Record Replays="0"`, `Record Hotlaps="0"`, `Auto Monitor Replay="1"`, `Number Track Replays="5"`, `Relevant Setups Only="1"`, `Fixed Setups="0"`, `Find Default Setup="0"`, `Current Control File="Controller"`, `Difficulty="0"`, `Basic Rules="2"`, `Basic Display="4"`, `Basic Audio="3"`, `Run Practice1="1"`, `Run Practice2/3/4="0"`, `Run Qualify="1"`, `Run Warmup="1"`, `Realtime In Monitor="1"`.

### 10.4 Strict preset applied (check of §6.1)

With `Basic Rules="2"`: `QUICK Fuel Consumption Multiplier="1"`, `QUICK Tire Wear Multiplier="1"`, `QUICK Failure Rate="2"`, `QUICK Flag Rules="2"`, `QUICK Race Length="0.50000"`, `QUICK Opponents="9"`, `Starting Pos="0"`, `Private Test Day="1"`: everything agrees. `Difficulty="0"` (Custom) and the aids at 0: no difficulty preset in force.

### 10.5 The player's `Controller.ini`

133 lines `Control - …` (from "Accelerate" to "Standings Display"); an unbound command is `(0, 89)`; `Basic Controls="0"`. `UserData\Controller\`: 8 `.ini` files (Logitech keyboards and wheels) and a picture.

### 10.6 Others

`ReplayFridge\Replays\` empty. `FavoriteAndFixedSetups.gal`: the single header line. `UserData\xfg\Settings\`: one folder per track ("Barcelona", "Brianza_Jr", … "Orchard Lake Oval"). `tempGarage.svm` present.

### 10.7 Tests to do in the port (Brianza_JR)

1. Grand Prix, practice 1 ticked, qualifying and warm-up ticked: at the monitor in practice 1, Next Session visible, Finish Session visible; Finish Session → progress bar, session finished ("0:00:00"), RACE hidden, then Next Session → qualifying; a file `…-NNS1.xml` and `BatchTemplateS1.ini` appear.
2. Next Session in qualifying without driving: the AIs receive times (simulation), the race grid takes them into account; `…SQ.xml` written.
3. Practice (mode 1): neither Finish nor Next Session; session time "-:--:--".
4. Race: before the green, Start in the car → menu (Exit Confirmation=1); "Exit To Monitor" → the race starts again. After the green: "Exit To Monitor" → retirement, RACE hidden, Finish Session visible; Finish Session → all the laps simulated, results `…SR.xml` with `FinishStatus` and `DNFReason`.
5. Add AI in practice: one more car in the list; Boot on an AI: it disappears.
6. Garage: Save of an existing name → "Overwrite File?".
7. Replay: Rename to an existing name → "OVERWRITE EXISTING FILE?".
8. Controls: bind Cross to "Brake" while it serves "Accelerate" → duplicate message, Cross to confirm.

---

## 11. Changes for the porting agent (advised order, file by file)

**C1. `menu.c` (+ `menu.h`)**: read `Do_Last_Page` (number of returns), `SimulateClick` (name of the gizmo to focus), `EnterTarget`; mark the pages of the layer `POPUPS` (and those whose `Pos-w-h` is not (0,0,800,600)) as popups and keep their origin.

**C2. `main.c`** (pages):
- stack of the visited pages; `Do_Last_Page` pops; Circle = `Do_Last_Page` (or Cancel/Back/No on a popup page), **without unloading the session**; Start in the menu = `EXIT GAME`;
- drawing of a popup page: previous page first, then the surface and the gizmos shifted by the origin; clicks shifted likewise;
- `apps_button` returns 0/-1: at -1, do not execute `run_code` nor `go_page` (§1.2);
- text entry: a press on a `TEXTINPUT_*` (or `SimulateClick` at the opening) opens the Vita's system keyboard (IME dialog rendered in the main loop), the text goes into the gizmo's box (garage, renaming of a replay, controller name);
- state "next session / restart" and "leave the track" passed through `race.c` (C4) to write the results;
- in the car, Start → exit menu (C4, §2.9) instead of a direct `race_stop_drive`.
- Do not show the example text (`Caption1`) of the unhandled `APP_TEXTVALUE_*` gizmos (X7); hide the network gizmos of the monitor and of the studio (chat, LOBBY CHAT, Quick Chat, video export).

**C3. `apps.c`**:
- update per frame of the monitor's buttons according to §2.6 (Finish, Next, RACE, Boot, Add AI, Restart Race, Restart Weekend), hiding = neither drawing nor click;
- texts §2.7: "(PRIVATE)", session time (test day "-:--:--", "Paused", race formats "m/N laps", "a/b mins", "p% complete", "*");
- list of the standings: grey icon (DQ, retirement in the race), mode "times of a driver" at the second press (header "SECTORS"), rows according to the recorded laps (format to read again, §12);
- `list_kind`: add `APP_UNIQUE_SELBOX_CONTROLCONFIGLIST` (same list as RT);
- Delete / Rename / PLAY REPLAY hidden without a selection; Rename + overwrite confirmation (§5.3, via `replay.c`);
- PRESETS: list of the port's `*.ini` in `UserData/Controller`, Load, Save + `NAME CONTROLLER` (via `controls.c`);
- BASIC presets (§6.1) via `settings.c`; spinners Difficulty 1..5, Rules 1..2;
- weather texts of `MONITOR MAXIMIZED` from the port's weather.

**C4. `race.c`** (and a new `results.c` advised):
- `race_finish_session`: simulation of the rest of the session (§2.6), no change of session; progress page ("RF PROGRESS BAR" or message);
- `race_next_session`: simulation of the ticked qualifying before leaving it; automatic skip of the unticked sessions (already implicit); end of the session → results;
- results (§3): header at the loading, block per session, stream of events (contacts, passings, penalties already sent to the message centre), closing, writing, rotation, `BatchTemplate`;
- leaving the car §2.9: menu (Exit To Monitor / Restart Race / Instant Replay / Cancel) according to `Exit Confirmation`; before the green of a race: close and restart the race; command "Restart Race" = restart the race (not `to_start`);
- Add AI (an opponent drawn by the current filter, within the port's limit `AI_MAX`) and Boot (remove an AI car);
- Restart Race / Restart Weekend;
- LEAVE TRACK: close the session (results) before `race_unload`; in a championship, simulation of the end of the race.

**C5. `replay.c`**: `replay_rename(old, new, overwrite)`; message "Saving Replay" on the screen (message centre) besides the log.

**C6. `controls.c`**: list of the game's 133 commands in their order (§10.5), the commands without an equivalent left unbound, the aid commands excluded from the list (rule of the project); detection with "Reserved Key" (Start, Select at the monitor…), duplicate "is currently used for" and confirmation; `controls_load_preset(name)`, `controls_save_preset(name)` (refused if the file exists: "Controller file already exists"); `controls_reset_defaults()` for "Basic Controls = PS Vita".

**C7. `settings.c`**: application of the presets Difficulty (§6.1, keys `QUICK` and `MULTI` of the options per mode) and Rules (single-player modes only: keys `QUICK`); reset to Custom (0) of the preset concerned when a covered option changes (aids and AI → Difficulty; rules, opponents, private practice, place → Rules; graphics options → Display; sounds → Audio); steps of Difficulty 1..5 and Rules 1..2.

**C8. `garage.c`**: Save of an existing name → page `GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION` (the click returns -1); Accept of this page = write; Delete hidden without a selection; Save hidden if the name is empty.

**C9. `hud.c`**: drawing of the exit menu (§2.9) in the centre of the screen, choice with the d-pad; progress bar of the simulation of the session.

**C10.** The dead pages (`POST RACE MONITOR`, `TELEMETRY`, `TRACK MAP`, `GARAGEPAGE`, `GARAGE FILE MANAGER`, `GARAGE_CONFIRM_LOSS CHANGES`): nothing to do.

**C11.** Studio (clips, bookmarks, saving of the studio block): after everything else; the video export stays not applicable.

**C12.** Game modes (X6): coordinate with the agent of the pre-track path to adopt the exe's numbering (Practice 1, Quick Race 2, Grand Prix 3); the rules of §2.6 are written in this numbering.

**C13.** AI DRIVERS: bound of the spinner = `Max Opponents` of the rFm, **19** when the key is missing (the port takes 103; `apps.c` `open_mod`).

---

## 12. Uncertainties

1. **Rows of the mode "times of a driver"** of the list of the standings (right click): trigger and format not read again; only the change of the header TEAM → SECTORS is read.
2. **`dword_752D58`**: flag that allows driving and exceeding the lap limit when everybody has finished; zero in single player according to the use (M), meaning not established. **`byte_AB9C2C`** (hides RACE): not identified.
3. **Bit 0 of `dword_9C8148`**: is 1 in single player (initialised to 3); meaning "session managed locally" deduced.
4. **Bound of Add AI**: read in a field of the button object (`+0x124`), which is also the gizmo's identifier in other classes; the real bound (field full) is deduced.
5. **Rules presets**: the assignment of Failure Rate / Flag Rules to the arrays `+0x99C` and `+0x10E8` comes from the order of the sections of the PLR (M); the values Casual 0/1 and Strict 2/2 are read. **Display, Audio**: rewritten keys not assigned.
6. **Description of a `.Vcr`** in `REPLAY MINIMIZED`: the game's format not read again (the port has its own).
7. **Weather texts** of `MONITOR MAXIMIZED`: exact labels ("Sunny", "25 C."…) and source (projected / current) to be read again with `spec_meteo.md`.
8. **Command "Time Acceleration"**: present in the controller file and the list; effect not traced (the scale `dbl_9D5C54` has no direct writing found).
9. **Command "Restart Race"** of the controller file: its direct path is not traced; the same effect as the choice "Restart Race" of the exit menu is assumed.
10. **Simulation of the end of a session**: the formula of the estimated lap time (`sub_46CA10`) and the probability of retirement (`sub_470650`, already mentioned in `PORTING.md` "Talent of the drivers") are not detailed here; to be read before the porting of C4.
11. **Difference between the lists `ControlConfigList` and `ControlConfigListRT`**: distinct classes, common behaviour assumed.
12. **Dead pages**: no reference by name in the exe nor `Do_Page` in the OSC; a dynamic construction of the name is not excluded (M).
13. **"(n)" of the watched driver**: slot or car number, not checked (the port writes ai + 2).
14. **Text "Press <Enter> …"** of the duplicate confirmation: only the beginning "Press" and the name of the Enter key are read.
15. **Hiding vs greyed**: the method +0x24 hides the button (read on `OnlySetupPhase` and "Move control to …"); the exact rendering of a hidden button (nothing) is assumed for all.
16. **`dword_7531F4`**: condition of the restart of a race when the player leaves the car before the green; also read by the steward (`sub_488900`, `sub_489470`, `sub_486A50`); meaning not established (perhaps a particular race mode). The restart was not checked in the game.
17. **Writing at the unloading**: `Steward::Post` (`sub_48D5C0`, called by `sub_4646D0`) closes the session and writes the file; that it is called at each leaving of the track is deduced from its role (M).
18. **Load of a controller preset** (`sub_4C31D0`): loading of the file read; the reset of the devices that follows and the possible rewriting of the player's `Controller.ini` are not followed (M).
19. **"Check, then goto Main"**: the confirmation depends on `byte_AEDFD4`, reset to 0 by the studio's savings; "unsaved changes" is deduced (M).

## 13. Drivers of a car (16 November 2026, `spec_stands` §8.11) [H]

Two spinner classes exist in the exe. No installed page uses them.
- `APP_SpinBox_AIControlsDriver` sets the bit field `AI Controls Driver`. Its choices depend on the number of drivers of the player's vehicle: "None", "Driver 1", "Driver 2", "Drivers 1, 2"… up to "Drivers 1, 2, 3, 4".
- `APP_SpinBox_StartingDriver` gives "Driver %d: <name>" for each named driver.

The change of driver is made in the pit, by the row `DRIVER` (`DriverTime`). It produces:
- the event `DriverChange` in the stream of the results;
- the count `<NumDriverChanges>`;
- the AI / player switch, according to the driver's bit.
