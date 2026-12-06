# Clean-room specification: safety car, lines 7 / 9 / 12 and lap counting under caution (rFactor 1)

Source: `rFactor.exe` 1.255. Full decompilation already extracted (`pits/all_dec.txt`) and working copy of the IDA database (`work_sc/sc.i64`) for a few disassemblies and data values. The text describes a **behaviour**. The `sub_XXXXXX` and the offsets `+0xNNNN` are verification landmarks. Written on 12 November 2026.

Related notes, not repeated here: `spec_formation.md` (§3.3 queues, §3.4 safety car, §3.7 rolling green), `spec_drapeaux.md` (§3.4 full-course yellow, queue law), `spec_steer.md` (§0 frame E, §3.3 line latitudes, §3.7 aimed point), `spec_contact.md` (§1.3, §5 to §9), `spec_tick.md` (§3.3 states 18 to 23, §4.2 fade, §4.3 t*), `spec_commissaire.md` (§3 lap counted at the line). §3.7 below lists the points of these notes that this note corrects.

Notations: Vf = `FormationSpeedKPH` / 3.6 (80 km/h by default); Vp = `RacePitKPH` / 3.6; L = `lap_length` of the AIW; S = `LaneSpacing`; E = point of the dry path of a waypoint (`spec_steer.md` §0); "SC" = safety car.

---

## 0. What to remember

1. **`wp_multipathlat` is stored as it is and counted from E**, not from `wp_pos`. The game converts nothing at the reading. The most direct proof is in the loading smoothing: when the game moves the dry line of a waypoint by Δ, it subtracts Δ from the two values of `wp_multipathlat` so that they stay at the same place in the world. At Brianza_JR, the 162 waypoints of the pit lane (not locked) are exactly the formula of `spec_steer.md` §3.3 counted from E (largest gap 4·10⁻¹⁶). **The port, which reads the locked values from `wp_pos`, places the inner line of Brianza_JR about 4 m to the side.** It is the gap of `wp_path[0]`, −3.99 m at waypoint 0.
2. Bits of `wp_lockedLats`: **1 = inner locked, 2 = outer locked**. A line not locked is recomputed at each use from the widths counted from E, then written back into `wp_multipathlat`.
3. **The smoothing of ±4.5 cm exists in the exe** (`sub_41E7A0`), but not as in the port. The criterion is the maximum cornering speed of the AI, not the curvature. The PLR option **`Auto Line Smooth`** controls it: 1 by default, which smooths only the dry line; 2 smooths the inner one; 3 smooths both. In practice the inner line is smoothed only if it is locked.
4. **Under yellow in single file, all the cars of the queue are in state 21 and follow line 9 (outer)**, not 7. The single file is stored in the second table of files (+0x348). Only the split into double file (yellow state 5) puts the stragglers into the other table (state 22, line 7). The SC follows line 12 (inner + 1.75 m), or the dry line if `ultracarefulyellow` ≠ 0. The head of the queue never takes the SC's line: it adjusts to it only in speed.
5. The SC is **a full vehicle**, loaded into slot 104. It is driven by the AI controller and integrated by the AI physics, like an AI. It has a few exceptions: the line speed cap is Vf and is not set back to 500, there is neither recovery module nor talent pace, and the other cars do not see it in their traffic logic. It stays in the simulation and in the collision set for the whole session, even parked.
6. **The yellow laps are counted at the SC's crossings of the timing line** (polygon `XFINISH`), not at the leader's crossings nor at waypoint 0 of the AIW. The entry into the queue (status 10) and the exit from the queue are also decided at each car's crossing of `XFINISH`. The cumulated position of the queues is n·L + s: n is a **queue counter updated at the timing line**, s is the **AIW distance `wp_score`** adjusted by ±L so that the cut of the lap falls on the timing line.
7. **The green (rolling formation and restart after a yellow) falls before the line**, on an AIW distance test (`sub_486130`). It never falls on a crossing of the line.

---

## 1. Triggering

| Moment | What happens | Landmark |
|---|---|---|
| Loading of the AIW | Reading of the waypoint keys, among which `wp_path`, `wp_multipathlat`, `wp_lockedLats`, `WP_PTRS`, `wp_score`, and of the header keys `LaneSpacing`, `drivinglines`, `ultracarefulyellow`, `SafetyCarReleaseDist` | `sub_41CFE0`; defaults `sub_41FE10`; pointers `sub_41ACB0` |
| Setting up of the field (once per distinct vehicle model) | Smoothing of the dry line and of the inner line (§3.1.6), curvatures, speed profile, then E recomputed according to the wetness and widths from E | `sub_428730` → `sub_41F0F0` → `sub_41E7A0`, `sub_41C290`, `sub_431F50`, `sub_4327A0` |
| Loading of the track | The SC is loaded into slot 104 and **enters the simulation** with the cars. It receives the "special" marker +0x5F0C = 1 and the grid number 104 | `sub_4709A0`; loop of entry into the simulation in `sub_4612F0` |
| Restart of a session | The SC is put back at its starting position and parked (AI state 4) | `sub_461680` → `sub_5B2910` |
| Each frame of a race (session type 7) | Update of the SC: requested line, pit request, end of service, exit under yellow | `sub_48B200` → `sub_5B2BA0` |
| Start of a rolling formation (phase 3, type 2) | Activation of the SC (§3.3.4) | `sub_464AE0` |
| Yellow machine, at each frame | Transitions 0 → … → 6 → 0 (§3.5.4); upkeep of the queues every second from state 2 | `sub_48A3B0`, state entries `sub_488180`, `sub_486690` |
| Timing polygons `XFINISH` (0), `XSECTOR1` (1), `XSECTOR2` (2) | Message "TIMING" (vehicle, sector). For a car of the field: lap score then AI event 1, 2 or 3. **For the SC (index 104): only its sector counter** (§3.5) | `sub_482790` → `sub_46C6F0` → `sub_46A5C0`; SC `sub_5B2A90` |
| Polygons `XPITIN` (−11), `XPITOUT` (−25) | Message "PITSTOP": AI events 4 and 5. **The SC is excluded** (index ≥ 104 ignored) | `sub_482890` |
| AI step, 40 Hz | The SC goes first: waypoint step, controller, physics, then contacts | `sub_4625A0` |

---

## 2. Inputs

| Key | File | Default | Role here |
|---|---|---|---|
| `wp_path=(dry, wet)` | AIW, waypoint | — | E = `wp_pos` + `wp_perp`·(s·dry + (1 − s)·wet), where s = 1 − mean wetness |
| `wp_multipathlat=(inner, outer)` | AIW, waypoint | 0, 0 | Inner and outer latitudes **from E**, stored as they are (+0x30, +0x34) |
| `wp_lockedLats=(n)` | AIW, waypoint | 0 | Bit 1: inner locked; bit 2: outer locked (+0x38) |
| `wp_width=(rl, rr, fl, fr)` | AIW, waypoint | — | wl' = rl − 1.5 + λp and wr' = rr − 1.5 − λp, counted from E (λp = latitude of E) |
| `WP_PTRS=(prev, next, link, branch of the link)` | AIW, waypoint | — | The **link** (+0x19C) serves the end-of-service test (§3.3.6) and the distance on the lap in the lane |
| `wp_score=(sector, distance)` | AIW, waypoint | — | Distance on the lap s (+0x88) and AIW sector (+0x84) |
| `LaneSpacing` | AIW, header | **4.5** | S |
| `drivinglines` | AIW, header | **1** | Number of lines (§3.2.1) |
| `ultracarefulyellow` | AIW, header | **0** | At 0, line 12 is inner + 1.75 m. Otherwise it is the dry line |
| `SafetyCarReleaseDist=(a, b)` | AIW, header | **(0.85; 0.95)** | Exit window of the SC under yellow. A value outside [0, 1] sets both back to (0.85; 0.95) |
| `pitlanepaths=(p, …)` | AIW, header | (7, 9) | Line of the pit lane |
| `[AUX]` `LocationIndex` 0 / 1 | AIW | — | 0: start on the track ahead of the pole; 1: garage place of the SC |
| `[TELEPORT]` `GridIndex` 1 | AIW | — | Reference point of the green (§3.5.6) |
| byte "side of the pole" | AIW, computed (`sub_41BF10`) | — | Parity of the formation lines |
| `Auto Line Smooth` | PLR, [ Game Options ] | **1** (bounds 0 to 3) | 1 = fastest line, 2 = inner/outer, 3 = both (§3.1.6) |
| `<SESSION> Safety Car Collidable` | PLR; championship `RACECOND_safetycarcollision` | 1 | §3.4 |
| `SafetyCar` | RFM | `safetycar.veh` | Vehicle file of the SC |
| `FormationSpeedKPH`, `RacePitKPH`, `RollingStartLoc` | GDB, then RFM | 80, 80, 0 | Vf, Vp, choice of AUX (`spec_formation.md` §2) |
| `MinimumYellowLaps`, `RandomYellowLaps`, `LeadYellowLaps`, `PitsClosedLaps`, `DoubleFileRestarts`, `LuckyDog` | RFM | 2, 1, 2, 1, 0, 0 | Cycle of the yellow (§3.5.4) |

State read during a session: the session phase, the yellow state (0 to 7), the status of each car (5 racing, 9 rolling green before the line, 10 in the queue), its official laps (+0x3CF8), its **timing sector** (+0x3CFC, 0, 1 or 2, updated by the polygons) and its **queue counter** (+0x3DF8). For the SC, its state is read (active, pending, sector, yellow laps, s₀, exit time, timer), stored at `0xB21C94`.

---

## 3. Behaviour

### 3.1 Latitudes of the lines (question 1)

#### 3.1.1 Reading
`wp_multipathlat` is stored as it is in the two floats of the waypoint, and `wp_lockedLats` as an integer. No conversion takes place at the reading. These values are changed afterwards only in two cases:
- the smoothing of the dry line (§3.1.6) subtracts from them the move of E;
- a line not locked is **written back** at each reading by the recomputed value (§3.1.3). The file's value therefore never serves for a line not locked.

#### 3.1.2 Frame
All the line latitudes are counted **from E**, along `wp_perp`.
- The dry line (mode 8) is 0.
- The 3D point of a line of latitude λ is **E + `wp_perp`·λ**, with the `wp_perp` of the file (3D, not renormalised) (`sub_432760`).
- To aim, the steering takes A = E(W_c) + φ·len·d, with d = `dir` in mode 8 and `dir_int` (direction of the inner line) in the other modes, then T = A + `wp_perp`(W_c)·λ_A (`spec_steer.md` §3.7).

E is first `wp_pos` + `wp_perp`·`wp_path[0]`. Once the wetness is known, it is recomputed with the dry/wet blend. Lines 7, 9 and 12 therefore follow E when the track gets wet. **A locked latitude is never read again from `wp_pos`.**

For a port that counts from `wp_pos`, the current latitude of E (λp, that is `wp_path[0]` in dry weather) must be added to all the line latitudes, locked or recomputed.

#### 3.1.3 Inner and outer (`sub_432510`)
- **Inner** I:
  - bit 1 raised: `multipathlat[0]` as it is, without a bound at this step;
  - otherwise: I = max(−wl' ; (S ≥ wr' ? wr' − S : 0)), written back into `multipathlat[0]`.

  On a wide enough road, the inner line not locked **is therefore the dry line**. It moves only if room is lacking on the positive side to fit the outer line.
- **Outer** X:
  - bit 2 raised: `multipathlat[1]` as it is;
  - otherwise: X = min(I + S ; wr'), written back into `multipathlat[1]`.

  If only the inner line is locked, the outer line is the locked inner line + S.
- wl' and wr' are recomputed at the load from E (`sub_4327A0`). They follow the E of the moment.

#### 3.1.4 Latitude of a mode (`sub_422EA0`, reminder completed)

| Mode | Latitude from E |
|---|---|
| 8 | 0 |
| 7 | I |
| 9 | X |
| 6 | I − 3.5 |
| 10 | X + 3.5 |
| 11 | −3.5 |
| 5 | I − 6.5 |
| 12 | **I + 1.75 if `ultracarefulyellow` = 0, otherwise 0** (dry line) |
| 0, 1 | Recovery edge (`spec_erreurs.md`) |
| 2, 3, 4 | 0 |

The requested offset is added, then the weave A_w·sin(t/P_w)·ρ, except in qualifying and in learning mode. The sum is finally bounded to [−wl' ; wr'] of the waypoint considered. The bound is applied only in the "weave" branch. In a race, a locked latitude that would leave the road is therefore brought back onto the edge, after the weave.

#### 3.1.5 Example, Brianza_JR, waypoint 0
- `wp_path[0]` = −3.9945; `wp_width` = (5.650; 5.588); `wp_multipathlat` = (0.6521; 5.1521); bit 1 only.
- From these, wl' = 0.1555 and wr' = 8.0825.
- Latitudes from E: I = 0.6521, X = min(0.6521 + 4.5; 8.0825) = 5.1521, line 12 = 2.4021.
- The same latitudes from `wp_pos`: I = −3.342, X = +1.158, line 12 = −1.592.
- The port, which puts I at +0.652 from `wp_pos`, is offset by 3.99 m. The error is the same for lines 9 and 12.

#### 3.1.6 Smoothing at the load (`sub_41E7A0`)
**It exists in the exe.** It runs at the start of the computation of the profiles, once for **each distinct vehicle model** of the field (`sub_428730`). The effect therefore accumulates from one model to the next.

It is controlled by the bits of the PLR option `Auto Line Smooth`:
- **pass 1 (bit 1)**: dry line;
- **pass 2 (bit 2)**: inner line.

With the default value 1, only pass 1 takes place.

1. **Preparation**: E is set back to `wp_pos` + `wp_perp`·`wp_path[0]` for all the waypoints.
2. **Order of processing**, for each pass:
   - The processing concerns only the waypoints of the main loop (branch 0) that have a previous and a next one.
   - Its maximum cornering speed v(w) is computed for each. It comes from the circle that goes through the line points of the previous one, of the waypoint and of the next one, projected on the ground, from the banking and the local gravity, with the performance tables of the vehicle (`sub_41C290`, then a search by bisection between 0 and 128 m/s).
   - Pass 1 takes the points E; pass 2 takes the points of the inner line.
   - The waypoints are sorted by increasing v: **the slowest first**.
3. **For each waypoint**, in this order:
   - m₀ = min(v(prev.), v(w), v(next)) is noted.
   - Ten positions are tried, **λ₀ − 0.045 to λ₀ + 0.045 m by steps of 0.01 m**. λ₀ is the current value: `wp_path[0]` in pass 1, `multipathlat[0]` in pass 2.
   - For each trial, the three speeds are recomputed. The position is kept if the minimum **strictly** exceeds the best minimum already found.
   - The original position stays the first "best": it moves only if a position does better.
4. **Application**, with Δ = λ* − λ₀:
   - pass 1: E = `wp_pos` + `wp_perp`·λ*, **`multipathlat[0]` and `multipathlat[1]` reduced by Δ**, then `wp_path[0]` = λ*. The move is permanent for the rest of the session;
   - pass 2: `multipathlat[0]` = λ*. For an inner line not locked, each trial is at once overwritten by the recomputation of §3.1.3. **This pass therefore changes only the locked inner lines.**
5. The outer line is never smoothed.

Probable gaps with the port:
- the criterion is the minimum of the AI cornering speed over three waypoints, not the curvature;
- the waypoints are processed from the slowest to the fastest;
- the compensation of `multipathlat` is mandatory;
- the PLR option is 1 by default, so no smoothing of the inner line;
- the steps are exactly 1 cm, at ±4.5 cm.

### 3.2 Lines followed by the SC and by the queues (question 2)

#### 3.2.1 Acceptance of lines 7, 9 and 12 when `drivinglines` = 1
There are three paths to change line.
- **Direct setting** (`sub_427DF0`): with a single driving line, the requested line is replaced by 8, **except in phase 3 (formation)**. The parity lines of the formation are therefore accepted.
- **Direct write without a check**:
  - in state 7, line 9 (second file) or 7 is written at each step, even with a single line;
  - the SC receives 12 at its exit under yellow (§3.3.5).
- **Request with a fade** (`sub_423890`): with a single line, any request other than 8 is refused, **except** in three cases:
  - the car is in state 21 or 22;
  - **the SC is active**. It is a global flag: as long as it is active, all the cars can request 7 or 9;
  - the request comes from the SC itself. It also passes all the gap and neighbourhood checks.

Return to the dry line: in state 7, the crossing of `XFINISH` sets state 6. With a single line, it sets line 8 and sets the start-lane offset to the line latitude aimed just before (§3.2.4).

#### 3.2.2 Rolling formation (phase 3, type 2)
- **Cars**: state 17. The parity line is rewritten at each step:
  - pole byte at 0: 9 for an odd grid number, 7 for an even one;
  - byte at 1: the reverse.

  The lateral offset o₁ is set back to 0 at each step, and the aimed latitude is bounded to the bounds of the step. This holds in both files, A and B.
- **SC**:
  - the activation first sets 12 for it (§3.3.4);
  - the AI reinitialisation that follows puts it back on the **parity line of its grid number, 104**, that is 7 with the pole byte at 0 and 9 otherwise;
  - from the next frame, the steward **requests line 12 with a fade of 5 s** (rate 0.005 per 40 Hz step, distance to the new line monotonic);
  - it requests 12 again at each frame, which has no effect once the line is reached;
  - the SC is then in state 8 (towards the pits), where nothing else touches its line.

#### 3.2.3 Full-course yellow
- **Single file** (yellow states 1 to 4, and 5 without a split):
  - any car that enters the queue is stored in the table +0x348 (`sub_484B70`). The "second file" test (`sub_482390`) is on this table;
  - all the cars of the queue are therefore in **state 21** and request **line 9 (outer)**, on the main loop, with a fade of 5 s. After 5 s of cumulated refusals, the request is forced;
  - a car with status 10 that is in no table (for example still in the pits) goes to state 22: line 7, and only outside the pit lane.
- **Double file** (`DoubleFileRestarts` > 0, at the entry of state 5, if at least `DoubleFileRestarts` laps remain for the leader):
  - the queue is split according to the value "official laps − queue counter";
  - the cars that have the largest value, that is the **leader's lap**, stay in +0x348: state 21, line 9;
  - **the stragglers** go into the table +4: state 22, line 7;
  - the cars that carry a "longest line" penalty are then put back at the end of the longest file (`sub_4851E0`);
  - the message "Double File Restart" appears only if at least one car was put into +4.
- **SC**: line 12 set directly at the exit (§3.3.5). It is the inner line + 1.75 m: with S = 4.5, it is 2.75 m from the single file, on the inner side.
  - As long as the "pending" flag is raised, the SC requests nothing (§3.3.5).
  - Then it requests 12 again at each frame. On the lucky dog rule, it requests **line 9 for 2 s**, with the same fade of 5 s: it therefore reaches only about 40 % of the way, then comes back towards 12.
- **Line 5** (inner − 6.5 m): it is taken by the SC only in state 19, if the "pending" flag is raised. Yet the exit of the SC puts it directly into state 18 (§3.3.5). This path is not taken in practice.

#### 3.2.4 Additional lateral offsets
- **Weave**: it applies to all the cars driven by the AI, **the SC included**, and to all the lines, outside qualifying.
  - Amplitude A_w = 0.10 to 0.99 m (draw by steps of 0.01); divisor P_w = 2 to 9 s (integer), in sin(t/P_w); factor ρ that rises from 0 to 1 in 1 s after each reinitialisation.
  - A_w and P_w are drawn again at each replacement of the car.
  - The total is bounded to the road (§3.1.4).
- **Offset o₁**:
  - forced to 0 at each step in states 7, 17, 24 and 25;
  - free in states 21 and 22, where it carries the traffic gaps (step of 0.025 m, 0.07 m towards the overtaking side);
  - in addition, the rule "neighbour in the queue" moves the car 3 m aside when the contact approaches (`spec_drapeaux.md` §3.4).
- **Start lane** (±2 m, held 100 m): **never** in a rolling formation nor at the restart. Only the carry-over at the crossing of `XFINISH` in state 7 with a single line remains:
  - the start-lane offset takes the old line latitude (that of 7 or of 9, weave included), and the target therefore does not jump;
  - it then comes back towards 0 by 0.02 m per step (0.8 m/s), as soon as the start-lane budget is used up (`spec_tick.md` §4.4).

#### 3.2.5 The head of the queue and the SC
The head of the queue **does not take the SC's line**.
- Laterally, it follows the line of its state: 9 in single file, 9 or 7 in double file, parity in formation.
- In speed, it settles about 20 m behind the SC (queue law, `spec_formation.md` §3.5).

### 3.3 The SC as an object (question 3)

#### 3.3.1 Identity
- **Vehicle**: a full vehicle (VEH, HDV, GEN). It is chosen by the RFM key `SafetyCar`, compared with the file name without a path, and replaced by the first vehicle of the list if it cannot be found (`sub_4709A0`).
- **Slot**: it occupies the reserved slot 104, just after the 104 slots of the field.
- **Markers**:
  - at the loading of the track: "special" marker (+0x5F0C) = 1, grid number 104, garage slot 51;
  - controller type: **AI (1)** in single player, 2 (remote) on a multiplayer client.
- **Simulation**: it **enters the simulation at the loading of the track and does not leave it**. It is part of the collision set for the whole session, parked or not.
- **Outside the score**: it appears neither in the list of the cars (`Value`), nor in the standings, nor in the results, nor in the incident severity, nor in the queues.
  - The timing polygons update only its sector counter (§3.5).
  - The pit lane polygons ignore it.
  - It has no strategy: the deadline "line + 2 s" is never armed, since it does not receive the AI event of the line.

#### 3.3.2 Driving and physics
It follows **the same code as an AI**: waypoint step, AI controller at 40 Hz (`sub_4318C0`), AI physics (`sub_5A1290`), then contact pass. It is even processed **first** at each step. Its commands come from the same functions: lateral `sub_421FF0`, steering `sub_421A30`, pedals `sub_426D90`, throttle cap at the last gear, gearbox `sub_421E40`, smoothing (3, 2, 1)/6.

Differences found:
- **Line speed**: its line speed (+0x5910) is **never set back to 500** at the start of the step, nor to Vp in the pit lane (`sub_422B20` ignores it).
  - The pedals make it a **hard cap** B = max(min(B ; line speed) ; floor).
  - The floor is 5 m/s, and 0.9·Vp in state 8.
  - With the line speed at Vf, **v ≤ Vf** is obtained in state 18 and **v ≤ max(Vf ; 0.9·Vp)** in state 8.
  - In the pit lane, state 8 sets its line speed and its limit A to 500: the cap falls.
- **Limit A**: the limit A (+0x590C) **is** set back to 500 at each step, as for the others. After the traffic module, A and B take back their value from before this module. The lateral bounds that this module computes stay applied.
- **No recovery module**: neither preferred line, nor slide, nor being stuck, nor reverse (`sub_42D260` skipped).
- **Pace**: the planner treats it as a track with several lines, with a **pace of 1** (no talent reduction on the profile). It also ignores some waypoint event speeds (`wp_wpse`).
- **AI mistakes** (`AI Mistakes`): they are armed as for any car that is not the player's. No exclusion was found.
- **Stop handler** (states 0 to 4): it only does brake 1, throttle 0, steering 0.
- **Invisible to the traffic of the others**: it is not in the list of the cars sorted by distance. The other AIs therefore **never** see it as a neighbour: no avoidance, no overtaking, no rule "neighbour in the queue". Only the queue law of the head and the mark t* hold them back. It finds its own neighbours by its distance on the lap.

#### 3.3.3 Position when it is not active
- **Restart of a session and skip of a rolling formation**: it is teleported, at zero speed, to the position of `sub_486A50`, then parked in state 4.
  - This position is `[AUX]` 0 only in a rolling start with `RollingStartLoc` = 0, in phase 0 without reconnaissance, in phase 2 or in the first 2 seconds of the formation (`spec_formation.md` §3.4.2).
  - In all the other cases, it is `[AUX]` 1.
- **End of service**: in state 8, it goes down the pit lane. At the arrival at its stopping place, the planner **puts it exactly on `[AUX]` 1**, at zero speed, in state 2. It stays there, since the stop handler does nothing for it. It is **not** teleported to the entry of the lane: the polygon `XPITIN` is not passed on to it.
- **Parked, it stays a physics object in the simulation**. It is solid if `Safety Car Collidable` = 1 (§3.4). No rendering exclusion was found (Uncertainties).
- An "active" byte of the car (+0x17AF) is copied at each frame and sent over the network. It is the car's warning byte: it switches `WARNINGLIGHT` on as long as it leads (read again on 16 November 2026, `spec_circuits.md` §11.3; `Warning Light Anim Speed` is never read).

#### 3.3.4 Activation in a rolling formation (`sub_464AE0`, start of phase 3, type 2, server or single player)
1. Activation (`sub_5B2B20`, without waiting):
   - exit time = t; lucky dog timer = −1; line 12; line speed and limit A = Vf;
   - start of the exit: state 18, flag "in the lane" = 1, imposed latitude 0, o₁ = 0;
   - yellow lap counter = 0; sector = 0; s₀ = its distance on the lap.
2. AI reinitialisation:
   - state 17 by the phase;
   - parity line (7 if the pole byte is 0);
   - o₁ = latitude of the car − latitude of the line, ρ = 0.
3. Flag "active" = 1.
4. At the next frame (`sub_5B2BA0`):
   - request of line 12 with a fade of 5 s;
   - since the yellow state is 0: **pit request**. The state goes to 8, the aimed branch to 1, the indicator "has driven on the track" is raised on branch 0.
   - These two requests are made again at each frame.
5. At each crossing of a timing polygon in phase 3, a new pit request is made (without effect if it is already in state 8).

#### 3.3.5 Exit under yellow (`sub_5B2BA0`, SC inactive)
- **Exit condition**: the yellow state is neither 0, nor 5, nor 6; the leader (place 1) exists; its distance on the lap (AIW distance without adjustment, in [0, L[) is **strictly between a·L and b·L** (`SafetyCarReleaseDist`, 0.85 and 0.95 by default).
- **Activation with waiting**:
  - as §3.3.4, point 1, but with the "pending" flag raised;
  - line 12 **set directly**, without a fade;
  - **state 18** (no processing of its own);
  - flag "active" = 1 and exit message.
- It therefore starts from `[AUX]` 1, generally in the pit lane, on line 12 of the waypoints where it is, at Vf at most. It is not limited to Vp, since it is not in state 9.
- **"Pending" flag**: it drops when the head of the queue (table +0x348, otherwise +4) is close enough.
  - With g = signed gap along the lap from the head to the SC (waypoint distances, brought back to ±L/2), −50 ≤ g < 30 m is tested.
  - If |g| < 50 m, g is replaced by the 3D projection of (SC − head) on the direction of the head's waypoint.
  - As long as the flag is raised, the SC requests no line. It is its only effect found: it does not touch its speed.
- **Speed**: no instruction tied to the queue. The SC drives like an AI capped at Vf. It is the head that catches it up (queue law). If the SC is behind (g < 0), the head is capped at v_SC − 4 and lets it pass.
- **Yellow state 5** ("green at the next lap"): pit request of the SC, which goes to state 8, keeps its line 12 and takes branch 1.

#### 3.3.6 End of service, or "peel off" (`sub_5B2BA0`, SC active)
At each frame, it is checked whether the branch of its current waypoint is no longer 0 (it has gone onto a pit branch) while it was at the previous frame:
- **It stays active** if the pit waypoint on which it is has a **`WP_PTRS` link to a waypoint of the main loop** and if s_pit + 2·v ≤ L. Here s_pit is the `wp_score` of this waypoint and v the 3D speed. The test is then made again at each frame.
- **Otherwise it becomes inactive**: flag at 0 and message.

Consequences:
- **Brianza_JR**: no waypoint of the lane has a link. The SC stops leading **as soon as its waypoint goes onto the pit branch** (s ≈ 1846 m out of 2418).
- **Jacksonville500**: the lane is doubled with links. The SC stays active until about 2·v before the end of the lap in AIW distance.

Then, the SC goes on in state 8 up to its stopping place (§3.3.3).

#### 3.3.7 Wear, damage, fuel
- **Car-to-car contacts**: no impulse, no position correction, no damage for the SC (§3.4).
- **Walls**: handled as for an AI. It receives the impulse and the correction, and damage is possible. During phase 3, there is no damage, as for any AI.
- **Fuel**: no exclusion in the consumption.
- **Retirement**: the common rule (damage out of use, fuel ≤ 0.001 or fewer than 4 wheels → state 5) does not exclude the SC. Case not studied (Uncertainties).

#### 3.3.8 Its waypoint at the exit, and its speed in the lane (complement of 15 November 2026)

Read on a copy of the database (`p1_susp`), functions `sub_5B2B20`, `sub_427C50`, `sub_425CC0`, `sub_41B170`, `sub_42D560`, `sub_41AEE0`, `sub_4277C0`, `sub_42C020`. **Certainty: high** for the order of the operations and the two choice rules; the tie-break rule of the nearest point (below, "refinement") is read but not ported.

**The starting point.** At each exit (start of a rolling formation, or yellow), the activation **clears all the waypoints** of the car (the current point and the chain of those that follow), then calls the pit-exit initialisation common to all the cars. It sets the car's "current branch" to **1** (the pit lane) and redoes the tracking of the points: for lack of a current point, it takes **the nearest point of branch 1** (3D distance to the line point), or the next point if the car has already passed it in the direction of the point. For the safety car, the state becomes 18.

In a rolling formation only, the AI reset of the phase change follows at once, and **clears the points again**. It decides whether the car is "in the pits": the vehicle's "in the lane" byte, or else the nearest point among the loop (branch 0) and the first lane (branch 1), and branch 2 if the AIW declares `pitlanes` ≥ 2 (`[Features]`), distance taken on `wp_pos` with the height counted **four times**, is a point of branch 1 **without a `WP_PTRS` link** to the loop. The stubs of the stalls and of the cells (branches beyond) do not count.
- In the pits: current branch 1, nearest point of the lane as above.
- Otherwise: current branch 0, nearest point of the loop.

The case "pit cell reached" of this reset (less than 1.75 m from its stall, state 2) does not play: the safety car's stall is `[AUX]` 1, but its pit state is 0 since it is parked (`sub_427C20`), and the rule requires a state that is not zero and different from 4.

Refinement (read, not ported): among the near points, the game prefers the one whose road (far widths) contains the position, or which it leaves the least. At the 77 `[AUX]` of the 37 installed AIWs, this tie-break gives the same answer ("in the pits" or not) as the nearest point (checked by taking the lateral distance outside the far widths, among the points less than 30 m further than the nearest).

Consequences on the installed tracks:
- **Orchard_Lake_Oval**: `[AUX]` 1 is 12 m behind stall 1 (`PitPos` of team 0, point 1031, a stub whose next is itself). The point kept is point 690 of the lane, at 17 m. The safety car joins the lane, goes down it at Vf up to its exit (point 926, towards point 295 of the loop, s ≈ 1,685 m), drives 260 m on the track, takes the lane again at the entry (point 338, s ≈ 1,947 m), stays in the lead there as long as s_pit + 2·v ≤ L (§3.3.6: the points of the lane are linked to the loop there), stops leading around s ≈ 2,860 m, then joins its place.
- **Jacksonville500**, **Joesville_Speedway**: `[AUX]` 0 and 1 are in the lane, without a link to the loop at the nearest point: the car is "in the pits", even starting from `[AUX]` 0.
- Everywhere else, `[AUX]` 0 is on the loop and `[AUX]` 1 in the lane.

A port that kept the point of the nearest branch, stubs included, trapped the safety car on the stub of a stall (its next is itself) at eight installed `[AUX]` 1: Lienz_Foothills, Lienz_GP, Lienz_RHC, Mills_Long, Mills_Short, Orchard_Lake_Oval, Toban_Long_24, Toban_Short. It stayed in the lead without moving: the field stopped behind it (formation of Orchard Lake) or the yellow did not end.

**Line speed in the lane (clarification of §3.3.2).** The pit request (`sub_4277C0`) sets back to 0 a flag "has driven on the track"; state 8 (`sub_42C020`) raises it as soon as the current point is on the loop. Only with this flag, on a pit point, do the line speed and the limit A of the safety car go to 500. Coming out of its place through the lane, before having driven on the track, it therefore keeps **Vf** (and the floor 0.9·Vp of state 8). The approach to the place is armed, too, only with this flag: the car does not stop at its place when going past it at the start.

The pit request is refused to a car already on branch 1 only if it is not "special"; the safety car is: it is in state 8 from the first frame, in the pits as on the track.

#### 3.3.9 In the pit lane: no lane speed (21 November 2026, copy `p2_3`)

The lane polygons never reach the safety car (`sub_482890` returns for a slot ≥ 104): the safety car's branch of the `XPITIN` event (`sub_5B2910`, line 12) is never reached, and in the lane it stays in state 8 (no state 9, no lane register, no Vp). Its walk skips the `wp_wpse` point and the marks: it has no lane speed at all, only its line speed (Vf, or 500 once it has driven on the track, §3.3.8), the corner speeds of the lane's points and the stop at its place. Details: `spec_garage` §9.3.

### 3.4 `Safety Car Collidable` (question 4)
- **Value**: PLR `<SESSION> Safety Car Collidable` (1 by default, 0 to 1), or `RACECOND_safetycarcollision` in a championship. It is copied into the byte read by the contact record.
- **Effect on the car-to-car contacts** (`sub_59DD00`):
  - a contact record between two cars is kept only if the value is 1, **or** if both slots are < 104;
  - at 0, any contact with slot 104 is thrown away, **in both directions**: the SC's feelers against the hull of a car, and the feelers of a car against the hull of the SC;
  - there is **no distinction between the player and the AI**, nor between SC active, pending, inactive or parked. The SC is in the collision set permanently, and the "active" flag is not read at this place.
- **Contact kept** (value 1): the SC is an **infinite mass**.
  - The effective mass of the hit is that of the other car alone.
  - The SC receives neither impulse, nor position correction, nor damage. The response loop skips the application for it, in A as in B, on the records of car type.
  - The other car receives everything.
  - The wheel-against-wheel test is not done against the SC (`spec_contact.md` §5.3).
- **Rate**: an SC-AI pair is filtered by the AI-AI rate (`AI to AI Collision Rate`), since both controllers are AIs. An SC-player pair is tested at each 40 Hz pass. This is deduced from `spec_contact.md` §1.2 and not checked again here.
- **Walls and track**: the option has no effect. The SC hits the walls like an ordinary car.
- **Private qualifying** (global byte of the steward +0xE9, set by `PrivateQualifying`): all the vehicles become untouchable, except those marked "special", so the SC. It has no effect in a race. This resolves the "global mode" uncertainty of `spec_contact.md`.

### 3.5 Counting of the laps under yellow and in formation (question 5)

#### 3.5.1 What is decided at the timing line (`XFINISH` and sectors)
Each car of the field has a **timing sector** (0 after `XFINISH`, then 1, then 2). It advances only in the order 0 → 1 → 2 → 0 (`sub_46C6F0`). At the crossing of `XFINISH` (`sub_46A5C0`, sector 0), in this order:
1. Status 9 goes to 5.
2. The **queue counter** is increased by 1.
3. The rest depends on the yellow state:
   - **0 or 6**: status "racing" (AI event 7);
   - **1 to 5 and 7**: the car **enters the queue** (status 10, event 7) if it has already driven (laps > 0, or sector 1 seen).
     - In state 1 only, in addition **no other car with more laps than it** must still be outside the queue: the queue fills in race order, the leader first.
     - If the car was not already in status 10, its queue counter is **brought back** by 1. The counter therefore counts only the crossings made in the queue.
     - At the first entry, if it is not in the pit lane, it is **added at the end of the queue** (`sub_484B70`), and the instant t* is t + 2 s (`spec_tick.md` §4.3).
4. The official lap is counted according to `spec_commissaire.md` §3: it is not during the formation phase.

For the **SC**, `XFINISH`, `XSECTOR1` and `XSECTOR2` update only its sector. If it crosses `XFINISH` **from sector 2**, while the yellow state is > 0 or the phase is < 5 (formation included), then:
- **its yellow lap counter increases by 1**;
- **the queue counter of all the cars decreases by 1**. Its own stays at its value, 0 since the start of the yellow.

This change of frame keeps the gaps continuous when the SC changes lap.

Other moments when the queue counter changes:
- reset to 0 of all the cars and of the SC at the entry of yellow state 1;
- −1 for the car designated "lucky dog";
- reset to 0 at the skip of a rolling formation;
- at the pit exit under yellow (states 2 to 5, and 7): −1 if the car comes out **ahead** of the SC by at least 200 m in distance on the lap (0 m in a special case of the lane), otherwise 0. The car is then added at the end of the queue **without** status 10. It will take it at its next crossing of `XFINISH`.

#### 3.5.2 What is decided on the AIW distance
- **s of a car** (`sub_595A30`): the `wp_score` (distance, +0x88) of the nearest AIW waypoint is taken, then the projection of (P − `wp_pos`) on the direction `wp_pos`(next) − `wp_pos`(previous) is added. The nearest waypoint is kept as long as the car has not moved by more than 0.25 m. Then, s is **adjusted with the timing sector**:
  - timing sector 2 (not yet past `XFINISH`) and AIW sector of waypoint 0 (already past waypoint 0): s + L;
  - timing sector 0 (already past `XFINISH`) and AIW sector 2: s − L;
  - for the SC, its own sector is used.

  The cut of the lap thus falls back **on the timing line**. s can leave [0, L[ by the gap between waypoint 0 and the line.
- **"AI" distance on the lap** (+0x5974): the `wp_score` of the current waypoint W₀, or that of the linked waypoint of the main loop if W₀ is in the lane. It has the resolution of a waypoint. It serves the signed gap brought back to ±L/2, used by the wait of the SC (30 m), by the gap to the partner (+15 m) and by the lucky dog test (40 m).
- **Exit of the SC**: distance on the lap of the leader, without adjustment, in [0, L[.
- **End of service of the SC**: `wp_score` of the pit waypoint, s_pit + 2·v ≤ L.
- **Green** (§3.5.6): s of the head and of the point `[TELEPORT]` 1.
- **Pits closed and open** (§3.5.4): distance on the lap of the SC, compared with a reference point X − 100 m.

#### 3.5.3 Cumulated position of the queues
**x = n·L + s**.
- n is the queue counter (§3.5.1, timing line).
- s is the adjusted AIW distance (§3.5.2).
- For the SC: n = its counter, frozen, and s = its distance with its sector.

The gap of a car to the one that precedes it is x_ahead − x_self. If it is less than 20 m in absolute value, it is replaced by a 3D projection (`sub_468500`).

It is therefore **neither** the number of official laps, **nor** a pure AIW distance. The laps come from the timing line, the position in the lap comes from the AIW, and the cut is on the timing line.

#### 3.5.4 Cycle of the yellow (`sub_48A3B0`)
- **0 → 1**: incident (`spec_commissaire.md` §1). At the entry into state 1:
  - queues emptied;
  - queue counters at 0;
  - yellow lap counter of the SC at 0, and **its sector set to 1**;
  - phase 6.
- **1 → 2**: when **the leader (place 1) has status 10**, that is **at its crossing of `XFINISH`**. N = `MinimumYellowLaps` + random integer in [0, `RandomYellowLaps`] is drawn.
- **2 → 3 or 4**, then **3 → 4** (`sub_482FD0`): everything is counted on the SC. Two conditions are needed:
  - the yellow lap counter of the SC is ≥ `PitsClosedLaps` − 1 (+ 1 in 3 → 4, and + 1 more if, at the entry into state 2, the SC was in a window just before the reference point);
  - the SC has passed X − 100 m, X being a reference point of the track not identified (probably the pit entry). The window is min(max(200; `AIRaceTimeMid`·Vf·1.25); 0.6·L).

  It goes directly to 4 if N ≤ `LeadYellowLaps`, if N + laps of the leader ≥ race laps, or if the condition "+ 1" is already met.
- **4 → 5**: **yellow lap counter of the SC ≥ N − 1**. These are therefore crossings of `XFINISH` by the SC.
  - The double file, if any, is formed at this moment (§3.2.3).
  - At the entry into 5, the SC requests the pits, and the message "Green Flag Next Time Around" is shown if no car is in its last lap.
- **5 → 6, green**: `sub_486130` is true (§3.5.6). There is **no** delay of 1 s here: the green is immediate.
  - The cars still in status 10 in states 21 and 22 go to state 7: they keep their file and no longer have a limit.
- **6 → 0**: the SC is inactive **and** the first car of the queue no longer has status 10. It loses it **at its next crossing of `XFINISH`**: status 5, then line event, state 6, and line 8 with a single driving line.

From state 2, the queues are kept up every second (car to follow, chain and T_s, `spec_formation.md` §3.3).

#### 3.5.5 Rolling formation
- The formation laps do not count as official laps: in phase 3, the crossing of sector 1 raises another indicator (`spec_commissaire.md` §3).
- The queue counter is increased at each crossing of `XFINISH` by a car. The yellow state is 0, so nothing brings it back.
- Each crossing of `XFINISH` by the SC from sector 2 lowers the counters of all the cars, as in §3.5.1.
- There is no formation lap counted by the SC to decide anything: it requests the pits from the first frame, and the end of the formation follows §3.3.6 then §3.5.6.

#### 3.5.6 Rolling green and restart (`sub_486130`, same function for both)
- The test is false as long as the SC is active.
- H is the head of the table +0x348, or that of +4 if the first is empty. Without H, the green falls as soon as t ≥ T_s + 2 s.
- s_H is its adjusted AIW distance (§3.5.2). It needs:
  1. s_H ≥ 0.75·L;
  2. if `[TELEPORT]` 1 exists and its waypoint W is found, and as long as s_H < L − 1.75·v_H: s_H ≥ s_W + D, with s_W brought back to ±L/2 around s_H and D drawn in [50, 100[ m;
  3. s_H + 1.5·v_H ≤ L;
  4. the head of the other table, if it is not H, also satisfies s + 1.5·v ≤ L;
  5. t ≥ T_s + 2 s.
- **The green therefore falls before the line**, at the latest about 1.5 s before it. The "line" is here the end of the lap in adjusted AIW distance.
  - In formation, the steward schedules the green 1 s later (`spec_formation.md` §3.7).
  - Under yellow, it is immediate (state 6).
- **Head that misses the green**: if H has passed the line with a queue counter equal to 1, while the conditions were met at the previous frame, a message is sent (network, code 30). The green is not given at this lap.
- **After the green**: status 9 and mode 7 at the rolling start, or mode 7 from states 21 and 22 at the restart. The next crossing of `XFINISH` sets the status back to 5 and puts the car into free racing.

#### 3.5.7 What this changes for a port that counts at waypoint 0 of the AIW
- **Entry into the queue** (status 10, insertion, t*), **crossing of the leader** (1 → 2), **exit from the queue** (6 → 0) and **return to free racing**: at the crossing of `XFINISH`, not at waypoint 0.
- **Advance of the cycle** 2 → 3/4 → 5: at the crossings of `XFINISH` **by the SC**, in its own counter. These are not the crossings of the leader.
- **Queue counter of the SC**: it is never "adjusted" at each crossing. It stays at its value, and it is **the counters of the cars** that go down by 1 when the SC crosses the line.
- **Cumulated position**: n·L + s, with s taken in the AIW but adjusted by ±L around the timing line with the timing sector.
- **Green**: AIW distance test before the line. There is never a green at the crossing.

### 3.6 Chronological summary

**Under yellow**:
1. Incident: state 1, queues emptied, phase 6.
2. Each car enters the queue at its crossing of `XFINISH`, the leader first: status 10, then state 21 and line 9.
3. When the leader is in the window [0.85; 0.95]·L, the SC starts from `[AUX]` 1, line 12, at Vf at most.
4. The head catches it up and settles at 20 m.
5. Laps counted at the crossings of `XFINISH` by the SC.
6. At N − 1 laps: state 5, double file if any, the SC requests the pits.
7. The SC enters the pit lane and stops leading (§3.3.6). The head accelerates towards 2·Vf.
8. Green before the line (state 6). Each car becomes free again at its next crossing of `XFINISH`.
9. State 0 when the head has passed the line.

**In a rolling formation**: the SC, set on `[AUX]` 0 or 1, is activated at the start of phase 3. It goes from the parity line to line 12 in 5 s, drives at max(Vf; 0.9·Vp) at most while aiming at the pits, stops leading according to §3.3.6, then the green follows `spec_formation.md` §3.7.

### 3.7 Corrections to the existing notes
- **`spec_drapeaux.md` §3.4, points 4 and 8, "In single file, everyone is in 22"**: this is wrong. The single file is stored in the table +0x348, which is the "second file": **state 21, line 9**. State 22 and line 7 hold only for the cars of the table +4, that is the stragglers after the split, and for a car in status 10 that is in no table.
- **`spec_drapeaux.md` §3.4, double file**: the split is not made by alternation. It separates the leader's lap (+0x348, line 9) from the stragglers (+4, line 7). `DoubleFileRestarts` is the minimum number of remaining laps to apply it.
- **`spec_tick.md` §3.3, state 19, "global flag of lucky dog"**: this flag is the SC's **wait for the head of the queue** (byte +1 of the SC state). The lucky dog is the timer of 2 s on line 9.
- **`spec_formation.md` §3.4.1, "stored limit … not reset to 500"**: it is the **line speed** (+0x5910) that is not reset and that becomes the cap B. The limit A (+0x590C) is set back to 500 as for all.
- **`spec_formation.md` §3.4.6**: "a neighbour on the main loop" is the **`WP_PTRS` link** of the pit waypoint where the SC is. Without a link, which is the case of Brianza_JR, the end of service is immediate at the entry of the pit branch. The lane entry event is not "ignored during the formation" for the SC: it is never passed on to it, in any phase.
- **`spec_steer.md` §6, point 4**: resolved. The latitudes of `wp_multipathlat` are counted from E (§3.1).
- **`spec_contact.md` §15, "global mode"**: it is the private qualifying (§3.4).

### 3.8 Broken-down safety car, `CrashRecovery` and `Vehicle Removal` (complement of 16 November 2026)

Read again on the copy `p2_3b` (`sub_4625A0`, `sub_45F700`, `sub_5A0DA0`, `sub_5B2BA0`, `sub_5B2980`, `sub_5B29F0`, `sub_464AE0`, `sub_489470`).

1. **Neither `Vehicle Removal` nor `CrashRecovery`** [H]. The two rules run only for the cars of the list `dword_756A78` (`Value` entries), filled by `sub_45F700` with the slots 0 to 103; the safety car's slot 104 is never in it. It is therefore never set on `[AUX]` 1 by `Vehicle Removal`, never receives the retirement status by this way, and gets no putting back on its wheels or return to a sound pose either (`spec_replacements.md` §8.1).
2. **The "active" flag** [H] drops only in two ways: the end-of-service test of `sub_5B2BA0` (§3.3.6; only call of `sub_5B2980(0)`, at `0x5B2D51`) and the restart of a session (`sub_489470` → `sub_5B29F0(0)`). The phase changes (`sub_464AE0`) do not lower it; neither the failure, nor the state of the AI, nor the mechanical state are read.
3. **No replacement** [H]: there is only one safety car slot (104), and nothing designates another car.
4. **When it breaks down under yellow** (with §4, point 4) [M]:
   - broken (mechanical state 2), it goes to the AI's retirement, pulls over at the edge and stays there; it does not come in: sending a stopped car back to the garage requires the retirement status, which it never receives (point 1);
   - it stays active: in yellow states 2 to 4, the cycle advances at the crossings of `XFINISH` by the safety car (§3.5.4) and no longer advances; in state 5, the green requires an inactive safety car (§3.5.6) and does not come; the yellow never ends;
   - the queue still follows it: the head adjusts to V_ref = |v_SC + 0.4·a_SC| = 0 (`spec_drapeaux.md` §3.4.6); below 20 m, the hard cap V_ref − 4 + 0.1·g is negative: the head **stops about twenty metres behind it** (distance on the lap, 3D projection below 20 m), the whole queue behind;
   - deduced consequence, not observed [B]: a timed race ends at its time, under yellow; a race over a number of laps can end only if the player, whom the queue law does not hold back, completes the distance in the lead.
5. **Current port** (16 November 2026; Corrected on 22 November 2026: `ai.c` now excludes the safety car from both `crash_recovery` and `bot_removal`, no gap left there, and the line numbers no longer match, `spec_replacements.md` §8.1): `ai.c:8305` (no `bot_removal` for it: conforming); `ai.c:8304` (`crash_recovery` is applied to it: gap); `ai.c:8348–8352` (it stays at the edge, active: conforming); queue law `ai.c:4903–4929` (the same law: the queue must stop behind it; the test of 15 November at Jacksonville500, flag fallen under yellow, is to be looked at again with this point in mind).

---

## 4. Uncertainties
1. **Reference point X** of the pits closed and open (`flt_B1AF14`): the reading is seen, the writer is not found (indirect write). It is probably the distance on the lap of the pit entry. The rest of the rule is sure.
2. **Rendering of the parked SC**: no exclusion found. It is assumed to be drawn at `[AUX]` 1. The roof lights probably depend on the car's "active" byte; the rendering function was not decompiled.
3. **Stopping place of the SC**: the arrival does set it on `[AUX]` 1. The approach target is the pit waypoint of the index "first pit + 1", and the garage slot is 51. The exact path in a lane without a stall was not followed.
4. **Retirement of the SC**: nothing excludes the SC from the retirement rule (damage, fuel ≤ 0.001, wheel lost), nor from the consumption. Its starting fuel was not traced. If it retired in service, it would stay active: case not studied.
   - **Complement of 15 November 2026**: its **failures** do not exclude it either. The preparation of the timers (`sub_59F140`) looks only at `Failure Rate` and the session type, and the slow update (`sub_5A6490` → `sub_59E800`) runs for any vehicle with an AI controller, the SC included in single player. Outside the yellow queue (it has no status 10 there), its timers run from the green, divided by s with `Failure Rate` 2. Observed in the port at Jacksonville500 (test race of 4 laps, s = 50.2, engine of the Hammer_PC 498 s on average): at the last lap of the yellow, the SC breaks down, stops on the track while staying active, and the restart does not come; the flag falls under yellow. The AI's 5 s checks (`sub_42B5B0`, `spec_stands.md` §3.6) do not exclude it either: their call skips only the player's car (`sub_47FC20`). Broken (mechanical state 2), it goes to state 5, parks at the edge and stays there; sending a stopped car back to the garage requires the retirement status of the score record, which it does not have. Its "active" flag changes only at its entry into the lane (§3.3.6): it therefore stays in the lead, the green of the restart (which requires an inactive SC) does not come, and the race ends under yellow. **Certainty**: high for the stop at the edge and the flag kept; in the yellow machine (`sub_48A3B0`), state 5 goes to 6 only through `sub_486130`, which requires an inactive SC: there is no other exit. The rest of the steward (end of the race, flag under yellow) was not read again for this case. The case requires a very short race (large s) or a very long yellow.
   - **Complement of 16 November 2026**: `Vehicle Removal` and `CrashRecovery` never touch it (it is not in the list of the cars); its "active" flag drops only at the entry of the lane or at the restart; the queue stops behind it. Detail: §3.8.
5. **AI mistakes of the SC**: they are armed for lack of an exclusion. Their effect on a car at Vf was not checked.
6. **Cumulative smoothing**: it is redone at each call of the setting up of the field, once per distinct model and at each new entry of cars into the simulation, without reading the AIW again. Over several sessions without reloading the track, the move can therefore accumulate. This is not checked in the game.
7. **SC-AI rate of the contacts**: deduced from `spec_contact.md` §1.2 (AI controller on both sides), not checked again.
8. **"Longest line" penalty**: the placing of the penalised cars at the end of the longest file is read, but the origin of these penalties in single player is nil (`spec_drapeaux.md` §3.8).
9. **Missed green message** (queue counter at 1): its effect on the screen is not identified. The green does not depend on it.

### Binary landmarks (verification only)
- **AIW** (object at `0x74B4A0`):
  - reading `sub_41CFE0`, defaults `sub_41FE10`, pointers `sub_41ACB0`;
  - fields: `ultracarefulyellow` +0x0C, learning +0x18, `drivinglines` +0x30, pole byte +0x38, `SafetyCarReleaseDist` +0x3C/+0x40, L +0x1AC, `pitlanepaths` +0x1F4;
  - `LaneSpacing` global `0x734124`;
  - waypoint: `wp_pos` +0x14, `wp_path` +0x2C/+0x3C, `multipathlat` +0x30/+0x34, `lockedLats` +0x38, `wp_perp` +0x40, `wp_score` +0x84/+0x88, wl'/wr' +0x90/+0x94, E +0xE0, λp +0xEC, previous/next/link +0x194/+0x198/+0x19C, branch +0x1B8.
- **Lines**: inner and outer `sub_432510`, line point `sub_432760`, latitude per mode `sub_422EA0`, smoothing `sub_41E7A0` (bits `0x75584C` = `Auto Line Smooth`), curvature `sub_41C290`, cornering speed `sub_59A3F0`.
- **SC**:
  - state at `0xB21C94`: +0 active, +1 pending, +4 sector, +8 in the lane at the previous frame, +0xC yellow laps, +0x10 s₀, +0x14 exit time, +0x18 lucky dog timer;
  - vehicle through `off_734768`;
  - functions: loading `sub_4709A0`, activation `sub_5B2B20`, update `sub_5B2BA0`, putting into service and withdrawal `sub_5B2980`/`sub_5B29F0`, garage `sub_5B2910`, sector `sub_5B2A90`, lap `sub_5B2A60`, distance `sub_5B2A10`/`sub_5B2A20`.
- **Queues** (`0x9D51C8`): table "A" +4, table "B" / single file +0x348; insertion `sub_484B70`, split `sub_485020`, longest line `sub_4851E0`, second file `sub_482390`, head `sub_4823C0`.
- **Timing**: messages TIMING `sub_482790`, PITSTOP `sub_482890`, order of the sectors `sub_46C6F0`, lap score `sub_46A5C0`, status `sub_468350`, queue gap `sub_468500`, adjusted distance `sub_595A30`, raw distance `sub_595920`.
- **Yellow**: machine `sub_48A3B0`, state entries `sub_488180`, pits closed `sub_482FD0`, green `sub_486130`, pit exit under yellow `sub_560490`.
- **Contact**: filter `sub_59DD00` (byte `0x75350C`), response `sub_5A7BD0`, application `sub_5A7780`.
