# Clean-room specification: penalties, track cutting, wrong way, blue flag, false start, pit lane, disqualifications and fines (rFactor 1.255)

Source: `rFactor.exe` 1.255, private copy `p2_3/rf.i64`, read for the behaviour only (16 November 2026, resuming the state of 15 November). The `sub_XXXXXX`, `dword_XXXXXX` and `+0xNNN` are landmarks for checking, not a code plan. No code of the exe is reproduced here.

Neighbouring documents, not repeated: `spec_drapeaux_joueur.md` (queue rules of the player, Stay Behind, pit lights §3.13), `spec_seances.md` (end of a session, chequered flag, `TimedRaceNonLeaderLaps`, `CountCautionLaps`, `FinishUnderCaution`, qualifying and `No AI Control`), `spec_phares.md` §4 (headlights steward), `spec_classement.md` (distances, sectors, "lap open" indicator), `spec_speed.md` §3.2 (speed profile of the waypoints), `spec_drapeaux.md` §3.8 (the AI has no automatic penalty).

Certainty: **[H]** read directly and cross-checked; **[M]** read, a part deduced; **[B]** assumed.

---

## 0. What to remember

1. **A penalty is an entry of a list of 6 at most** in the score record: type (0 stop-and-go, 1 drive-through, 2 "longest line"), laps remaining to serve it, seconds. It arrives with `LapsToServePenalty` laps (key missing: 3). With `AdditivePenalties` non-zero, or from 6 entries on, the new one **merges into the first**. [H]
2. **Texts**: "Stop/Go Penalty: <reason>", "Drive-Thru Penalty: <reason>", "Longest Line Penalty: <reason>"; "Warning: <reason>"; "Disqualified: <reason> (-<N> credits)" with N = 2 % of max(career money; 5,000); "Fined <N> Credits: <reason>". Nothing is given to a car whose finish status is not 0. [H]
3. **In a race, at each crossing of the line outside the queue**, each penalty loses a lap. At 1 lap remaining outside the lane: "Warning: One Lap To Serve Stop/Go Penalty" (or Drive-Thru). At 0 laps, or at 1 lap without being in the lane at the crossing: **disqualification "Ignored Stop/Go Penalty"** (whatever the type). [H]
4. **At the finish with penalties not served**, the total time receives **seconds + 25** per penalty; if a car one lap down passed in that interval, the car loses **one lap** more. [H for the +25; M for the test of the backmarker]
5. **Track cutting**: an excursion beyond "road + `cut`" of the AIW by more than 2.5 m, closed within 1 m, receives a score (slide, places gained, time gained). Above 1.75: warning "Warning: Cut Track", then **stop-and-go of 10 s** in a race at the third cut or above 2.75; the flying lap is invalidated ("Lap Will Not Count" outside a race). [H]
6. **Wrong way**: accumulated distance driven backwards; "Wrong Way" at 10 m; **disqualification "Wrong Way"** beyond 96 m. [H]
7. **Blue flag**: in the green phase of **any session** (not only race and qualifying), with a hysteresis per car; outside a race it aims only at the player outside a flying lap, ahead of a car on a flying lap. Warning "Blue Flag Warning: Move over soon or be penalized" at 18 s, drive-through "Ignored Blue Flags" at 30 s, in a race only. [H]
8. **False start**: "False Start" drive-through (≤ 7.5 m), stop-and-go 10 s (≤ 15 m), disqualification beyond; the position test has no rear bound. [H]
9. **Pit lane**: speeding judged at the exit of the limited zone ("Speeding In Pitlane": drive-through, stop-and-go 10 s, or a fine of 100 + 50·k credits outside a race); drive-through served by crossing the lane without stopping if one entered it under green; stop-and-go served at the stop (duration = seconds of the penalty) if one entered it under green; "Pitted On Closed Pitlane" at the end of a stop made in a closed lane, of type `ClosedPitPenalty` (missing: 1), 0 s. [H]
10. **The AI is never penalised automatically** (`spec_drapeaux.md` §3.8), except the exit from the pits at the red light (`spec_drapeaux_joueur.md` §3.13); all the rest of this note concerns only the player's car.

---

## 1. Landmarks

- Score record (`spec_drapeaux_joueur.md` §1.2): +0x0C laps, +0x10 timing sector, +0x34 place, +0x38 finish status, +0x40 passes through the lane, **+0x44 number of penalties, +0x48 entries** (8 bytes: type on 32 bits, laps remaining on 16, seconds on 16; 6 entries up to +0x78), +0x78 "lap open" indicator, +0x9C total time, +0xC4 total of the fines, +0xDC/+0xDD "already in the queue at the previous crossing" / "in the limited zone", +0xE0 accumulated speeding, +0xE4 accumulated wrong way, +0xE8 headlights timer, +0xEE cut in progress, +0xF0 to +0x108 state of the cut, +0x138 car of the blue, +0x13C timer of the blue, +0x140 to +0x14C hysteresis bits of the blue (104 cars), +0x14D blue shown.
- Functions: addition `sub_467600`, service `sub_467980`, setting and message `sub_4673F0`, warning `sub_467320`, disqualification `sub_467D60`, fine `sub_467030`, serving of a type `sub_4678E0`, number of drive-throughs `sub_4B5DE0`, names of the types `sub_466F10`; steward of the player `sub_46B7D0` (40 Hz); speeding `sub_46A250`; finish `sub_46A350`; line `sub_46A5C0`; false start and lining up `sub_469F00`; entry into and exit from the lane `sub_560290`, `sub_560490`; stop `sub_560670`, end of a stop `sub_563220`; stop-and-go line of the pit menu `sub_55E700`; pits open `sub_55E1C0`; flying lap invalidated at the pit entry `sub_467F20`.
- Globals: current `Flag Rules` `dword_7536D4`; session type `*dword_9C814C` (0 test day, 1–4 practice, 5 qualifying, 6 warm-up, 7 race); phase `dword_9C8150`; state of the yellow `dword_9D4C54`; limit of the lane in m/s `flt_9D4B6C`; effective Blue Flags `dword_9D4B50`; private qualifying `byte_9D4B59`; length of the lap `flt_74B64C`; reference time of the lap `flt_74B658` (AIW +0x1B8); career money `dword_7569B0`.

## 2. The list of penalties

### 2.1 Setting (`sub_4673F0`: reason, type, seconds, laps removed) [H]

1. Nothing if the driver's finish status is not 0.
2. For the local player: message of level 3 "<prefix> <reason>", the prefix being "Stop/Go Penalty:" (type 0), "Drive-Thru Penalty:" (1) or "Longest Line Penalty:" (2).
3. A penalty event carries the type (2 bits), the seconds (6 bits, so 63 at most) and, if there are any, the laps removed (16 bits). It is handled by the addition (§2.2).

### 2.2 Addition (`sub_467600`) [H]

1. The **laps removed** are subtracted from the laps of the record.
2. **Merging** if the list is not empty and `AdditivePenalties` is present and non-zero (key missing: 0), or if the list already has 6 entries. The new penalty then modifies the **first** entry, whose laps remaining do not change:

   | New | First entry | Result |
   |---|---|---|
   | stop-and-go, s seconds | stop-and-go | seconds + max(s; 10) |
   | stop-and-go | drive-through or longest line | becomes a stop-and-go of **s** seconds (exactly s) |
   | drive-through or longest line | drive-through or longest line | seconds + max(s; 10), type unchanged |
   | drive-through or longest line | stop-and-go | becomes the **new type**, seconds = max(s; 10) |

3. **Otherwise**, the penalty is added at the end of the list with `LapsToServePenalty` laps (key missing: 3; the value is read as an integer, without a bound), its type and its seconds.
4. Journal (stream "Penalty" of the results): "<driver> received <type> penalty, <s>s, <laps>laps. Result: penalties=<n>, 1st=<type of the 1st>,<seconds of the 1st>s". The type names are "Stop/Go", "Drive Thru", "Longest Line" ("None" without an entry).
5. The STOP/GO line of the pit menu (`sub_55E700`) becomes "available, Yes" as soon as one entry of the list is a stop-and-go, "N/A" otherwise (same rule after a service).

### 2.3 Service (`sub_467980`, on the event sent by `sub_4678E0`) [H]

- The **first entry of the type served** is removed; the following ones move up. Without an entry of that type, nothing.
- Journal: "<driver> served 1st <type> penalty, result: penalties=<n>, 1st=<type>,<s>s". No message on the screen in single player (the messages "penalty assigned/removed by live steward" come only from a human steward on the network).
- The STOP/GO line is recomputed as in §2.2.

### 2.4 Disqualification (`sub_467D60`) [H]

Finish status = 3 (nothing if it already is). For the local player: "Disqualified: <reason> (-<N> credits)", N = rounding of 0.02 × max(career money; 5,000), formatted by the game (thousands separators). The car is removed from its yellow queue; a result event is emitted. The amount is only displayed here [M: the deduction from the career was not followed].

### 2.5 Fine (`sub_467030`) [H]

Only if the finish status is 0 and for the local player: N = rounding of the amount; if N > 0, message "Fined <N> Credits: <reason>" ([M] on the exact place of "Credits:") and N is added to the total of the fines of the record.

### 2.6 All the sources of penalties (player) [H]

| Reason (text of the exe) | Where | Type | Seconds | Condition |
|---|---|---|---|---|
| Cut Track | §3.2 | 0 | 10 | race, 3rd cut or score > 2.75 |
| Ignored Blue Flags | §3.4 | 1 | 0 | race, 30 s of blue |
| False Start | §4 | 1 / 0 | 0 / 10 | ≤ 7.5 m / ≤ 15 m |
| Speeding In Pitlane | §5.3 | 1 / 0 | 0 / 10 | race, k ≤ 0 / k ≥ 1 |
| Pitted On Closed Pitlane | §5.4 | `ClosedPitPenalty` | 0 | stop made in a closed lane |
| Accelerated Too Early, Driving Too Slow, Illegally Passed Before …, Lapped Field Under Yellow | `spec_drapeaux_joueur.md` §3.10 | 1 / 0 | 0 / 10 | queue rules |

Disqualifications: Wrong Way (§3.3), False Start (§4), Ignored Stop/Go Penalty (§6.1), Exiting / Entering Pits Under Red (`spec_drapeaux_joueur.md` §3.13), Driving In Dark Without Headlights (`spec_phares.md` §4), Lapped Field Multiple Times (`spec_drapeaux_joueur.md` §3.7), "<N> Laps" in qualifying (`spec_seances.md` §5). Fines: Speeding In Pitlane and Exiting / Entering Pits Under Red outside a race.

## 3. The steward of the player (`sub_46B7D0`, 40 Hz, dt = 0.025 s)

It runs only for the player's car driven by a human (`spec_drapeaux.md` §0). Order: speed in the lane, track cutting, wrong way, blue flag, headlights, queue rules.

### 3.1 Speed in the lane [H]

While the car is in the limited zone of the pit lane: at the entry, the accumulation restarts from 0; at each step, if |v| (3D) exceeds the limit, the accumulation receives (|v| − limit)^1.5 · dt. At the exit of the zone, and at the car's chequered flag, the accumulation is judged (§5.3).

### 3.2 Track cutting [H]

**Measurement.** e = (position − `wp_pos`)·`wp_perp` at the car's current racing-line point. The excess is x = e − C_r if e ≥ 0, otherwise −e − C_l, with **C_l = left `wp_width` + 3rd value of `wp_dwidth`** and **C_r = right `wp_width` + 4th value of `wp_dwidth`** (fields +0xA8 and +0xAC computed by `sub_4327A0`; the comments of the AIW files say "cut left, cut right"). A missing `wp_dwidth` value is 0.

**When it counts.** The common test (`sub_469EA0` at level 1): `Flag Rules` ≥ 1, game in session, phase 3, 5, 6 or 8, and finish status neither 1 nor 3 — except in qualifying, where a car that has finished (1) is still judged. At queue status 10, or if the test fails, a cut in progress is abandoned.

**Start**: x > 2.5 m. The laps, the place, the branch of the point (0 = the loop), the reference time T₀ at the position (§3.2.1), a duration D = 0 and a minimum m = cos(heading, velocity) (`sub_5957D0`: normalised dot product between the velocity and the forward axis; 0 when stopped) are kept.

**During**: m = min(m; cos(heading, velocity)); D += dt.

**End**: x < 1 m.
1. g = 0; in a race, if the current place is better than the kept place, g = 0.725 × (places gained).
2. If the cut started and ended on the loop (branch 0 at both ends): Δ = T(now) − T₀ + (laps − kept laps) × T_lap, with T_lap the reference time of the lap. Then g += 0.375 × max(0; Δ/D − 0.9) + 0.675 × (Δ − D). Δ − D is the time gained over the reference.
3. Score S = (direction of the point · v̂) − 1 + g + m, with v̂ the normalised velocity (direction of the point: +0xF0, towards the next one).
4. If S > 1.75 and `Flag Rules` ≥ 1:
   - in a race, if the cut counter is already **2 or more**, or if S > 2.75: stop-and-go of **10 s** "Cut Track";
   - otherwise "Warning: Cut Track";
   - the cut counter increases by 1 (it is reset to 0 only with the record, at the reset of the session);
   - if the "lap open" indicator is not 0, it becomes 1 (the lap no longer counts for the time) and, **outside a race**, "Lap Will Not Count" (level 3) is displayed.

#### 3.2.1 Reference time (`sub_595B50`, field +0xD8 of the waypoints) [H]

- The speed profile of the waypoints (`spec_speed.md` §3.2, `sub_41F0F0`) is that of the last vehicle computed: the player's, in reference mode, each time he takes the wheel. +0xD8 is the **time accumulated since the start of the branch**: t(i) = t(previous) + 3D distance / mean of the speeds +0xD4 of the two points; a point whose lap distance is smaller than that of its previous one (crossing of the line) restarts from distance/mean speed. T_lap (AIW +0x1B8, `flt_74B658`) is the largest time of branch 0.
- At the car's position: W is its current point (the nearest, redone when it has moved more than 0.25 m), P and N the previous and the next. According to the car's timing sector: in sector 0, the points of AIW sector 2 take t − T_lap; in sector 2, the points of AIW sector 0 take t + T_lap. Then, with û the direction from P to N, a = (W − P)·û, b = (car − P)·û and ℓ = |N − P|: b ≤ 0 gives t(P); b < a gives t(P) + (t(W) − t(P))·b/a; b ≥ ℓ gives t(N); otherwise t(W) + (t(N) − t(W))·(b − a)/(ℓ − a).

### 3.3 Wrong way [H]

At each step, s = v·(N − W) with N the next point. If s ≥ 0, the accumulation is reset to 0. Otherwise it receives −s/|N − W| · dt (the distance driven backwards). On passing 10 m: "Wrong Way" (level 3). Beyond **96 m**, with `Flag Rules` ≥ 1: **disqualification "Wrong Way"**, except in a race for a car that has finished (status 1) whose point is not in AIW sector 2.

### 3.4 Blue flag [H]

**Conditions** (otherwise timer, bits and indicator reset to 0): car outside the lane, **phase 5** (never under yellow nor before the green), cut excess x < 8 m, |v| > 1 m/s, not in private qualifying, effective `Blue Flags` n ≥ 1. All the sessions are concerned.

**Thresholds**: radius R = 100 m (105 if the blue was shown at the previous step); τ = 0.5 s if n = 1, otherwise 0.1 + 0.2·(n − 1); τ doubled in qualifying; + 0.18 s if the blue was shown.

**For each other car** of the session:
1. **Horizontal** distance (x, z) ≥ R: nothing (its bits do not change).
2. Gap d = (r_player − length of the player's car) − r_other, r being the raw lap distance, r_other reduced by L if it is larger than the player's; the length is the front-rear extent of the car's box (+0xB28 − +0xB1C). d ≥ R (car far behind, or ahead): its bit is **set**.
3. Otherwise (d < R): nothing if the other is in the lane or drives at less than 5 m/s. With t = d / ((|v_other| + |v_player|)/2): if t ≥ τ, nothing, and the bit is **cleared** if t > τ + 0.18 s.
4. t < τ: nothing if the blue was not shown and the bit of that car is set (a car that has just been passed or that comes from far away must first be seen at more than τ + 0.18 s).
5. **In a race**: the other must be **better placed** than the player, and have **more laps** than him or be in **another timing sector**. **Outside a race**: the player must **not** be on a flying lap (indicator 2), the other **must** be, and the player must drive at more than 0.4 × the speed of the profile (+0xD4) at his point.
6. The blue is then shown; the nearest car (smallest d) is kept.

**Sanction** (race only): if the blue is shown for the **same** car as at the previous step, the timer advances by dt; otherwise it goes back to 0. With `Flag Rules` ≠ 0 and n > 1: on passing 18 s, "Blue Flag Warning: Move over soon or be penalized" (level 3); beyond 30 s, drive-through "Ignored Blue Flags" (0 s) and timer at 0.

### 3.5 Headlights and queue rules

See `spec_phares.md` §4 and `spec_drapeaux_joueur.md` §2–§3.

## 4. False start and lining up (`sub_469F00`) [H]

Measurements from the grid slot: 3D distance from the car's AIW point to the slot, advance along the slot's axis (positive ahead), and cosine between the two headings. A car in the pit lane is always good. On the network, tolerance of 0.125 m.

- **Lining up** (formation, without judgement): good if |v| ≤ 1 m/s, distance ≤ 2 m, advance ≤ 1.375 m and cosine ≥ 0.85. For the player, "Not Lined Up Properly" (level 2) is displayed when he is not lined up within 20 m of his slot, and removed when he is.
- **Judgement at the green**: good if |v| ≤ 0.5 m/s, distance ≤ 2.5 m, **advance ≤ 1.75 m (no rear bound)** and cosine ≥ 0.75. Otherwise, with `Flag Rules` ≠ 0 and a car that is not driven by the AI: distance ≤ 7.5 m, drive-through "False Start" (0 s); ≤ 15 m, stop-and-go 10 s "False Start"; beyond, **disqualification "False Start"**.

## 5. Pit lane

### 5.1 Entry (`sub_560290`, first entry only) [H]

"Can stop" and "entered under green" become 1. For the player, real entry: "can stop" = pits open for him (`sub_55E1C0`: always without `ClosePits`; with it, closed in states 1, 2 and 7; in state 3, open if he is at most one lap down on the leader and, with exactly one, if he is not behind him in adjusted distance); closed: "Warning: Entered Closed Pitlane (Cannot Make Pitstop)". "Entered under green" = (state of the yellow = 0). Limiter not engaged: "Pit Speed Limit: <N> kph" (or mph). Then: queue judgement m = 3 at status 10; in the lane, no stop made; removed from its queue; **outside a race, a flying lap (indicator 2) becomes 1** (`sub_467F20`); red entry light (`spec_drapeaux_joueur.md` §3.13).

### 5.2 Exit (`sub_560490`) [H]

Passes + 1; red exit light: disqualification or fine; otherwise, in phase 5 without a yellow, status 5. Real exit: **if the car did not stop and it had entered under green, and it has at least one drive-through, the first drive-through is served** (without any other condition: speeding is judged separately). Under yellow (state ≥ 2 and ≠ 6), car in the race: end of the queue (`spec_drapeaux_joueur.md` §3.13). Then "can stop" and "entered under green" go back to 1.

### 5.3 Speeding (`sub_46A250`) [H]

If the accumulation is positive: A = `PitSpeedingAllowance` (key missing: 4.0). If accumulation > A and `Flag Rules` ≠ 0: k = integer part of (accumulation − A)/(5·A). In a race: k ≤ 0, drive-through "Speeding In Pitlane" (0 s); otherwise stop-and-go 10 s. Outside a race: fine of 100 + 50·k credits "Speeding In Pitlane". In every case the accumulation goes back to 0.

### 5.4 Stop (`sub_560670`) and end of a stop (`sub_563220`) [H]

- **Stop-and-go**: served at the stop if the STOP/GO line is on "Yes" and the car **entered under green**; the duration added is the number of seconds of the first stop-and-go penalty ("Stop/Go <N> sec" in the description if N ≥ 1), and the penalty is served. The normal service is done, or not, according to `Smart Pitcrew` and `StopGoSimultaneous` (already in the port).
- **Closed lane**: at the end of a stop, if "can stop" is 0 (player entered a closed lane), penalty "Pitted On Closed Pitlane" of type `ClosedPitPenalty` (key missing: **1**, drive-through; a value outside 0 to 2: none), **0 seconds**. Type 2 ("longest line") is served by the place in the yellow queue (`sub_484B70`: at the insertion into the queue, a car that carries one is put last and the first is served).

## 6. At the line, in a race (`sub_46A5C0`)

### 6.1 Countdown [H]

At each counted crossing, for each penalty, if the car is not at status 10 and was not in the queue at the previous crossing:
- laps remaining T ≥ 2, or T = 1 in the lane: T − 1; if 1 remains and the car is not in the lane: "Warning: One Lap To Serve Drive-Thru Penalty" (type 1) or "Warning: One Lap To Serve Stop/Go Penalty" (type 0); nothing for type 2;
- T = 0, or T = 1 outside the lane: **disqualification "Ignored Stop/Go Penalty"** (the text is the same for all the types), T = 0.

Then "already in the queue" = (status = 10).

### 6.2 Reminder at sector 1 [H]

At the crossing of split 1 (all sessions), for the player: if he has a stop-and-go or a drive-through with **1 lap** remaining, he is not in the lane and the pits are open for him: "Enter Pits This Lap To Serve Penalty" (level 3, without "Warning:").

### 6.3 Finish with penalties [H, test of the backmarker M]

At the crossing where the car takes the chequered flag, for each remaining penalty: P = seconds + 25. Another car is looked for that is one lap down on it and whose crossing of the line on that lap is later than the car's and at most P seconds after. The total time receives + P (journal "<driver> finished before serving penalty, added <P> seconds to totalET"); if such a backmarker exists, the car loses **one lap** more (journal "… subtracted 1 lap and adjusted totalET because lapped vehicle within <P> seconds was detected").

## 7. Comparison with the port (before this work item, worktree of 16 November)

| Rule | Game | Port before | Difference |
|---|---|---|---|
| List of penalties | entries type/laps/seconds, merging §2.2, `LapsToServePenalty` per entry | `g_pen_list` of types; a common `g_penalty_laps` reset to 0 at each setting; with `AdditivePenalties` a single service serves everything | Different |
| Texts | "Stop/Go Penalty: <reason>"… | "<reason>: Stop/Go 10s" | Different |
| Countdown and DQ | §6.1, at the line in a race outside the queue | `race.c:4157` "Disqualified: penalty not served" after LapsToServePenalty laps, all sessions | Different |
| One Lap To Serve, Enter Pits This Lap | §6.1, §6.2 | missing | Missing |
| Finish +25 | +(s + 25) per penalty, test of the backmarker | text "(+25 s, penalty not served)" without effect on the time | Missing |
| DQ and fines | "Disqualified: <r> (-N credits)", "Fined N Credits: <r>" | the port's own texts | Different |
| Track cutting | §3.2 | missing; neither `wp_dwidth` nor reference time | Missing |
| Lap Will Not Count | §3.2 | missing | Missing |
| Wrong way | §3.3 | missing | Missing |
| Blue flag | §3.4 | `race.c:2249`: race and qualifying only, no hysteresis per car, gap without the length, "faster" instead of the flying lap in qualifying, without 5 m/s nor lane, text and timer of its own | Different |
| False start | §4 | "Jump start"; abs(advance) ≤ 1.75 | Different |
| Not Lined Up Properly | §4 | missing | Missing |
| Speeding | "Speeding In Pitlane", integer k, fine 100 + 50k | texts of its own; real k | Different |
| Drive-through served | exit without a stop, entry under green | requires a penalty already present at the entry and no speeding | Different |
| Stop-and-go served | at the stop, entry under green, duration = seconds | fixed 10 s, penalty present at the entry | Different |
| Closed lane | "Pitted On Closed Pitlane", `ClosedPitPenalty` missing = 1, 0 s; type 2 in the list | missing = 2, put at the end of the queue at once | Different |

## 8. Porting plan (without code)

1. Replace the list with entries {type, laps, seconds} (6 at most), with the setting, the addition and the merging of §2, the service of §2.3, the STOP/GO line, the journal "Penalty" of the results.
2. Disqualification and fine of §2.4 and §2.5; amount taken from the career money.
3. Countdown at the line (§6.1), reminders (§6.1, §6.2), finish with penalties (§6.3).
4. Pit lane (§5): drive-through and stop-and-go served according to the game, duration of the stop-and-go, speeding, closed lane, flying lap invalidated outside a race.
5. False start and lining up (§4).
6. Steward at 40 Hz: track cutting (with `wp_dwidth` read by the track and the reference time of the player's profile), wrong way, exact blue flag.

## 9. Uncertainties

- Deduction of the credits: real and immediate (`sub_46EE70`: Money += rounding(−`FineMoneyMult` × X), D = before − after, the message shows D; without a debit, the fine says nothing) [H], ported.
- Fine message: "%s %s %s %s" with "Fined", D, "Credits:", the reason (pushes read again) [H].
- Test of the backmarker at the finish: the comparison is on the table of the crossing times per lap of the other cars; the reading of the lap indices is [M].


## 10. Ported (16 November 2026, branch worktree-agent-a5727481f9fc052b1 of rfvita)

All of §8 is ported (`race.c`: list of penalties, `give_penalty`, `pen_serve`, `pen_line`, `disqualify`, `fine`, `stew_tick`; `ai.c`: `ai_track_here`, `ai_blue_flag`, reference profile +0xD4/+0xD8; `track.c`: `wp_dwidth`). Measurements resolved on 16 November (evening): the length of the blue, +0xB28 − +0xB1C of the vehicle, is the front-rear extent of the feelers' box of the physics object housed at +4 (+0xB18..+0xB24 of that object; the same box gives the length and the width of the AI, `sub_4304B0`), which the port takes (`phys_body_span`) [H]; the direction of the point (+0xF0) is `wp_pos` of the next one minus its own, unit, that of the previous one without a next one (`sub_4327A0`), ported [H].

## 11. Incident stream of the results (read on 16 November 2026, not ported)

- The event handler (`sub_491C60`) writes `<Incident>`: "%s(%d) reported contact (%.2f) with another vehicle %s(%d)" for a vehicle (object byte 0 to 104), otherwise "%s(%d) reported contact (%.2f) with %s", the object being Cone (105), Post, Sign, Wheel, Wing, Part, "Vehicle?", "Scoring?", Track (113), Immovable (114)… [H].
- The intensity is coded on 5 bits (k/31); the event comes from the damage code of the player (`sub_5A7BD0`): an intensity in ]0.01; 1], above a threshold of the part hit (`sub_5AFB20`); type 6: the other vehicle, type 9: Track, otherwise 105 + the kind of the object [M].
- Not ported: the game's measure is not matched with the port's damage model (`phys_take_impact`).
## 12. Incident stream: read again and ported (16 November 2026, third pass, copy `p2_3`)

- **Who reports it**: `sub_5A7BD0` (called by the loop of the steps `sub_4625A0`) walks the collision records **of the pass of the player's car** (list `unk_B1DBB8`, 96 bytes each: signed impulse +4, kind +0x0C, object +0x10). A car hit by the pass of an AI reports nothing (its side goes through `sub_5A7780`). [H]
- **The intensity is the volume of the hit sound**: kind 6 (car) and 9 (ground, wall): v = (|J| − 1000) × 0.00025; kinds 0 to 5 (free objects): v = (√m × |J| − 4) × 0.025 with m a double of the object (+0x190) [M on m]. If v > 0.01, v is capped at 1; the sound chosen is 45 + level (car), the hit sound of the TDF block (+0x3C; 40 or 45 + level, otherwise as it is, 51 for `InsideColl`) or 50 (object), the level = rounding(3 v) bounded to 0..3, plus 1 when the next number of the second shared table (`flt_B24054`, counter `dword_B23C50`) is positive. Then, **only if v exceeds the volume already requested for that sound in this frame** (`sub_5AFB20`: flag +296 and volume +304 of the sound slot), the sound is played (`sub_5AFE20`) and the incident event is posted (`sub_491270`: v on 5 bits, 31 steps). [H]
- **The object**: kind 6 → the slot of the other car (0 to 104); kind 9 → 113 ("Track") when the `Dry` of the TDF block (+8) is positive, otherwise 114 ("Immovable"); kinds 0 to 5 → 105 + kind ("Cone", "Post", "Sign", "Wheel", "Wing", "Part"). [H]
- **The writing** (`sub_491C60`, subtype 4): nothing for a disqualified car (finish status 3); "%s(%d) reported contact (%.2f) with another vehicle %s(%d)" (driver and slot of each) or "%s(%d) reported contact (%.2f) with %s"; the same values also go to `sub_53B370` (network journal, probably [M]). [H for the text]
- **Port**: `physics.c` marks the impacts of the records of the player's pass (`PhysImpact.rec_kind`, `rec_id`: car and its identifier, object and its number, track according to `Dry`); `race.c` `incident` makes of them the `Incident` line of the results with the volume of the port's sound (`veh_hit`), once per sound and per frame while it rises, and the `incident:` line of the test journal. The draw of the extra level is the sound's (the sound does not draw from the game's tables, `AGENTS.md`): the game's threshold per sound is approached by its kind and its level without this draw.

## 13. "Exiting Pits Under Red" and the player's car under the AI (18 November 2026, copy `p2_3`)

[H] `sub_560490`, at the exit from the lane of a car marked "in the pits" (+2032 of its pit object: set by the placement in the garage `sub_55E180` and by the entry of the lane `sub_560290`, removed at the exit), when the exit light is 2 (red), `Flag Rules` is not zero and the car's type is 0 or 1:
- in a race: `sub_467D60("Exiting Pits Under Red")`: status 3 for any car; the message "Disqualified: Exiting Pits Under Red (-N credits)" and the debit of 2 % of the money (5,000 at least) **for type 0 only**;
- outside a race: `sub_467030("Exiting Pits Under Red", 100)`: the fine ("Fined N Credits: Exiting Pits Under Red", debit of the career) **for type 0 still classified only**; nothing for a car of type 1.

The player's car entrusted to the AI (type 1) is therefore never fined; in a race it is disqualified without a message. The game does not make it leave the garage before the green (`spec_controle_ia` §13): the rule comes up only for a car that the AI already drives in the lane, or for the car taken by `AI Controls Driver` outside a race (state 6 from the garage, no fine). A player who takes back control in the lane before the exit line becomes type 0 again: his exit at the red is judged as his own.

Port: `race.c` `timing` (the mark is `g_in_pits`, set in the garage by `to_start` and at `XPITIN`): type 0 `pit_lane_out` (fine or disqualification with a message, as before); under the AI in a race, `car_done(3)` without a message or debit (new); under the AI outside a race, nothing. `ai.c` `pit_out_line` no longer judges the player's car under the AI (a single mark, that of the vehicle).
