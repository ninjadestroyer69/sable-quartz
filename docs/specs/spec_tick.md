# Clean-room specification: AI tick, order of the operations, state machine, coverage audit (rFactor 1)

Source: `rFactor.exe` 1.255, private copy of the IDA database (decompilation and disassembly read for the behaviour only). The `sub_XXXXXX` and the offsets `0xNNNN` (in the AI object of a car) are **landmarks**, not things to reproduce.

Neighbouring notes: `spec_erreurs.md`, `spec_garage.md`, `spec_drapeaux.md`, `spec_formation.md`, `spec_peloton.md`, `spec_stands.md`, `spec_ai_physics.md`, `spec_hdvkeys.md`, `spec_contact.md`, `spec_placement.md`. Being written in parallel: `spec_steer.md` (tracking of the waypoint, bounds, lateral target, steering, choice of line) and `spec_speed.md` (aimed speed, pedals, gearbox). This note does not repeat them. (Corrected on 22 November 2026: both are written and translated; the "(in progress)" of the tables of §1 is dropped.)

---

## 0. What to remember

Corrected on 22 November 2026: the sentences "The port …" of points 1 to 3 and 5 and the table of §5 are the port of the time of the reading (an `ai.c` of 3,506 lines), kept as history. Today the controller runs at a fixed 40 Hz (`ai.c` `AI_TICK` 0.025, the accumulator `g_tick_acc`), a line request starts a fade (`fade_w`, `fade_rate`), and the port still has its five states `ST_*`, from which, with its flags, it takes the game's states that it ports (8, 9, 17, 19, 21…: `lane_state8` and the comments of `ai.c`).

1. **The AI controller runs at a fixed 40 Hz, not at the frame rate.** The simulation advances by steps of 1/360 s; one time in nine, a general pass processes all the cars in this order: tracking of the waypoint of **all** the cars, sorting by distance on the lap, controller of **all** the cars, physics of **all**, then contacts. The port calls `ai_update` at **60 Hz** (`main.c:508`, `race.c:1100`) and chains controller then physics car by car. All the "per step" constants of the PC (0.025 and 0.07 m of lateral step, 0.02 m of return of the start lane, 0.005 and 0.0005 of line fade, +5/−1 of the slide counter, smoothings over three steps, bands 2·dt) are therefore applied **1.5 times too often**: the aimed latitude moves 1.5 times too fast. It is the most important structural gap for the zigzag.
2. **The PC never changes line at once.** A line request starts a **fade** of the line latitude, from the latitude aimed at the previous tick to the new line, in 1/rate ticks (0.005 → 5 s; 0.0005 → 50 s), with a distance to the new line that can only decrease (§4.2). The port sets `b->line` directly (`ai.c:1796`) and the target jumps.
3. **Order of the PC tick**: timers → reset of the caps → state machine (aim slot, line fade) → mistakes → neighbours → planner → bounds → pack → lateral → steering → pedals → throttle cap at the last gear → target ≤ B → gearbox → slide/being stuck/recovery and preferred line → smoothing and output. The port does the recovery, the choice of line and the pack **before** the planner and the steering, and the mistakes after the pack (§2.2, §5).
4. **Behaviours not covered elsewhere**, described in §4: throttle cap at the last gear (0.65 + 0.35·pace), line fade, "full-width" marks under caution and instant t* (2 s after the last entry into the queue), start-lane counter 100 m then 50 m at the line, internal settings of state 8, memory of opponents at the green for one car in four, **automatic recovery `CrashRecovery`** at 8 Hz (car turned over put back on its wheels, car in the air or off any surface brought back to its last sound position), AI grip recomputed at 1 Hz, soft cut at the limiter in the AI physics.
5. **State machine**: 26 possible values, of which 20 are used. States 12 and 13 return "I am not driving" (steering 0, brake 1, throttle 0, without smoothing); states 0 to 4 go through a separate stop handler (`sub_430FC0`) but keep the smoothing; all the others drive. The port has only five states (`ST_GRID`, `ST_GARAGE`, `ST_PIT`, `ST_STOP`, `ST_TRACK`) and a few flags (§3, §5).

---

## 1. Call tree with coverage

Depth pushed down to the functions that write the AI driver's state or its commands. "Here" refers to a section of this note. "NOT COVERED" = no note describes the behaviour; the uncovered ones that affect the driving are described in §4.

### 1.1 World loop (`sub_4625A0`, called at each frame)

| Function | Role | Coverage |
|---|---|---|
| `sub_4625A0` | Catches up the clock by steps of 1/360 s (at most 181 steps); step not a multiple of 9: physics of the human player only; multiple of 9: general pass below | Here §2.1; `spec_contact.md` §1.1 |
| → `sub_425CC0` (safety car, then each car) | Tracking of the current waypoint, latitude, on-track indicator, ratio v/expected speed, t_ok, start-lane counter, first obstacle marks | `spec_steer.md`; `spec_erreurs.md` §3.6 (marks); `spec_drapeaux.md` §3.6 (100 m) |
| → `sub_420FA0` | Insertion sort of the linked list of the cars by distance on the lap (from 6 cars) | Here §4.12 (serves `sub_422720`) |
| → reset to 1 of a byte in 104 records of 120 bytes (`unk_74B708`) | Not identified | NOT COVERED (Uncertainties) |
| → `sub_4318C0` (safety car, then each car) | AI controller of a car | Here §1.2, §2.2 |
| → `sub_4441B0` → `sub_443F20` → `sub_5A7520` → `sub_5A1290` | Advances all the objects of the collision set up to the current instant; for an AI car, one AI physics step of 1/40 s | `spec_ai_physics.md` §2; here §2.4 |
| → `sub_5A7BD0` (each car) | Contact detection and response | `spec_contact.md` |
| → `sub_59B9E0` (each car, if a global flag is zero) | Outside the AI (also called by the rendering) | Out of scope |
| → `sub_5A6490(1,0)`, every 360 steps (1 Hz) | AI car: AI grip of each wheel (`sub_59E800`) with a step of 1 s; counter of distance covered | `spec_ai_physics.md` §2.5 (**correction: 1 Hz, not each tick**, here §4.10) |
| → `sub_45FA80`, `sub_5A6E50(0,125)`, `sub_59B790(0,125)`, every 45 steps (8 Hz) | `sub_5A6E50`: automatic recovery `CrashRecovery`; `sub_59B790` (AI cars only): brake temperatures | **NOT COVERED** → here §4.8 and §4.9 |
| → `sub_46B7D0(0,025)` if the player is human | Flags and sanctions of the player | `spec_drapeaux.md` §3.2 |

### 1.2 Controller per car (`sub_4318C0`)

| Depth | Function | Role | Coverage |
|---|---|---|---|
| 1 | `sub_4318C0` | AI tick: prologue, human → AI transition, stop/driving routing, driving sequence, cap at the last gear, smoothing and output | Here §2.2, §4.1, §4.5 |
| 2 | `sub_422EA0` | Latitude of a line (5 to 12, or recovery edge 0/1) at a waypoint, plus offset, plus weave, bounded to the road outside qualifying | `spec_erreurs.md` §3.5, §3.10; PORTING §14 |
| 3 | `sub_432510` | Inner and outer latitudes of a waypoint (`LaneSpacing`, locked latitudes) | PORTING §14; `spec_steer.md` |
| 2 | `sub_423890` | Line change request (refusal, storage of the old line and of the starting offset of the fade, hold) | `spec_peloton.md` §4.12; `spec_steer.md`; effect of the fade: here §4.2 |
| 2 | `sub_47FC20` | "This car is the local player's" | Utility |
| 2 | `sub_4316E0` | Timers: decision 2 s after the line; rise of the weave ρ; checks every 5 s | `spec_stands.md` §1; `spec_erreurs.md` §1; here §2.2 |
| 3 | `sub_41C150` | Track learning mode (test day, one AI) | Not applicable in a race |
| 3 | `sub_4277C0` | Pit request (refused if state 8/9, on the lane except the safety car, or pits closed; state 14 under caution, otherwise 8) | `spec_stands.md` §3.7; here §3.3 |
| 3 | `sub_4314E0` → `sub_42BFC0` | Decision to come in at the line; laps of fuel | `spec_stands.md` §3.4, §3.1 |
| 3 | `sub_423610` → `sub_420170`, `sub_420100` | Chat messages | `spec_erreurs.md` §3.9 (without effect) |
| 3 | `sub_42B5B0` | Checks every 5 s: preferred line (360 s), decay of advantage, retirement, damage | `spec_stands.md` §3.6; `spec_erreurs.md` §3.7; `spec_peloton.md` §4.9, §4.12 |
| 4 | `sub_4237E0`, `sub_4325A0` | Setting of an obstacle mark; mark primitive | `spec_erreurs.md` §3.6; here §4.3 |
| 4 | `sub_4278F0`, `sub_422C60`, `sub_427AC0`, `sub_596240`, `sub_596040`, `sub_595500` | Fuel, end of the car's session, continuation of a stop, physical stop, physical fuel, engine cut | `spec_stands.md` §3.8–3.10; `spec_erreurs.md` §3.7 |
| 3 | `sub_42D820` | Race form (every 5 s, race only) | PORTING §11 (talent); `spec_stands.md` §3.11 |
| 2 | `sub_422B20` | Line speed `0x5910`: 500, or `Vp` (code 18); never for the safety car | `spec_garage.md` §3.4; here §3 |
| 2 | `sub_42C020` | State machine, aim slot, line fade | **Here §3** (partial: garage, flags, formation, mistakes) |
| 3 | `sub_4251E0` | Writes the state | — |
| 3 | `sub_482390`, `sub_482320`, `sub_4822F0` | Formation/caution queues: second file?, partner, car to follow | `spec_formation.md` §3.3 |
| 3 | `sub_423C40` (+ `sub_422B50`, `sub_421F10`, `sub_468500`) | Queue speed law | `spec_drapeaux.md` §3.4.6; `spec_formation.md` §3.5 |
| 3 | `sub_422610` | Lower B (floor `0x3E70`) | `spec_peloton.md` §3.4 |
| 3 | `sub_427DF0` | **Immediate** setting of a line (8 forced with a single line outside phase 3), fade cancelled | Here §4.2 |
| 3 | `sub_4286F0` | Formation line according to the grid parity | `spec_drapeaux.md` §3.5; `spec_formation.md` §3.3 |
| 3 | `sub_424240` | Reset of the lateral offset onto the latitude of the car (branch 0) or to 0 with a line lock of 5 s (other branch) | Here §4.2 |
| 3 | `sub_482E80`, `sub_482E30`, `sub_482DF0`, `sub_41B840`, `sub_595520`, `sub_59C540` | Setting of garage, stall, cell; position; placement | `spec_placement.md` |
| 3 | `sub_420DA0` | Angle gap brought back into ]−π, π] | Utility |
| 3 | `sub_422B10` | Aimed branch (`0x5984`) | `spec_garage.md`, `spec_stands.md` |
| 3 | `sub_55D530`, `sub_427C50` (→ `sub_425CC0`, `sub_595480`) | Exit authorisation; start of the exit (state 10, 11 or 18) | `spec_stands.md` §3.10; `spec_garage.md` §1, §3 |
| 2 | `sub_42D0F0` | Arming of the mistakes | `spec_erreurs.md` §3.1 |
| 2 | `sub_422720` (+ `sub_420E90`, `sub_420E70`, `sub_420EF0`, `sub_420F30`) | Selection of the 5 neighbours along the sorted list | `spec_peloton.md` §4.1 |
| 2 | `sub_429D50` | Line and speed planner, approach to the cell and to the stall | `spec_speed.md`; `spec_garage.md` §3.4, §3.6; `spec_drapeaux.md` §3.5 |
| 3 | `sub_4215B0`, `sub_424570`, `sub_431E90`, `sub_41B740`, `sub_59A800`, `sub_593CF0`, `sub_593C60`, `sub_420DE0`, `sub_4217B0` | Next waypoint and curvature term, perf tables, gap on the lap, grid cell, slipstream, holding throttle, roots, pedal pass | `spec_speed.md`; `spec_hdvkeys.md` |
| 3 | `sub_424450` | **Faded** line latitude at any waypoint (same blend as §4.2) | Here §4.2 |
| 3 | `sub_432660` | Reading of a mark | `spec_erreurs.md` §3.6; here §4.3 |
| 2 | `sub_427F30` (+ `sub_4226D0`, `sub_422680`) | Lateral road bounds and reachable range | `spec_steer.md`; `spec_peloton.md` §3.4 |
| 2 | `sub_430A90` (+ `sub_4245B0`, `sub_424630`, `sub_4246B0`, `sub_4210F0`, `sub_421210`, `sub_4212B0`, `sub_42D9D0` and its calls `sub_421F70`, `sub_420D50`, `sub_4251F0`, `sub_4230B0`, `sub_422CC0`, `sub_422C00`, `sub_421FC0`, `sub_425820`, `sub_428A00`, `sub_431E40`) | Pack | `spec_peloton.md` |
| 2 | `sub_421FF0` | Final lateral target (`0x56F8`) | `spec_steer.md` |
| 2 | `sub_421A30` | Steering (`0x575C`) | `spec_steer.md` |
| 2 | `sub_426D90` (+ `sub_593C20`, `sub_425A90`) | Pedals | `spec_speed.md`; `spec_garage.md` §3.5; `spec_hdvkeys.md` AISlipReaction |
| 2 | `sub_421E40` → `sub_5952D0` | Gearbox; shift order to the physics | `spec_speed.md`; `spec_garage.md` §3.7 |
| 2 | `sub_42D260` (+ `sub_429800`, `sub_4296F0`, `sub_429A30`) | Preferred line in state 6, line 7 in state 8, slide, being stuck, recovery modes | `spec_erreurs.md` §3.3–3.6; `spec_peloton.md` §4.12 |
| 2 | `sub_430FC0` | Handler of the states 0 to 4 (stop) | **Here §3.5** (partial: `spec_drapeaux.md` §3.6) |
| 3 | `sub_42D560` (+ `sub_41AEE0`, `sub_4322E0`, `sub_41B2B0`) | Reinitialisation of the AI (player at the green outside a race; elsewhere: phase change, skip of the formation) | `spec_formation.md`, `spec_placement.md` §3.8; here §3.6 |
| 3 | `sub_427E40` (+ `sub_41B270`, `sub_432710`) | Phase → state | `spec_peloton.md` §2.3; here §3.6 |
| 3 | `sub_427C00` | Imposed latitude at 0; state 0 → 6 | Here §3.5 |
| 3 | `sub_423220` (+ `sub_4231F0`) | Start lanes | `spec_drapeaux.md` §3.6 |
| 3 | `sub_469F00` | Test "Aligned" | `spec_formation.md` §3.6.1 |

### 1.3 Inputs outside the tick that change the AI state

| Function | Role | Coverage |
|---|---|---|
| `sub_4292C0` | Events: 1 line, 4 lane entry, 5 lane exit, 6 end of service, 7 flag status, 0 miscellaneous | `spec_drapeaux.md` §1; `spec_garage.md` §1; complements here §3.6 |
| `sub_430000`, `sub_4304B0` | Initialisation per session | `spec_stands.md` §1; `spec_erreurs.md` §1; complements here §3.6, §4.7 |
| `sub_464AE0` → `sub_42D560` | Change of session phase | `spec_formation.md` §1 |
| `sub_46A5C0` | Lap score; sets t* under caution | Here §4.3 |
| `sub_425AC0` | Constructor of the AI object | `spec_erreurs.md` (appendix) |

---

## 2. Order of the tick

### 2.1 Rate and world loop

- The simulation clock advances by steps of 1/360 s. A **general pass** takes place every 9 steps, that is **40 Hz, Δt = 0.025 s exactly**. The intermediate steps integrate only the human player's car.
- Order of a general pass:
  1. **Tracking of the waypoint** of the safety car then of each car of the field (`sub_425CC0`), with the positions from the physics of the previous pass.
  2. **Sorting** of the list of the cars by distance on the lap (`sub_420FA0`).
  3. **AI controller** of the safety car, then of each car in the order of the slots (`sub_4318C0`). All the controllers read the **same** physical positions; on the other hand a car processed later sees the controller fields already updated of the cars processed before it (side timers, overtaking side of the tick, rank in the queue, marks).
  4. **Physics**: all the objects advance up to the current instant; an AI car makes one AI physics step of 1/40 s in N passes (`spec_ai_physics.md` §2.1).
  5. **Contacts** car by car (`spec_contact.md`).
  6. Periodic tasks: AI grip at 1 Hz, `CrashRecovery` and brake temperatures at 8 Hz (§4.8–4.10).

### 2.2 Order in the tick of a car (`sub_4318C0`)

1. **Prologue, always.**
   - A working field (`0x584C`) and the flag "overtaking of this tick" σ_tick are set back to 0.
   - **Start lane**: if the start distance counter (`0x5904`) is ≤ 0, the start-lane offset (`0x5938`) gets closer to 0 by 0.02 m (without passing it). As long as the counter is > 0, it is held (§4.4).
   - **Control transition**: if the controller type has changed since the previous tick and goes from human to AI, transition described in §4.5. The current type is stored.
2. If the car is not driven by the AI: **end** (no output).
3. If a global flag (`byte_AB8ADC`, meaning not elucidated) is raised and it is the player's car: steering 0, brake 1 (throttle unchanged), **end**.
4. **States 0 to 4**: stop handler (`sub_430FC0`, §3.5), then directly the **smoothing and the output** (step 22).
5. Otherwise, without a current waypoint: **end**.
6. **Timers** (`sub_4316E0`): if the deadline "line + 2 s" has passed, pit request (phase 8) or pit decision; for a car that is not the player's, ρ rises by Δt up to 1; every 5 s: messages, parking of a retired stopped car (< 1 m/s → state 4), checks of 5 s, race form.
7. **Reset of the caps**: A = 500 m/s, B = 999,999 m/s, line speed = 500 m/s (except the safety car, which keeps its own).
8. **State machine** (`sub_42C020`, §3): retirement prologue, floor 5 m/s, mark t*, processing of the state, then aim slot and line fade. If it returns "I am not driving" (states 12, 13), **end**: the outputs were written raw.
9. **Uses of grip**: mean of the two front wheels and mean of the two rear wheels (use rate u of the wheels), stored for the pack.
10. **Mistakes** (`sub_42D0F0`), except for the player's car.
11. **Neighbours** (`sub_422720`).
12. **Planner** (`sub_429D50`): line, aimed speed, marks, approach to the cell and stall, first pass of the pedals.
13. If the car is no longer driven by the AI: **end**.
14. **Lateral bounds** (`sub_427F30`).
15. **Pack** (`sub_430A90`). For the safety car, A and B take back their value from before the pack.
16. **Lateral target** (`sub_421FF0`), **steering** (`sub_421A30`), **pedals** (`sub_426D90`, with steering cut, passes B and A, grip reaction, mistake windows, off-track cap).
17. **Throttle cap at the last gear** (§4.1).
18. **Target capped by B**: the expected speed `0x5AAC` is brought back to B if it exceeds it. It is this value that the tracking of the waypoint reads again at the next tick for "slow" and "healthy" (`spec_erreurs.md` §3.6).
19. **Gearbox** (`sub_421E40`), which decides nothing during a shift in progress.
20. Except the safety car: **preferred line, slide, being stuck, recovery modes** (`sub_42D260`). The modes 0, 1 and 4 overwrite here the pedals and the steering of the tick.
21. (States 0 to 4: arriving here from step 4.)
22. **Smoothing and output**:
    - throttle sent = (3·g₀ + 2·g₋₁ + g₋₂)/6, where g₀ is the request of this tick and g₋₁, g₋₂ those of the two previous ticks;
    - brake sent = max((3·f₀ + 2·f₋₁ + f₋₂)/6; f₀);
    - steering sent = request of the tick, without smoothing (a history of three values is kept but not read);
    - the two smoothed values replace the stored requests; it has no effect, the planner and the pedals rewrite them at the next tick.

### 2.3 Values taken from the previous tick

| Value | Written | Read again |
|---|---|---|
| Position, velocity, heading, gear, revs, grip per wheel | physics of the previous pass | the whole tick |
| Current waypoint, latitude, on track, t_ok, ratio v/v_attendue | `sub_425CC0` at the start of the pass | the whole tick |
| Expected speed `0x5AAC` capped by B | step 18 of the previous tick | `sub_425CC0` (marks, "healthy") |
| Line mode (including the recovery modes 0 to 4) | `sub_42D260` at the end of the tick | gearbox (reverse in modes 1 and 3), steering (inversion), lateral of the next tick |
| Current line, old line, weight and rate of the fade, maximum distance `0x3EC8`, offsets `0x5938` and `0x593C` | line requests, state machine | fade (§4.2) |
| Final aimed latitude `0x56F8`, lateral offset `0x3EA0` | lateral | start of a new fade, steering |
| Aim slot (index `0x581C`, fraction `0x5820`) | state machine | line latitude for lack of a waypoint (`sub_422EA0`), including during the human → AI transition of the prologue (slot of the previous tick) |
| Held bounds ± 0.1 m, side timers, overtaking side, memory per opponent | pack | pack |
| Throttle and brake histories (three values) | step 22 | step 22 |
| Slide counter, stuck sample, guard t_h | recovery | recovery |
| Obstacle marks (0.25 s; 0.1 and 0.5 s for the caution marks) | all the cars | planner of the others |
| Deadlines (line + 2 s, 5 s, mistakes, line lock, line hold) | various | various |

Only A, B, the line speed, the floor 5 m/s, σ_tick, the rank in the queue and the counter of tightened bounds start again from their default value at each tick.

### 2.4 Passing of the commands to the physics

- **When**: the three outputs (throttle `0x2938`, steering `0x293C`, brake `0x2940`, in the controller's object) are written at the end of the AI tick of each car, then **all** the cars advance their physics in the same general pass. The sensor → actuator delay is therefore one tick (25 ms): the controller decides on the state at the end of the previous step and the command acts during the next step.
- **Steering**: at the start of the AI physics step, the angle of the front wheels is AI steering lock × command + static toe, for both wheels, computed once for the whole step (`spec_ai_physics.md` §2.2). No filter, no steering speed.
- **Throttle**: the smoothed command is taken again at each pass; at each pass, if the revs exceed a cut-start threshold, the throttle is capped by the soft cut of the limiter (§4.11). During a gear shift, the physics replaces the throttle with a revs regulator (`spec_garage.md` §3.7).
- **Brake**: taken as it is at each pass; it also serves the sleep test (brake exactly 1).
- **Gear**: the controller's gearbox does not choose a gear "continuously": it gives a shift order (`sub_5952D0`), which the physics carries out over the shift time. As long as the shift lasts, the controller decides nothing.
- **Sub-steps**: N = `AIMinPassesPerTick` passes of 1/(40·N) s, N + 1 if the rotation of the body exceeds `AIRotationThreshold` at the start of the step.
- **Equivalent delays**: smoothing of the throttle ≈ 0.67 tick of mean delay (17 ms); brake without delay when rising, smoothed when falling; steering without delay.

---

## 3. State machine (`sub_42C020` and `sub_430FC0`)

### 3.1 Overview

| Class | States | Processing |
|---|---|---|
| Stop | 0, 1, 2, 3, 4 | `sub_430FC0` (§3.5); request brake 1, throttle 0, steering 0, **with** smoothing |
| Waiting | 12, 13 | `sub_42C020` returns "I am not driving"; raw outputs steering 0, brake 1, throttle 0; nothing else runs in the tick |
| Driving | 5 to 11, 14 to 25 | `sub_42C020` then the whole driving sequence |

Values never set in the code read: 3, 15, 16, 23 (states 15 and 23 have a processing, probably dead). State 18 (safety car in service) has no processing of its own.

### 3.2 Common prologue of `sub_42C020` (each driving tick)

1. **Retirement**: if the damage state is 2 (out of use) or if the fuel is ≤ 0.001, and the state is not 4, the state becomes **5**. The state before is stored for the end (§3.4).
2. **Floor of the caps** A and B: 5 m/s.
3. **Mark t***: as long as t < t* (§4.3), the car sets on its current waypoint a **full-width** mark at its own speed, valid 0.1 s.

### 3.3 Processing per state

| State | Meaning | What the tick does | Exit from the state |
|---|---|---|---|
| 5 | Retirement | Nothing in the processing; everything is in the epilogue (§3.4) | Parking (4) by the checks of 5 s or by `sub_4316E0` (retirement status and v < 1 m/s); see `spec_erreurs.md` §3.7 |
| 6 | Free racing | Line speed 500, A = 500 | Pit request (8 or 14); event 7 under caution (21); phase 6 (21) |
| 7 | Green given, keep its file up to the line | Lateral offset `0x3EA0` = 0; line **set directly** 9 if the car is in the second file, otherwise 7 (even with a single driving line); high-side timer: if it is active, brought back to t + 1 (it therefore stays active as long as the state lasts); low-side timer: if it has expired, set again to t + 1 (it is therefore always active) | Event 1 (line) → 6, with line 8 if a single line (§3.6) |
| 8 | Towards the pits, still on the track | Floor of the caps = 0.9·`Vp`. Arming of the approach: an indicator "has driven on the track since the request" is set as long as the current waypoint is on branch 0; when it is set and the waypoint goes onto branch 1, the approach is armed and the distance to the stall set back to 99,999 (safety car: line speed and A = 500 on the pit branch). As long as the car has no stall, or its waypoint is not on the aimed pit branch, or it is the safety car: three internal settings set (§4.7), aimed branch = pit branch (1 for the safety car), and, except the safety car, request of line 7 (rate 0.005, not forced, default hold) if it is not already on 7; in case of refusal, a deadline `0x5A88` = t + 2 | Event 4 (lane entry) → 9; pits closed (`sub_427840`) → 6 or 21 |
| 9 | In the pit lane | Line speed = `Vp`; B ≤ `Vp`; lateral reachable range opened to ±100 m; imposed latitude 0. If the current waypoint has come back onto branch 0: state 6 if the car's status is "racing" (5), otherwise 7 | Event 5 (exit) → 6 or 21; arrival at the stall → 2 (planner); fallback onto branch 0 opposite |
| 10 | Way out of the stall, steering | Imposed latitude 10 m beyond the reachable range, on the side opposite to the stall | \|heading − heading of the stall\| > 0.37 rad → 19 (steering stored and lateral offset at 0); `spec_garage.md` §3.2 |
| 11 | Way out of the garage, straight line | Lateral offsets at 0; reachable range ±2 m | 3D distance to the garage ≥ `GarageDepth` → 9; `spec_garage.md` §3.1 |
| 12 | Waiting after a stop (race) | Outside a race: goes to 13, car put back at its garage, waypoint searched again; then as 13 | Exit authorisation → 10 or 11 |
| 13 | Waiting in the garage | If the garage deadline has passed (or state 12): end of the outings of the session (stint index beyond the plan, outside a race) → 0 and putting back in the garage; finish status "retirement" → 0; if the exit authorisation passes and the state is > 4 → start of the exit; otherwise new deadline t (+4 s outside a race). Raw outputs steering 0, brake 1, throttle 0; returns "I am not driving" | — |
| 14 | Pit request under caution | Arming of the approach as in 8 (distance 999,999); A = queue law (car to follow and partner); aimed branch = pit branch. No floor 0.9·`Vp` | Event 4 → 9 |
| 15 | (dead) | Imposed latitude towards the stall, exit towards 21 | — |
| 17, 24, 25 | Rolling formation; formation before a standing start; the same aiming at the cell | Lateral offset 0; parity line set directly; A = queue law, plus 2·(t_boost − t) as long as t < t_boost; as soon as the status is 9 (green given): state 7, parity line, start-lane offset 0, reset of the offsets (`sub_424240`), line lock t + 0.02·U{200..699} (4 to 13.98 s) | `spec_drapeaux.md` §3.5; `spec_formation.md` §3.7; 24 → 25 at the line |
| 18 | Safety car in service | No processing | Pit request of the safety car |
| 19 | Rejoining the line of the lane | Imposed latitude cleared; safety car: line 5 (global "lucky dog" flag) or 12, state 18. Otherwise reachable range = road edges; on a pit branch: line `pitlanepaths`, or 7 if this line + 4.5 m reaches the right edge; on branch 0: line 6 | \|heading − heading of the waypoint\| < 0.25 rad → 9 |
| 20 | On the grid at the start of the formation | Parity line; start type 2 → 17, type 1 → 24 | — |
| 21 | Caution, second file | A = 0.8·Vf; on branch 0, off line 9 and outside a fade: request of line 9 (0.005); cumulated refusals > 5 s → forced request. If v > 1.5·Vf: full-width mark at its speed, 0.5 s (§4.3). A = queue law, but Vf as long as t < t* and the law is below Vf; with several lines, A ≥ 0.75·Vf. If the car is not in the second file → 22 | Status 10 and yellow 6 → 7; yellow 0 → 7 |
| 22 | Caution, first file | A = 0.8·Vf; off line 7, outside a fade and on the main loop: request of line 7 (0.005); A = max(queue law; 0.8·Vf). If the car is in the second file → 21 | The same as 21 |
| 23 | (dead) | Line 7 forced, A = max(law; A) | — |

### 3.4 Common epilogue of `sub_42C020`

**Retirement (state 5)**: the line latitude target `0x573C` becomes the track exit point (rules of `spec_erreurs.md` §3.7). Complements:
- the two "side flags" that allow a side are the pack's "side free" flags (`0x57EC` low, `0x57F0` high), recomputed at each tick: a car alongside forbids the exit on that side for this tick;
- when both sides have run-off, the nearest edge is chosen; if its flag is not raised, it does **not** fall back on the other side;
- if the exit is found, the function returns "I am driving" at once: **neither the aim slot nor the fade are recomputed** this tick; otherwise the state takes back the value it had when entering the function and the normal continuation applies.

**Aim slot** (already ported, PORTING §14): the speed (halved in state 25) gives the index n = number of `AIAimSpeedsPerWP` thresholds that it reaches and a fraction in the interval; the distance covered since the current waypoint divided by the length of the segment is added to it; the total is capped at 2; beyond 1, the index advances by 1 and the fraction loses 1. No floor at 0 is applied.

**Line fade**: §4.2.

The function returns "I am driving" in all these cases.

### 3.5 Handler of the states 0 to 4 (`sub_430FC0`)

At each tick, before anything: request of brake 1, of throttle 0, of steering 0 (then smoothed by step 22: the throttle falls back in two ticks). Then:

1. Safety car: nothing else. Car not driven by the AI: nothing else.
2. **State 4**: if the car is more than √3 m from its garage place, it is put back there.
3. **Finish status "retirement"**: state 4, physical stop (zero speeds, neutral).
4. **State 2** (at the stall): if the crew has nothing in progress (crew state 0) or has finished (4), state 6. It is a fallback; the normal path is the event 6 → 12.
5. **Phase change** (phase different from the last one seen):
   - if the new phase is not the green (5), or if the car is at the stall (2): the phase is simply stored;
   - **green, test day**: learning mode if allowed (a single AI, grid 1) then start of the exit; otherwise as practice;
   - **green, practice / qualifying / warm-up**: player's car → reinitialisation of the AI; AI → state 13;
   - **green, race**: imposed latitude 0 and, from state 0, state 6; parity line (8 with a single line); flag "start in progress" and start-lane counter at 2 × 50 = 100 m (§4.4); **start lanes** computed only once per race for the whole field, by the first car that comes here; reset of the offsets; line lock t + 0.02·U{0..499}; memory of opponents of one car in four (§4.6); state 6.
6. **Lights phase (4)**: neutral order at each tick, then throttle blips and holding of the revs (`spec_drapeaux.md` §3.6); the throttle is bounded to [0, 1] and goes through the smoothing.
7. **Formation phase (3)**: a car that is not in state 1 goes to 20 (imposed latitude 0); a car in state 1 is put back on its cell every 6 s if it is not aligned.

### 3.6 Transitions set outside the machine

| Source | Transition |
|---|---|
| Phase → state (`sub_427E40`, at each reinitialisation) | Phases 0, 2, 4 → 0; 1 and 3 → 17 (type 2) or 25 with the aimed cell (type 1), nothing in type 0; 5, 7, 8 → 6; 6 → 21 |
| Reinitialisation (`sub_42D560`) | Aimed waypoints cleared; brake 1; with a placement index: throttle history filled with **1** (the car sets off again flat out), smoothed output of the queue law = 2·Vf, t_boost = t + 1. On the track: branch 0, state by the phase. In the lane: state by the phase; less than 1.75 m from its stall with a service in progress → 2; less than `GarageDepth` from its garage in state 6 → 11; otherwise in state 6 in the lane → 9. In all the cases: bounds ±100, ρ = 0, steering 0, a deadline at t + 5, tracking of the waypoint, reset of the offsets, line lock t + 5 + 0.1·U{0..29}, ratio v/v_attendue = 0.3, parity line |
| Pit request (`sub_4277C0`) | 21/22/14 → 14; others → 8 (except 8, 9, 16); refusal if pits closed |
| Cancellation (pits closed, `sub_427840`) | 8 → 6; 14/21/22 → 6 if yellow ≤ 1, otherwise 21 |
| Event 1 (line) | If the flag "start in progress" is raised: it is lowered and the start-lane counter starts again at **50 m** (§4.4). Decision deadline t + 2. State 7 → 6, and with a single line: line 8 set directly and start-lane offset = current line latitude. State 24 → 25 (aimed cell) |
| Event 4 (lane entry, outside the formation) | Approach armed; state 9 if the state is not 0; line speed `Vp`; request of the line `pitlanepaths` (rate 0.02, forced) |
| Event 5 (lane exit) | Two internal settings go back to (2; 1) (§4.7); outside 17/20: yellow ≤ 1 → forced request of line 9 (stall on the + side) or 7 (0.005), state 6; otherwise 21. Line speed 500, imposed latitude 0 |
| Event 6 (end of service) | Finish status ≠ 0: parking; otherwise (state ≠ 4) → 12; line speed `Vp` |
| Event 7 (flag status) | Status 9: A = 500, line speed 500. Status 5 at the green (except a restart not led by the leader): 21 → 6, others (≠ 6) → 7, A = 500. Status 10: → 21 except in 9 or 2, A = Vf |
| Checks of 5 s | Retirement (5); parking outside a race (4) |
| Planner | Arrival on the cell (1); arrival at the stall (2) |
| After a stop (`sub_427AC0`) | Practice / warm-up / test → 12; qualifying → 13 or 4 (remaining laps) |

Usual graph in a race: 0 → (green) 6 ⇄ 8 → 9 → 2 → 12 → 10 → 19 → 9 → 6; retirement 6 → 5 → 4; caution 6 → 21 ⇄ 22 → 7 → (line) 6. Outside a race: 0 → (green) 13 → 11 → 9 → 6 → 8 → 9 → 2 → 12 → 13.

---

## 4. Functions not covered: behaviour

### 4.1 Throttle cap at the last gear (`sub_4318C0`)

After the pedals, before the gearbox and the smoothing:
- if the gear engaged is the **last forward gear** and the throttle request exceeds (1 + P)/2, where P is the **current pace** (`0x5930`, the port's `pace_now`), the request becomes **0.65 + 0.35·P**;
- otherwise it does not change.

With P = 1, nothing changes. With P = 0.9, a request beyond 0.95 is brought back to 0.965. It is, with the pace applied to the speed profile, what lowers the top speed of the slow drivers on a straight line. The recovery modes that overwrite the pedals come after.

### 4.2 Line fade (`sub_42C020`, `sub_424450`, `sub_427DF0`, `sub_424240`)

Two ways to change line:
- **Immediate setting** (`sub_427DF0`): the requested line (replaced by 8 when the AIW has only one line, except in the formation phase) becomes the current line; the fade is cancelled; if the line changes, the start-lane offset is set back to 0 and the lateral offsets are reset (below). Uses: parity lines, recovery modes, realignment 6/10, line 8 at the line after a rolling start.
- **Request** (`sub_423890`, refusal and hold: `spec_peloton.md` §4.12): if it is accepted, the old line L_a and a starting offset δ_a are stored, the weight w goes to 1 and the rate τ is that of the request. δ_a is:
  - without a fade in progress: (final aimed latitude of the previous tick, `0x56F8`) − latitude of L_a; for the player's car under the AI, the latitude of the car instead of the aimed latitude; δ_a = 0 if the current waypoint and the aimed waypoint are not on the same branch;
  - fade in progress with w ≤ 0.5: current line latitude − latitude of the line that was aimed, and the latter becomes L_a;
  - fade in progress with w > 0.5: latitude of the car − latitude of L_a, L_a kept.

  The maximum distance D is set back to 100.

**Computation at each tick** (end of the state machine), with ℓ_n = latitude of the current line plus the start-lane offset, ℓ_a = latitude of L_a plus δ_a (both through `sub_422EA0`, so with weave and bounding):
1. if w ≤ 0: line latitude = ℓ_n, direction indicator = 0;
2. otherwise w ← w − τ, brought back to 0 if it becomes negative; line latitude λ = (1 − w)·ℓ_n + w·ℓ_a;
3. **the distance to the new line can only decrease**: if |λ − ℓ_n| ≤ D, then D ← |λ − ℓ_n|; otherwise w is recomputed so that λ is exactly at D from ℓ_n (w = D/|ℓ_n − ℓ_a| if this gap is ≥ 0.1 m, otherwise w = 0) and λ is recomputed;
4. direction indicator `0x5A94` = +1 if ℓ_a + δ_a ≤ ℓ_n, otherwise −1 (δ_a is counted twice: that is the binary).

The same blend (without steps 3 and 4) serves the planner for the line latitude at any waypoint (`sub_424450`).

Durations: τ = 0.005 → 200 ticks = 5 s; 0.0075 → 3.3 s; 0.0005 → 50 s; 0.02 (line of the pit lane) → 1.25 s. The default rate at the initialisation is 0.0005. A path "cancel and go back to the old line after 2 s" exists, but its flag is never raised: it is dead.

**Reset of the offsets** (`sub_424240`): on branch 0, the lateral offset `0x3EA0` (and its twin) becomes latitude of the car − latitude of the current line, and the line is not locked; on another branch, both offsets are 0 and the line changes are locked for 5 s.

The lateral step of 0.025 / 0.07 m (`spec_steer.md`) applies **in addition**, on the lateral offset, around this faded line latitude.

### 4.3 "Full-width" marks and instant t*

The mark primitive (`sub_4325A0`, `spec_erreurs.md` §3.6) takes a lateral interval [low, high]. An **inverted** interval (low = 1, high = −1) is a **full-width** mark: at the reading, no lateral relief; any car that passes over this waypoint has as allowed speed that of the marking car (at least a global floor, `flt_74B4F4`). At the merging, if the new car is slower or as fast, it takes the mark; the interval stays inverted.

Two uses, both in the state machine, on the **current waypoint** of the marking car:
- **t***: when a car joins the caution queue at the crossing of the line (status 10 set by the steward, yellow state ≥ 1 and ≠ 6), t* = t + 2 s. As long as t < t*, **each** AI car driving marks its current waypoint, at its speed, for 0.1 s: nobody can plan to overtake for 2 s after each entry into the queue. In state 21, as long as t < t*, the limit does not go below Vf. t* is −1 at the start of a session. (Resolves the uncertainty "t*" of `spec_drapeaux.md`.)
- **State 21 beyond 1.5·Vf**: the car marks its current waypoint, at its speed, for 0.5 s. (Resolves the uncertainty "Temporary request at 1.5·Vf" of `spec_drapeaux.md`: it is not a lateral bound, it is this mark.)

### 4.4 Start-lane counter (100 m, then 50 m)

- At the green of a race (stop handler), the counter `0x5904` is 2 × 50 = 100 m and a flag "start in progress" is raised. The tracking of the waypoint decreases it by the length of each segment crossed (`spec_drapeaux.md` §3.6).
- At the **first crossing of the line** with the flag raised, the flag is lowered and the counter starts again at **50 m**. On a grid placed before the line, the start lane therefore holds until 50 m after the line (or 100 m from the green if the line comes later).
- The start-lane offset comes back towards 0, by 0.02 m per 40 Hz tick (0.8 m/s), only when the counter is ≤ 0. It also holds for any offset set by the line after a rolling start (§3.6, event 1).
- The constant 50 comes from the AIW (field initialised at the load, without a known key).

### 4.5 Human → AI transition (for the record)

When a car goes from a human driver to an AI driver (the player's "AI Control", skip of the rolling formation):
- the lateral offset δ becomes (latitude of the car at its reference point, `0x5730`) − (latitude of the current line); it is set back to 0 if |ℓ − δ| > |ℓ|, ℓ being the current latitude of the car (`0x5744`);
- the current line is set to 8; the forced request of line 8 that follows (rate 0.005) therefore has no effect, the line being already 8;
- the imposed latitude is cleared.

The port has no switch of the player under the AI: not applicable as long as it does not exist.

### 4.6 Memory of opponents at the green (one car in four)

At the green of a race, a car whose **grid number is a multiple of 4** initialises its record of **each** opponent (`spec_peloton.md` §3.2): `t_tight` = t + 60·a (a = aggression) and `t_opportunity` = 1 (instant past, window closed). The other cars keep their values from the start of the session. The reader of `t_tight` is not described in `spec_peloton.md` (see Uncertainties).

### 4.7 Internal settings of state 8

At each tick of state 8 where the car is not yet on its pit branch: `0x5880` = 4, `0x5884` = 3, `0x588C` = 2.
- `0x5880` is the base "4 − a" of the pack (`spec_peloton.md` §2.2): the car that goes to the pits behaves as a zero aggression for the side by side and the following margin. This value **is not set back** after the stop: it stays until the initialisation of the next session.
- `0x5884` and `0x588C` are (3; 2) at the start of a session with a single line, (2; 1) with several; the lane exit (event 5) sets them back to (2; 1) whatever the number of lines. Their readers were not found by direct address.

### 4.8 Automatic recovery `CrashRecovery` (`sub_5A6E50`, 8 Hz, all the cars)

PLR key `QUICK CrashRecovery` / `MULTI CrashRecovery` (ISI comment: "0=none, 1=artificially keep cars on track, 2=flip cars upright, 3=both"; the shipped PLR is 3). Evaluated every 45 steps of 1/360 s (0.125 s) for each car whose controller is human or AI. Bits:

**Bit 2, put back on its wheels.** With u_y the vertical component of the "up" axis of the body and v the speed:
- if u_y ≥ 0.5 or v ≥ 5 m/s, the turning-over timer comes back to 0;
- otherwise it increases by 0.125 s; beyond **4 s**, the car is stopped (zero speeds, neutral), its heading is kept, roll and pitch are cancelled, and it is set back on the ground at its position.

**Bit 1, keep on the track.** The attached wheels R are counted and, among them, the wheels of which a contact field is zero (read as "without contact / without a surface", see Uncertainties), written S.
- **Last sound pose**: as long as none is recorded, or when S = 0, R ≥ 3, u_y > 0.7071 (less than 45° of tilt), v > 1 m/s and the failure counter is zero, the current position and orientation are recorded as soon as the car has moved by more than 1 m from the last recorded pose.
- **Reset**: otherwise, if (S = R and counter > 0) or counter > 24, the car is stopped, put back at the last sound pose (position and angles) and set back on the ground.
- **Counter**: set back to 0 if S ≤ 1, otherwise +1 (cap 255). So: two wheels or more without contact for more than 3 s (25 checks), or all the wheels without contact two checks in a row (0.25 s), send the car back to its last sound pose.
- **Complement of 15 November 2026** (`spec_replacements.md` §2.2): the "contact field" is the field holding the **pointer of the ground triangle** under the wheel (AI: probe under the hub, at most 1.2 m above, without a limit below; player: first probe of the tyre). "Without contact" means **without a ground triangle under it**, not lifted off: a car in the air above the track is not counted. The reset takes back the position and the three angles, without setting back on the ground; the end of `sub_5A6E50` always calls `sub_5A0DA0` (`Vehicle Removal`, same note §3).

### 4.9 AI brake temperatures (`sub_59B790`, 8 Hz, AI cars)

Two temperatures (front, rear), step of 0.125 s: T ← T + Δt·[½·k_c·Σ (net brake torque of the wheel)·|ω_wheel| + (k₁·|v| + k₀)·(T_amb − T)], with T_amb the mean of two ambient temperatures + 273.16. For each wheel, a factor clamp((T − T₀)·k, 0, 1) is stored in the wheel structure. Use of the factor not followed: probably the visual glow of the discs (`spec_ai_physics.md` §2.7 sees no temperature effect on the torque). Without known incidence on the driving.

### 4.10 AI grip at 1 Hz and distance covered (`sub_5A6490`)

Every second (360 steps), for a car with AI physics: recomputation of the grip G of each wheel (`sub_59E800`, formula of `spec_ai_physics.md` §2.5) with a step of **1 s**, and a car flag raised. For all the cars: distance covered += |v|·1 s. **Correction of `spec_ai_physics.md` §2.5**: it is not "at every tick".

### 4.11 Soft cut at the limiter (AI physics, each pass)

At the start of each pass of the AI physics step, if the revs exceed a threshold R_d (cut-start revs, set at the initialisation of the AI physics), the throttle is capped at max(0; (R_f − R)/(R_f − R_d)), R_f being the cut-end revs. The throttle therefore decreases linearly from 1 to 0 between R_d and R_f. The two revs are read in the engine at the initialisation (exact keys to be identified; probably the limiter and its range, `RevLimitLogic`).

### 4.12 Sorting of the list of the cars (`sub_420FA0`)

A circular linked list of the cars of the field is built once, then, at each pass and from 6 cars, sorted by insertion according to the distance on the lap (local swaps of neighbours). The selection of the neighbours (`spec_peloton.md` §4.1) walks it from the car, alternately forwards and backwards. With fewer than 6 cars, the order is not sorted again (it stays that of the build).

---

## 5. Comparison with `game/ai.c`

(Corrected on 22 November 2026: the port of the time of the reading, kept as history; see the note of §0.)

Line numbers read on an `ai.c` of 3,506 lines (the file changes; the function names are authoritative).

| # | Line(s) | PC | Port | Exact correction |
|---|---|---|---|---|
| 1 | `ai_update` 3094; call `race.c:1100`; rate `main.c:508` | Controller at a **fixed 40 Hz**, Δt = 0.025; all the "per step" constants hold per 40 Hz tick | Called at **60 Hz** (dt = 1/60); lateral steps, 0.02 m, counter +5/−1, smoothings and bands applied at 60 Hz | Accumulate the frame time in `ai_update` and run a full AI tick each time 0.025 s are accumulated (zero, one or two per frame), with dt = 0.025 everywhere in the tick. Adjust nothing in the constants: they become right |
| 2 | 3117–3399 (one loop) | Pass in phases: tracking of the waypoint of all → sorting → controllers of all (on the same physical snapshot) → physics of all → contacts | For each car: controller then `phys_step_ai` at once; the next car sees positions already advanced | Split into loops: (a) `reacquire`/progress for all; (b) controllers of all, output `PhysInput` stored per car; (c) `phys_step_ai` of all; (d) `route_reactions`, line crossings, `warn_behind` |
| 3 | 3369–3370 | AI physics step of 1/40 s in N passes (N + 1 in rotation), h = 1/(40N) | passes = max(N, ⌈dt·40·N⌉) over 1/60 s → 3 passes of 1/180 s for the AE86 | With the 40 Hz tick: `phys_step_ai(&in, 0.025f, spin_passes())` |
| 4 | 3260–3288 | Order: timers → A, B, line speed reset → state machine (slot, fade) → mistakes → neighbours → planner → bounds → pack → lateral → steering → pedals → cap at the last gear → target ≤ B → gearbox → recovery → smoothing | `reacquire` → `approach_stall` → `retire_check` → `recover_step` → `choose_line` → `traffic_step` → `arm_mistake` → `desired` → steering → gearbox → pedals (with recovery overrides) → smoothing | Reorder: `arm_mistake` before `traffic_step` and `desired`; `traffic_step` (pack) **after** `desired`: the planner does not see the B of this tick, so `desired()` must no longer take `cap_b`; B acts through its pedal pass and through the cap of the target at the end of the tick (`spec_speed.md`); `recover_step` after the choice of the gear (its mode decision serves the steering and the gearbox of the next tick; its pedal overrides stay in the same tick) |
| 5 | 3263, 2914–2920 | Slide and being stuck evaluated **at the end of the tick**, after pedals and gearbox, when the line mode is 3 or ≥ 5 | Evaluated before the steering and the pedals | See row 4 |
| 6 | — (after 3336) | If gear = last gear and throttle > (1 + P)/2: throttle = 0.65 + 0.35·P (§4.1) | Missing | After the off-track cap (3336) and before the recovery overrides (3338): if `phys_gear()` is the number of forward gears and `thr > 0.5f*(1+b->pace_now)`, `thr = 0.65f + 0.35f*b->pace_now` |
| 7 | 1795–1800, 1882 | Line change by **fade** from the previous aimed latitude, in 1/τ ticks, distance to the new line not increasing (§4.2); immediate setting only for parity, recovery, realignment, line 8 after a rolling start | `choose_line` sets `b->line`; `aim_steer` reads the latitude of the new line at once | Add per car: old line, δ_a, w, τ, D. Any line request (pack, preferred line, pits) goes through the fade; `aim_steer` takes as line latitude the faded value instead of `line_lat(&p, mode)` |
| 8 | 3034–3035, 3044 | "Expected speed" of the "slow" and "healthy" tests = planner target **capped by B** | `vref = g_lim[wp]·pace_now`, without a traffic cap: a car held behind another sets marks and is never "healthy" | Store per car, after the pack and the pedals, min(planner target; `cap_b`) and use it at the next tick as `vref` in `warn_behind` ("slow" and "healthy" tests, `ok_t`) |
| 9 | 2321–2324 | Floor of the caps 5 m/s, **0.9·`Vp`** in state 8 | Always 5 m/s | Floor = 0.9·`g_pit_ms` when the car is `ST_TRACK` with `want_pit` |
| 10 | 3141–3152, 2825–2826 | Counter 100 m from the green, set back to **50 m** at the first crossing of the line; decreased by the segment lengths; offset brought back by 0.02 m **per 40 Hz tick** only when the counter is ≤ 0 | 100 m of v·dt, no reset to 50 m, 0.02 m per 60 Hz step | In `cross`: at the first crossing after the green, `start_run` starts again for 50 m; count the segment lengths crossed; decay at the 40 Hz tick |
| 11 | 2759–2829 | At the green of a race: parity line (8 with a single line), start lanes, reset of the offsets, lock 0–9.98 s, memory of opponents of the grids multiple of 4 | Start lanes, line 8, lock: conforming; no memory of opponents | In `start_lanes`, for a car with a grid multiple of 4: for each `Opp`, `tight = clock + 60·aggr`, `chance = 1.0f` (closed) |
| 12 | 20, 3221–3229 | States 0 to 4: physics running with brake 1; neutral during the lights; throttle of the lights smoothed (3, 2, 1)/6 | Cars frozen (no physics) outside the lights; `grid_rev` without smoothing of the throttle | Low priority: pass `grid_throttle` through the same smoothing as the driving |
| 13 | 20 (`ST_*`) | 20 states (§3) | 5 states + `want_pit`, `leaving`, `exit_phase`, `held`, `finished`, `retired`, `rec` | Add at least: 7 (keep its file up to the line), 14, 17/20/24/25, 21/22, 1, 18 with the formation and the yellow (`spec_formation.md`, `spec_drapeaux.md`). The existing states correspond: 0 = `ST_GRID` (race) or `ST_GARAGE` (outside a race); 6 = `ST_TRACK`; 8 = `ST_TRACK` + `want_pit`; 9 = `ST_PIT` without an exit phase; 10/19 = `exit_phase`; 11 = `leaving`; 2/12 = `ST_STOP`; 13 = `ST_GARAGE`; 4 = `ST_GARAGE` + `finished`/`retired` = 2; 5 = `retired` = 1 |
| 14 | 1631–1636 | State 8 until **event 4** (lane entry line), then 9 | Goes to `ST_PIT` at the junction waypoint `pit_to` | `spec_garage.md` §5 (already listed) |
| 15 | 2995–3003, 3007–3017 | Retirement: damage state 2 and fuel ≤ 0.001 at each tick, wheels < 4 every 5 s; exit only towards a side with D > W + 1 **and** free for the pack; otherwise no exit this tick (the car keeps its line and tries again); slot and fade not recomputed during the exit | Dead engine → retirement (port choice); nearest side without a run-off test nor a free-side test | `spec_erreurs.md` §3.7; test `wp_dwidth` and `side_lo`/`side_hi` |
| 16 | — | `CrashRecovery` at 8 Hz: turned over > 4 s → put back on its wheels; ≥ 2 wheels without contact > 3 s or all without contact 0.25 s → return to the last sound pose (§4.8) | Missing: an AI turned over or stuck on a kerb, a wall or in the void stays there | Read `CrashRecovery` (prefix of the game mode, default of the shipped PLR 3); add the two rules, evaluated every 0.125 s for each AI (and the player if wanted), with `phys_halt` then `phys_place_aiw` |
| 17 | `ai_update` 3126–3130 | Form (5 s): race only, driving states (> 4), not for the player's car | Any car outside `ST_GARAGE` when the race order is given | Exclude `ST_GRID` and `ST_STOP` |
| 18 | 3210, 1355 | No fuel safety net; fuel ≤ 0.001 → retirement; pit decision at the line + 2 s | Safety net `fuel < 0.3` and "last lap" when `g_k ≤ 0` | Keep only as long as `g_k` cannot be computed; to be removed otherwise (`spec_stands.md` §5) |
| 19 | 1755–1801 | With several lines, no "reply" 7/9 held 20 s; preferred line drawn every 360 s, applied by a slow fade; overtaking lines by the pack | `reply_mode` held 20 s | `spec_peloton.md` §6.3; to be removed with the porting of the multi-line pack |
| 20 | 1920 | Factor 0.6 of the lateral step "a car is within 30 m": missing from the functions of the tick read here | Present | Have it confirmed by `spec_steer.md`; to be removed if it does not exist in `sub_421FF0` |
| 21 | 3347–3349 | Throttle (3, 2, 1)/6; brake max(smoothed; request); raw steering | Identical | Conforming |
| 22 | `physics.c:3169–3172` | Wheel angle = command × steering lock, immediate | Immediate for an AI | Conforming |
| 23 | `physics.c:2129–2133` | Soft cut of the throttle between R_d and R_f at each pass (§4.11) | Cut of the player around `RevLimitLogic` | Check that R_d, R_f correspond; otherwise a cut specific to the AI |
| 24 | 3126, 3265 | ρ rises by dt per driving tick, not for the player's car | `wob_rho += dt` | Conforming (in seconds) |
| 25 | — | Full-width marks 2 s after each entry into the caution queue, and in state 21 beyond 1.5·Vf (§4.3) | No caution | With the yellow: "inverted" interval = full width in `post_mark`/`mark_limit` |
| 26 | — | Settings of state 8 (§4.7) | Missing | With the pack: `0x5880` = 4 (a = 0) from the pit request and until the next session |
| 27 | — | Human → AI transition (§4.5) | No switch | Not applicable |

**What the port does and the PC does not** (to be removed or kept as a declared adaptation): controller at 60 Hz (row 1); interleaved physics (row 2); immediate setting of any line (row 7); fuel safety net 0.3 L (row 18); line reply 20 s (row 19); factor 0.6 at 30 m (row 20, to be confirmed); retirement on a dead engine (row 15, port choice); `held` at the pit lane exit light (adaptation of the port, `spec_drapeaux.md`).

---

## 6. Order of implementation

1. **Fixed AI tick at 40 Hz and pass in phases** (rows 1, 2, 3, 4, 5). It is the base: without it, no constant ported "per step" has the right value. Then check that the largest lateral step is 2.8 m/s (0.07 × 40) and 1 m/s (0.025 × 40).
2. **Line fade** (row 7, §4.2), with the non-increasing distance. It is what prevents the lateral target from jumping.
3. **Cap at the last gear** and **expected speed capped by B** for "slow" and "healthy" (rows 6 and 8); floor 0.9·`Vp` in state 8 (row 9).
4. **`CrashRecovery`** (row 16, §4.8): puts the AIs turned over or stuck back into play.
5. **Faithful retirement** (row 15) and reordering of the recovery (row 5).
6. **Start-lane counter** 100 m / 50 m and memory of opponents at the green (rows 10, 11).
7. **Formation and caution states** (row 13) with `spec_formation.md` and `spec_drapeaux.md`, full-width marks and t* (row 25).
8. Details: smoothing of the throttle on the grid (12), form outside the grid and the stall (17), safety nets of the port (18), settings of state 8 (26).

---

## 7. Uncertainties

- **Last gear**: "last gear" is deduced from the controller's gearbox, which compares the gear engaged with this same field to forbid an upshift; high confidence.
- **Contact field of the wheels** in `CrashRecovery`: the field tested at zero (one per attached wheel) is read as "no contact / no surface". If it means "surface off the road", the rule "keep on the track" would send back a car gone onto the grass; the ISI comment ("artificially keep cars on track") goes in that direction. To be checked in the game (take an AI into a gravel trap).
- **"Up" axis** of `CrashRecovery`: component read in the orientation matrix, interpreted as the vertical of the body's up axis (thresholds 0.5 and 0.7071).
- **`byte_AB8ADC`** (holds the player's car on the brake at the start of the tick): meaning not elucidated, already reported by `spec_formation.md`.
- **Records `unk_74B708`** (104 × 120 bytes, one byte set back to 1 at each pass): not identified.
- **`0x5884`, `0x588C`**: readers not found; `0x5880` is indeed read by the pack.
- **`t_tight`**: its reader is described nowhere; the effect of the initialisation to t + 60·a is therefore not quantified.
- **Direction indicator of the fade** (`0x5A94`): its reader was not followed; the double counting of δ_a is reproduced as it is.
- **Offset set at the line after a rolling start**: the binary copies the **absolute** line latitude into the start-lane offset; if the dry line is not at latitude 0, the target is offset by as much. Reproduce as it is, or check on a track where `wp_path` ≠ 0.
- **AI brake temperatures** (§4.9): use of the factor per wheel not followed (visual probable).
- **R_d, R_f** of the soft cut: engine revs set at the initialisation of the AI physics; exact HDV keys not named.
- **Sorted list with fewer than 6 cars**: no re-sorting; the build order is that of the slots.
- **Player's car under the AI**: several branches exclude it (mistakes, 5 s timers, ρ, fade settings); overall behaviour not tested, not applicable to the current port.
- **States 3, 15, 16, 23**: never set in the code read; considered dead.
