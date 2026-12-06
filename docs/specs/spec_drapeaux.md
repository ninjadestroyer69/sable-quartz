# Clean-room specification — AI: flags, start, caution, end of race, penalties

Source: `rFactor.exe` (32-bit PE), read in IDA (working copy). This document describes a **behaviour**. The addresses `sub_XXXXXX` are landmarks for checking, not a code plan.

## 0. What to remember

1. **The AI sees neither the blue flag nor the local yellow.** The blue flag, track cutting, the false start, speeding in the pit lane, passing under yellow and the other automatic sanctions are evaluated only for the car of the local human player (`sub_46B7D0` is called, in `sub_4625A0`, only if the player is driven by a human; `sub_469F00` and `sub_563220` exclude the AI). An AI therefore receives **no automatic penalty** in single player, and it never moves aside for a backmarker or a leader: the faster car passes it with the normal overtaking logic.
2. **The AI has real modes for the formation, the rolling start and the caution (safety car)**. A queue speed law (`sub_423C40`) sticks it to the car it follows, in one or two files. At a standing start, it blips the throttle at the lights, then takes a lane offset by 2 m from the car ahead of it. It keeps this offset for 100 m and does not change line for 0 to 10 s.
3. **After the chequered flag, the AI goes back to the pits**: 2 s after the line, it requests the pits, takes the lane and stops. Its race is over: it goes into the "parked" mode and it is placed in its garage.

---

## 1. Triggering

- **AI loop per car** `sub_4318C0`, called for each AI car (and for the safety car) from the world update `sub_4625A0`. At each call, the AI's speed limit first goes back to "none" (500 m/s). Then the **mode dispatcher** `sub_42C020` lowers it according to the current mode.
- **"Stopped" modes** (modes 0 to 4: garage, grid, pit, parked): `sub_430FC0` handles these cars and reacts to the **change of session phase**.
- **Events received by the AI** (`sub_4292C0`): crossing of the start/finish line (1), entry of the pit lane (4), exit (5), end of a stop (6) and **change of the car's flag status** (7). The status is set by the steward: `sub_468350` puts the car "under caution" or "racing" and sends event 7.
- **Strategy check** `sub_4316E0`: it runs 2 s after each crossing of the line, then every 5 s.
- **Steward**: global object, updated at each frame (`sub_488900`). It moves the phases on (formation, lights, green, chequered flag) and the machine of the full-course yellow (`sub_48A3B0`, `sub_488180`). Its step is fixed (0.025 s passed to `sub_46B7D0`).

## 2. Inputs

### 2.1 File keys

| Key | File / section | Default if absent | Role for the AI |
|---|---|---|---|
| `FormationAndStart` | GDB, otherwise RFM `DefaultScoring` | according to the player's option | 0 = standing start without formation, 1 = formation then standing start, 2 = rolling start, 4 → 2 with "fast rolling" |
| `FormationSpeedKPH` | GDB / RFM `DefaultScoring` | **80 km/h** (22.222 m/s) | Formation speed **Vf** (÷ 3.6). All the queue speeds depend on it. |
| `RacePitKPH` / `NormalPitKPH` | GDB / RFM | 80 km/h | Limit of the pit lane **Vp** (already in the port) |
| `StandingStartLoc`, `FormationStandingStartloc`, `RollingStartLoc` | GDB / RFM | 0 | Choice of the starting point (not traced on the AI side) |
| `ClosePits` | GDB / RFM | 0 | Pits closed during the full-course yellow |
| `PitsClosedLaps` | GDB / RFM | 1 | Laps with the pits closed (minus 1 internally) |
| `MinimumYellowLaps`, `RandomYellowLaps` | RFM scoring (`sub_484650`) | 2 and 1 | Duration of the yellow: min + random integer in [0, Random] |
| `LeadYellowLaps` | RFM scoring | 2 | Opening of the pits "leader's lap only" or for all |
| `DoubleFileRestarts` | RFM scoring (overridden by a PLR option if ≥ 0) | 0 | Restart in double file |
| `LuckyDog`, `LuckyDogLapsLeft` | RFM scoring | 0, 10 | Oval rule (bit 1 oval, bit 2 road) |
| `SafetyCarRoadMult` / `SafetyCarOvalMult` | RFM scoring | ×1 | Threshold of incident severity to bring out the safety car |
| `LocalYellowsRoad` / `LocalYellowsOval` | RFM scoring | 1 | Local yellows (steward only, see §3.3) |
| `LapsToServePenalty`, `AdditivePenalties` | RFM scoring | 3, 0 | Penalties (see §3.8) |
| `drivinglines` | AIW | **1** | Number of lines. If it is 1, the formation files serve only during the formation phase. Above 1, the caution floor is 0.75·Vf. |
| `ultracarefulyellow` | AIW | **0** | At 0: under caution, an AI that catches up a much slower car goes into the other file (§3.4). It also enables the line "inside + 1.75 m". |
| `pitlanes`, `pitlanepaths` | AIW | 1; 7 and 9 | Base index of the cells (grid after the pit lanes); line of the pit lane |
| `[GRID]` / `GridIndex` | AIW | — | Grid cells, aimed at at the end of the formation |
| constant "lane hold at the start" | AIW (field initialised in `sub_41FE10`, no key found) | **50 m** | The start offset holds **2 × 50 = 100 m** |
| "pole side" | AIW (byte, source not found) | 0 | Reverses the inside/outside assignment of the files |

### 2.2 The player's settings (PLR / menu)
- **Flag Rules** (0 = none, 1, 2 = full). It conditions the player's sanctions, not the AI.
- **Blue Flags** (0 = none; n ≥ 1 sets the threshold, see §3.2), only for the player.
- **Formation** (bits forcing the formation, the standing start or the fast rolling), already read by the port.
- **AI Mistakes** (`flt_7555E8`): unrelated to the flags.

### 2.3 Race state read by the AI
- **Session phase** (global): 0 before the session, 1 and 2 pre-race / grid, **3 formation**, **4 lights**, **5 green**, **6 full-course yellow**, 7 red flag, **8 chequered flag / session over**.
- **State of the full-course yellow** (field of the steward): 0 none, 1 pending, 2 pits closed, 3 pits open on the leader's lap, 4 pits open, 5 last lap ("green at the next crossing"), 6 restart (green waved), 7 red flag.
- **Status of the car** (score record): 3 on the grid before the start (race), 5 in normal racing, **9 green given, line not crossed yet**, **10 in the caution queue**, 11 (rare, not used by the AI). At the first crossing of the line after the green, 9 becomes 5.
- **Finish status** (score record): 0 racing, 1 finished, 2 retired, 3 disqualified.
- Place (1 = leader), laps, grid number (1 = pole), caution queue (car to follow, car of the same row in double file) and presence of the safety car.

## 3. Behaviour

### 3.1 Modes of the AI useful here (original numbers as landmarks)

| Mode | Meaning |
|---|---|
| 1 | Stopped on its grid cell after the formation |
| 4 | Parked / race over (placed in the garage if it is not there) |
| 6 | Free racing |
| **7** | Racing **keeping its file** (green given, line not passed yet) |
| 8 | Pit request, goes towards the entry |
| 14 | Pit request during a caution |
| **17** | Rolling formation (behind the safety car) |
| 20 | On the grid at the start of the formation, becomes 17 or 24 |
| **24 / 25** | Formation before a standing start (25 = aims at its cell) |
| **21** | Caution, file B (outside / right line) |
| **22** | Caution, file A (inside / left line) |

Lines (original identifiers, already described in PORTING §14): 7 = inside, 9 = outside, 8 = dry, 6 = inside − 3.5 m, 10 = outside + 3.5 m, 5 = inside − 6.5 m, 12 = inside + 1.75 m (only if `ultracarefulyellow` = 0).

### 3.2 Blue flag

- **No reaction of the AI.** No code of the AI reads the blue flag indicator of the score record, which only the display reads (`sub_4B6190`). The computation (`sub_46B7D0`) runs only for the human player.
- For the record, the computation on the player's side: in a race, at the green, outside the pits, with the option Blue Flags = n ≥ 1, a faster car further ahead in laps, less than 100 m away (105 m if the flag is already shown), comes up behind.
  - Time threshold: τ = 0.5 s if n = 1, otherwise τ = 0.1 + 0.2·(n − 1). It is doubled in qualifying and increased by 0.18 s if the flag is already shown (hysteresis).
  - Warning after 18 s of continuous blue, then drive-through "Ignored Blue Flags" at 30 s (if n > 1 and rules active). This is outside the AI's scope.
- **AI that laps a backmarker**: nothing specific to the lap down. The general overtaking logic (`sub_42D9D0`) compares the paces: the following car attempts the pass if its pace × 0.94 exceeds that of the car ahead and if the gap is less than 15 m (0.92 in another branch). It then changes line. The change is locked for 10 s afterwards.
- **Backmarker AI**: it does not move aside. The only exception, unrelated to the blue: if the neighbouring car is in pit mode (8), the AI prefers the outside line (9) for 90 s.

### 3.3 Local yellow (sector)

- The steward (`sub_48A870`, every 0.07 s) computes an incident severity per car.
  - It compares the speed along the track with a threshold: max(0.21·V_wp, V_wp − 60) on the track (Corrected on 22 November 2026: this said min; `spec_commissaire.md` §1.2); 0.5·Vp in the pit lane (weighting 0.3), and no threshold in the pits. During the 20 s that follow the green, the threshold becomes (t − t_green)·4 − 10 if it is lower.
  - The severity is increased if the car is stopped with the engine off or has lost a wheel, and according to `Spin…Severity`.
  - With `LocalYellows…`, it marks the zone yellow.
- **The AI does not read these zones**: no slowing down, no ban on passing under local yellow. The AI reacts only to the **full-course yellow** (§3.4).
- The accumulated severity of a car, compared with a global threshold × `SafetyCar…Mult`, triggers the full-course yellow. This part concerns the steward.

### 3.4 Full-course yellow and safety car

**Cycle of the steward** (context, `sub_48A3B0` / `sub_488180`):
- 0 → 1: incident. The queue is frozen if the option "Track Order Frozen" is active; the pits are closed if `ClosePits`.
- 1 → 2: when the car at the head of the queue has status 10. The number of laps of yellow is then `MinimumYellowLaps` + a random value in [0, `RandomYellowLaps`].
- 2 → 3 or 4: after `PitsClosedLaps`. It goes to 4 if the remaining laps ≤ `LeadYellowLaps` or if the end of the race is near, otherwise to 3, then to 4 at the next lap.
- 4 → 5: at the last-but-one lap of yellow, with the choice of the double file (`DoubleFileRestarts`).
- 5 → 6: when the leader reaches the restart point and the safety car has come in.
- 6 → 0: when the safety car is in the pits and the leader out of status 10.

The session phase goes to 6 during the yellow and comes back to 5 in states 0 and 6.

**Reactions of the AI:**

1. **Yellow pending (1) with frozen order**: when the AI catches up a car straight ahead, it takes it as "car to follow" and no longer passes it. It settles behind with the same gap regulation as for a refused pass, without a lateral margin. This lock is cleared as soon as the state is no longer 1.
2. **Closing of the pits** (states 1 and 2 with `ClosePits`): an AI on its way to the pits but not yet in the lane cancels its request. It goes back to free racing if the state ≤ 1, otherwise to caution (21). Any new pit request is refused as long as the state is 2.
3. **Entry into the queue** (status 10, event 7): mode 21, and the car keeps the limit Vf in memory. At the pit exit during a yellow (state > 1), mode 21 directly.
4. **Modes 21 and 22: choice of the file.** A car placed in the second file is in 21, the others in 22. The mode switches as soon as the placement changes.
   - Mode 21: outside line (9). The request is repeated; if it fails during **5 s** in total, the change is forced.
   - Mode 22: inside line (7), only on the main loop.
   - In single file, everyone is in 22. (Corrected on 22 November 2026: wrong, `spec_safetycar.md` §3.7: the single file is the table +0x348, state 21, line 9; state 22 and line 7 hold only for the stragglers of the table +4 and a car in status 10 that is in no table.)
5. **Aimed speed**: V_f = queue speed (see 6 below).
   - Mode 22: V = max(V_f, 0.8·Vf).
   - Mode 21: V = V_f, but V = Vf before an instant set by the score at the line crossing if V_f < Vf (instant not identified). If `drivinglines` > 1, V ≥ 0.75·Vf.
   - Beyond 1.5·Vf, a temporary request of the racing line module is armed for 0.5 s (exact effect not elucidated).
   - **Neighbour in the queue** (`sub_428A00`): if a car is ahead and overlaps laterally (|lateral gap| < 1.1 × mean half-widths), the AI sets its distance behind it (margin 2 m).
   - If this car is further on in the queue and in the second file, the AI goes to 22. With `ultracarefulyellow` = 0, it also goes to 22 if its own limit × 0.6 exceeds the limit of the other and if it is faster than its target.
   - If the closing speed exceeds 1.5 m/s and the contact would come in less than 2 s, it moves aside laterally by 3 m.
6. **Queue speed law** (`sub_423C40`).
   - Notation: V = own speed; the followed car has a speed V_L, an anticipated change a_L and a length ℓ_L. Let Ṽ_L = V_L + 2·a_L if a_L > 0, otherwise V_L + a_L.
   - d = gap along the track (wrapped on the lap length), replaced by the 3D distance between the centres if it is in [0, 50 m[ or if the AI is not on the main loop.
   - If Ṽ_L ≤ V: V₁ = Ṽ_L + **0.4**·(d − (ℓ_L + **2** + **2**·(V − Ṽ_L))).
   - Otherwise: V₁ = Ṽ_L + **0.2**·(d − (ℓ_L + 2)).
   - **Double file**: V₂ is computed in the same way on the car that the row partner follows, with the 3D distance + 3 m (or the gap along the track if it is ≥ 50 m on the main loop).
   - Target: min(V₁, V₂, 2·Vf).
   - **Head of the queue** (no car to follow):
     - With a safety car: V_ref = |speed of the safety car + 0.4 × its acceleration| and g = gap to it. In double file, on the main loop: g = min(g, gap to the car the partner follows + 15 m).
     - Without a safety car (and during the rolling formation without it): V_ref = 2·Vf and g = 50 m.
     - If g < 20 m, hard cap V ≤ V_ref − 4 + 0.1·max(g, 0).
     - Formation before a standing start: target = min(V_ref + 0.2·(g − 10), Vf).
     - Otherwise: target = min(V_ref + 0.2·(g − 10), C), with C = Vf + g − 20 if the safety car is on the track, otherwise 2·Vf.
   - **Floor 5 m/s.**
   - **Smoothing**: previous output o (initialised to 2·Vf when the AI is placed again).
     - Rising step S: 0.1 at the head of the queue. When following, S = 0.005·Ṽ_L + (a_L if a_L > 0, otherwise 0.1), replaced by a_P if the partner accelerates.
     - If target > o + S: o ← o + S. If target ≤ o − 0.1: o ← target. Otherwise the decompilation gives o ← o − 0.1 (see Uncertainties). o ≥ 0.
   - **Lucky dog**: if the option is active, if the target exceeds 1.25·Vf and if the safety car is less than 40 m away, the latter is asked to accelerate and the smoothed value is returned.
7. **Pits open (state 4)**: at each strategy check, the AI decides to stop (`sub_430E40`) in these cases:
   - it has finished or is disqualified, or damaged;
   - without a stop plan: the mean wear of the four tyres is below **0.815**;
   - with a plan: it is beyond half − 1 lap of its planned stint;
   - the fuel does not cover the remaining laps (with a margin of 0.2 lap);
   - in a race, the number of remaining stops requires it.

   The mode then becomes 14 (pit under caution).
8. **Restart**:
   - At the green, when the status goes back to "racing", the leader (place 1) goes directly to free racing (6). The others go to **mode 7**: no more speed limit, but they keep their file (9 for the second file, 7 otherwise).
   - A car still at status 10 goes to mode 7 as soon as the state of the yellow is 6 or 0.
   - At the next crossing of the line: free racing. With a single line, it takes the dry line (8) again.
   - **Line change lock** after a green from a file: uniform draw from **4 to 13.98 s** (step of 0.02 s).
9. **Safety car**: it is an AI car of class `PACECAR` with the same controller. It ignores the traffic logic, comes back to the pits at the end of the procedure and is parked. Its own speed (read in `sub_5B2B20` from Vf) has not been detailed.

### 3.5 Formation lap and rolling start

- **Start of the formation** (phase 3): each AI is placed again and enters:
  - mode 17 in a rolling start, with the safety car activated;
  - mode 25 in a formation followed by a standing start, aiming at its grid cell (cell = grid number + `pitlanes`).
  - An AI already stopped on the grid goes through mode 20, then 17 or 24. At the crossing of the line, 24 becomes 25.
- **Formation files**: odd grid (pole = 1) → outside line (9), even grid → inside (7). The "pole side" byte reverses this choice. With a single line (`drivinglines` = 1), these files hold only in the formation phase, otherwise line 8.
- **Speed in formation**: queue law (§3.4.6) + 2·max(0, t_boost − t), where t_boost = instant of placement + 1 s. In mode 25, the aimed point is brought halfway closer.
- **Arrival on the cell** (formation before a standing start, only after a first crossing of the line during the formation):
  - at less than **40 m**, the aimed latitude becomes that of the cell;
  - at less than **10 m** (along the axis and in 3D), desired speed = **0.8 × remaining distance**. If the AI is too fast, the brake is 0.8 − r when r < 0.5 (r = desired / actual) and the throttle is "holding throttle" × r. If it is too slow, there is no brake and the throttle is holding × r′ + (1 − r′), with r′ = actual / desired;
  - stop (mode 1, full brake) when the remaining advance is < **0.5 m** and the 3D distance < **10 m**.
- **Well aligned?** (`sub_469F00`, the same test as the player): speed ≤ 1 m/s, distance to the cell ≤ 2 m, longitudinal gap ≤ 1.375 m, heading aligned (dot product ≥ 0.85). An AI in mode 1 that is not is **placed back on its cell every 6 s**.
- **Launch of the lights** (steward `sub_484270`): at least 20 s after the start of the formation, when all the cars are aligned, or at most ¼ are not, none is going faster than 1 m/s and 10 s have passed. Lights at t + 3 s, green at t + 3 + 5 + 2·random[0,1) (already in the port).
- **Rolling start**: at the green, all the cars go to status 9 and the phase to 5. The AI in formation goes to **mode 7**: no more limit, it keeps its file until the line. Line change lock of **4 to 13.98 s**, lateral offset set back to 0.
  - The instant of the green is scheduled by the steward; the crossing of the line has not been traced.
  - A pass before the line is sanctioned only for the player (`PassingBeforeLineRoad/Oval`).

### 3.6 Standing start

- **During the lights** (phase 4, from the phase's start: the lights' launch, 3 s before the first light), a car waiting (the controller's states 0 to 4, `sub_430FC0`; on the grid, or in its garage) holds the **brake fully** and the steering straight, and asks for **neutral at every tick** (`sub_5952D0` with 0: neutral engaged and aimed at once, no change running, the clutch fraction 1, no launch).
  - While the time since the first light (the steward's `flt_9D4BE8`, written by the lights' message `sub_484560`; negative before the first light) is at most **2.5 + 2 × (1/7) × (G mod 8)** s, G being the car's **index in the list of vehicles** (+0x3EF8: the player's car 0, the field from 1 in the order the cars were added; corrected on 27 November 2026, this said the grid number), it **blips the throttle** in parts, press and rest in turn (the flag +0x5950, turned over at the start of each part and kept through the placings; the part's start +0x5948 and end +0x594C, both 0 at every placing, `sub_4304B0`):
    - at the tick a part ends (a placing's 0 at once) the next one begins and the throttle of that tick is 0; a **press** lasts (rand() % 100) × 0.01 s (0 to 0.99), a **rest** 1 + (rand() % 100) × 0.02 s (1 to 2.98), each drawn when it begins;
    - d = the time since the part began, held to [0, 1]; the table at 0x734018 holds sin(0.05·k) to four decimals for k = 0 … 25 (0 to 0.949); a press reads step ⌊25·d⌋ (rising), a rest step 25 − ⌊25·d⌋ (from 0.949 down to 0 in 1 s, whatever the press reached, then 0); the conversions truncate (`__ftol2_sse`);
  - Then, until the green, it **holds the revs**: throttle = 0.5 + 0.004·((N_L + N_lim)/2 − ω), held to [0, 1]: N_L the object's **launch speed** (+0x3174), N_lim its **stored rev limit** (+0x317C), ω its engine speed (+0x3178), all in **rad/s** (the reading of 27 November 2026 at 0x4312DA; corrected: R_a and R_b of the first reading). The real game's race 043 (the player's car under the AI, index 0): blips from the lights' launch (1.55 s) to 2.5 s after the first light (7.05 s), each rest from 0.949, then 14,614.4 rpm held at a throttle of 0.2702: (9,516.8 + 18,615) / 2 rpm (its launch speed, held after the green, and its limit) less 57.45 rad/s, to the tenth.
  - In a race at the phases 3 and 4 every car's starter is started at once at the phase's placing (`sub_47FA60` → `sub_595480` with 1, `spec_controle_ia` §13.4): the engine waits at its idle at least, and the blips and the hold above raise it (043: the engine stopped through the grid walk runs at its idle, 4,037.5 rpm, from the lights' launch). At the green the launch of `spec_garage` §3.7 starts from those revs: the engine comes down to N_L in the change and the clutch's slip, 043's 14,383 → 9,516.8 rpm in 0.5 s.
- **At the green**: immediate change to free racing (mode 6), **without added reaction time**. The only delay comes from the smoothing of the pedals (3, 2, 1)/6 already ported.
  - **Wheelspin**: no dedicated start logic. The safeguard "throttle × (rear grip blend)²" acts only above 10 m/s (already in the port).
- **Start lanes** (once per race only, `sub_423220`): the two cars of the front row keep their latitude. Each following row (grid 3-4, 5-6, …) places itself as follows:
  - window = [own latitude − 3 m, own latitude + 3 m], bounded to the road edges;
  - reference = the one of the two lanes of the previous row nearest to the car;
  - by a coin toss, reference − 2 m or reference + 2 m is tried first, then the other; a lane is taken only if it falls inside the window, otherwise the car keeps its latitude.
  - The two chosen lanes serve as the reference of the next row. Result: each car aims at the gap between the cars ahead.
- **Holding this lane**: the chosen offset is added to the current line as long as the car has not covered **100 m** since the green (sum of the lengths of the segments crossed). Then it goes back towards 0 by **0.02 m per AI step**.
- **Line change lock** at the green: uniform draw from 0 to 9.98 s (step of 0.02 s).
- **False start**: never applied to the AI (test skipped for the AI cars).
- **First corner**: nothing specific beyond the offset held for 100 m and the line lock. The normal overtaking logic then takes over again.

### 3.7 End of the race

- **Chequered flag**: a car takes the chequered flag at its first crossing of the line after the end of the race (leader's laps, or time). Its finish status goes to "finished" and the phase to 8 from the first chequered flag.
- **Return to the pits**: 2 s after the crossing, the strategy check sees phase 8, or the status "finished" or "disqualified", and makes a **pit request**. The request is refused if the AI is already on its way to the pits or if the pits are closed (yellow state 2).
- **Cool-down lap**: in mode 8, the AI joins the inside line (7) for the pit entry. **No dedicated cool-down speed** has been found: it drives at its pace up to the lane, then at 0.9·Vp in the lane.
- **Arrival at its place**: the race being over for it, it goes into **mode 4 (parked)**. A "vehicle returned" event is published, and it is **placed at its garage slot** if it is not there.
- **Retirement** (finish status 2): mode 4 as soon as the speed is below 1 m/s.

### 3.8 Penalties of the AI

- **No automatic penalty** for the AI in single player. All the sanctions are reserved for the local human car, and the false start check explicitly excludes the AI. They are: track cutting, ignored blue flags, too slow, passing before the line, accelerating too early, laps made up under yellow, closed pit lane, speeding in the lane, driving without headlights.
- Only a human steward in multiplayer (administration commands, `sub_52DD70`) can penalise an AI. Types: 0 = stop-and-go, 1 = drive-through, 2 = "longest line". Duration 10 s by default. `LapsToServePenalty` (3 by default) laps to serve it.
- If an AI had one: the lap counter goes down at each line crossing outside a caution. When it reaches 0, the car is **disqualified** ("Ignored Stop/Go Penalty"), the AI included.
- **No AI logic reads the list of penalties** to go and serve it. The pit crew handles the stop-and-go if the car stops.
- **Conclusion for the port**: nothing to implement for the AI in single player.

## 4. Outputs

- **Speed limit** aimed at by the AI (formation, queue, floor 5 m/s; lifted in mode 7 and in free racing).
- **Aimed line** (7 / 9 / 8) and **lateral offset** (start lanes, latitude of the cell).
- **Pedals on the grid**: brake 1 and warming throttle during the lights; brake and throttle of the approach to the cell.
- **Change of mode**: formation, 1, 7, 6, 21, 22, 8, 14, 4.
- **Line change lock** (0–10 s at a standing start, 4–14 s after a green from a file, 10 s after a pass).
- **Pit request** (end of the race, caution with the pits open) and cancellation (pits closed).
- **Replacement** on the grid cell (every 6 s if badly aligned) and in the garage (mode 4).

## 5. Comparison with the port

| Subject | Current port | Status |
|---|---|---|
| AI blue flag | none (`race.c`, `ai.c`) | **Conforming**: rFactor has none for the AI |
| AI local yellow | none | **Conforming** |
| AI sanctions | none; sanctions of the player only (`race.c:596-603`, `612-630`, `660-671`) | **Conforming** |
| Lights and green | `race.c:591-594`: lights at +3 s, green at +5 + 2·random; `race.c:633-642`: alignment of the player after 20 s (2 m, 1.375 m, 0.85, 1 m/s) | **Done**, same constants |
| Release of the AI at the green | `ai.c:1650-1653`: goes onto the track at the first step where `release` (= `g_green`, `race.c:1070`) is true | **Done** (no added reaction, like the PC) |
| AI on the grid during the lights | `ai.c` `grid_rev`, `grid_throttle` (27 November 2026): from the lights' launch, neutral at once, the blips by the vehicle's index, the revs held at the middle of the launch speed and the stored limit (rad/s); `ai_engines_start`, `race.c` `phase_engines`: the starters at once at the phases 3 and 4 | **Done** |
| Start lanes ±2 m and hold of 100 m | `ai.c:1364-1367`: the latitude starts from the position, then joins the line at the step of 0.07 / 0.025 m | **Different**: neither offset per row, nor hold of 100 m, nor return at 0.02 m/step |
| Line change lock at the start | absent (`choose_line`, `ai.c:1255`) | **Missing** (0–9.98 s) |
| Formation (standing start) | `race.c:637-640`: formation of the **player alone**; the AI stays parked on the grid (`ai.c:1703`) | **Missing**: modes 25/24, files by parity, queue law, approach to the cell, realignment every 6 s |
| Rolling start | `race.c:1133-1136`: green at the player's crossing; the AI starts **stopped** from the grid | **Different / missing**: formation behind the safety car, mode 7 until the line, lock 4–14 s |
| Full-course yellow / safety car | absent (neither steward, nor safety car; `PACECAR` excluded from the opponents, PORTING §12) | **Missing** (player and AI) |
| Closing of the pits under yellow | only closing before the green (`race.c:1049`, `ai.c:1753`, `1836-1841`) | **Partial** |
| AI chequered flag | `ai.c:1079-1101`: counts the laps without an end of race; `race.c:1081-1105`: chequered flag of the player only | **Missing**: finish status, pit request +2 s, parked mode, placement in the garage |
| AI pit decision | `ai.c:1696-1701`, `1099`: fuel only | **Partial** (rules of wear and yellow absent, out of scope except §3.4.7) |

## 6. Advised order of implementation

1. **End of race of the AI** (small, very visible): finish status at the first line crossing after the leader's chequered flag, pit request 2 s later, pit lane, parked mode, placement in the garage. The port already handles the lane and the stop at the pit.
2. **AI standing start**: brake fully on and warming at the lights (the AI's sound benefits from it), start lanes ±2 m per row, hold of 100 m then return at 0.02 m/step, line lock 0–10 s.
3. **Queue speed law** (§3.4.6) in a separate module: it serves the formation, the rolling start and the yellow.
4. **AI formation lap** (standing start): files by parity, approach to the cell (0.8·d, stop at 0.5 m), alignment check and replacement every 6 s, lights when the field is aligned (and no longer when only the player is).
5. **Rolling start**: safety car (an AI car `PACECAR` or a virtual leader at Vf), mode 7 until the line, lock 4–14 s.
6. **Complete full-course yellow**: state machine of the steward, caution queue, modes 21 / 22, closing and opening of the pits, restart. It is the largest work item; the steward on the player's side is needed first.
7. Blue, local yellow and AI penalties: **do nothing** (original behaviour).

## 7. Uncertainties

- **Downward smoothing of the queue law**: the decompilation gives "o ← o − 0.1" when the target is between o − 0.1 and o + S. It is perhaps a wrong reading of a saturation. To check in the assembly of `sub_423C40` (end of the function) before coding; failing that, simply saturate in [o − ∞, o + S].
- **Instant "t*" of mode 21** (`flt_73400C`, written at the line by `sub_46A5C0`): it is not identified. It could be a delay after the entry into the queue. (Resolved, note of 22 November 2026: t* = t + 2 s when a car joins the queue at the line; `spec_tick.md` §4.3.)
- **Temporary request at 1.5·Vf** (`sub_4325A0` / `sub_432660`): its effect (lateral bounds? throttle limit?) is not elucidated. (Resolved, note of 22 November 2026: a full-width mark of the car's current waypoint, at its speed, for 0.5 s; `spec_tick.md` §4.3.)
- **R_a, R_b** of the holding of the revs: two engine speeds of the engine model (probably the speed of maximum torque and the rev limiter), whose unit is not checked. (Resolved, note of 27 November 2026: the object's launch speed +0x3174 and stored rev limit +0x317C, in rad/s; §3.6, and the real game's race 043 to the tenth.)
- **Warming table**: 26 known samples (sin 0.05·k, k = 0…25). Beyond 1 s in release, the reading falls outside the table (≈ 0). (Resolved, note of 27 November 2026: the time is held to [0, 1] before the reading, `sub_425A90` at 0x431344: past 1 s the rest reads step 0, 0 exactly; the samples are sin 0.05·k to four decimals.)
- **AI step**: the lateral return of 0.02 m is per call of the AI. The game calls the steward at 0.025 s in the same loop, but the exact step of the AI is not confirmed (≈ 0.8 m/s if 40 Hz). (Resolved, note of 22 November 2026: the AI runs at 40 Hz, dt = 0.025 s, so 0.8 m/s; `spec_formation.md` §1.)
- **"Pole side" byte** and **hold of 50 m**: no AIW key found; these values may be computed or fixed. Keep 50 m and 0 by default.
- **Green of the rolling start**: scheduled by the steward (time field of the steward), not tied to a traced line crossing.
- **Own speed of the safety car** (`sub_5B2B20`) and exact order of the queue (`sub_481C40`, `sub_481C80`, `sub_481CB0`): not decompiled in detail. The notion "car to follow / row partner" is deduced from the use.
- **Assignment of status 10**: the steward puts a car under caution (`sub_468350`) when it joins the queue. The exact point of integration (yellow line, leader's crossing) has not been traced.
- **Cool-down lap**: no speed reduction found in mode 8 outside the pit lane. A limit could come from the racing line module (`sub_422B10(1)`) without being visible here.

### Binary landmarks (checking only)
- AI loop `sub_4318C0`; dispatcher `sub_42C020`; stop / grid / lights `sub_430FC0`; events `sub_4292C0`; phase → mode `sub_427E40`; queue law `sub_423C40`; neighbours in the queue `sub_428A00`; gap `sub_4251F0`; start lanes `sub_423220`; file by parity `sub_4286F0`; approach to the cell in `sub_429D50`; pit request `sub_4277C0`; strategy `sub_4316E0`, `sub_4314E0`, `sub_430E40`; cancellation (pits closed) `sub_427840`.
- Steward: reload `sub_489470`, frame `sub_488900`, yellow `sub_48A3B0` / `sub_488180`, severity `sub_48A870`, alignment and false start `sub_469F00`, player's blue `sub_46B7D0`, lap scoring `sub_46A5C0`, penalty `sub_4673F0` / `sub_467600`.
- Score record at +0x3CEC in the car: status +0x3CF4, laps +0x3CF8, grid number +0x3D18, place +0x3D20, finish status +0x3D24, number of penalties +0x3D30.
