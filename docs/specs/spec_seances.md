# Clean-room specification — Sessions: phases, end, limits, qualifying, test day, time scales, grid, results, rules of the rFm and of the GDB (rFactor 1.255)

16 November 2026. Behaviour note for rfvita. Source: the 1.255 exe in the private copy `p2_3c/rf.i64` (never the master), the game's files (`rFm/*.rfm`, `GameData/Locations/**/*.gdb`) and the player's (`UserData/xfg/xfg.PLR`), read without modification; the port read-only (`game`, worktree `agent-a5727481f9fc052b1`, state of 16 November). The `sub_XXXXXX`, `dword_XXXXXX` and addresses are **search landmarks**; no code of the exe is reproduced here.

Certainty: **[H]** read in the exe and cross-checked (other reader, player's file or existing spec); **[M]** read once or deduced from the use; **[B]** assumed. The unresolved points are in §13.

Neighbouring documents, not repeated: `spec_menus_seance_options.md` (§2.6 buttons of the monitor, §2.7 texts, §3 results files), `spec_reglages.md` (E.1 Starting Pos and grid, E.2 Race Finish Criteria), `spec_formation.md` (§3.1–3.2 start types and phases 0 to 4 of the race), `spec_drapeaux.md` (§3.7 AI after the chequered flag), `spec_controle_ia.md` (§2.6 `No AI Control`), `spec_classement.md`, `spec_commissaire.md`, `spec_commandes.md` (§11.3 Time Acceleration), `spec_annexes_physique.md` (§2.3 factor s, §6.4 time of day), `spec_meteo.md`, `spec_replay.md` (§4.1 hotlap), `spec_championnat.md` (§2.5, §3.1 mid-session).

---

## 0. What to remember

Corrected on 22 November 2026: the sentences "The port …" / "missing from the port" of the points below and the table of §11 are the port before 16 November 2026: §14 says that points 1 to 10 and 12 of §12 were ported that day (`rfm.c` `rfm_rule`, `rfm_session_start`; `race.c` `finish_lap`, `pit_exit_open`, `time_remaining`; `ai.c` the timed chequered flag, the out lap, `ai_session_done`; `apps.c` the private test day: the player drives alone). Not ported that day: point 11 (the grid without qualifying by `QualifyingAbility`), the `Incident` stream, the reconnaissance laps (in `race.c` since), the fade before the monitor (§14). Kept as history.

1. **The test day is green from the opening** (phase 5, start 0, no end, no lap limit, pits open); practice, qualifying and warm-up go green at **30 s** without a message and end at 30 s + duration **without a message** (phase 8). The port puts the test day green at 30 s and shows "Green flag" / "Checkered flag", which the game does not show. **[H]**
2. **Durations and laps of the sessions**: key `<Session>Duration` (minutes) and `<Session>Laps`, searched **GDB → Season block → `DefaultScoring` → root of the rFm**; defaults 60/60/45/45/60/30 min, **qualifying 12 laps**. The port reads only the root of the rFm then the GDB: with NSCRS06 (DefaultScoring `QualifyLaps = 4`) at Brianza_JR, the game limits the qualifying to **4 laps**, the port to 12. **[H]**
3. **The out lap from the pits counts** in the number of laps outside a race (the game counts crossings of the line). The port does not count it: the qualifying limit, "One Lap To Go" and the RACE button are offset by one lap. **[H]**
4. **Qualifying, `No AI Control` = 1 (default, player)**: at lap N (N = limit), "Enter Pits To Avoid Exceeding Lap Allowance" at each split; at crossing N the car is finished; at crossing N + 1: **disqualification "<N+1> Laps"**. With 0: automatic return to the monitor from N − 1 crossings. The port has neither the message nor the DQ and, when the player reaches the limit, it **closes the session for everybody** (the AIs come in). **[H]**
5. **Timed race**: the car that crosses the line after the end of the time takes the chequered flag only if **no other car has as many laps** (the leader), or at its **`TimedRaceNonLeaderLaps`**-th crossing after the end (key missing: **2**); from the first chequered flag (phase 8), any crossing gives the chequered flag. The port gives the chequered flag at any crossing after the end. **[H]**
6. **`CountCautionLaps` missing = the laps under caution count** (no lap added), contrary to the comment of the rFms ("default=0"); **`ClosedPitPenalty` missing = drive-through (1)**, not 2; `FinishUnderCaution` has a law per crossing of the leader in the queue (§4.4). The port adds laps by default, takes 2 and another law. **[H]**
7. **"Time Remaining: h:mm:ss"** in a timed race at 1, 5, 10, 30 min and at each multiple of `Race Timer` (PLR, 3600 for the player); missing from the port. **[H]**
8. **`Private Test Day` = 1 (default, player): the player drives alone** on the test day. The port loads the opponents there. **[H]**
9. **Scale of the time of day**: test day = `RaceTimeScale` (≠ −1) like the race, practice/qualifying/warm-up = 1; starting time of the test day = `RaceStartingTime`; −2 and −3 have a law (§7.3). The port does neither. The factor s of the race reads `RaceTime` down to `DefaultScoring` (240 for NSCRS06), the port only in the GDB (120). **[H]**
10. **No "Hotlap" session** in 1.255: "hotlap" is only the file `… HOT LAP.Vcr` of the best lap (`Record Hotlaps`) and a server setting. **[H]**

---

## 1. Landmarks

**Session object (steward) at `0x9D4A70`** (decimal offsets) [H]: +176 lap limit (`dword_9D4B20`, 0x7FFFFFFF = none); +180 start / green time (`flt_9D4B24`); +188 end time (`flt_9D4B2C`, 3.4·10³⁸ = none); +192 race duration in s (`flt_9D4B30`, 3.06·10³⁸ = none); +196 factor s of the failures (`flt_9D4B34`); +200 scale σ of the time of day (`flt_9D4B38`); +204 start type (`dword_9D4B3C`); +220 effective ParcFerme (`dword_9D4B4C`); +224 effective BlueFlags; +230 road course (`byte_9D4B56`, 0 = oval); +233 private qualifying; +248 starting time of day (s); +236 day of the week; +274 mid-session flag (`byte_9D4B82`); +497 extension state "FinishUnderCaution" (`byte_9D4C61`).

**Score record of a car** (car + 0x3CEC) [H]: +8 flag status (3 grid, 5 racing, 9 green not yet crossed, 10 in the queue); +12 laps; +56 finish status (0 racing, 1 arrived/finished, 2 retirement, 3 DQ); +120 "lap open" indicator; +156 total time; +336 counter of crossings after the end of the time (16 bits).

Phase `dword_9C8150`: 0 before the session, 1 reconnaissance, 2 grid cinematic, 3 formation, 4 lights, 5 green, 6 full-course yellow, 7 red (dead code), 8 session finished / chequered flag. Session type `*dword_9C814C`: 0 test day, 1–4 practice, 5 qualifying, 6 warm-up, 7 race. Internal names (`sub_463370`, without a space): `TestDay`, `Practice1`…`Practice4`, `Qualify`, `Warmup`, `Race`; shown names: "Test Day", "Practice 1"… [H]

---

## 2. Where the game looks for a rule (order and missing key)

- **Four-level search** (`sub_484650`, and direct calls of `sub_5BD840` in `sub_489470`): 1) the GDB block of the current track (internal section `SeasonRaces` of the rFm document, `sub_476C70`); 2) the block `Season = <current season>` of the rFm (`sub_5BE730`, name without path or extension, case-insensitive comparison); 3) the section `DefaultScoring` of the rFm; 4) the root of the rFm. The **first one found wins**. [H]
- **Three-level search** (`sub_5BE880`): GDB, Season, root — **without** `DefaultScoring`. Serves `NumStartingLights`, `PitOrderByQualifying`, `SceneOrder`. [H]
- Values read as text then converted to an integer or a float; a non-numeric text is 0. The textual boolean keys (`PrivateQualifying`, `PitOrderByQualifying`) accept "1", "true", "yes" (case-insensitive). [H]
- The names are compared without case: `TestDaystart` of Brianza_JR is indeed `TestDayStart`. [M]
- The **comments of the rFms do not always give the default of the code**: `CountCautionLaps` ("default=0", code: like 1), `ClosedPitPenalty` ("default=2", code: 1). The port must follow the code. [H]

The full table of the keys is in §10.

---

## 3. Phases and end of each session

### 3.1 Setting up (`sub_489470`, at each start or restart of a session) [H]

| Session | Initial phase | Start | End | Lap limit | Pit lights | σ (time of day) |
|---|---|---|---|---|---|---|
| Test day (0) | **5** (immediate green) | 0 | none | none | open | `RaceTimeScale` if ≠ −1, otherwise 1 |
| Practice 1–4 (1–4) | 0 | 30 s | 30 s + duration | none, except `<Session>Laps` | closed | 1 |
| Qualifying (5) | 0 | 30 s | 30 s + duration | **12**, except `QualifyLaps` | closed | 1 |
| Warm-up (6) | 0 | 30 s | 30 s + duration | none, except `WarmupLaps` | closed | 1 |
| Race (7) | 0, 2 or 4 (`spec_formation` §3.2) | green | green + duration | CURNT laps (0 = none) | according to the formation | `RaceTimeScale`, −1 → s |

Default durations: practice 1 and 2 **60 min**, practice 3 and 4 **45 min**, qualifying **60 min**, warm-up **30 min**; the key `<Session>Duration` (minutes) replaces them (§2). The race reads its duration and its laps in the CURNT values (`spec_reglages` E.2: 0 meaning "unlimited"; laps and time at 0 together give a **never-ending race**, the game has no fallback). The end of the race is green + duration: set when the lights are scheduled (`sub_484560`, standing start) or at the green of the rolling start (`sub_488900` phase 3).

In multiplayer only (mode 5): `Multiplayer.ini` replaces the duration of practice 1, of the qualifying and of the warm-up and the qualifying laps ("Qualifying Laps", "Qualifying Time": 0 = value of the GDB). Not applicable in single player. [H]

### 3.2 Course of a session (`sub_488900`, at each frame) [H]

- **Test day**: the steward does not handle it; it never ends by itself. It is closed by LEAVE TRACK.
- **Practice, qualifying, warm-up**: phase 0 → 5 when the clock reaches the start (30 s); the pit lights go green; **no message**. Phase 5 → 8 when the clock reaches the end; the mid-session flag is set; the pit lights close; **no message**. (In phase 7, the end would move back by the duration of the frame: red flag, dead code.)
- **Race**: phases 0 to 4 according to `spec_formation`; "Green Flag!" is shown only at the green of the **rolling start** (and at the restarts after a yellow); at the standing start, the green is the lights going out (`sub_4843A0`). In phases 5 to 7: mid-race of a timed race (§4.7), "Time Remaining:" (§4.6). Phase 8 from the first chequered flag.
- **The session clock is never frozen by the end**: it goes on after phase 8; the monitor then shows "0:00:00" (`spec_menus_seance_options` §2.7). It stops only in pause (Finish Session, exit menu, Pause command).

### 3.3 Crossing of the line (`sub_46C6F0` → `sub_46A5C0`) [H]

- A crossing is handled only if the session is in **phase 3, 5, 6 or 8** and the car is **neither finished (1) nor disqualified (3)** — except in **qualifying**, where a finished car is still handled (that is what allows the DQ "n Laps", §5). Phases 0, 1, 2, 4 and 7: nothing. The triggers count only in the order line → split 1 → split 2 (`spec_classement` §3).
- The lap is counted only if the "lap open" indicator is not zero. **Outside a race it is 1 from the start of the session** (`sub_46A390`): the first crossing after the pit exit therefore counts a lap (the out lap, without a time). The number of laps is the number of crossings. Confirmed by the player's file `…-31S1.xml`: `<Lap num="1" … et="--.---">--.----</Lap>`, `<Laps>2</Laps>`. In a race it is 0 at the start (`spec_classement` §3).
- The lap time is recorded **before** the end tests: the lap in progress when the time runs out is completed and timed.
- **Outside a race (practice, qualifying, warm-up)**, car not finished: if its laps reach the limit **or** if the crossing takes place at the end time or after, it is **finished** (status 1, `sub_46A350`). No message. A finished car is no longer counted (except in qualifying).
- **Test day**: no end test; only the spotter's announcement of the lap time.
- **Race**: §4.3.
- Each crossing adds a `<Score>` line to the results stream (§9).

### 3.4 After the end [H unless stated]

- The AIs come back to the pit (phase 8, car finished): `spec_drapeaux` §3.7.
- The RACE button is hidden when the phase is 5 or 8 and the clock has passed the end, and when all the cars have finished (except `No AI Control` = 1) (`sub_4D8370`, `spec_menus_seance_options` §2.6).
- The player in the car: with **`No AI Control` = 1** (registration default and player `xfg`), nothing takes it out; it drives as long as it wants. With 0: when it is finished or disqualified, fade in 0.5 s and **return to the monitor 5 s later** (`sub_4BCF20` → `sub_4BCE50`); in a race, at its arrival, track camera and takeover by the AI (`sub_4BD950`, `spec_controle_ia` §10.5).

---

## 4. Limits and end of the race

### 4.1 Durations and laps of the sessions (§3.1) [H]

Real examples: NSCRS06 (`DefaultScoring`) `Practice1Duration 60`, `QualifyDuration 60`, **`QualifyLaps 4`**, `WarmupDuration 30`, `RaceLaps 60`, `RaceTime 240`; Lienz_GP.gdb `QualifyLaps 10`, `Practice3Duration 45`; Brianza_JR.gdb has only the `…Start` times and `RaceLaps 53`. At Brianza_JR with NSCRS06: qualifying 60 min and **4 laps**, practice 60 min, warm-up 30 min, reference `RaceLaps` 53 (GDB), reference `RaceTime` **240** (DefaultScoring).

### 4.2 `Race Finish Criteria` (confirmed, `spec_reglages` E.2) [H]

0 "% Track Default": laps = round(RaceLaps × Race Length), at least 2, minutes = round(Race Length × RaceTime + 0.25), **both limits active**; 1 "Laps": laps only; 2 "Time": time only; 3 "Laps and Time": both. With two limits, **the first one reached** stops the race (§4.3). Default 1, player 1 (5 laps).

### 4.3 Chequered flag in a race (`sub_46A5C0`, session 7) [H]

At a counted crossing:
1. **Phase 8 already open**: the car is finished (status 1), its total time = time of the crossing − time of the green.
2. Otherwise, **crossing at the end time or after** (timed race): if **no other car** (whatever its status, retirement included) has as many laps or more, it is in the lead and takes the chequered flag. Otherwise its counter of crossings after the end increases by 1; when it reaches **`TimedRaceNonLeaderLaps`** (key missing: **2**; 1 = behaviour of the versions ≤ 1.070), it takes the chequered flag all the same.
3. Otherwise, if its laps reach the limit, it takes the chequered flag.
4. The chequered flag: status 1, total time, phase 8 if it was not, journal line `Checkered for <name>, laps=<n>/<max>, endET=<t>/<end>, crossedAfterTime=<counter>` in the `<Score>` stream of the results. No text in the message centre (the winning player triggers an interface event No. 18, not identified).

Consequence: the counter serves only if the leader does not cross again (retirement with more laps, stop); normally the leader crosses first and everybody follows at their next crossing.

### 4.4 Caution at the end of the race (`sub_46A5C0`) [H]

Only when the car that crosses is **in the queue** (status 10), race **not finished** for it, and **no other car has as many laps** (the leader of the queue):
- **`FinishUnderCaution`** (missing: nothing): if its laps are between limit − 3 and limit − 1 and the value is 3 or more, or is 1 or 2 and the extension state is not "already restarted": laps added = laps − limit + **2** (odd value) or **+ 3** (even value), if positive. The state then goes to "extended"; the green of the restart (`sub_488180`, "Green Flag!") sets it to "already restarted"; it goes back to zero at each session. The computation is redone at each crossing of the leader in the queue, so a yellow that lasts pushes the end back at each lap. Journal line `Adding <n> lap(s) to avoid finishing under caution (FinishUnderCaution=<v>)` (`<Score>` stream, **no** message on the screen).
- **`CountCautionLaps`**: **missing or not zero → no lap added** (the laps under yellow count). Present and equal to 0: if `FinishUnderCaution` added nothing at this crossing, **1 lap** is added (journal `Incrementing MaxLaps because CountCautionLaps=0`).
- Effective addition only if the limit is below 0x3FFFFFFF (never for a timed race alone); the lap tables of the cars are enlarged and the strategy of the AIs warned.
- If laps were added at this crossing, "One Lap To Go" is not shown.

### 4.5 "One Lap To Go" (`One Lap To Go Warning`, PLR, default 1, bounds 0–7) [H]

Comment of the game: "Race only: 0=none, 1=message, 2=white flag, 3=both, Race+Qual: add 4. Feature not implemented for timed races or lapped vehicles."
- **Race**: message "One Lap To Go" (message centre, level 3) at the crossing where **the player's car** has laps = limit − 1, if bit 1 is set, and this crossing did not add laps (§4.4). Timed race alone: never (infinite limit).
- **Practice, qualifying, warm-up** (not only the qualifying): at the crossing where the player's car has laps = limit − **2**, if bits 1 **and** 4 are set. With the out lap counted, it is "one flying lap to do".
- Bit 2: white flag icon (`spec_hud` §9, already in the port).

### 4.6 "Time Remaining:" (timed race) [H, identification of the key M]

In a race, phases 5 to 7, when the end is finite: r = rounded to the second (truncation of end − clock + 0.5). If r ≥ 0 and is **60, 300, 600 or 1800**, or is a multiple of **`Race Timer`** (PLR, seconds, 0 = disabled; player 3600; comment "Seconds between displaying time remaining in race other than 1/5/10/30 minutes (zero disables)"): message "Time Remaining: h:mm:ss" (level 3). It is set again at each frame of this second (the identical text resets the 5 s counter). With `Race Timer` > 0, r = 0 also gives "Time Remaining: 0:00:00".

### 4.7 Mid-session [H mechanism, B effect]

Flag set once per session (`sub_483BC0`, `byte_9D4B82`): in a race at the crossing of a car whose laps reach (limit + 1) ÷ 2, or when the clock passes the middle between green and end; outside a race at the end of the time (phase 8). It conditions the carrying of the qualifying and of the race to the season (`spec_championnat` §3.1); the other effect (draws on track tables) is not identified.

---

## 5. Qualifying

- **Lap limit**: `QualifyLaps` (§2), **12** without a key; it counts the out lap and the in lap (N = out + N − 2 flying laps + in). Duration `QualifyDuration`, 60 min. [H]
- **The option is `No AI Control`** (`dword_752D58`, PLR `[ DRIVING AIDS ]`, boolean, **default 1**, comment "AI never has control over car (except autopit)"; decoded at the registration, entry that follows `Stability Control`). It chooses between two behaviours. [H]
- **With `No AI Control` = 0**: at the crossing where the watched car (the player) reaches **N − 1** laps (or crosses after the end of the time), fade in 0.5 s and **return to the monitor 5 s later**; the RACE button is hidden from N − 1 laps; the return is "virtual". [H]
- **With `No AI Control` = 1** (player `xfg`):
  - during lap N (laps = N − 1), at **each split crossing** (1 and 2): "**Enter Pits To Avoid Exceeding Lap Allowance**" (human player only, level 3);
  - at crossing N: the car is finished (status 1), without a message;
  - if it crosses the line again (laps = N + 1 > N): **disqualification**, reason "<laps> Laps" (word "Laps" translated, e.g. "13 Laps"); message to the player "**Disqualified: 13 Laps (-<c> credits)**", c = 2 % of max(player's money, 5000) (`sub_467D60`). The rule holds for the player and the AI (control 0 or 1), but the AI comes in before;
  - the RACE button stays visible beyond the limit (the player can set off again, at the risk of the DQ). [H]
- **Flying lap** (indicator 2) in qualifying with ParcFerme > 0: parc fermé snapshot (fuel according to `ParcFermeFuel`, share of the qualifying elapsed; tyres) (`sub_524390`). [M]
- **Private qualifying**: `PrivateQualifying` of the PLR (0 no, 1 yes, 2 = key `PrivateQualifying` of the rFm/season/GDB: "1", "true", "yes"); in Replay mode, the recorded state. The monitor adds "(PRIVATE)". [H]
- **End by the time**: like practice (§3.3). A car finished by the time that crosses again is disqualified only if its laps exceed the limit. [H]
- Next Session in qualifying first simulates the end of the qualifying (`spec_menus_seance_options` §2.6); the change qualifying → warm-up gives the grid (`spec_reglages` E.1).

---

## 6. Test day and "Hotlap"

### 6.1 Test day [H]

- Game mode 1 (Practice, "TESTING") → session 0 directly (`sub_48BD00`: mode 1 → session 0, mode 2 Quick Race → **session 7**, mode 3 Grand Prix → session 1, mode 5 → 1 or the server's session; championship: `RaceSession`).
- **`Private Test Day`** (PLR, registration default **1**, 0–1; player 1): in mode 1, the field is reduced to the **player alone** (`sub_472580`); with 0, the opponents are drawn as elsewhere (QUICK values copied to PRACT, `spec_reglages` E.0).
- `Autocalibrate AI Mode` (0–3, default 0): "When in a test day with 1 AI, AI will attempt to perfect his driving line, and save his knowledge for future use"; read by the AI (`sub_428B90`, `sub_42B940`, `sub_430FC0`): `spec_petits_systemes` §2 (ported on 16 November 2026, evening).
- Phase 5 from the opening, no limit, no end; pit lights open; pit lane limit = `RacePitKPH` (sessions 0, 6 and 7; practice and qualifying: `NormalPitKPH`; `QualPitKPH` is not read).
- Starting time: `TestDayStart` / `TestDayDay` (§2) then `RaceStartingTime` of the PLR (§7.3); σ = `RaceTimeScale` if it is not −1.
- Monitor: time "-:--:--", neither Finish Session (mode 1) nor Next Session. Results: block `<TestDay>`, `Setting` "Practice", `Laps` 2147483647, `Minutes` 0, suffix `ST` (player's file `…-83ST.xml`).

### 6.2 "Hotlap" [H]

There is no session type or mode "Hotlap" in 1.255 (sessions 0–7, modes 1–6). The word covers only:
- `Record Hotlaps` (PLR): file `<replay> HOT LAP.Vcr` of the player's best lap, from 3 s before to 1.5 s after, message "Saving Hotlap" (`sub_44DBA0`, `spec_replay` §4.1, already in the port);
- `Allow Hotlap Completion` and the delay before a session change (Multiplayer.ini, dedicated server: "1=practice1 … 16=qual, 32=warmup, 63=all"): not applicable in single player.

---

## 7. Time scales

### 7.1 Time Acceleration (`dbl_9D5C54`) [H, `spec_commandes` §11.3]

Command "Time Acceleration" (and Ctrl+T): ×1 ↔ ×30; all the simulated time is multiplied (session clock, physics, AI, so fuel, wear, failures, weather), bounded to 0.5 s per frame; set back to 1 on the network and in replay playback. The monitor adds "*" to the session time when it is not 1. No option of the PLR.

### 7.2 σ, scale of the time of day and of the weather (`flt_9D4B38`) [H code; M identification of `dword_753BD8` = `RaceTimeScale`]

- PLR option per mode `RaceTimeScale` ("RACE TIME SCALE", −1..60; registration default QUICK 5, player 5; comment "-1 = use race distance percentage, 0 - 60 = multiply time by given factor"); labels −1 "Use Race %", 0 "Off" (time frozen), 1 "Normal", n "Xn".
- Value per session (§3.1): test day = `RaceTimeScale` if it is not −1, otherwise 1; practice, qualifying, warm-up = **1**; race = `RaceTimeScale`, and −1 → s (§7.4).
- σ acts only if `TimeScaledWeather` = 1 (default 1); it advances the time of day and the weather (`spec_meteo`). It **accelerates neither the session clock, nor the fuel, nor the wear**.

### 7.3 Starting time (`sub_489470`, `sub_483AC0`) [H]

1. Defaults: 9 h 00 min 00 s, "Wednesday".
2. Keys `<Session>Day` (11 characters at most) and `<Session>Start` ("h:m" or "h:m:s") by the four-level search.
3. Then the option of the PLR: test day and race `RaceStartingTime` (per mode); practice 1 `Practice1StartingTime`; qualifying `QualifyingStartingTime`; warm-up `WarmupStartingTime`; practice 2 to 4: none. Values: 0–1439 = minutes after midnight; **−1** = keep the track's; **−2** = draw at the quarter of an hour between **8:00 and 15:45** (32 + rand % 32 quarters of an hour); **−3** = draw of any quarter of an hour of the day (rand % 96). Draw by the game's `rand`. Player: race 840 (14:00), the other three −1.

### 7.4 Factor s of the failures (`flt_9D4B34`) [H, `spec_annexes_physique` §2.3]

Race only: s = mean of (RaceLaps·120 / RaceTime + 1) / (laps + 1) and of 7350 / (duration in s + 150), according to the terms defined. **RaceLaps, RaceTime and RaceTimeScaled are read there by the four-level search** (RaceTime: 120 without a key). Brianza_JR + NSCRS06: RaceLaps 53 (GDB), RaceTime **240** (DefaultScoring). It multiplies the wear of the brakes and divides the life of the engines with `Failure Rate` 2, and serves as σ when `RaceTimeScale` = −1. Outside a race: 1.

---

## 8. Starting order [H, pointers]

- Initial session according to the mode: §6.1. Grand Prix: sessions not ticked (`Run Practice1..4`, `Run Qualify`, `Run Warmup`) skipped at the next frame, without simulation, going through each transition (`spec_menus_seance_options` §2.6): the change 5 → 6 always takes place.
- **Without qualifying** (Quick Race, Grand Prix without `Run Qualify`, test day): AIs in the order of the draw sorted by `QualifyingAbility` + noise ±0.2, player placed by `Starting Pos` (0 random, 105 "Selected Season") (`spec_reglages` E.1).
- **With qualifying**: practice → classification by car number; qualifying → warm-up: grid = place in qualifying, grid time = best lap (a DQ keeps its old time); warm-up → race: renumbering 1..N (`spec_reglages` E.1).
- **Standing or rolling start, formation**: `Formation Lap` (0 standing, 1 formation + standing, 2 rolling, 3 track, 4 fast rolling), `FormationAndStart`, `Force Formation` (`spec_formation` §3.1). **A single formation lap**, never an adjustable number; the **reconnaissance** laps (`Reconnaissance`, 0–12, default 0) are a distinct phase 1 before the grid (`spec_formation` §3.2).
- **No grid inversion rule** in 1.255 (no key nor string). In multiplayer, the administrator can edit the grid (`/editgrid`, `BatchTemplate`). [H]

---

## 9. Results [H, completes `spec_menus_seance_options` §3]

- Files: `<LogDir>\Results\YYYY_MM_DD_hh_mm_ss-NN<S>.xml` (S = ST, S1–S4, SQ, SW, SR) and `BatchTemplate<S>.ini`, at each end of a session, leaving the track and restart; nothing if the clock ≤ 5 s; rotation `Number Race Results`; a single file per weekend with `Multi-session Results` = 1. All the sessions, test day included.
- **Stream `<Stream>`**: each line is `<Category et="t,1 s">text</Category>`. Categories and texts of the steward:
  - `Score`: each crossing of a trigger (`<name>(<slot>) lap=<n> point=<0|1|2> t=<time> et=<clock>`), the chequered flag ("Checkered for …"), "Adding … lap(s) to avoid finishing under caution (FinishUnderCaution=…)", "Incrementing MaxLaps because CountCautionLaps=0";
  - `Penalty`: "<name> received <type> penalty, <s>s, <n>laps. Result: penalties=<k>, 1st=<type>,<s>s", "<name> finished before serving penalty, added <s> seconds to totalET", "… subtracted 1 lap and adjusted totalET because lapped vehicle within <s> seconds was detected";
  - `Incident`: contacts ("<name>(<n>) reported contact (<g>) with <object>").
- **Arrival with a penalty not served**: total time + (seconds of the penalty + 25) per penalty; one lap removed if a car one lap down crosses within this interval (`spec_penalites.md` §6.3, in §6 "At the line, in a race", `sub_46A5C0`; Corrected on 22 November 2026: this cited a state "At the line" that does not exist).
- `FinishStatus`: "Finished Normally" for any **finished** car, including outside a race (end of the time or lap limit); "DQ" in any session; "DNF" and `DNFReason` in a race.

---

## 10. Keys read (name, where, default when it is missing)

Search "4" = GDB → Season → DefaultScoring → root; "3" = without DefaultScoring. [H unless stated]

| Key | Search | Missing | Effect |
|---|---|---|---|
| `<Session>Duration` (TestDay without effect) | 4 | 60/60/45/45/60/30 min | duration of the sessions 1–6 |
| `<Session>Laps` | 4 | qualifying 12, others unlimited | lap limit 1–6 |
| `RaceLaps` | 4 | 5 (E.2); s: term missing | reference of criterion 0, factor s |
| `RaceTime` / `RaceTimeScaled` | 4 | 120 min | the same (Scaled replaces) |
| `<Session>Start` / `<Session>Day` | 4 | 9:00:00 / Wednesday | starting time and day |
| `TimedRaceNonLeaderLaps` | 4 | **2** | §4.3 |
| `FinishUnderCaution` | 4 | no addition | §4.4 |
| `CountCautionLaps` | 4 | **like 1: no addition** | §4.4 |
| `PrivateQualifying` | 4 | not private | if PLR = 2 |
| `FormationAndStart` | 4 | 0 (ignored if > 2) | if `Formation Lap` = 3 |
| `StandingStartLoc` / `FormationStandingStartloc` / `RollingStartLoc` | 4 | 0 | only one, according to the type |
| `FormationSpeedKPH` | 4 | 80 km/h | formation |
| `RacePitKPH` (sessions 0, 6, 7) / `NormalPitKPH` (1–5) | 4 | 80 km/h | pit lane |
| `GarageDepth` | 4 | 0 | garage |
| `ClosePits` / `PitsClosedLaps` | 4 | 0 / 1 | yellow |
| `MinimumYellowLaps` / `RandomYellowLaps` / `LeadYellowLaps` / `DoubleFileRestarts` | 4 | 2 / 1 / 2 / 0 | yellow (`spec_drapeaux`) |
| `LuckyDog` (if PLR < 0) / `LuckyDogLapsLeft` | 4 | 0 / 10 | yellow |
| `LocalYellowsRoad` / `LocalYellowsOval` | 4 | 1 | local yellows |
| `SafetyCarRoadMult` / `SafetyCarOvalMult` | 4 | ×1 | threshold of the yellow |
| `SpinRoadSeverity` / `SpinOvalSeverity` | 4 | 0 | severity |
| `FreezeOrder` | 4 | 0 | frozen order |
| `ParcFerme` (if PLR = 3) | 4 | 0, bounded 0..2 | parc fermé |
| `ParcFermeFuel` / `ParcFermeTires` / `ParcFermeSetup` | 4 | not noted (B) | parc fermé |
| `BlueFlags` (if PLR = 7) | 4 | **3**, bounded 0..6 | blue flag |
| `FreeSettings` (if PLR = −1) | 4 | **11** (also if > 255) | free settings |
| `AdditivePenalties` | 4 | 0 | penalties |
| `LapsToServePenalty` | 4 | 3 | penalties |
| `PitSpeedingAllowance` | 4 | 4.0 | speed in the lane |
| `ClosedPitPenalty` | 4 | **1 (drive-through)**; outside 0..2: nothing | closed lane |
| `PassingBeforeLineRoad` / `…Oval` | 4 | 0 (M) | passing before the line |
| `Trackside1First` | 4 | 0 (M) | camera |
| `NumStartingLights` | 3 | 5, bounded 1..6 | lights |
| `PitOrderByQualifying` | 3 | no | pits |
| `TrackType` / `HeadlightsRequired` | GDB | road / yes | oval if (super)speedway or short track |

PLR (single values or per mode) read for the sessions: `Run Practice1..4`, `Run Qualify`, `Run Warmup`, `Race Finish Criteria`, `Race Laps`, `Race Time`, `Race Length`, `RaceTimeScale`, `TimeScaledWeather`, `RaceStartingTime`, `Practice1StartingTime`, `QualifyingStartingTime`, `WarmupStartingTime`, `Private Test Day` (1), `Starting Pos` (0), `No AI Control` (1), `One Lap To Go Warning` (1), `Race Timer` (M), `Formation Lap`, `Force Formation`, `Reconnaissance`, `PrivateQualifying`, `ParcFerme`, `BlueFlags`, `FreeSettings`, `Multi-session Results`, `Number Race Results`.

---

## 11. Game / port / gap

(Corrected on 22 November 2026: the port before 16 November 2026, its line numbers included; most gaps were closed that day, §14 and the note of §0.)

| # | Game | Port (file:line) | Gap |
|---|---|---|---|
| 1 | Test day: phase 5 from 0 s, pits open, no message | `race.c:3947-3958` green at 30 s; `race.c:1883-1885` "Green flag"; `race.c:3960-3963` pit exit closed 30 s | green delayed, invented message |
| 2 | Practice/qualifying/warm-up: green at 30 s and end without a message | `race.c:1884` "Green flag", `race.c:3954` "Checkered flag" | invented messages |
| 3 | Durations/laps: 4 levels, defaults 60/60/45/45/60/30, qualifying 12 | `race.c:596-619`, `rfm.c:353-365` (root then GDB only), `rfm->qualify_laps` never read | DefaultScoring and Season ignored (NSCRS06: 4 laps → 12) |
| 4 | Rules: 4 levels | `race.c:1689-1693` (GDB then DefaultScoring) | Season and root missing |
| 5 | Out lap counted outside a race | `race.c:4143-4154` (`g_lap` without the out lap) | limits offset by one lap |
| 6 | Qualifying, No AI Control 1: message at the splits of lap N, finished at N, DQ "N+1 Laps"; No AI Control 0: monitor at N − 1 | `race.c:4181-4182` "Lap allowance reached" at `g_lap` ≥ N; `race.c:6397` RACE hidden at N − 1 whatever No AI Control | message, DQ, return to the monitor missing |
| 7 | The end of a car does not close the session | `race.c:1821` `take_flag` sets `g_over`; `race.c:3992`, `ai.c:2949-2952` | the AIs come in and the pit exit closes when the player reaches its limit |
| 8 | Timed race: chequered flag to the leader, otherwise at the 2nd crossing (`TimedRaceNonLeaderLaps`) | `race.c:4176-4180`, `ai.c:2732-2739` | any crossing after the end takes the chequered flag |
| 9 | `CountCautionLaps` missing → no lap added | `race.c:2161` (default 0 → adds) | default inverted |
| 10 | `FinishUnderCaution`: at the crossing of the leader in the queue, laps ∈ [lim−3, lim−1], + (laps − lim + 2 or 3), once (1, 2) until the green of the restart; journal only | `race.c:2171-2187` (at the start of the yellow, another law, message on the screen) | law and message |
| 11 | `ClosedPitPenalty` missing → 1 | `race.c:2412` (2) | default |
| 12 | "One Lap To Go": race lim − 1; sessions 1–6 lim − 2 (bits 1+4), laps with the out lap | `race.c:4166-4167` (qualifying only, `g_lap` without the out lap) | practice/warm-up missing, qualifying offset |
| 13 | "Time Remaining: h:mm:ss", `Race Timer` | missing (no occurrence) | to do |
| 14 | `Private Test Day` 1 → player alone | `apps.c:1731-1746`, `main.c:2850` (QUICK Opponents) | opponents present |
| 15 | σ test day = `RaceTimeScale` | `race.c:3331-3334` (race only) | test day at 1 |
| 16 | Time: test day `RaceStartingTime`; −2/−3 drawn | `race.c:3305-3319` (no PLR key for 0, −2/−3 ignored) | to complete |
| 17 | s: RaceLaps/RaceTime in 4 levels | `race.c:3278-3292` (GDB only, RaceTime 120) | NSCRS06: s ≈ ×2 in the port |
| 18 | Race laps and time at 0 → never-ending race | `race.c:3591` (fallback on the track's laps or 5) | invented fallback (harmless) |
| 19 | `No AI Control` missing → 1 | `race.c:1847` (default 0) | default |
| 20 | AIs without qualifying sorted by `QualifyingAbility` + noise | no occurrence in `game` | raw draw order |
| 21 | Results stream: Score + chequered flag, FUC, CCL, Penalty, Incident | `results.c:276-309` (crossings only) | lines missing |
| 22 | "Finished Normally" outside a race | `race.c:6142-6148` (status 0 except AI retirement; player never) | status |
| 23 | Monitor (time, "*", formats) | `race.c:5770-5811` | conforming |
| 24 | Pit lane: `RacePitKPH` in 0, 6, 7 | `race.c:2550-2551` | conforming |
| 25 | Finish Session, Next Session, qualifying grid | `race.c:6210-6338`, `race.c:6168-6180`, `race.c:6418-6423` | conforming to `spec_menus_seance_options` |
| 26 | White/chequered icons | `hud.c:1238-1246` | conforming |

---

## 12. Porting plan (without code)

1. **Search of the rules** (`race.c`, `rfm.c`): a single four-level reading function (GDB, Season block of the current season, DefaultScoring, root) and a three-level one (without DefaultScoring). `rfm.c` must keep, for the root and for each Season block, all the numeric and textual keys as it does for DefaultScoring. `build_sessions`, `failure_scale`, `track_reference`, `session_start_time` and `scoring` go through it.
2. **Durations and laps**: `<Session>Duration` and `<Session>Laps` by the four-level search, defaults of §3.1; remove the fallback of §11 No. 18 (or keep it as an explicitly documented safeguard).
3. **Counting of the laps outside a race**: count the out lap (the first crossing after the exit from the garage), like the game and as the results file already does; then realign the qualifying limit, "One Lap To Go" (race lim − 1; sessions 1–6 lim − 2 with bits 1 and 4) and the RACE button.
4. **End of a car ≠ end of the session**: separate the state "session finished" (phase 8: time elapsed, first chequered flag in a race) from the state "player finished"; `take_flag` no longer touches the session; the AIs come in only at phase 8 or at their own end.
5. **Qualifying**: according to `No AI Control` (default 1): message "Enter Pits To Avoid Exceeding Lap Allowance" at the two splits of lap N, end at N, disqualification "<n> Laps" at N + 1 with the message "Disqualified: … (-c credits)" and the credit penalty (2 % of max(money, 5000)); with 0, return to the monitor 5 s after crossing N − 1 (fade 0.5 s) and RACE hidden.
6. **Chequered flag of a timed race**: rule of the leader and counter `TimedRaceNonLeaderLaps` (default 2), for the player and for the AI (`ai.c`), phase 8 staying open from the first chequered flag; line "Checkered for …" in the stream.
7. **Final caution**: `CountCautionLaps` missing = nothing; `FinishUnderCaution` at the crossing of the leader in the queue (window lim − 3..lim − 1, +2 odd / +3 even, extended/restarted state reset at each session, raised at the green of the restart); texts in the results stream only. `ClosedPitPenalty` missing = 1.
8. **Test day**: immediate green, pit exit open, no message; `Private Test Day` = 1 → no opponent; σ = `RaceTimeScale` (≠ −1); time `RaceStartingTime`; draws −2 and −3 through `gamerand.h` for all the sessions.
9. **Messages**: remove "Green flag" (except restart and rolling start), "Checkered flag", "Session complete", "Lap allowance reached"; add "Time Remaining: h:mm:ss" (60, 300, 600, 1800 s and multiples of `Race Timer`, default to be noted); key `Race Timer` in `settings.c`.
10. **Defaults of the PLR**: `No AI Control` 1 when the key is missing.
11. **Grid without qualifying**: sorting of the AIs by `QualifyingAbility` + noise ±0.2 (shared random table), `Starting Pos` 105.
12. **Results**: full `Score`/`Penalty`/`Incident` stream (§9); `FinishStatus` "Finished Normally" for any car finished outside a race.
13. Tests at Brianza_JR to plan: Grand Prix NSCRS06 qualifying → limit shown "n/4", message at the 4th lap, DQ at the 5th crossing; timed race of 5 min → chequered flag of the leader then of the others at their next crossing, "Time Remaining: 0:01:00"; test day → alone on the track, immediate green.

---

## 13. Uncertainties

1. **`Race Timer` = `dword_753128`**: identified by the comment of the key and the values 60/300/600/1800 of the code; the address of the entry was not decoded. Registration default 3600, bounds 0 to 2,147,483,647 (pushes of the registration of the key, read again on 16 November). [H]
2. **`dword_753BD8` = CURNT `RaceTimeScale`**, `dword_753ADC` = CURNT `RaceStartingTime`, `dword_753A70/753AB8/753A94` = `Practice1/Qualifying/WarmupStartingTime`: deduced from the use and from the neighbouring specs, entries not decoded. [M]
3. **Season block outside a championship**: `sub_5BE730` looks for the current season by its name; outside a championship the current season can be empty (no block). Not followed. [M]
4. **Race without RaceLaps anywhere**: the "laps" term of s starts from a value not initialised (NaN); result not computed. [B]
5. **Effect of `sub_483BC0`** (mid-session) on track tables: not identified. [B]
6. **Event No. 18** (`sub_519450`) of the winner: not identified (not the chequered flag icon). [B]
7. **`ParcFermeFuel/Tires/Setup`**: defaults not noted (read elsewhere, `sub_57F6F0`, `sub_5BAC30`, `sub_5BC880`). [B]
8. **`PassingBeforeLine…`, `Trackside1First`**: default 0 assumed (readers not read again here). [M]
9. **Message of "Time Remaining"** during a whole second: set again at each frame; the resulting display duration (≈ 6 s) is deduced from the message centre. [M]
10. **"Lap open" indicator at 1 outside a race**: read in `sub_46A390` (setting up); its reset to 1 when the player comes back to the garage then sets off again was not followed (does the next out lap count?). The two crossings of the file `…S1.xml` are compatible with a single stint. [M]
11. **Condition of the interface `dword_9C8144` = 5** in the test of the active rules (`sub_469EA0`): does it also hold when the player is in the car? The use (laps counted while driving) says yes. [M]


## 14. Ported (16 November 2026, branch worktree-agent-a5727481f9fc052b1 of rfvita)

Points 1 to 10 and 12 of §12 ported (`rfm.c` `rfm_rule` and `rfm_session_start`; `race.c` sessions, `finish_lap`, `pit_exit_open`, `time_remaining`; `ai.c` timed chequered flag, out lap, `ai_session_done`; `apps.c` Private Test Day). Not ported: point 11 (grid without qualifying by `QualifyingAbility`: follows the draw of the opponents, work item of `spec_carriere.md` §4), `Incident` stream (`spec_penalites.md` §11), reconnaissance laps, fade of 0.5 s before the return to the monitor.
## 15. Third pass (16 November 2026, copy `p2_3`)

### 15.1 `Qualify Laptime` and `Race Laptime`: read by nothing [H]

The two keys of the GDBs have only a name pointer in the data (`off_735FDC`, `off_735FE0`, next to `off_735FE4` "Qualifying" and `off_735FE8` "QualifyingAbility"): no instruction of the exe reads these two pointers (neither their address, nor that of the table), and the strings have no other reference. The base of the simulated times is elsewhere (§15.2). Nothing to port.

### 15.2 Simulated sessions (Finish Session, Next Session in qualifying, LEAVE TRACK) [H unless stated]

- `sub_4C0F30` puts each AI car back in the garage, then calls `sub_471630` as long as it returns true; outside a race the clock ends at the end + 1 s; phase 8.
- Setting up (`sub_470760`, once): simulated clock = session clock; time limit = end − start of the session, **compared as it is with the clock**; lap limit = that of the session (2³¹ − 1 without); the accidents always possible; the failures according to `Failure Rate` (1: factor 1, in a race 1/s; 2: factor 1; 0 and 3: none); step of **45 s**. For each AI still racing: its base lap = **1.05 × the lap time of its speed profile** (`sub_428730`: `sub_41F0F0` on its vehicle, the largest cumulated time of the loop, `flt_74B658`, once per vehicle); time on the current lap 0 (a lap begun is started again).
- At each step (`sub_471630`): stop if the time limit is below the clock; in a race, "end" if a car has already finished. The simulated clock advances by 45 s, then each AI (not the player) that has fewer laps than the limit — outside a race also laps + 2 below the limit, and, outside qualifying, laps that do not exceed the lap of its planned stop (`sub_422C30`) — and is neither finished, nor retired, nor disqualified, adds 45 s to its time. Its lap time is drawn when it has none (`sub_46CA10`): x = (rand % 40) × 0.01 − 0.01 + 1 − `Speed` (kept talent, 0..1), bounded to [0; 1]; p = x^1.334; r = min((rand % 50) × 0.01 + 0.5; 1); lap = b + 0.25 b r p − 0.25. When its time exceeds the lap: possible retirement (`sub_470650`, race only: wheel lost → accident, mechanical state 2 → failure, `Failure Rate` 3 → nothing, otherwise accident if u ≤ `Crash` × 0.01 / limit, then failure if u ≤ (1 − 0.01 `CompletedLaps`) / limit × factor; u the shared table; cause of the failure by one more u: < 0.3 engine, < 0.45 gearbox, < 0.6 clutch, < 0.75 suspension, < 0.89 brakes, < 0.91 (7), < 0.93 electronics, < 0.96 fuel, otherwise 0); otherwise the lap counts (1 in a race, **3** outside a race), with its time, the best, the rest carried over; at the lap limit, or in a race after an arrival, the car finishes (and in a race the loop stops after this step). The session clock also advances by 45 s.
- End (`sub_46CC50`): each car that has a drawn lap finishes it (one lap, its time up to the clock), then any car still in status 0, **player included**, is finished; mid-session set.
- `ParcFerme`, fuel, wear: not touched by the simulation.

### 15.3 Grid without qualifying [H]

The port's draw of the opponents (`opponents.c`, merged) already sorts by `QualifyingAbility` + noise (§12 point 11 done). There remained `Starting Pos` = 105 "Selected Season" (`spec_reglages` E.1), ported (`apps.c` `apps_season_grid`).

### 15.4 Port

`race.c` `race_finish_session` follows §15.2 (`sim_lap_time`, `sim_retire`, `sim_reason`); `ai.c` gives the talent `Speed`, the base 1.05 × the lap of the profile and the lap of the planned stop (`AiSim`). A race left before the green: the game does not yet have an end time (its loop would stop only at the flag); the port then counts the time of the race from the simulation. Measured effect: the grid of a simulated qualifying changes (Brianza_JR, OWChallenge06: 4 simulated laps from 52.3 to 56 s per car, 12 laps counted).

## 16. Phases of the session and car given to the AI in the garage (18 November 2026, copy `p2_3`)

The phase of the session (`dword_9C8150`, set by `sub_464AE0`) decides the state that the AI takes at its reset (`sub_427E40`) [H]: 0, 2 and 4 → waiting (0); 1 and 3 → formation (17 rolling start, 25 formation then standing start, nothing with a standing start); 5, 7 and 8 → race (6); 6 → caution queue (21). Outside a race the session goes from 0 to 5 at its start time (30 s after the opening in the port) and to 8 at its end time; the test day is in 5 from the opening; the race goes through 0 (reconnaissance: 0 then 1), 2 (presentation), 3 (formation) or 4 (lights), then 5.

Consequences for the player's car given to the AI in its garage (`spec_controle_ia` §13): before the green of practice, qualifying or warm-up it waits and goes out at the green, with the exit light; after the green or on the test day it goes out at once; during the reconnaissance (standing start) it waits until the procedure, which puts it on its cell; at the start it waits for the green of the race, throttle blips included. Each phase change 0, 2, 3 and 4 places all the cars and redoes their AI (state 0), without changing their type.

The exit light (§ "Exit light" of `spec_drapeaux_joueur` §3.13): outside a race red in 0 and in 8, green in 5; in a race red until 2.5 + 0.4 N s after the green with a car on a flying start (or all in the lane), open during the `Recon Pit Open` seconds of phase 1. Checked in the port's journal (line `aitoggle: bot … phase= exit=`): Brianza_JR, practice: phase 0 and `exit=red` until 30 s, then phase 5 and `exit=green`; reconnaissance (word `recon`, opening 30 s, closing 30 s): phase 0 red, phase 1 green from 30 to 60 s then red, procedure at 90 s, phase 2, 4, green of the race at 100 s, exit light green at 120 s.

## 17. End of a session outside a race: the AIs on the track (18 November 2026, copy `p2_3`; detail in `spec_stands` §10)

Completes §3.4 ("The AIs come back to the pit") [H]:

- **Each crossing of the line**, counted or not (out lap from the garage included), arms the AI's decision 2 s later (`sub_482790` → `sub_4292C0` event 1). In phase 8, this decision is a pit request (`sub_4316E0` → `sub_4277C0`).
- An AI on the track at the end time therefore finishes its lap (the crossing finishes it, status 1, `sub_46A350`), requests the pits 2 s later, does the rest of its lap at its pace, enters the lane (`XPITIN`), stops at its stall (0 s if its stint has the flag 8, otherwise a normal service), then is put in its garage and stays there. After the crossing that finished it, its crossings are no longer handled (no lap, no `Score` line), except in qualifying.
- With a lap limit (qualifying, `<Session>Laps`), an AI that reaches it is finished and comes in in the same way (status 1 → request, `sub_4314E0`), and the second qualifying outing comes in by itself at lap L − 1 (record N = L).
- Why AIs are on the track at the end: the last planned stop of practice fills the tank (record N = the lap limit, 0x7FFFFFFF without a limit); the last outing lasts until the fuel rule (`spec_stands` §10.1).
- The AIs in the garage at the end stay there when their session is over for them (state 0: finished at a crossing, relays used, a qualifying's laps done); nothing in the phase 8 holds the others: a car in its 180 s wait with relays left goes out once, finishes at its first crossing and is back for good after one lap (read again on 22 November 2026, `spec_stands` §12.5; the user's observation of 18 November, `spec_stands` §9, and the test of `spec_stands` §12.3).
- In a race, the car that takes the chequered flag likewise does the rest of its lap up to its stall (0 s), then its garage (`spec_stands` §10.6).

Measured in the port (PC, Brianza_JR, practice 1 of 60 min, 12 AIs, word `log`): before, no AI on the track at the end (last outing of 2 laps with 4 L); after, the 12 are on the track at 3,630 s (final outings with 70 L), finish their lap, request the pits 2 s after their crossing, are served at their stall (6 to 10 s) and are in the garage at 3,752 s, for good.
