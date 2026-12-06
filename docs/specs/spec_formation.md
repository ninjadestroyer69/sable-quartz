# Clean-room specification: formation lap, safety car, rolling and standing starts

Source: `rFactor.exe` (32-bit PE), read in IDA on a working copy. This note **completes** `spec_drapeaux.md` (§3.4.6 queue law, §3.5 formation, §3.6 standing start) without repeating it. It describes a **behaviour**. The addresses `sub_XXXXXX` are only landmarks for checking.

## 0. What to remember

1. **Default value: `FormationAndStart` = 0**, that is a standing start **without** a formation lap. The port takes 1 (formation) when the key is missing (`race.c:578`). All the tracks without the key (almost all of them) therefore wrongly go through a formation that only the player drives.
2. **The start never depends on the player alone.**
   - Formation followed by a standing start: the lights start when the **field** is aligned, with a tolerance of a quarter of the field motionless for 10 s. At that moment, every badly placed car, **player included**, is **teleported onto its cell**.
   - Rolling start: the green depends on the safety car, which must have gone into the pit lane, and on the **head of the queue**, which must be in the last quarter of the lap. The green falls 1 s after these conditions are met, **before** the line.
3. **The player drives himself**, without an autopilot. The game puts him back on his cell at the start of the formation and when the lights are launched. He can skip the formation (SPACE key). He holds the lights back only if he is still moving.
4. **The safety car** is the vehicle `SafetyCar` of the RFM (`Hammer_PC.veh` in the supplied RFMs). It is a car driven by the AI, outside the standings, limited to Vf, which drives in the middle of the two files and which, as soon as it is out, **wants to go back to the pits**. It stops leading when it is in the pit lane, less than 2 s (2·v metres) from the end of the lap. A virtual leader can replace it without changing the behaviour of the queue (§3.4.7).

---

## 1. Trigger

- **Loading of the race session** (`sub_489470`, race branch): reading of the keys (§2), choice of the type of start (§3.1), construction of the **two formation files** (`sub_486800`, §3.3) and first phase (§3.2).
- **Steward, at each frame**, in two passes:
  - `sub_48B200` takes the decisions: test of the lights, test of the rolling green, skipping of the formation, update of the safety car (`sub_5B2BA0`).
  - `sub_488900` advances the phases with the clock: scheduled green, sequence of the lights, messages.
- **Change of phase** (`sub_464AE0`): for each car of the field, the AI is reset (mode according to the phase, `sub_427E40`), then the car is **put back at its starting position** if it is not aligned there (`sub_47FA60`, see §3.6.3). This holds for the phases 0, 2, 3 and 4.
- **AI step: 40 Hz.** The simulation loop runs at 360 Hz and calls the AI once out of 9 (`sub_4625A0`), that is dt = 0.025 s. This resolves the uncertainty "AI step" of `spec_drapeaux`: the lateral return of 0.02 m per step is 0.8 m/s, and a smoothing step of 0.1 m/s is 4 m/s².
- **Player at the monitor before the green** (`sub_4BC7C0`): going back to the monitor during the phases 0 to 4 **pauses the session** and resets the start procedure. After the green (phase ≥ 5), it is a retirement. The procedure therefore progresses only with the player in his car. The port, which launches the procedure in `race_start_drive`, complies on this point.

## 2. Inputs

### 2.1 Keys and options

| Key | Where (priority) | Default if missing | Role |
|---|---|---|---|
| `Formation Lap` (`QUICK`/`MULTI`/…) | PLR | — | 0 standing, 1 formation + standing, 2 rolling, **3 = the track's value**, 4 fast rolling |
| `Force Formation` | PLR | 0 | Bits applied only if `Formation Lap` = 3 (§3.1) |
| `FormationAndStart` | GDB, then RFM `DefaultScoring` | **0** | Read only if `Formation Lap` = 3; ignored if it is more than 2 |
| `FormationSpeedKPH` | GDB, then RFM `DefaultScoring` | **80 km/h** (22.2222 m/s) | **Vf** (÷ 3.6). Orchard Lake writes `FormationLapSpeedKPH`, a key that the game **ignores**. |
| `RacePitKPH` | GDB, then RFM | 80 km/h | **Vp** (limit of the pit lane) |
| `StandingStartLoc` / `FormationStandingStartloc` / `RollingStartLoc` | GDB, then RFM; only one read depending on the type | 0 | "Place of start". Only effect found: the initial position of the safety car (§3.4.2) |
| `SafetyCar` | RFM (header) | `safetycar.veh` | .veh file of the safety car |
| `NumStartingLights` | GDB | 5 | N lights (already in the port) |
| `Grid Walkthrough` | PLR (`QUICK` = 1 by default) | — | Grid cinematic before the formation (§3.2) |
| `Reconnaissance`, `Recon Pit Open`, `Recon Pit Closed` | PLR | 0, 300 s, 150 s | Reconnaissance laps (§3.2), out of scope if 0 |
| `Safety Car Collidable` | PLR | 1 | Safety car solid or not |
| `[GRID]` | AIW | — | Cells. An entirely zero cell is extrapolated from the cells of rank −2 and −4 of the same column |
| `[TELEPORT]` (`GridIndex`) | AIW | — | **Rolling start positions** per grid number: skipping of the formation, and reference point of the green (§3.7) |
| `[AUX]` (`LocationIndex`) | AIW | — | 0 = start of the safety car **on track** (in front of the pole); 1 = its **place in the pits** |
| `startinggrid`, `pitlanes` | AIW | ≥ 104; 1 | Size of the grid table; offset of the aimed cells in mode 25 |
| Draw **D** | internal (at each restart of the steward) | — | **D = 50 + 50·u** metres, u uniform in [0, 1) |

### 2.2 Data read during the procedure
- For each car: position, speed (vector), acceleration, distance along the lap s ∈ [0, L[, laps, grid number, place, state "in the garage / out of the race" and alignment (§3.6.1). L is the length of the lap.
- The two files and the state of the safety car (active, position, speed, acceleration).

## 3. Behaviour

### 3.1 Choice of the type of start (question 1)

1. One starts from the PLR option `Formation Lap` of the current game mode. Any value other than 3 is taken as it is, and the track's keys are ignored.
2. If the option is 3, the type is **0 by default**. If `FormationAndStart` exists (GDB first, otherwise RFM `DefaultScoring`) and is 0, 1 or 2, it is taken. The other values, 4 included, are **ignored** and the type stays 0.
3. Still with the option at 3, `Force Formation` is applied:
   - type 0 and bit 1 → 1;
   - type 1 and bit 2 → 0 (these two rules hold outside multiplayer);
   - type 2 and bit 8 → 4 (fast rolling).
   Bit 4 has no effect, since a 4 cannot come from the file.
4. A type 4, whether it comes from the PLR or from bit 8, becomes **2 with the flag "fast rolling"**.

Case asked for (PLR `QUICK Formation Lap="3"`, `Force Formation="0"`, key missing from the GDB and the RFM): **type 0, standing start without formation**.

### 3.2 Chronology of the race session

The phases are those of `spec_drapeaux` §2.3: 0 before the race, 1 reconnaissance, 2 grid cinematic, 3 formation, 4 lights, 5 green. The clock t is the session's.

- **At loading**:
  - with reconnaissance → phase 0, then 1 (countdown of the pits, out of scope);
  - otherwise, with grid cinematic → **phase 2**;
  - otherwise, type 1 or 2 → phase 0, with a start of the formation at **t = 5 s** (35 s in multiplayer);
  - otherwise (type 0) → **phase 4 directly**.
- **End of the cinematic** (phase 2). It ends:
  - when the cinematic no longer plays and t > **4 s** (types 1 and 2) or **1.5 s** (type 0);
  - or on SPACE;
  - or at the latest at 300 s.

  What follows is the formation (phase 3) for the types 1 and 2, and the immediate scheduling of the lights (§3.9) for type 0. The port has no cinematic and can skip this phase.
- **The view during the start** (18 November 2026, detail and landmarks in `spec_mods_seuls` §5.2 bis) [H]: the first frame of phase 2 puts the view on the track cameras; **every change of phase** (`sub_464AE0`) lowers the steward's "view done" byte, and the first frame of phase 3 (formation) or 4 (lights) gives the starting view back to the player in his car who is on the track cameras (`sub_484870`, called at each frame of these two phases by `sub_488900`, once per phase). Types 1 and 2: track cameras 3 s, starting view at 3 s, formation at 4 s. Type 0: track cameras 1.5 s, starting view at the entry into phase 4 (1.5 s), first light 3 s later (4.5 s). The track camera has always gone before the lights or the formation.
- **Start of the formation** (switch to phase 3, types 1 and 2):
  - message "Begin Formation Lap";
  - each AI is put back in mode 25 (type 1) or 17 (type 2), see `spec_drapeaux` §3.5;
  - **every car not aligned on its cell is teleported onto it**, player included;
  - the AIs still in the garage are forced onto their cell;
  - in type 2, the safety car is activated (§3.4.3).

  t_F denotes the instant the formation starts.

### 3.3 Formation files (question 3)

There are two ordered files, **A** and **B**. A is the **left** file on a road course and the **inside** one on an oval. B is the **right** file, or the **outside** one. These are the texts shown to the player: "(In Left/Inside Line)" and "(In Right/Outside Line)".

1. **Construction**, once at the loading of the race session (`sub_486800`):
   - The cells 1 and 2 of the grid are taken, P₀ and P₁, and the waypoint of the main loop nearest P₀, with its lateral vector n.
   - If P₁ is on the side of n relative to P₀ (n·P₁ ≥ n·P₀), or if no point of the main loop is found, the **odd** places (1, 3, 5…) go into A and the even ones into B. Otherwise it is the reverse. In other words, each column of the grid forms a file, on the side where it is.
   - The cars are added by **increasing place**. At the start, the place is the grid order. The **player** is in the files like the others. The safety car is not.
   - In each file, the car to follow is the previous one. The head one follows "−2", that is the safety car, or nothing.
2. **Row partner** (`sub_482320`): the car that holds **the same rank in the other file**.
3. **Car to follow** (`sub_4822F0`, recomputed by `sub_481D70`). The recomputation takes place **every second** during the formation (`sub_486690`) and at each insertion. It is done for each file.
   - x denotes the cumulative position of a car: laps × L + s. The safety car, if it is active, serves as "rank −1".
   - **Intact chain**: starting from the safety car, the chain is intact up to rank k if each car is at most 10 m **ahead of** its previous one and at most 80 m **behind** it. As soon as a gap leaves [−10 m, +80 m], everything that follows is out of the chain.
   - **Mark "has overtaken"**: the head of the queue is marked if it is more than 40 m ahead of the safety car. Another car is marked if it is more than 40 m ahead of the car it follows.
   - **Choice**: the car of rank k follows the car **nearest ahead of it in the order of the file** (the largest j < k) that meets three conditions:
     - it is not more than **12 m behind** car k (**30 m** if it is already the followed car, by hysteresis), or the chain is intact up to it;
     - it is not marked "has overtaken";
     - it is still in the race: not in the garage for more than 1.5 s.
     If none fits, the car follows −2.
   - **Stability timestamp** T_s: it is set to t when the followed car changes **and** the new followed car is no more than 1 m ahead (x_j − 1 < x_k). It signals a putting back in order. The rolling green waits for T_s + 2 s (§3.7).
4. **Removals**: from t_F + 4 s, a car in the garage or out of the race is removed from its file, and the rest of the file moves up.
5. The **order** of the files does not change during the formation. Only the "car to follow" relations are recomputed.
6. **Formation lines** (reminder of `spec_drapeaux` §3.5): the line depends on the parity of the **grid number** and on the byte "side of the pole", not on the file. The origin of this byte is now known (`sub_41BF10`, at the loading of the AIW). With Pᵢ = (xᵢ, zᵢ) the cell i+1:

   byte = 1 if (x₀ − x₂)·(z₃ − z₂) − (x₃ − x₂)·(z₀ − z₂) < 0, otherwise 0.

   It is the side where the column of cell 4 is relative to the column of the pole (cells 1 and 3). With the byte at 0, the odd numbers take line 9 (outside) and the even ones line 7; with the byte at 1, it is the reverse.

### 3.4 Safety car (question 2)

#### 3.4.1 Identity
- It is a vehicle loaded in addition to the field, in the reserved slot No. 104 (`sub_4709A0`).
- File: the value of the RFM key `SafetyCar`, otherwise `safetycar.veh`. The file name without the path is searched among the known .veh. If it cannot be found, the game takes the first vehicle of the list.
- The supplied RFMs give `Hammer_PC.veh` (`GameData/Vehicles/PaceCar/Hammer_PC`, class `PACECAR`).
- It is neither in the standings, nor in the files, nor in the test of the lights.
- Its driver is the ordinary AI, with three differences: it **ignores the traffic logic** (its limits are not touched by the avoidance module), its **stored limit** (the cap applied by the regulation of the pedals) is **not reset to 500** at each step as for the other cars, and its line changes are not subject to the gap tests.

#### 3.4.2 Starting position (`sub_486A50`, safety car branch)
- **`[AUX]` 0** (on track, in front of the pole) in a single case: rolling start, place of start (`RollingStartLoc`) = 0, and phase 0 without reconnaissance, phase 2, or in the first 2 seconds of the formation. A skip of the formation in progress also excludes this case.
- **`[AUX]` 1** (its place in the pits) in all the other cases, in particular with `RollingStartLoc` ≠ 0.
- It is put there at the restart of the session, then put back in its place when its service ends.
- Examples:
  - Orchard Lake: AUX 0 is about 22 m in front of the pole, AUX 1 is near pit 1.
  - Jacksonville: AUX 0 = AUX 1, at the pit exit.

#### 3.4.3 Activation (start of the formation, type 2 only)
- The safety car becomes **active**. The instant and its position s₀ are stored.
- Its line is set to **12**, that is the inside line + 1.75 m, in other words **the middle of the two files**.
- Its two speed limits are **Vf**. The stored one serves as a **hard cap** at each step, through the regulation of the pedals.
- There is **no** safety car in a formation of type 1.

#### 3.4.4 Speed law
- **v ≤ max(Vf, 0.9·Vp)** on the track. The second term is a floor that the mode "towards the pits" imposes on the limits. It counts only if Vf < 0.9·Vp.
- Under this cap, it drives like an AI on its line: acceleration and braking of the car, speed limited in corners. There is no other instruction.
- It does **not** set its speed on the cars that follow it. It is they who adapt (§3.5).
- The only exception, the "lucky dog" rule (outside the start): if a car asks for it, it spends 2 s on line 9.

#### 3.4.5 Going back to the pits
- As long as the full-course yellow is at 0, which is the case during the whole formation, the safety car **asks for the pits at each frame**. It is therefore in the mode "towards the pit entry" from the first frame (`sub_4277C0` called by `sub_5B2BA0`).
- It does the lap at most at Vf, on line 12, then **takes the pit lane**, which is its objective.
- In the pit lane, its cap Vf is lifted.
- The event "entry into the pit lane" is **ignored during the formation**, without teleport or garage.

#### 3.4.6 End of service ("peels off")
At each frame where it is in the pit lane while it was not there at the previous frame, the safety car **stays active** as long as two conditions hold:
- its pit lane waypoint has a neighbour on the main loop;
- s_pit + 2·v ≤ L, where s_pit is the distance along the lap of this point and v its speed.

Otherwise it **becomes inactive**. It therefore stops leading when it is in the pit lane, **less than 2·v metres from the line** (in lap distance), or at once if the lane is not doubled by the track at this place. Then it finishes the pit lane and parks. The port can make it disappear.

#### 3.4.7 Replacement by a virtual leader
The followers read only six data of the safety car:
- its active state;
- its cumulative position (laps × L + s);
- its 3D position, used to correct the gap below 20 m;
- its speed vector and its acceleration vector, through V_ref = |v + 0.4·a|;
- its role of "rank −1" in the chain of the files (§3.3);
- and, for the green, the fact that it is inactive.

A **virtual leader** that reproduces these six quantities gives **the same behaviour of the queue**. It must:
- start **stopped** from AUX 0, or from AUX 1 if `RollingStartLoc` ≠ 0;
- follow the path of line 12;
- have as its speed min(cap of §3.4.4, corner speed of the line), reached with a plausible acceleration and braking (those of the reference AI car, or about 3 to 4 m/s²);
- take the pit entry;
- become inactive according to §3.4.6.

What disappears: the picture of the car and the contacts (`Safety Car Collidable`). If the port can load `Hammer_PC.veh` as an AI car, it is more faithful. It is enough to leave it out of the list of the opponents (`apps.c:827`), and the rule of §3.4.4 applies as it is.

### 3.5 Queue law: complements to `spec_drapeaux` §3.4.6

- **Smoothing, uncertainty resolved** (assembly of `sub_423C40`, end of the function). With the target c, the previous output o and the rising step S:
  - if c > o + S: o ← o + S;
  - otherwise, if c ≤ o − 0.1: o ← c;
  - **otherwise: o ← o − 0.1**. The reading was right; it is not a badly decompiled saturation.

  Then o is brought back to 0 if it is negative. Consequence: in steady state, the output oscillates in a sawtooth between c − 0.3 and c m/s. It must be coded as it is.
- **Head of the queue in a formation of type 1** (without safety car): V_ref = 2·Vf and g = 50, hence the target is min(2·Vf + 8, Vf) = **Vf**.
- **Head of the queue in a rolling formation, safety car active**:
  - the target is min(V_ref + 0.2·(g − 10), Vf + g − 20);
  - if g < 20 m, the hard cap V_ref − 4 + 0.1·max(g, 0) is added;
  - g is the signed gap along the lap to the safety car, minus L × (difference of laps). If |gap| < 20 m, it is replaced by the 3D projection on the car's axis.
  - Result: the head settles **about 20 m** behind the safety car, at its speed. If the safety car is behind (g < 0), the head is capped at v_SC − 4 and lets it pass.
- **Head of the queue in a rolling formation, safety car gone in**: V_ref = 2·Vf and g = 50, hence the target is **2·Vf**. The head accelerates at the smoothing step of 0.1 m/s per AI step, that is 4 m/s². **The pack therefore starts to accelerate before the green**, as soon as the safety car has left the track.
- **Followers**: nothing new; they apply V₁ and V₂ on the car to follow and on the one that the row partner follows (§3.3).

### 3.6 Formation then standing start (type 1, question 5)

#### 3.6.1 "Aligned" (reminder, `sub_469F00`, test before the lights)
A car is aligned if:
- its 3D speed is ≤ 1 m/s;
- its distance to the cell is ≤ 2 m;
- its **signed** advance along the cell's axis is ≤ 1.375 m (a step back does not count);
- its heading is aligned (dot product ≥ 0.85).

A car **in the garage or out of the race** always counts as aligned.

#### 3.6.2 Launch of the lights (`sub_484270`, evaluated at each frame of phase 3, except during a skip)
N denotes the number of cars of the field (player included, safety car excluded). The lights are launched as soon as t ≥ t_F + **20 s** and one of the two following conditions holds:
- **all** the cars are aligned;
- at most **⌊N/4⌋** cars are badly aligned, **none** of them has a horizontal speed above 1 m/s (vx² + vz² ≤ 1), and this lasts **more than 10 s in a row**.

The counter of the 10 s adds up with the frame step. It is **reset to zero** at each frame that does not meet the condition, and during the first 20 seconds.

Examples: N = 8 tolerates 2 badly placed cars; N ≤ 3 requires a complete alignment.

#### 3.6.3 Effect of the launch
- Scheduling: first light at **t + 3 s**, green at **t + 3 + 5 + 2u** with u ∈ [0, 1) (already in the port).
- Switch to phase 4. At that moment, **every car not aligned is teleported onto its cell**, speed reset to zero, **player included**. A car in the garage stays in the garage.
- This is what guarantees the start even if the player or an AI is off its cell.

#### 3.6.4 Sequence of the lights (phase 4)
With t₁ the instant of the first light and N_f the number of lights, the number of lights on is:

| Instant | Lights on |
|---|---|
| t < t₁ | 0 |
| t₁ ≤ t < t₁ + 1 | N_f − 4 |
| t₁ + 1 ≤ t < t₁ + 2 | N_f − 3 |
| t₁ + 2 ≤ t < t₁ + 3 | N_f − 2 |
| t₁ + 3 ≤ t < t₁ + 4 | N_f − 1 |
| t ≥ t₁ + 4 | N_f |

Any negative value counts as 0: with N_f < 5, the first lights come on later. All the lights are on at t₁ + 4; the green falls 1 to 3 s later. The green light stays shown for 10 s.

#### 3.6.5 The player during this type of formation
- **He does not drive and stays on his cell**: he is aligned and blocks nothing. The AIs of **his** file that are behind him follow him. This is a deduction from the queue law: they stay on their cells, hence aligned. The others do the lap and come back. The lights start as soon as everyone is aligned, at the earliest at t_F + 20 s.
- **He stops off his cell**: he counts among the badly placed. If the total stays ≤ ⌊N/4⌋, the lights start after 10 s of immobility, then he is teleported onto his cell.
- **He is still moving** (more than 1 m/s, off his cell): **the lights do not start**. This is the original behaviour.
- **He is in the garage or at the monitor**: before the green, the session is paused (§1). A car in the garage counts as aligned and leaves the files at t_F + 4 s.
- From t_F + 15 s, if he is less than 20 m from his cell without being aligned, the message "Not Lined Up Properly" is shown.
- **Skip**: SPACE, see §3.8.

### 3.7 Rolling start (type 2, question 4)

#### 3.7.1 Condition of the green (`sub_486130`, evaluated at each frame of phase 3)
It is evaluated only as long as no green is scheduled and no skip is in progress. Notations: H is the **head of file B**, or that of A if B is empty; s_H is its distance along the lap; v_H its speed. In order, it takes:

1. the safety car is **inactive** (§3.4.6);
2. **s_H ≥ 0.75·L**, the head is in the last quarter of the lap;
3. **launch point**. The position `[TELEPORT]` 1 (the pole's cell) and the nearest waypoint W are taken.
   - This test applies only if this position exists and W is found, and only as long as H is more than 1.75 s from the line, that is s_H < L − 1.75·v_H.
   - s_H is computed relative to W by bringing it back to ±L/2, then **s_H ≥ s_W + D** is required, with D ∈ [50, 100[ m drawn at loading.
4. **s_H + 1.5·v_H ≤ L**: the head is still at least 1.5 s from the line;
5. if the head of A is not H: **s_A + 1.5·v_A ≤ L** too;
6. **t ≥ T_s + 2 s**, that is the files stable for 2 s (§3.3).

If everything is true, the green is **scheduled at t + 1 s**.

In practice, the safety car goes into the pit lane towards the end of the lap. The green falls 1 s after the head has passed the launch point + D, when it is still 1.5 s or more from the line. It depends **neither on the player** (unless he is at the head of a file), **nor on a crossing of the line**.

#### 3.7.2 At the green (`sub_488900`, phase 3)
- Message "Green Flag!" and sound `GreenFlag`.
- **All** the cars switch to status 9 (green given, line not crossed yet); the phase switches to 5.
- The player's rules are initialised: overtaking before the line, player alone.

#### 3.7.3 The AI just before the green
- Mode 17, queue law (§3.5), line according to the parity (§3.3.6).
- The safety car having gone in, the head rises towards 2·Vf at 4 m/s², and the followers follow it.

#### 3.7.4 The AI just after the green
- As soon as the car sees status 9, its speed limit is lifted (500) and it switches to **mode 7**.
- It takes the parity line back, its lateral offset is reset to 0, and a **lock on line changes** is drawn uniformly between **4 and 13.98 s**, in steps of 0.02 s.
- In mode 7, it keeps its file (line 9 if it is in B, 7 otherwise) without a speed limit.
- **When it crosses the line**, it switches to free racing (mode 6); with a single driving line, it takes the dry line back. Its status goes from 9 to 5.
- There are neither start lanes ±2 m nor holding of 100 m: these rules hold only for the standing start.

### 3.8 Skipping the formation and fast rolling start

- **Trigger**:
  - the player's SPACE key, during the phases 0 to 3 (a global state `byte_AB8ADC`, of unresolved meaning, blocks it);
  - in **fast rolling**, automatically at **t_F + 1.5 s**.

  The message "Press SPACE To Skip Formation Lap" is shown as long as the formation is not skipped.
- **Type 1**: the lights are scheduled **at once** (§3.6.3). The switch to phase 4 teleports everyone onto his cell.
- **Type 2**: the message "Skipping Formation Lap ..." is shown for **3 s**, then if there is a position `[TELEPORT]` 1 (`sub_4863B0`):
  - each car that is not in the garage is teleported onto the `[TELEPORT]` of index (grid number − 1), bounded to the table, with a **speed of 0.75·Vf**;
  - its AI is reset: the smoothed output is 2·Vf and the bonus lasts 1 s;
  - the lap counter used by the files is reset to 0;
  - the safety car is **sent back to its place in the pits and deactivated**;
  - the **human player goes under the AI's control** and takes the controls back **3 s later**, with the countdown "Player Control: n seconds".

  The green then follows the rule of §3.7.1. The safety car being inactive, it falls when the head reaches the last quarter of the lap.
- Without `[TELEPORT]`, the type 2 skip does nothing visible and the formation goes on.

### 3.9 Standing start without formation (type 0, question 7)

- No phase 3, no file, no safety car.
- **Phase 4 from the loading**, or at the end of the grid cinematic (≥ 1.5 s). The lights are **scheduled at the first frame**: first light at +3 s, green at **+8 to +10 s**. The first frame of phase 4 gives back the starting view (track cameras left), 3 s before the first light (§3.2).
- **No alignment condition.** The switch to phase 4 puts the badly placed cars back on their cell.
- Then, everything happens as in `spec_drapeaux` §3.6: throttle blips, holding the revs, start lanes ±2 m, false start of the player.

### 3.10 The player during the formation (question 6)

- **Human control by default.** There is no formation autopilot.
- The player can switch his car himself **under the AI's control** ("AI Control"); the AI then drives in formation mode. The only automatic switch is that of the skip of a rolling formation (§3.8, 3 s).
- **Teleport onto his cell**:
  - at the start of the formation, if he is not aligned;
  - at the launch of the lights, if he is not aligned;
  - in type 0, at the switch to phase 4.
- **He is part of the files**: the AIs of his file follow him and may wait for him.
- Messages:
  - "Formation Lap: Stay Behind \<name\> (In Left/Right/Inside/Outside Line)", or "Stay Behind The Safety Car", when his car to follow changes;
  - "Not Lined Up Properly" (§3.6.5).

## 4. Outputs

- **Type of start**: 0, 1, 2, or 2 with the flag "fast".
- **Session phase** (0, 2, 3, 4, 5) and **times**: t_F; t₁ first light; green.
- **Files A and B**: order, car to follow, partner, T_s.
- **Safety car**: position, speed, line 12, active or inactive state.
- **Speed limits of the AI** during the formation (queue law) and **lifting at the green** (mode 7, then 6).
- **Teleports**: onto the cell (start of the formation, lights); onto `[TELEPORT]` at 0.75·Vf (rolling skip).
- **Status 9** for the whole field at the rolling green.
- **Line locks**: 4 to 13.98 s after the rolling green.
- **Messages** (optional): "Begin Formation Lap", "Press SPACE To Skip Formation Lap", "Skipping Formation Lap ...", "Green Flag!", "Stay Behind …", "Not Lined Up Properly".

## 5. Comparison with the port

| Subject | Port (`game`) | Difference |
|---|---|---|
| Default type | `race.c:578`: `track_gdb_value("FormationAndStart", START_FORMATION)` | **Wrong**: the default is 0 (standing without formation). It is the main cause of the "start that never comes" on the tracks without the key. |
| Source of the keys | `track.c:668`: GDB alone | **Missing**: fallback to RFM `DefaultScoring` for `FormationAndStart`, `FormationSpeedKPH`, `RollingStartLoc` and `RacePitKPH` (Panoz.rfm sets `FormationAndStart=2`). |
| Bits of `Force Formation`, value 4 | `race.c:579-584` | Complies. Bit 4 has no effect in the game either. |
| Start of the procedure | `race.c:1001-1014` (`race_start_drive`): field on the grid, player placed, t_F = t, immediate lights in type 0 | Complies in substance: the procedure waits for the player. Minor difference: without a cinematic, the game starts the formation 5 s after the start of the session. |
| Lights in type 0 | `race.c:592-595`, `1013` | Complies: +3 s, then +5 + 2u. |
| Lights in type 1 | `race.c:633-641`: requires `g_left_slot` (player out of 30 m, line 637) and tests **the player alone** | **Wrong**: the condition on the field is needed (§3.6.2, ⌊N/4⌋, 10 s of immobility, counter reset to 0) and `g_left_slot` must be removed. The teleport of the badly placed, player included, at the launch of the lights is also missing. |
| Green in type 2 | `race.c:1157-1162` (`timing`): green when the player crosses the line after 20 s | **Wrong**: condition of §3.7.1, green scheduled 1 s later, independent of the player. |
| Fast rolling | `race.c:1160`: green at the first crossing of the line | **Wrong**: automatic skip at t_F + 1.5 s, 3 s of message, teleport `[TELEPORT]` at 0.75·Vf, 3 s of AI control of the player, then the rule of §3.7.1. |
| Release of the AI | `race.c:1088-1093` passes `release = g_green` to `ai_update`; `ai.c:3066-3069` leaves `ST_GRID` at the green; `ai.c:676-679` (`desired`) returns 0 on the grid | **Missing**: in type 1 and 2, the AI must leave **at the start of the formation** (phase 3). A phase information distinct from the green is needed. |
| Files, car to follow, partner | absent | **Missing** (§3.3), player included |
| Queue law, modes 17, 24, 25, 7 | absent; `choose_line` (`ai.c:1737`) ignores the formation | **Missing** (`spec_drapeaux` §3.4.6 and §3.5, plus §3.5 here) |
| Approach to the cell, realignment every 6 s | absent | **Missing** (`spec_drapeaux` §3.5) |
| Throttle blips and holding the revs at the lights | `ai.c:2818-2856`, `3061-3064` | Done |
| Start lanes ±2 m | `ai.c:2741` (`start_lanes`), called at the green (`ai.c:3041-3045`) | Complies for the standing start; **not to be applied** at the rolling green (mode 7 instead) |
| Safety car | `apps.c:827` excludes `PACECAR` from the opponents; nothing else | **Missing** (§3.4): real vehicle or virtual leader |
| `[AUX]` | not read (`track.c:1485` knows only GRID, TELEPORT and PITS) | **Missing**: start and place of the safety car |
| `[TELEPORT]` | read (`track.c:1585`, `track.h:57`), used outside the race | Reusable for the launch point and the skip |
| Zero grid cell | `track.c:1777` (`track_grid`) | Minor difference: the game extrapolates a zero cell from the cells of rank −2 and −4 |
| Race information for the AI | `ai.h:20-33` (`AiRace`), filled by `race.c:1068-1085` | **To be extended**: phase, type, Vf, Vp, t_F, state and position of the safety car, scheduled green |
| SPACE skip | absent | **Missing** (button of the port) |

## 6. Order of implementation

1. **Default at 0 and RFM fallback** (`race.c:578`, `track.c:668`). It is one line, and it unblocks all the tracks without the key: direct standing start, already working.
2. **Formation lights on the field.**
   - Condition of §3.6.2, player included, parked AIs counted as aligned as long as they have no formation.
   - Teleport of the badly placed at the launch of the lights.
   - Skip by a button.

   At this stage, a formation of type 1 always starts, even if the AI still stays motionless.
3. **"Formation" phase passed to the AI** (extension of `AiRace`) and departure of the AI at t_F. Then **files A/B**: construction, car to follow, partner, T_s (§3.3).
4. **Queue law in a separate module.** It includes the confirmed smoothing and the head without safety car (Vf in type 1, 2·Vf in type 2); it will serve again for the yellow.
5. **Complete formation of type 1**: modes 25 and 24, lines by parity with the byte of §3.3.6, approach to the cell, realignment every 6 s (`spec_drapeaux` §3.5).
6. **Rolling start**:
   - safety car, real or virtual (§3.4): AUX 0 or 1, line 12, cap max(Vf, 0.9·Vp), pit entry, end of service at L − 2v;
   - mode 17;
   - green according to §3.7.1 with D and `[TELEPORT]`;
   - mode 7 and lock of 4 to 14 s.
7. **Fast rolling and type 2 skip** (§3.8): teleport `[TELEPORT]` at 0.75·Vf, AI control of the player for 3 s.
8. Optional: grid cinematic, messages, green light shown for 10 s.

## 7. Uncertainties

- **`RollingStartLoc` ≠ 0** (Orchard Lake and Jacksonville): the only effect found is that the safety car starts from `[AUX]` 1, its place in the pits.
  - **Resolved on 15 November 2026** (`spec_safetycar.md` §3.3.8, read in the exe, high certainty): it goes out through the lane. Its waypoints are searched for again at its exit: the nearest point of the lane (branch 1) when it is in the pits. The pit request it makes again at each frame does not stop it at its place: the approach to the place is armed only after a pass on the track. It therefore goes down the lane at Vf to its exit, drives on the track to the entry, takes the lane again and stops leading according to §3.4.6 (at Orchard Lake towards s ≈ 2,860 m, at 2·v from the line). It does not stay at its place.
  - If it comes out behind the head, the head is capped at v_SC − 4 until the safety car passes it. At Orchard Lake and at Jacksonville, its place is in front of the grid in lap distance: the head follows it from the start.
- **Mode of the safety car** at the very start of the formation: the phase reset first gives it mode 17. From the next frame, the pit request puts it in the mode "towards the pits". The law of §3.4.4 assumes this second mode; it is consistent with a realistic leader.
- **Pause at the monitor**: `sub_4BC7C0` shows the pause and the reset when the player leaves his car before the green. The state before the very first "Race!" was not traced back to the main loop. The session clock is advanced, statically, only by the accelerated simulation.
- **Event manager**: the actual switch to phase 3 or 4 and the setting of the times (t₁, green) go through a message (`sub_491BB0`, `sub_4843F0`, `sub_4844A0`). It is assumed that in single player it is handled in the same frame.
- **Lateral vector n** of the waypoint (fields 16 to 18): it is interpreted as the "right" vector, for consistency with the Left/Right messages. The test of §3.3.1 depends on it only through its sign.
- **Sign of the byte "side of the pole"**: the formula is sure; the left/right correspondence depends on the world's frame. The simplest is to copy it as it is.
- **State "in the garage / out of the race"** (byte of the car): its meaning is deduced from the use (aligned by default, removed from the files, placed in the garage). Its writer was not read.
- **Player motionless on the grid in type 1**: the blocking of the AIs of his file behind him is deduced from the queue law, with a floor of 5 m/s and the traffic logic. The game does not test it explicitly.
- **Resolved by this note**:
  - smoothing downwards (§3.5);
  - AI step (§1);
  - origin of the byte "side of the pole" (§3.3.6);
  - rolling green (§3.7);
  - speed law of the safety car (§3.4.4);
  - order of the files (§3.3).

  Still open in `spec_drapeaux`: t* of mode 21, request at 1.5·Vf, R_a and R_b, holding of 50 m, status 10 and cool-down lap.

### Binary landmarks (checking only)

- **Steward** (global object at `0x9D4A70`):
  - fields: +204 type of start, +256 Vf, +252 Vp, +264 place of start, +180/+184/+188 times, +208 D, +212 skip, +228 SPACE, +234 fast, +376 first light, +380 N_f;
  - functions: reloading `sub_489470`, decisions `sub_48B200`, clock of the phases `sub_488900`, change of phase `sub_464AE0`, formation lights `sub_484270`, scheduling of the lights `sub_4844A0`, rolling green `sub_486130`, rolling skip `sub_4863B0`, upkeep of the files `sub_486690`, alignment `sub_469F00`, starting position `sub_486A50`, replacement `sub_47FA60`.
- **Files** (steward object + 0x758, file A at +4, file B at +0x348): construction `sub_486800` (`sub_484F30` for A, `sub_484F50` for B, insertion `sub_484A30`), car to follow `sub_481D70`, access `sub_481C40`, `sub_481C80`, `sub_481CB0`, `sub_4822F0`, `sub_482320`, `sub_482390`, `sub_4823C0`, `sub_4823F0`, removal `sub_482250`.
- **Safety car** (state at `0xB21C94`, vehicle through `off_734768`): loading `sub_4709A0`, activation `sub_5B2B20`, update `sub_5B2BA0`, end of service `sub_5B2910`, pit request `sub_4277C0`.
- **AI**: loop `sub_4318C0` (40 Hz from `sub_4625A0`), reset `sub_42D560`, phase to mode `sub_427E40`, queue law `sub_423C40`, side of the pole `sub_41BF10`.
- **AIW**: `[AUX]` read by `sub_41B740`, `[TELEPORT]` by `sub_41B7C0`, `[GRID]` by `sub_41B4E0`.
- **Player**: AI/human switch `sub_47F710`, return to the monitor `sub_4BC7C0`.

## 8. Complements of 16 November 2026, third visit (copy `p2_3`)

### 8.1 Reconnaissance laps (phase 1) [H unless stated]

- **Options of the PLR** (record reread, `sub_4540C0`, `sub_447020`): `Recon Pit Open` (integer, default 300, bounds 30 to 900, value `dword_75314C`), `Recon Pit Closed` (default **150**, 30 to 900, `dword_753170`), `Recon Timer` (boolean, default **1**, "Whether timer is displayed in message box", `byte_753194`), `Reconnaissance` per mode (current value `dword_7531F4`). The game reads `Reconnaissance` only as "non-zero": the number of laps is read nowhere (five readers, all tests against 0).
- **Setting up** (`sub_489470`, race): with the reconnaissance, phase 0, start (+180) **30 s**, end (+188) = 30 + `Recon Pit Open` + `Recon Pit Closed`, pit exit light red. The cars are put **in the garage**: the choice of the place (`sub_486A50`) takes the grid in phase 0 only without reconnaissance.
- **Phase 0 → 1** (`sub_488900`): at 30 s, phase 1 and exit light open (0). The change of phase puts no car back (`sub_464AE0` does not handle phase 1) and resets no AI.
- **Phase 1**: starting lights = the number of minutes left (5 beyond 240 s, 4 beyond 180, 3 beyond 120, 2 beyond 60, otherwise 1; never more than `NumStartingLights`). As long as `Recon Pit Open` + 30 − t ≥ 0: with `Recon Timer`, "Time until pit closes: mm:ss" (the time + 1 s, `sub_483140`; the text of the previous second removed). Then exit light red, the text removed once, and with `Recon Timer` the time left "mm:ss". 15 s before the end, without a cinematic, `sub_4888D0` frees an object of the steward (+168, probably that of the cinematic [M]: without effect on the rules). At the end: the text removed; cinematic → phase 2 (300 s); standing start (type 0) → the lights at once (`sub_4844A0`); types 1 and 2 → phase 3, start = the hour, end infinite.
- **The AI during the reconnaissance**: it **stays in the garage**. Its mode is that of the repair (0, `sub_425AC0`, `sub_430000`), which nothing changes in phase 1: the switch 0 → 1 resets nobody, and only the modes 12 and 13 read the permission to go out (`sub_55D530`). The rule "phase 1 → mode 17 (rolling) or 25 (towards the cell, formation)" of `sub_427E40` serves only a car reset during phase 1: the player's car given to the AI (`sub_47F710` → `sub_42D560`), which then drives towards its cell (formation) or in the queue (rolling); in a standing start without formation, its mode stays the previous one.
- **At the end**: the switch to phase 3 or 4 puts each badly aligned car on its cell (`sub_464AE0`, `sub_47FA60`), player included (if he is at the monitor, his car is put too; taking the wheel back more than 2 s after the start of the formation: in the garage, `sub_486A50`).
- **Monitor** (`sub_4BC7C0`): with the reconnaissance, going back to the monitor before the green **does not restart** the race; the car goes back to the garage.
- **Space in phases 0 and 1** (`sub_48B200`): moves on to what follows (cinematic, or formation, or lights) without waiting for the end.

### 8.2 Skipping the formation, complements [H]

- The key: `(dword_AB1CC0 & 1)`, the "pressed" byte (bit 2) of key 0x39 (Space) of the keyboard's array, and `byte_AB8ADC` zero; it sets the steward's byte +228, kept until the restart of the session, in a race only.
- Phase 3 (`sub_48B200`), when no skip is in progress (+212 = +∞) and no green or light is scheduled (+188 = +∞): Space, or the fast rolling (+234) 1.5 s after the start of the formation → "Press SPACE To Skip Formation Lap" and "Beginning Formation Lap" removed; formation before a standing start: the lights at once (`sub_4844A0`, switch to phase 4 which puts everyone on his cell); rolling start: skip at t + 3 (+212). Otherwise the message "Press SPACE To Skip Formation Lap" (level 3) is set again at each frame. The tests of the rolling green and of the lights do not run during a skip.
- Phase 3 (`sub_488900`): until the hour of the skip, "Skipping Formation Lap ..." (level 3); at the hour, the message removed, +212 = −∞ (no more skip or message afterwards), then `sub_4863B0`. At the rolling green, "Press SPACE To Skip Formation Lap" is removed.
- `sub_4863B0`: only if the position `[TELEPORT]` 0 is not zero. The player's car in type 0 without a pending switch: switch to the AI (`sub_47F710`) and return at t + 3.0 s (not `Driver Hotswap Delay`). Each car of the field: `[TELEPORT]` of index (grid number − 1), bounded to [0; number of cars − 1]; out of its garage, put without adjustment to the ground (`sub_59C540(…, 0)`), at 0.75 Vf forwards (`sub_5A1100`), lane exit "not true" (`sub_560490(0)`), timing sector 2; for all, queue counter at 0 and AI reset (`sub_42D560(0)`: smoothed output 2 Vf, bonus 1 s, nearest point of the loop, mode of the phase). Safety car: end of service and deactivated.
- `Begin Formation Lap` is shown at the switch to phase 3 only with `Recon Timer` (`sub_464AE0`).

### 8.3 Port (rfvita, branch of the third visit)

Ported: §8.1 (`race.c` `recon_step`, `race_procedure_begin`, `pit_exit_open`, `race_start_lights`, `game_phase` 0 and 1, `race_stop_drive`) and §8.2 (`race.c` `skip_step`, `skip_rolling`, `form_lights`; `ai.c` `ai_form_skip`; `physics.c` `phys_set_forward_speed`). Difference of the port: without a cinematic, the end of the reconnaissance goes directly to the formation or to the lights (like the start without reconnaissance); a player's car given to the AI at the end of the reconnaissance is given back to the player to be put down (`ai_drop`). Key: Space on the PC; on the Vita, the rear touch pad (line `~Skip Formation Pad` of `port.h`, no button being free in a race). Test words `skipform`, `form4`, `recon`.

## 9. The formation's states in the reconnaissance: states 17 and 25 in phase 1 (21 November 2026, copy `p2_3`) [H unless stated]

The reconnaissance (§8.1) keeps the field's AI in its garages. The formation's states 17 and 25 still exist in phase 1,
for one car only: the one whose AI is reset during that phase. This section gives the rule for it, and three points of
the formation (phase 3) that the same reading settles.

### 9.1 When the states begin

- **Who.** The reset of the AI (`sub_42D560`) takes the state from the session's phase (`sub_427E40`). Its callers are
  Toggle AI Control (`sub_47F710`), the change of phase (`sub_464AE0`: phases 0, 2, 3 and 4, never 1), the skip of the
  formation (`sub_4863B0`, phase 3) and the waiting state 0 at the green (`sub_430FC0`, phase 5). In phase 1 only the
  **player's car handed to the AI** gets a reset; the field's cars stay in their garages in state 0 (§8.1).
- **Which state.** In phases 1 and 3 (`sub_427E40`):
  - rolling start (type 2): **17**;
  - formation then standing start (type 1): **25**, and the car's **grid slot is aimed at**: the field `0x57BC` takes
    the waypoint of the slot (§9.2), with its lap distance and an approach distance of 40 m, and the car's wanted branch
    (`0x5904`) becomes the slot's branch;
  - standing start (type 0): nothing, the state stays.
- The same holds in phase 3: a car handed to the AI during the formation before a standing start goes to **25 at
  once**, its slot aimed, and not to 24 (24 comes only from the waiting state 0, through 20: §1 of `spec_formation_stop`).
- **What the reset leaves.** With the index −1 (the toggle), the reset does not touch the file law's smoothed output
  o (`0x3F04`) nor t_boost (`0x3E74`): they keep what the last placement gave (`sub_4304B0`: o = 99,999.9, t_boost = 0).
  Only the reset with a placement index (the skip) sets o = 2·Vf and t_boost = t + 1.
- **Where.** In its garage or in the lane, the garage exit (11) and the lane state (9) are given only from the state 6
  (`spec_controle_ia` §13.1): a car in 17 or 25 leaves its garage on the pit branch's waypoints, without the straight
  exit, in the formation's state. Its line speed is 500 at each step (no lane limit); only the walk's speed point of the
  lane (`wp_wpse`) keeps Vp there.

### 9.2 What the car does in 17 and 25 (`sub_42C020`)

- At each step: the lateral offset is 0, the **parity line** (7 or 9 by the grid number and the pole side byte, §3.3.6)
  is set directly, and A = **file law** (`sub_423C40`) + 2·(t_boost − t) while t < t_boost.
- The pack: anti-contact only in 17, nothing in 25 (`spec_formation_stop` §2.2). The anti-contact rule can still take a
  17 into 22 (then 7 with no caution, then 6 at the line: `spec_peloton`).
- **The slot's waypoint.** `sub_41B270(n)` returns the last waypoint of the AIW whose branch (`wp_branchID`) is n, or
  nothing; n is the grid number + the AIW's `pitlanes`. The AIWs of the formation's tracks give each grid slot a branch
  of **one waypoint** placed on the slot: Barcelona_GP, `pitlanes=1`, branches 2 to 25 for slots 1 to 24, each point
  exactly on its `[GRID]` position, its `WP_PTRS` (point of the main loop it hangs from, itself, none); the point of the
  main loop before it names it as its third pointer. The AIW's reader (`sub_41CFE0`) is the only writer of the branch
  field: the game makes no such point. An AIW without them (Brianza_JR: branches 0 and 1 only) gives **no aimed slot**:
  `0x57BC` stays 0.
- **The way to it.** The car's waypoint step and its braking walk take a point's third pointer when the branch it leads
  to is the car's wanted branch (`sub_4215B0`; the same rule takes the pit lane). With its slot aimed, the car enters
  the slot's point from the main point it hangs from, ahead of the slot; that point is its own next: the car's
  waypoint stays there, and the walk ends there.
- **The aimed slot**, whatever the state (`sub_429D50` reads `0x57BC`, not the state): the braking walk has no
  low-speed threshold and treats the slot's waypoint as a limit of **0 m/s**. The approach that sets the car on its slot
  (state 1, the slot no longer aimed) needs, besides the aimed slot, the record's byte `0x3DD9` and **phase 3**. The byte
  is set by the crossing of the first intermediate in a race in phase 3 (`sub_46A5C0`), for the car's record whoever
  drives it.
- Status 9 (the green given) takes 17 and 25 to 7: it never comes in phase 1.

**Consequence in phase 1** (computed, not observed):
- 25 on the track, on an AIW with the slots' branches: the car drives at the file law on its parity line, enters its
  slot's point at its next pass, **stops there and stays** (no approach before phase 3; its recovery is undone by the
  line set again at each step). Without them: it drives on at the file law.
- Handed over on its slot during the formation (phase 3): the car is past the point its slot hangs from; it drives its
  lap and stops on its slot at the next pass (approach), as a car of the field.
- 17: the car drives on its parity line at the file law, lap after lap, until the end of the reconnaissance.

### 9.3 The file law in phase 1

- **The files** are those of the race's loading (`sub_486800`, whose only caller is `sub_489470`): every car by its
  place (the grid order), the cars in their garages included, each following the one before it in its file, the heads
  following −2 (§3.3). Nothing keeps them up before the formation: the upkeep (`sub_486690`: the car to follow
  recomputed each second, the cars in the garage removed after t_F + 4 s) is called by the steward in phase 3 only
  (`sub_48B200`; the caution has its own from its state 2), and an insertion recomputes the chain only in multiplayer.
- **The safety car** is inactive (it is activated at the start of a rolling formation only): no leader.
- **Head of a file** (rank 0): V_ref = 2·Vf and g = 50, or, on the main loop, g = min(50, ŝ + 15), ŝ being the gap
  along the lap to its row partner (the partner's AI lap distance `0x5974`, in its garage too, brought into ±L/2). The
  cap at Vf of a head before a standing start holds only **in phase 3** (`sub_423C40` tests type 1 and phase 3): in
  phase 1 the target is min(2·Vf + 0.2·(g − 10), 2·Vf), with the hard cap 2·Vf − 4 + 0.1·max(g, 0) below g = 20 m.
- **Follower** (rank ≥ 1): the car it follows is the car before it in its file, standing in its garage: V_L = 0, a_L = 0,
  and d is the signed cumulative gap (`sub_468500`: laps × L + s of the followed car's place, its queue counter 0, less
  the car's own) on the main loop, the 3D distance between the two cars off it or when 0 ≤ d < 50 m. Then V₁ = 0.4·(d −
  (ℓ + 2 + 2·V)); V₂ is the same law on the car that the row partner follows (+3 m); c = min(V₁, V₂, 2·Vf), floor 5 m/s.
  `sub_468500` drops the gap only for a remote car (type 2) gone for 0.8 s: never in single player.
- The queue counter counts each crossing of the line in every phase (`spec_safetycar` §3.5.1). Past the car's first
  crossing, d is below −L and the follower stays at the floor.

**Consequence** (computed, not observed): handed over in its garage, a follower leaves at the floor when the car before
it is parked near (V₁ grows with the 3D distance to it, 0.4 m/s per metre), then on the track crawls at the floor,
about 4.85 m/s, wherever the place of the car it follows is behind it along the lap; the pole and the second of the grid
(the heads) drive at 2·Vf, slowed down where their row partner's place is behind them along the lap.

### 9.4 When they end

- **The pit exit's line** (event 5, `sub_4292C0`, every phase): 17 and 20 stay; any other state of a car that drives
  (25 and 24 included) becomes **6** (the yellow at most 1; otherwise 21) with a forced request of the line 9 or 7 (the
  side of its stall), line speed 500. The aimed slot **stays**: `0x57BC` is written only by `sub_427E40`, event 1 of
  `sub_4292C0` (24 → 25), the end of the approach in `sub_429D50` and the placement `sub_4304B0`. In 6 the walk still
  brakes to 0 at the slot's waypoint, has no low-speed threshold, and the car takes its slot's branch. Consequence
  (computed): handed over in its garage during the reconnaissance of a race with a formation, the car leaves its garage
  in 25, races in 6 from the exit line and stops on its slot at its next pass.
- **The pit entry's line** (event 4) outside phase 3: a car in any state but 0 goes to 9 (into the pits).
- **The line** (event 1): only 24 becomes 25; 17 and 25 do not change.
- **The end of the reconnaissance** (phase 2, 3 or 4, `sub_464AE0`): the placement puts the car on its slot, its AI's
  state 0, no slot aimed; the formation follows (§3.2).
- The player taking the car back.

### 9.5 Port (rfvita, 21 November 2026)

- `ai.c` `ai_files_load` (the files of the loading, called by `race.c` `start_session` for a formation or a rolling
  start; the parked cars' places taken once; `Bot.gnum`, the grid place of a car in its garage), `files_make` (shared
  with `ai_form_begin`), `law_ok` (no upkeep before the formation: the file law reads a parked car), `pl_reset` (17,
  or 25 with the slot aimed, in phases 1 and 3), `pit_out_line` (24 and 25 to 6, the slot kept), `slot_approach` (the
  aimed slot, the byte, phase 3), `slot_wp_of` and `slot_into` (the slot's one-point branch, `track_pitlanes`), the
  car's step (`advance`, `follow_next`) and the walk (`walk_follow_next`, `WalkIn.slot_on`, `slot_stub`) into it,
  `player_line` (the player's record byte, `g_fpl.sec1`), `pl_bot_make`, `ai_player_session`, `ai_player_to_slot` (the
  slot's waypoint of the player's car; o = 99,999.9 and no slot at each placement).
- Before: in phase 1 the player's car handed to the AI raced in 6 from its garage (the port had no formation outside
  the formation); in phase 3 a car handed over took 24 (the port's own step through the line); its slot's waypoint
  was waypoint 0; its file law started from 0 m/s per step instead of the placement's 99,999.9; a 24 or 25 kept its
  state across the pit exit's line; the slot's zero limit and the approach followed the state 25, not the aimed slot;
  the slot's waypoint was the main loop's point nearest the slot (every car of the formation).
- Kept: on an AIW without the slots' branches the port's stand-in, the main loop's point nearest the slot, aimed as
  before (the game aims at none there: §9.6; replaced on 23 November 2026 by the port's choice of §9.7); the partner's
  AI lap distance (`0x5974`) read as the port's lap distance at the car's place (as in the formation).

### 9.6 Uncertainties and the test to ask

- The behaviour of §9.2 to §9.4 is computed from the laws; it was not observed. Test in the real game (a quick race with
  `Reconnaissance` set, the AI field, the telemetry plugin): with `Formation Lap` = 2 (rolling), once the pit exit is
  open, hand the car to the AI (I) in its garage, from a grid place other than the first two, and record 2 minutes
  (expected: about 17 km/h on the track, on the line of its grid side); again
  from the pole (expected: up to 2·Vf, 160 km/h at 80 km/h of formation speed); with `Formation Lap` = 1, hand it over on
  the track (expected: it drives to its grid slot and stops at it) and in its garage (expected: out in the formation's
  state, then racing from the pit exit's line, then a stop on its grid slot at its next pass); during the formation
  before a standing start, hand it over on its slot before moving (expected: it drives its lap and stops on its slot).
- **Brianza_JR** (no slot branch in its AIW): with `Formation Lap` = 1 (formation then standing start) and the AI
  field, do the AIs stop on their grid slots at the end of the formation lap, and do the lights come? By the reading
  they cannot (no aimed slot, no approach), and the lights wait for the field to be lined up (§3.6.2). Seen on
  23 November 2026 (recording 042): they do not stop; §9.7.

### 9.7 A formation before a standing start on an AIW without the slots' branches: the real game (recording 042) and the port's choice (23 November 2026, copy `p2_crew`) [H unless stated]

**The real game's recording 042** (`rfvita_scor_042.csv`, `rfvita_telem_042.csv`: SRGrandPrix05, Brianza_JR,
`Formation Lap` 1, 9 AIs, the player's car handed to the AI from the grid walk; the GDB's `FormationSpeedKPH` 100,
Vf = 27.78 m/s):
- phase 2 to 4.0 s, then phase 3 (the player's car's first throttle at 4.08 s: the 2nd AI step after t_F);
- the ten cars drive lap after lap at Vf (27.4 to 28.9 m/s at 50, 100, 150 and 195 s); none slows down for its slot
  or stops on it; the pole crosses the line at 101.0 s and 194.0 s (laps of 93 s, L ≈ 2,415 m); 5,004 to 5,043 m
  covered from t_F to 199.5 s;
- at **199.64 s** (195.6 s after t_F, in the third lap, the player's car 166 m past the line) the ten cars are set on
  their slots, at rest (the player's car jumps 236 m): the placing of the switch to phase 4 (§3.6.3); the green comes
  at 209.4 s (the player's car's AI lets go of its pedals; the scoring stream: phase 4 at 200.0 s, phase 5 at
  209.5 s), 9.8 s later, within the 8 to 10 s of §3.6.3; until then every car stands on its slot;
- the 17 to 19 m/s at the end of the file (226 s) are the race's first lap, not the formation.

**Why phase 4 at 199.6 s** (read again in the exe): in phase 3 of a type 1 start, `sub_48B200` schedules the lights
(`sub_4844A0`) by two ways only:
1. `sub_484270` (§3.6.2): from t_F + 20 s, every car lined up (`sub_469F00`), or at most ⌊N/4⌋ not lined up, all under
   1 m/s, for more than 10 s in a row. Not possible here: the ten cars drove at 27.7 m/s;
2. the steward's byte +228: set only in `sub_48B200`, at the key 0x39 (Space) pressed (`dword_AB1CC0` bit 1,
   `byte_AB1DFD` bit 2, `byte_AB8ADC` zero); cleared at the loading (`sub_489470`) and by the two phase messages
   (`sub_484450`, `sub_484560`). The fast rolling start's automatic skip (+234) holds for type 2 only.

No maximum delay: neither `sub_48B200` nor the phases' clock (`sub_488900`, case 3: the starting view, the lights off,
"Not Lined Up Properly" after t_F + 15 s, the rolling skip) counts the formation's length; the other switches to phase 4
(`sub_464AE0(4)`) are the lights' message (`sub_484560`, after `sub_4844A0`) and the end of the grid walk or of the
reconnaissance of a standing start without formation (`sub_488900`, type 0). So the formation of 042 was ended by
Space, 195.6 s after it began [M: to be confirmed by the user].

**The game's rule (`~AI Parks On Its Grid Slot` at 0)**: on an AIW without the slots' branches (Brianza_JR: branches 0
and 1 only) no car aims at its slot (`sub_41B270` finds none, `0x57BC` stays 0): in 25 past the line it drives at the
file law (Vf at a file's head), with no zero limit and no approach, lap after lap, until the placing of phase 4; the
lights come only with Space. A human player stopped on his slot counts as lined up, but the AIs driving hold the
⌊N/4⌋ rule back. At the switch to phase 4 every car not lined up is set on its slot at rest; the green 8 to 10 s later.

**The port's choice (`~AI Parks On Its Grid Slot` at 1, the user's decision of 23 November 2026, PC and Vita)**: "the
formation lap, then everyone parks on his slot; once everyone is ready, the start begins". A slot without its branch is
aimed at as if the AIW had its one-point branch:
- the slot's point is the slot itself (`track_grid`, the place the port takes for the starting grid), hung from the
  main loop's point before it (the one whose segment to its next holds the slot), as the AIWs with branches hang theirs;
- a car that passes that point with its slot aimed at goes into the branch: its braking walk makes a last step to the
  slot (the straight distance, less at the first step what the car has covered past the point; the factor 0.25 of a
  step off the line), limit 0 m/s, and ends there; no low-speed threshold of the walk while the slot is aimed at;
- the game's approach sets it there (§9.2, `spec_formation_stop` §6: the slot's latitude in the last 40 m, 0.8 × the
  distance in the last 10 m, the stop under 0.5 m, state 1);
- in the formation's phase the speed down to the slot is the port's own profile (`~AI Grid Park Deceleration`, 2 m/s²
  from Vf to 2 m/s, 6 m at that pace, a stop at 1 m/s² 0.25 m short), a ceiling with the file law in place of the walk's
  last step braking at full rate and of the approach's speed law; the car is set on its slot under 0.1 m/s and counts as
  lined up only then (manual, "Formation before a standing start on an AIW without the slots' branches: the real game
  and the port's choice"); at 0 the walk's step and the approach above;
- a car that gets its slot past that point (at the line's crossing, or handed to the AI on its slot) sees it only at its
  next pass, as a car past the point a branch hangs from;
- the lights follow the game's rule (§3.6.2): they come once the whole field is lined up (or ⌊N/4⌋ still for 10 s);
  the human player stops on his slot himself.

What still differs from a real branch: the car's waypoints stay the main loop's (its steering aims along the line; the
slot's latitude is imposed in the last 40 m); in phase 1 (the reconnaissance, no approach) a car handed to the AI slows
down to its slot, then drives on, and is set on its slot at the reconnaissance's end. A slot with its branch follows
the game's rule whatever the value.

**Port** (rfvita, 23 November 2026): `port.h` `PORT_AI_PARKS_ON_GRID_SLOT`; `ai.c` `slot_wp_of` (a slot without its
branch: the point it hangs from, `Bot.slot_pos`; −1 at 0), `advance` (`Bot.slot_in`), `plan_walk` (the last step,
`WalkIn.slot_in`, `slot_pos`), the line's event and `pl_reset` (the slot aimed at only when there is one), `slot_note`
(the journal's "slot:" line); `race.c` `form_lights` (the "formation:" line), the test word `skipform=S`. Before: the
port's stand-in, the main loop's point nearest the slot, aimed at with its zero limit: the player's car handed to the
AI on its slot, past that point, stood still (about 100 s at Brianza_JR), the lights at 191 s instead of 105 s.

**The test to ask**: 042 again without touching the keyboard for 6 minutes (`Formation Lap` 1, the AI driving from the
formation): the formation should go on for ever; then Space, and the lights come (the skip of §3.8).
