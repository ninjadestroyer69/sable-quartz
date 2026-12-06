# Clean-room specification — AI: way out of the garage, pit lane, stop at and start from the stall (rFactor 1)

Source: `rFactor.exe` 1.255, private copy of the IDA database (decompilation read for the behaviour only). The `sub_XXXXXX` and the offsets `0xNNNN` (in a car's AI object, unless "AI physics" is mentioned) are **landmarks**, not things to reproduce.
Related notes: `spec_stands.md` (strategy: when to come in, service, exit scheduler outside a race), `spec_peloton.md` (queue at 7 m, caps A/B), `spec_hdvkeys.md` (AISlipReaction), `spec_erreurs.md` (slide counter, recovery).

---

## 0. Vocabulary

**AI state** (field `0x5908`, the machine `sub_42C020`, called at every tick by `sub_4318C0`). Only those that matter here:

| State | Meaning | Port equivalent |
|---|---|---|
| 2 | stopped at the stall (service) | `ST_STOP` |
| 4 | parked in the garage, session over | `ST_GARAGE` + `finished/retired` |
| 6 | normal race | `ST_TRACK` |
| 8 | towards the pits, still on the track | `ST_TRACK` + `want_pit` |
| 9 | in the pit lane (limit active) | `ST_PIT` |
| 10 | **way out of the stall**: steering out of the stall | — (absent) |
| 11 | **way out of the garage**: straight line out of the box | `leaving` (dead code, see §5) |
| 12 | waiting after a stop (race) / passage to 13 (outside a race) | `ST_STOP` after `stop_until` |
| 13 | waiting in the garage (outside a race) | `ST_GARAGE` |
| 19 | **rejoining the lane** after state 10 | — (absent) |

In the states 12 and 13 the machine returns "I am not driving": throttle 0, brake 1, steering 0; no planner runs.

**Other landmarks**
- `Vp`: speed limit of the lane, m/s (`flt_9D4B6C`). Read in the GDB: `RacePitKPH` if the session is the test day (0), warm-up (6) or race (7), otherwise `NormalPitKPH`; × 1/3.6; default **80 km/h**. `QualPitKPH` is not read.
- `G`: **`GarageDepth`** of the GDB, in metres (`flt_9D4B74`), **default 0**. Values shipped: 1.0 to 5.5 (Barcelona 1.0; Brianza 4.0; Lienz 1.1; Mills 1.0; Montreal 3.5; Nuerburg 5.5; Toban 1.9/2.5; three tracks without the key → 0).
- `GarPos/GarOri`: the car's garage place; `PitPos/PitOri`: its stall. `ψ`: heading (yaw) of the car.
- **Stall stub**: the short waypoint of the stall (field `0x56EC`), linked to the lane by its `wp_ptrs` link. `s` = its **stall latitude** (field +44 of the waypoint): signed lateral offset of the stall from the lane; its sign tells on which side the stall is.
- **Caps** (see `spec_peloton.md`): A (`0x590C`, 500 at the start of the tick), B (`0x5848`, 999,999 at the start of the tick). **Line speed** `0x5910`: 500 at the start of the tick. Floor of the caps `0x3E70`: 5 m/s at the start of the tick.
- **Slide counter** `n` (`0x5824`, `sub_429800`): +5 per tick if |β| > 0.5 rad and v > 0.5 m/s, otherwise −1 (floor 0); at n > 50 → n = 0, downshift if gear > 2, line mode 0 (recovery, replaced by 8 when `drivinglines = 1`). β = angle between the velocity and the nose. **It runs whatever the state**, pit lane included, as soon as the line mode is 3 or ≥ 5.

---

## 1. Triggering

| Event | Effect |
|---|---|
| Outside a race, state 13, authorisation test (every 4 s, `sub_55D530`, see `spec_stands.md` §3.10) passed | start of the way out (`sub_427C50`) |
| Race, state 12, at every tick, authorisation passed (only the 55 m traffic test counts in a race) | start of the way out (`sub_427C50`) |
| Start of the way out | **state 10** if the car is closer to its stall than to its garage, or if a caution is under way (yellow state ≥ 2, a car that is not the safety car); otherwise **state 11** |
| State 11 and distance (3D) between the car and `GarPos` ≥ `G` | state 9 |
| State 10 and \|heading difference with the stall's heading\| > **0.37 rad** | state 19 |
| State 19 and \|heading difference with the current waypoint's heading\| < **0.25 rad** | state 9 |
| Crossing of the lane's entry line (event 4, outside the formation lap) | state 9, line speed = `Vp`, registration in the lane register |
| Crossing of the exit line (event 5) | state 6 (or 21 under a caution), line speed 500, deregistration |
| Arrival at the stall (approach, §3.6) | state 2 (service) |
| End of service (event 6) | state 12 |

---

## 2. Inputs

| Data | Origin | Role |
|---|---|---|
| `GarageDepth` | GDB | length of the straight line out of the box (state 11) |
| `RacePitKPH` / `NormalPitKPH` | GDB | `Vp` |
| `GarPos/GarOri`, `PitPos/PitOri` | AIW `[GARAGE]`/`[PITS]` | positions, heading of the stall |
| `wp_branchID`, `wp_ptrs`, `wp_width`, `wp_path` | AIW | branch, link of the stall, widths, line latitude |
| `wp_wpse` | AIW | first integer = 1 (or 7): **speed event** on this waypoint = `Vp` (a single waypoint of the pit branch has it in the shipped AIWs: `wp_wpse=(1, …)`) |
| `pitlanepaths` | AIW | line of the lane (e.g. `(7,8)`); brought back to 8 when `drivinglines = 1` |
| `AIAimSpeedsPerWP` | HDV | aim slot (already ported) |
| `AISlipReaction` | HDV | front predictor and recovery (already ported) |
| `LaunchRPMLogic` | engine HDV | **launch revs of the AI** (ISI comment: "used for AI even if launch control is N/A"); AE86: (2000, 3000) |
| `LaunchEfficiency` | engine HDV | "launch control present" flag (> 0) |
| `IdleRPMLogic`, limiter, `ClutchEngageRate` (and neighbouring clutch keys) | HDV | idle, cap, engagement speed |
| Car state | — | position, ψ, speed v, β, grip per wheel g, use u, gear, revs |

---

## 3. Behaviour

### 3.1 Way out of the garage (outside a race: state 13 → 11 → 9)

1. **Waiting** (state 13): brake 1, throttle 0, steering 0. Authorisation: `spec_stands.md` §3.10 (refused if a car is arriving in the pit lane less than 55 m behind at more than 2 m/s; a 1/40 draw every 4 s; 18 s apart in the last quarter).
2. **Start of the way out**: the car takes the pit branch ("in the lane" indicator = 1), chooses its waypoint (the nearest to its position on the current branch, or the next one if it is behind the nose), the stored distance to the stall is reset to 0. It is near its garage → **state 11**.
3. **Straight line (state 11)**, at every tick:
   - **steering forced to 0** (the steering computation runs but its result is replaced by 0): the car leaves its box straight ahead, along the `GarOri` axis;
   - the two lateral line offsets are reset to 0;
   - **no lane limit**: the line speed stays 500, only the planner's target (profile of the branch's waypoints) applies;
   - exit from the state when ‖position − `GarPos`‖ ≥ `G` (with `G = 0`, from the next tick).
4. **Lane (state 9)**: from then on the speed target is `Vp` (§3.4) and the steering aims at the lane's line (§3.3).

### 3.2 Way out of the stall (race: state 12 → 10 → 19 → 9)

1. **Waiting** (state 12): brake 1. At every tick, it sets off again as soon as the traffic test passes: no car **registered in the lane**, outside the states 12/13, at more than 2 m/s, whose distance along the lane (cumulated abscissa of the waypoints) from it is in ]−55 m; 0[.
2. **Start**: as §3.1 point 2. The car is on its stall → **state 10**. During this single tick, the steering requested is −1 if `s > 0`, +1 otherwise (read as "towards the lane"; sign convention of the steering not checked in the game), and the car's stored latitude is set at ±10 m on the stall's side.
3. **Steering (state 10)**, at every tick:
   - the imposed latitude is put **10 m beyond the farthest latitude the car can reach**, on the side opposite the stall. (The reachable range is recomputed every tick from the heading ± 1.2 × min(relative turning radius, 1.3) rad; here it only serves to guarantee full lock.) Effect: **steering at full lock towards the lane**;
   - no lane limit (line speed 500), planner alone;
   - end when |ψ − heading of the stall| > **0.37 rad** (≈ 21°). At the transition: stored steering 0, lateral offset 0.
4. **Rejoining (state 19)**, at every tick:
   - imposed latitude cleared; the target becomes the lane's line again (line `pitlanepaths`, or 7 if this line + 4.5 m goes past the right edge; 8 when there is only one line);
   - no lane limit;
   - end when |ψ − heading of the current waypoint| < **0.25 rad** → state 9.

### 3.3 Steering and latitude in the lane

- The **aimed latitude** in the lane is the waypoint's line latitude (for `drivinglines = 1`: `wp_path`, often 0, bounded to the widths). On the pit branch, the current lateral offset (the equivalent of the port's `b->lat` less the line) is **reset to 0** at every change of line and at every tick of state 11, and the second offset is forced to 0 as long as the car is registered in the lane: **the aim starts from the line, not from the car's latitude**. Then the offset moves only at the usual step (0.025 m; 0.07 m on the overtaking side; more if outside the edges) and stays ≈ 0.
- Aimed point: current waypoint + `AIAimSpeedsPerWP` slot (already ported) + perpendicular × aimed latitude.
- **Steering** on a branch ≠ 0: angle between the nose and the aimed point, divided by `SteerLock`, bounded to ±1 (already ported). The "latitude" arc tangent is used only on branch 0.
- Exceptions: state 11 → steering 0; state 10 → full lock through the imposed latitude.

### 3.4 Aimed speed and pedals in the lane

- **State 9**: line speed = `Vp` exactly; cap B is lowered to `Vp` (twice per tick, without further effect). **No factor 0.9, no limiter**: the AI engages no speed limiter; the speed is held by the pedal. No speed penalty in the lane for the AI.
- **States 10, 11, 19**: **no lane limit** (line speed 500); target = planner (profile of the branch's waypoints, braking by segments), traffic caps.
- **State 8** (towards the pits, on the track): the floor of the caps goes from 5 m/s to **0.9 × Vp** (the traffic cannot lower A or B below this value).
- **Speed event `wp_wpse`**: when the planner walks the pit branch, the marked waypoint has `Vp` as its point speed (valid without a time limit, not for the safety car). So the braking by segments makes the car arrive at `Vp` **at this waypoint**, before the entry line.
- **Segment factor of the braking** (walk `a·t² + b·t + c = 0`, already ported):
  - segment on a branch ≠ 0: **0.5** outside a race; in a race **1.0** if the distance to the stall is ≥ 35 m, **0.75** otherwise. This distance is measured only during the approach (§3.6) and is 0 after the start from the stall: in a race, on the way out, the factor is therefore 0.75;
  - segment that **changes branch** (lane entry or exit, stall link): **0.25**;
  - branch 0: unchanged (`max(0,1 ; μ·min(1 ; 0,025·L))`).
- **Pedals** (order of a tick):
  1. planner pass: smoothed gap (2, 1.5, 1)/4.5, throttle band 0.5, brake band 2·dt divided by the factor of the first segment walked (the port takes a fixed 2 × 0.025);
  2. pass B: `B − v`, bands (0.5; 2·dt);
  3. pass A: `A − v`, bands (0.5; max(dt; 0.5 − 0.02·q));
  4. steering cut above 20 m/s; grip reaction (§3.5); mistake windows; cap 0.8 off the road (margins 2.5 m, measured on the lane's current waypoint: **a car still in its box is often "off the road"**); smoothing (3, 2, 1)/6.
  Each pass can only close the throttle and add brake. With a gap ≥ 0.5·max(a_drive; 0.1) the throttle is **full**: from a standstill, the PC's AI also starts flat out. The restraint at the start comes from the launch (§3.7), not from the pedal.
- **Traffic in the lane** (state 9, details in `spec_peloton.md` 4.10): single file, cap A lowered to `v_other + d' − 7` when the other car is within ±1.5 m laterally (gap 7 m); gap keeping of 2 m towards a partner or when approaching the stall; overtaking heavily penalised; no braking harder than the 5 m/s floor allows.

### 3.5 Throttle and grip at low speed (`sub_426D90`)

The AI controller has **no traction control dedicated to low speed**. The protections are:

1. **Oversteer**: active if R < 0.9 **and (v > 12 m/s or n > 0)**, where n is the slide counter (§0). It is the condition that was described as "a manoeuvre state": it is **n ≠ 0**, that is a slip > 0.5 rad (28.6°) at more than 0.5 m/s in the last ticks. The throttle goes towards the **neutral throttle** θ₀ = clamp(−T₀/T₁, 0, 1) (T₀ torque with the throttle closed, T₁ = full − closed, at the current revs: neither traction nor engine braking):
   - if F < 0.75: throttle = min(throttle, θ₀);
   - otherwise: throttle += (θ₀ − throttle)·(1 − R/0.9), only if it goes down.
   A counter of activations (0 to 5) rises and the indicator of lateral recomputation is set. (Traction: different test, see `spec_hdvkeys.md`.)
2. **Special case**: if n is exactly 20 and v < 10 m/s, the brake takes a stored value (field `0x5888`, not identified).
3. **Front predictor and cap** (`spec_hdvkeys.md`, AISlipReaction): the "no loss predicted" branch (F², F⁴) acts only above 10 m/s; the "loss predicted" branch is weighted by min(v/60, 1), so almost zero at a standstill; the recovery of the cap δ = clamp((1 − U)·R_t / max(v, 1), 0.02, 1) brings it back to 1 almost at once at low speed.
4. **Steering cut** above 20 m/s only.
5. **Off the road**: throttle ≤ 0.8.
6. Lock of 5 steps if a wheel carries less than 50 N.

### 3.6 Approach and stop at the stall (race, stop with service)

**Arming**: in state 8, as soon as the current waypoint is on the pit branch, the approach indicator is set (it stays set in state 9). It enables, at every tick of the planner:

- **Distance to the stall** D: difference of abscissa along the lane between the stall stub and the car. If −10 < D < 50 m, D is replaced by the straight distance (horizontal plane) to the stall's waypoint, and p = projection of (stall − car) on the direction of the linked waypoint is computed (p < 0: stall passed).
- **Planned braking**: the lane waypoint linked to the stall (and any end of a branch) receives a fictitious curvature **0.8 m⁻¹** (radius 1.25 m): its cornering speed is a few m/s, and the braking by segments (factor 1 then 0.75 under 35 m) brings the car to this pace level with its stall.
- **Imposed latitude** (with K = min(|s| + 10; 28) m):
  - D ≥ 1.34·K: no new value (the imposed latitude keeps its value, normally 0: the car stays on the lane's line);
  - K ≤ D < 1.34·K: s − 5 m (towards the stall, without passing the lane's line: bounded to 0 on the lane side) for s > 0; s + 5 for s < 0;
  - 0.5·K ≤ D < K: s + 3 m (s > 0) or s − 3 m (s < 0), **3 m beyond** the stall to dive into it;
  - D < 0.5·K: exactly s, and the aim slot goes to 0 (the current waypoint is aimed at).
- **Stop**: if D < 0.5 m **or** p < 0: throttle 0, **brake 1**. Then, as soon as v < 0.5 m/s: the car is **set back exactly** on `PitPos/PitOri` (teleport), imposed latitude and offsets at 0, state **2** (service, `spec_stands.md` §3.8).
- So a car that passes its stall brakes fully and is then put back in place.

### 3.7 Standing start: gear, clutch, revs (AI physics, `sub_5952D0`, `sub_597780`, `sub_598880`)

- **Gearbox** (controller, `sub_421E40`): from neutral or reverse → 1st. Upshift when the revs exceed the limiter and the **two rear wheels** have g > 0.8; downshift when the revs fall below the gear's downshift threshold.
- **Shift neutral → 1st**: shift time = upshift time of the HDV, or **0.22 + 0.03·r** s (r ∈ [0,1)) at the start of a race within the second that follows the green. The car goes into **launch mode**: clutch fraction c = 0.
- **During the shift time**: the physical throttle is replaced by a revs regulator θ = clamp((N_target − N + 50) × 0.01, 0, 1), N_target = launch revs N_L. *Clarified on 23 November 2026 (`spec_ai_physics` §36.3)*: the free engine turns only on its torque × c, which is 0: it keeps its speed (its idle out of a garage) until first gear. A waiting car does not call the gearbox: first gear is asked for only when it leaves.
- **N_L**: drawn once per car, uniformly between the two values of `LaunchRPMLogic`, bounded between the idle and the engine's maximum (AE86: 2000–3000 rpm).
- **In 1st, launch mode active**:
  - c rises by r_c·dt per step up to 1; r_c is derived from the HDV's clutch keys, with a random variation per car of +0 to +33 %;
  - aimed revs N* = N_idle + (N_L − N_idle) × throttle; if the engine is above, it comes back down towards N* (clutch slip weighted by max(1 − throttle; c)), capped at the limiter;
  - **torque at the wheels = engine torque(N, throttle) × gear ratio × c**;
  - end of the launch when the engine revs ≤ the revs imposed by the wheels (gear ratio × wheel speed): c = 1, engine coupled.
- So the engine **never rises to the limiter before coupling**: at full pedal, the AE86 starts at about 3000 rpm at most with a progressive clutch.
- **Correction of 22 November 2026** [H] (`sub_598880` at 0x598BD0 to 0x598CE7, `sub_597890`, `sub_5952D0` read again): the launch **never raises the engine**. At the end of each pass in 1st with the launch flag (+0x3237): c (+0x323C) += the rate (+0x3240) × the pass, at most 1; N* = idle (+0x3188) + (N_L +0x3174 − idle) × the pass's pedal (+0x2934); if N* is below the engine's speed (+0x3178), the speed becomes speed + T(speed, pedal 0, intake speed +0x31D0) × max(1 − pedal; c) × the pass / (EngineInertia + ClutchInertia) (`sub_5974F0`, the closed-throttle torque; 1 / inertia +0x3170), no lower than N*; otherwise **the speed is kept**; then the upshift speed (+0x3244) is a ceiling; at or under the coupled speed (+0x30F0) the launch ends (flag 0, c = 1, the engine at the coupled speed). The pass's torque (`sub_597890`) is the engine's at its speed and the pedal × c (the c of the last pass's end). The flag is set by `sub_5952D0` at any first gear asked from neutral, in any session (only the shift time is 0.22 + 0.03 r at a race's green). Consequences: at a race's start the engine has been raised before (the grid's revs, the change's regulator towards N_L); **out of a garage** (the engine at its idle, an upshift time too short for the regulator) the car pulls away at its idle's torque until the wheels catch the engine. Real game, recording 029 (Brianza_JR, the player's car under the AI): 1,259.5 rpm held from 0 to 3.1 m/s, then the coupled speed. The port raised the engine in the launch by (torque − the share passed) / inertia up to N* until 22 November 2026 (PORTING "AI: the launch holds the engine's speed (the game's rule)").

### 3.8 End of the lane

At the crossing of the exit line (event 5; the line is the polygon `XPITOUT` of the scene, code −25 of the message `PITSTOP`, `sub_48BD00` then `sub_482890`, which also calls `sub_560490`; made precise on 18 November 2026, copy `p2_2` [H]: the line speed 500 is set there, the car accelerates from this line and not at the junction of the branch): line chosen 9 if the stall is on the + side (s > 0), otherwise 7 (then 8 with a single line); state 6 (or 21 under a caution); line speed 500; imposed latitude 0; deregistration from the lane register. Precision of 16 November 2026 (night, `spec_ai_physics` §17): the line goes through a request with a fade (`sub_423890`, 0.005); in the states 17 and 20 (formation), neither request nor change of state. (Exit light closed: `spec_drapeaux.md`.)

---

### 3.9 Entry into the lane before the XPITIN line (18 November 2026, copy `p2_3`, outputs `e15.txt`, `e19.txt` to `e23.txt`)

Confirms the lines 82, 110 and 111 of this file [H]:
- the line speed (+0x5910) is set to Vp by event 4 (`XPITIN`, `sub_482890` → `sub_4292C0`) and in state 9 (`sub_42C020`); in state 8, it stays at 500 (set in state 6). It acts only by capping B at every tick (`sub_426D90` → `sub_422610(+0x5910, 1)`, floor +0x3E70: 5 m/s, 0.9 Vp in state 8);
- in the braking walk (`sub_429D50`), a waypoint whose pointer +0x1C8 is `&flt_9D4B6C` takes Vp as its speed, **instead of** its curvature limit, as long as the clock is below its deadline +0x74, for every car except the safety car. The reading of the AIW (`sub_41CFE0`) sets this pointer and a deadline of 3.4·10³⁸ on the waypoints `wp_wpse` 1 or 7. The setting up of the points (`sub_41E420`) sets back to −1 any deadline that is not infinite;
- the obstacle marks of the other cars go through the same fields, but the placing of a mark (`sub_4325A0`) does not touch a point whose deadline is infinite: the marked point never receives a mark and keeps Vp the whole session [H, corrected on 18 November 2026 in the evening, §3.10.5; the previous reading said "a mark would replace the pointer", M];
- installed AIWs: one point `wp_wpse=(1, …)` per circuit on the pit branch (two at `MONTREAL_GP`, `Nuer_EuropeanGP`, `Orchard_Lake_RC`; none at `Lienz_24H`, `Mills_Long_rev`, `S_HEIGHTS_LONG`, `S_Heights_Short`). At Brianza_JR, the branch leaves at about x = 790 m, the marked point is at x = 546 m (the waypoint after 507), the `XPITIN` line at x = 516 m.

Port: §3.10.8.

### 3.10 Entry into the lane: the car in state 8 on the branch, the XPITIN line, the `wp_wpse` point (18 November 2026, evening, copy `p2_3`, outputs `x01.txt` to `x14.txt`)

Reading of `sub_430A90`, `sub_42D9D0`, `sub_422720`, `sub_4210F0`, `sub_422610`, `sub_42C020` (cases 8 and 9), `sub_4292C0` (events 4 and 5), `sub_425CC0`, `sub_4325A0`, `sub_4237E0`, `sub_429D50`, `sub_430000`. The landmarks are those of the AI object. [H] read directly, [M] deduced.

#### 3.10.1 The quantities of the lane

- **Current branch** `0x5988`: the branch of the current waypoint, copied at every change of waypoint (`sub_425CC0`). When it goes from 0 to 1, the car is registered in the lane register (`sub_55DA60(1, 1)`), and deregistered on the return to 0. A car in state 8 that has taken the branch is therefore "in the lane" for this register (the 55 m test of the way out of the garage) and for the pack's "branch = 1" tests, before the line. Event 4 also copies it (aimed branch `0x56F0`). The pack's tests compare with 1: a second lane (branch 2) does not count there. [H]
- **Approach** `0x57A0`: set by case 8 of the machine when the current waypoint is on branch 1 and the car has driven in state 8 on the track (`0x57A4`, set by case 8 on branch 0); also set by event 4 if `0x57A4` is 0; reset to 0 at the stop at the stall (`sub_429D50`, with `0x57A4`), at event 5 (`XPITOUT`), at the reset. So a car coming from the track has it **from the first waypoint of the branch** and until its stop; a car leaving the garage or the stall does not have it. [H]
- **Floor of the caps** `0x3E70`: 5 m/s at the start of every driving tick, 0.9 Vp in case 8 (on the track and on the branch, up to the line). [H]
- **Line speed** `0x5910`: 500 in state 8; Vp set by event 4 and at every tick of state 9 (`sub_422B20(18)`, not for the safety car); it lowers only B (`sub_422610(0x5910, 1)`, floor included). The braking walk never reads it (no read of `0x5910` in `sub_429D50`): no point of the lane is capped at Vp there, in any state. [H]
- **Release distance** `0x5880`: 4 − a set by `sub_430000` (the AI made for the session, called only by `sub_480D90`); **4.0** set by case 8 at every tick as long as the car has no stall, its waypoint is not on the aimed branch or it is the safety car (so on the track). Nothing else writes it: after a first pit request, it stays 4 until the next session (a car serviced in a race keeps it until the chequered flag). It serves two things in `sub_42D9D0`: the release of the side by side (`|d| > 0x5880 + L_o`) and the margin of the follow (`φ·0x5880`, one line; several lines, outside a stuck draft). [H]

#### 3.10.2 The pack of a car in state 8 (track and branch) [H]

It is the track's pack (`spec_peloton.md`, `spec_peloton2.md`), without any special case of the lane apart from these:
1. **Speed of the other car** (`sub_4210F0`, `sub_430A90`): in state 8, the speed of each neighbour projected on the direction of its waypoint is taken on its speed **plus its acceleration × 1 s** (the acceleration vector of its physics). It serves Δv, the window of interest, the follow.
2. **Δλ of the slot** (`sub_430A90`): if my current branch is 1 and the other's is 0, the Δλ field of the slot (+0x44 of the slot) takes the y that **this slot** had at the previous tick (the fields of a slot do not follow the car when `sub_422720` redoes the order: only the car and the distance² are shifted). But `sub_42D9D0` recomputes its Δλ (λ_o − λ at the other's waypoint) and reads this field only when it takes a draft target (the 4 latitude samples, state 6): **no effect on a car in state 8**. (Corrects `spec_peloton.md` §4.1, "Exception".)
3. **Closing speed**: V_c ← max(0; V_c − 3) (state 8 only).
4. **Relation 2 (ahead)**: with the approach (or the partner), **gap keeping towards B, margin 2 m**, before the decision; lateral weight **2 if the other's imposed latitude (`0x5740`) is not zero, otherwise 0** (a car that dives towards its stall releases the cap of the one following it). The gap keeping (`sub_4251F0`) reads the slot's Δv at the moment of the call: before the decision, it is still that of `sub_430A90` (the other's speed on my heading less mine); Δv_p = v_o − v is written there only afterwards (the follow 16 and the queue of state 9 read it).
5. **Decision**: in state 9, **or with the approach and the current branch 1**, the two scores × 0.25, then −1000 to the high side if the latitude of my stall (`+44` of the stub) is ≥ 0, otherwise to the low side; without a stall, −400 to both. On the branch, a car in state 8 therefore almost never overtakes, and never on the side of its stall. The cancellation "the other is not clearly slower → follow" is reserved to state 9.
6. **Follow (16)**: the queue at 7 m is only for **branch 1 and state 9**. In state 8, even on the branch: the follow of one line (gap keeping towards B, margin `φ·0x5880` = 4φ, lateral weight 1); several lines: the multi-line law, without the floor of "no harsh braking" when the current branch is 1, and the queue rank q raised in state 8.
7. **Relation 0 (alongside, nose ahead)**: with the approach, gap keeping towards A, margin 2 m, same lateral weight as in 4. **Relation 1**: gap keeping towards A only for the partner and **without** approach. **Relation 3**: gap keeping towards A only for the partner off branch 1.
8. **Floor 0.9 Vp** on A and B during the whole of state 8: a car in state 8 on the branch cannot be slowed below 0.9 Vp by the traffic before the line; only its walk (point `wp_wpse`, approach of the stall) brakes it more.
9. A neighbour in state 8, me not: my preferred line 9 for 90 s (all the relations, before the routing by state). The draft (state 6 only) treats a target in state 8 as a target that is coming in.

For a car in state 8, the cars already in state 9 ahead of it are cars like the others: relation, gap keeping (2 m towards B with the approach, then 4φ in follow), penalised decision. The one that slows for its stall has an imposed latitude: the lateral weight 2 releases the cap of the next one as soon as the first moves aside by more than 1.25 m. In state 9, the same gap keeping of 2 m (towards B before the decision, towards A in relation 0 and in the queue) holds **during the whole approach**, not only near its own stall, with the same lateral weight.

#### 3.10.3 The lane's mark (`sub_425CC0`, end) [H]

At every tick, a car whose state is neither 0 nor 4, on the road (`0x5978`: latitude at the current waypoint between −(left width + 2.5) and right width + 2.5), **whose current waypoint is on branch 1**, which **decelerates** (`0x57C8` = 0.2 (‖v + a·1 s‖ − ‖v‖) < −1, that is more than 5 m/s²) and drives **faster than Vf** (`flt_9D4B70`, `FormationSpeedKPH` / 3.6, strict comparison) puts a mark **over the whole width** (band (1; −1)) on its current waypoint, at its speed, for **0.25 s** (`sub_4325A0`). So a car that brakes hard on the branch warns those that follow it: their braking walk sees its speed at this point. In the lane at Vp ≤ Vf, no mark (Brianza_JR: Vf 27.8 m/s, Vp 22.2 outside a race and 27.8 in a race). The marks of a slow car (`sub_4237E0(0)`) stay those of branch 0.

#### 3.10.4 The `XPITIN` line (event 4, `sub_4292C0`) [H]

Outside the formation phase (`dword_9C8150` ≠ 3): without `0x57A4`, the approach is set (and, for the player's car without approach, the current waypoint taken again on branch 1); then, if the state is not 0: current branch = aimed branch, line speed Vp, **state 9**, registration in the lane register (the safety car: `sub_5B2910` and line 12), request of the line `pitlanepaths` (`dword_74B694`, rate 0.02, forced, hold −1; refused with a single line). So the car goes at once from the track's pack (floor 0.9 Vp, no line speed) to the lane's law (queue at 7 m, floor 5 m/s, B ≤ Vp).

#### 3.10.5 The `wp_wpse` point and the marks (`sub_41CFE0`, `sub_41E420`, `sub_4325A0`, `sub_429D50`) [H]

- `wp_wpse` 1 or 7: value brought back to 1, speed pointer on Vp, deadline 3.4·10³⁸; any other value: null pointer. The setting up of the points sets back to −1 any non-infinite deadline.
- In the walk, a point whose deadline has not passed: pointer on Vp → its limit **becomes** Vp (instead of the curvature limit), for every car except the safety car; another pointer → the cut of the mark. **Corrected on 23 November 2026** (§10.5): only the walk's points after the first; its first point, the waypoint just passed, never takes the pointer.
- The placing of a mark (`sub_4325A0`) does nothing on a point whose deadline is infinite: **no mark on the `wp_wpse` point**, neither of a slow car, nor of a car braking in the lane, nor of the player.

#### 3.10.6 What the game leaves as contacts [M]

Between the marked point and the line (30 m at Brianza_JR), a car in state 8 cannot be slowed below 0.9 Vp by the traffic: if the car ahead stops just after the line, the game has only the walk of the next one (marked point, approach of its own stall) and, after the line, the lane's law (floor 5 m/s). No rule of the AI sees the car ahead stopped at its stall (it is no longer a neighbour within √3 m of its stall, `sub_424630`). The contacts that remain in the port with these rules are therefore those of the game (not checked in the game).

#### 3.10.7 What remains not read or not ported

(Read and ported on 21 November 2026: §9.)

- The `pitlanepaths` line requested at the line (several lines only: Jacksonville500): the port does not read `pitlanepaths`.
- The safety car in the lane: its state 8 sets its line speed to 500 and its walk skips the marked point; its driving in the lane (`sub_5B2910`, line 12) was not read here.
- After `XPITOUT`, state 6 on the branch (the track's pack with V_c × 0.75): the port has no pack between this line and the end of the branch.

#### 3.10.8 Port (rfvita, 18 November 2026)

rfvita, branch of the worktree `agent-a00658d9a1b51e43c` (commits f153850: tool `lanelog` and reading of `wp_wpse`; then the port): `ai.c` `lane_entry` at the `XPITIN` line, `lane_state8`, `bot_state8`, `pit_limited` (state 9, in the controller only), the `wp_wpse` point in `plan_walk`, `mark_open`, `traffic_step` (pack of state 8 on the branch), `pit_file` (approach in the whole lane, `imposed_weight`), `relax_of`, `lane_brake_mark`. Measures before and after: `docs/PORTING.md`, "AI: lane entry, from the pit request to the XPITIN line (the game's rule)".

## 4. Outputs

- AI state (12/13 → 10 or 11 → 19 → 9 → 6; 8 → 9 → 2 → 12).
- Steering (0 imposed in 11; full lock in 10), imposed latitude (10; approach), lateral offsets reset to 0.
- Line speed (`Vp` in 9 only), floor of the caps (5 m/s; 0.9·Vp in 8), point speed `wp_wpse`.
- Pedals: throttle/brake of the passes, grip reaction (oversteer with n > 0).
- AI physics: gear, launch mode, clutch fraction, revs regulator.
- Exact setting back on `PitPos/PitOri` at the stop; register "cars in the lane".

---

## 5. Comparison with `game/ai.c`

| Subject | rFactor | ai.c | Correction |
|---|---|---|---|
| "Straight line" phase out of the box | state 11: **steering 0** until ‖pos − GarPos‖ ≥ `GarageDepth` (GDB, default 0) | l. 3082–3101: `ST_GARAGE` → `ST_PIT`, `leaving = 0`, `wp = lane_join()`: the steering aims at the lane **from the first tick**, from inside the box. `leaving` is **never set to 1** (l. 1285, 1549, 1592, 3090, 3169): the branch l. 1856–1857 and the block l. 3157–3178 are dead code; their geometry (heading `home_yaw`, door = projection of the stall − wheelbase) is not that of the PC | Read `GarageDepth` (`track_gdb_value`, default 0). On the way out, a phase where `in.steer = 0` until the 3D distance ≥ G, then aim at the lane. Remove or rewrite `leaving`. Correct the row "AI at the wheel" of PORTING.md ("take the waypoint at once…") |
| Aimed latitude at the start | offset reset to 0 on the pit branch: **the lane's line** is aimed at | l. 1870–1873: `b->lat = car_lat()` then step of 0.025 m (l. 1896; larger outside the edges, l. 1904–1915): the aim is **parallel to the lane, at the box's latitude**; for a box set across, the angle nose → aimed point ≈ 90° → steering at full lock in the garage | On a branch ≠ 0 (or in `ST_PIT` on the way out), initialise `b->lat` to the target `goal` instead of `car_lat` |
| Steering in the lane | angle nose → aimed point / SteerLock | l. 2033–2040 | Conforms |
| Way out of the stall | states 10 (full lock towards the lane until 0.37 rad) then 19 (line until 0.25 rad from the waypoint's heading) | l. 3102–3124: `ST_STOP` → `ST_PIT`, `wp = lane_join()`, `lat_set = 0`: the car leaves parallel to the lane at the stall's latitude | Add the two phases (side given by the sign of the stall's latitude relative to the lane) |
| Traffic test before leaving | abscissa along the lane ∈ ]−55; 0[, v > 2 m/s, cars registered in the lane, outside the states 12/13 | l. 1491–1514: projection on `PitOri`, ±8 m laterally, `ST_PIT` only, player included | Acceptable (geometric approximation). Ideally: abscissa `along` of the waypoints |
| Lane limit | `Vp` in state 9 only; nothing in 10/11/19 | l. 684 (`desired`) and l. 3241 (2nd pass): `Vp` in the whole of `ST_PIT`, way out of the garage included | Faithful: no `Vp` during the phases of the way out. The port can keep `Vp` from the box (more cautious): it is **not** the cause of the wheelspin |
| Factor 0.9 / limiter | no limiter; target = `Vp` exactly; 0.9·Vp = **floor** of the caps in state 8 | l. 3038: `g_pit_ms` exactly | Conforms for the target. Add the floor (5 m/s; 0.9·Vp on approach) if the traffic caps are ported |
| Braking before the entry | event `wp_wpse`: point speed `Vp` on the marked waypoint, the braking by segments anticipates | `advance` l. 1612–1617 switches to `ST_PIT` at the junction; `desired` sees `Vp` only afterwards; `bind_ahead` in `ST_TRACK` does not follow the branch | Read `wp_wpse`; give `Vp` to the marked waypoint in `bind_ahead` as soon as the car has chosen the pits |
| Segment factor | branch ≠ 0: 0.5 outside a race; race 1.0 (≥ 35 m from the stall) / 0.75; change of branch 0.25 | l. 691–698: 0.5 on every branch ≠ 0 | Add 0.25 at the change of branch and the race values |
| Oversteer at low speed | R < 0.9 and (**v > 12 or n > 0**); target θ₀ = −T₀/T₁ | l. 2112: `R < 0.9f && V > 12.0f`; target `phys_hold_throttle(V)` (l. 2113). And `recover_step` (l. 2895–2898) **resets `slip_n` to 0 outside `ST_TRACK`**: the counter does not run in the lane | Condition `V > 12.0f || b->slip_n > 0`; make `slip_n` (l. 2905–2906) run in `ST_PIT` too (without triggering the recovery if there is a single line). θ₀: ideally the throttle at zero engine torque at the current revs (equal to `phys_hold_throttle(0)` at a standstill, small difference) |
| Front predictor | > 10 m/s for F²; loss predicted weighted min(v/60,1) | l. 2129–2146 | Conforms |
| Standing start | 1st from neutral in launch mode: revs held at N_idle + (N_L − N_idle)·throttle, N_L drawn in `LaunchRPMLogic`; clutch fraction 0 → 1; torque × fraction; regulator (N_L − N + 50)·0.01 during the shift | physics.c l. 2079–2090: automatic clutch of the player (target 1 as soon as the throttle > 0.05, rise `ClutchEngageRate`); during the shift time the engine rises freely at full pedal, then the torque `ClutchTorque × clutch` arrives with the engine high. `LaunchRPMLogic` is not read | **Probable main cause of the wheelspin at the start from the box.** Add, for the AI car only, the launch mode: revs capped at N*, torque transmitted × progressive fraction, end when the engine reaches the wheels' revs |
| Upshift | revs > limiter and g > 0.8 at the **two rear wheels** | physics.c l. 2950–2952: front **and** rear > 0.8 | Minor: only the rear |
| Approach of the stall | fictitious curvature 0.8 at the linked waypoint → planned braking; imposed latitude in 3 steps (s∓5, s±3, s) according to K = min(\|s\|+10, 28); brake 1 at < 0.5 m or stall passed; setting back at < 0.5 m/s | l. 1608–1610 and `begin_stop` l. 1583–1598: teleport onto the stall when `wp == stop_wp`, at the lane's speed | Add the approach; keep the teleport, but only at the stop (< 0.5 m/s, < 0.5 m) |
| Queue at 7 m in the lane | `spec_peloton.md` 4.10 | partial (traffic caps) | See `spec_peloton.md` |
| End of the lane | line 9/7 according to the stall's side, state 6 | l. 1621–1633 | Conforms for the state; line: no effect with a single line |

**Reading of the symptom** ("accelerate flat out, slide all the time, hit everything"):
1. The steering aims at the lane from the box, at a parallel latitude (l. 1870, 3093): immediate full lock, contacts with the garage.
2. The engine rises to the limiter during the shift into 1st, then the player's clutch transmits all the torque: wheelspin (l. 2079–2090 of physics.c, no launch mode).
3. Once sliding below 12 m/s, no cut: the condition `n > 0` is missing and `slip_n` is forced to 0 off the track (l. 2112, 2895–2898).
4. Full throttle: it is also the case on the PC (§3.4). It must not be "corrected" through the pedal.

---

## 6. Order of implementation

1. **Way out of the box**: `GarageDepth` + phase with steering 0; aimed latitude initialised on the lane's line in `ST_PIT`. Remove the dead code `leaving`. *(Corrects the contacts in the garage.)*
2. **Launch mode of the AI** in the physics (revs N* from `LaunchRPMLogic`, progressive clutch fraction, regulator during the shift). *(Corrects the wheelspin at the start.)*
3. **Oversteer**: `slip_n` active in `ST_PIT`, condition `v > 12 || slip_n > 0`, target θ₀. Upshift on the rear only.
4. **Way out of the stall** in a race (states 10 then 19).
5. **Approach and stop at the stall** (curvature 0.8, latitude steps, brake 1, setting back at the stop).
6. **Lane**: `wp_wpse`, segment factors (0.25; 0.75/1; 0.5), floor 5 m/s / 0.9·Vp, then the queue at 7 m (`spec_peloton.md`).
7. **Only if the wheelspin persists after 1–3**: a wheelspin limiter of the port's own, documented as an **adaptation** (the PC controller has none, see Uncertainties 1).

---

## 7. Uncertainties

1. **Different AI tyre model.** The PC's AI physics normalises the longitudinal slip by max(speed; 13 m/s) and saturates the combined force at Fmax by bringing it back onto the grip circle, without a drop after the peak (`sub_592B30`). The port drives the AI with the player's tyre. Part of the wheelspin may come from there; it is not a rule of the controller. Effect in the game not measured.
2. **Stall latitude `s`** (field +44 of the stall's waypoint): role deduced from the use (sign = side, value = lateral target of the approach). Its computation at loading was not read.
3. **Stall heading of state 10**: it is read at the stall index − 1 (if the index is > 0). It is either an index offset (1-based stalls) or an original defect. No effect when the neighbouring stalls have the same `PitOri`.
4. **Engagement speed r_c**: formula (ratio of two HDV keys × a third × (1 + r/3)) read, exact keys not identified (probably `ClutchEngageRate` and clutch torque/inertia). The rise of c during a shift other than into 1st was not followed.
5. **Launch keys**: the association `LaunchRPMLogic` → N_L and `LaunchEfficiency` → flag rests on the order of the fields of the engine block and on the ISI comment; the two strings are indeed read by the engine loader (`sub_5AAD90`).
6. **Field `0x5888`** (brake imposed when n = 20 and v < 10): not identified.
7. **States 10/11/19 without a limit**: established by the absence of a call that sets `Vp` in these states; an indirect cap (profile of the lane's waypoints) is not excluded. On a straight lane, the PC's AI therefore accelerates hard out of the stall before falling back to `Vp` in state 9.
8. **Abscissa D of the approach**: the function that computes it seems to read a field of the car rather than of its waypoint; the value described (difference of abscissa along the lane) is the most probable reading.
9. **Register "cars in the lane"** used by the 55 m test: registration at the lane entry and when the waypoint goes from branch 0 to 1, deregistration at the exit. The case of the player's car was not checked.
10. **Race factor 0.75 on the way out**: it follows from the reset to 0 of the distance to the stall at the start; it lasts as long as the approach does not measure it again.
11. State 15 (imposed latitude towards the stall, exit towards 21) has **no** call that sets it in the code read: probably dead.

## 8. Complement of 20 November 2026 (evening): the reachable range of the lane's states, the step on the way out [H]

- **The state machine sets the reachable range** (`sub_42C020`, +0x570C R+ and +0x5710 R-, at every tick, after the waypoint step and before the bounds of the tick and the aimed latitude read them): state 9 (the lane) +-100 m around the line point, and the imposed latitude to 0; state 11 (the straight out of the garage) +-2 m; state 19 (rejoining the lane after the stall) the current waypoint's road edges less 1.5 m (+0x94, -+0x90); state 10 the imposed latitude on both. The aimed latitude therefore seldom leaves the range there, the range flag (0x3F00) stays down, and the car's latitude (0x5744) and its flag "on the track" (0x5978) are measured again only at a new waypoint.
- **The waypoint step runs in every state** (`sub_4625A0` calls `sub_425CC0` for every car at every AI tick), on the straight out of the garage too. The way out (`sub_427C50`) gives the car the lane's branch and runs the step: the nose already past the plane of the lane's nearest waypoint takes the next one at once.
- Effect: out of its garage the car keeps the off-road throttle cap of 0.8 until its nose passes the next lane waypoint. Real game, Montreal (recording 015, BMW F1 2007): the cap held for the straight and the first half of the turn into the lane; the port now follows that recording line by line (speed, pedal, steering, yaw rate within 0.1 to 0.4 m/s and 0.05 rad/s up to 1.7 s after the start); before, the cap ended 0.9 m out of the garage.
- Port (rfvita, 20 November 2026, evening): `ai.c` `aim_prepare` (the range of states 9, 11 and 19), `ai_tick` (`reacquire` also while `leaving`).

## 9. Complement of 21 November 2026: the pit lane's driving lines, the safety car in the lane, the state 6 past XPITOUT (copy `p2_3`, outputs `pl01.txt` to `pl27.txt`)

### 9.1 `pitlanepaths`: which value is read [H]

- The AIW header key `pitlanepaths` holds two integers (`sub_41CFE0`, stored at +0x1F4 and +0x1F8 of the AIW object; defaults 7 and 9, `sub_41FE10`). The AI reads **only the first** (the global at +0x1F4, three readers: event 4 of `sub_4292C0` and state 19 of `sub_42C020`, twice). No AI function, no safety car function reads the second value.
- Installed AIWs: `(7,8)` everywhere except `(8,8)` (Joesville_Speedway) and `(11,11)` (Mills_Long_Rev, Toban_Short). Only Jacksonville500 has `drivinglines=2`; with one driving line every request of a line other than 8 is refused (`sub_423890`), except in the caution's states 21 and 22 and while the special flag of the safety car is up (`spec_safetycar` §3.2.1). So the first value changes the driving line in the lane only at Jacksonville500 (where it is 7, the inside line) and, on every track, under the safety car.
- The "several pit lines" of a track are therefore its driving lines in the lane, not several lanes: no rule chooses between lanes (`pitlanes` is the number of pit branches the nearest-point search looks at, `spec_safetycar` §3.3.8).

### 9.2 The line of a car from the pit request to the end of the branch [H]

- **State 8** (to the pits, on the track and on the pit branch up to `XPITIN`), with more than one driving line: the line part of the recovery block (`sub_42D260`, not run for the safety car) asks at every AI tick for the inside line 7 (rate 0.005, forced, held 5 s) while the line is not 7. Nothing in state 8 asks for the dry line on the branch.
- **`XPITIN`** (event 4, outside the formation phase, state not 0, a current waypoint): request of the first `pitlanepaths` value (rate 0.02, forced, default hold 10.5 − 6.5 a). A request is refused while the previous change is held, even forced.
- **State 9** (the lane), **10**, **11**, **12**, **13**: no rule touches the line. The placement's reset (`sub_4304B0`) sets the line 8; the garage's poses of states 12 and 13 (`sub_482E80`, `sub_59C540`) do not.
- **State 19** (back to the lane after the stall, race): at every tick the line is **set** (`sub_427DF0`: no fade, the fade weight set to 0, and the start-lane offset +0x5938 set to 0 when the line changes): on a pit branch (the current waypoint's branch ≠ 0) the first `pitlanepaths` value, or the inside line 7 when that line's latitude at the aimed waypoint (`sub_422EA0`, from the line point) + 4.5 m reaches the current waypoint's right road edge (+0x94); on the main loop the line 6. With one driving line, outside the formation phase, `sub_427DF0` turns any value into 8.
- **`XPITOUT`** (event 5): request of 9 (stall on the + side) or 7, rate 0.005, forced (already in §3.8).
- **State 6 on branch 1** (+0x5988 = 1: the current waypoint's branch, set by the waypoint step `sub_425CC0`): the preferred line is written 7 at every tick (`sub_42D260`), and the state 6's slow request (0.0005, held 5 s, under the usual conditions: no pass running, no draft target, no fade, the side not timed) applies it. The 7 stays the preferred line after the branch, until the next draw (every 360 s).
- **The fade** (`sub_423890`): an accepted request always starts a fade (weight 1 at the given rate); its offset starts from the line latitude when the current and the aimed waypoints are on the **same branch**, else from the old line itself (offset 0).

### 9.3 The safety car in the lane [H]

- `XPITIN` and `XPITOUT` never reach the safety car: `sub_482890` (the `PITSTOP` message of the lane polygons) returns at once for a slot ≥ 104. The safety car's branch of event 4 (`sub_5B2910`, which would place it in its garage and park it, and the line 12) is therefore never reached in a session; `sub_5B2910` runs at a session restart (`sub_461680`) and when the cars are placed for a phase (`sub_4863B0`), as `spec_safetycar` §3.3.3 says.
- In the lane the safety car stays in state 8 (its pit request is renewed at every frame, `spec_safetycar` §3.3.4): no state 9, no lane register, no line speed Vp. Its line speed (+0x5910) is Vf, or 500 on a pit point once it has driven on the track since its request (`spec_safetycar` §3.3.8); the floor of its ceilings 0.9 Vp.
- Its braking walk (`sub_429D50`) skips, for the special car, both the `wp_wpse` point (whose limit becomes Vp for every other car) and the marks: **the walk gives it no lane speed at all**, only the corner speeds of the lane's points and the curvature 0.8 of the waypoint of its place, where its approach stops it ([AUX] 1, `spec_safetycar` §3.3.3).
- No line request in the lane: the recovery block (`sub_42D260`, the state 8's line 7) does not run for it; it keeps the line 12 its activation set.

### 9.4 The state 6 past `XPITOUT`, on the branch [H]

- Event 5 gives the car the free race's state 6 (21 under a caution) at the line; the branch still runs to the main loop (Brianza_JR: 260 m). The peloton (`sub_42D9D0`) runs for the car in state 6 whatever its branch: the track's rules (relations, gap keeping, overtaking decision, bounds, line requests with several lines).
- Branch 1 (+0x5988 = 1) changes three things there: the overtaking speed V_c × 0.75 after the retention step of the decision (`spec_peloton` §4.7 point 3, only in state 6); in state 1 of the caution, the 2 m gap keeping toward the car held as the one to follow (+0x5ACC) is skipped [M: the role of +0x5ACC not followed further; not ported]; with several lines the floor of the follow's ceiling (the ceiling no lower than v − 2·max(0.05, coast)·dt) is skipped (already ported).
- The cars of the track already see it (the neighbour list is by distance); before, the car out of the lane did not see them.


### 9.6 Against the real game (recordings 031 and 032, 21 November 2026) and two more readings [H]

(Note of 22 November 2026: §9.6 stands before §9.5 in this file; both keep their numbers, which other documents cite.)

- **032** (the real game, Jacksonville500, `#01 rFactor` alone, handed to the AI after the green, a stop for fuel): down the lane after `XPITIN` the car holds z = 70.57 m to 0.01 m from x = −146 to 184 m, at 22.0 m/s. The AIW's line 7 there (the inside line rebuilt from the dry line point: the right room less than `LaneSpacing`) lies at z = 70.54 to 70.57 m; the dry line 8 runs from z = 69.05 to 69.88 m. The real game follows the line 7: the reading of §9.1 and §9.2 holds. The port before: the line 8 (z 68.9 to 69.8); after: z = 70.48 m constant (its reference point 0.09 m off the plugin's). The braking from the junction to the line matches within 0.5 m/s (60.1 / 58.2 m/s at x −447, 41.6 / 41.3 at −307, 30.7 / 30.6 at −237, 25.8 / 24.9 at −210).
- The way out of the garage in 032 follows the **dry line** (z 69.5 to 69.9 m, as the line 8), in **031** (`Team rFactor #21`, handed to the AI before the green) the **line 7** (z 70.55 m). Read: every reset of the AI (`sub_42D560`) ends with the grid's parity line (`sub_4286F0`: 7 or 9 by the grid number +0x3D18 and the pole byte, `spec_formation` §3.3, set by `sub_427DF0`, so 8 with one line); Toggle AI Control (`sub_47F710`) then sets 8, the reset at the green (`sub_430FC0`, phase 5, the player's car) does not. With the pole byte 1 at Jacksonville500, 031's line 7 means an odd grid number for the player's car outside a race; it is 1-based and set at the session's start (`sub_46D930`: list index + 1; `sub_470B20` for the player's car, held to 1..N), the rule for the player not read further. The port keeps 8 at its reset (its player's grid number outside a race is 0, which would give 9).
- **The order of the tick** (`sub_4318C0`): the state machine (`sub_42C020`), the walk (`sub_429D50`), the peloton (`sub_430A90` → `sub_42D9D0`), the lateral law, the steering, the pedals, the gearbox, then the line block (`sub_42D260`: the state 8's line 7, the preferred line). The peloton's own line requests (side by side with several lines) therefore come first in a tick, and a change asked by `sub_42D260` is read from the next tick. Ported (`ai_tick`: `choose_line` after the traffic and the pedals).
- Contacts at Jacksonville500 in the port (lane: §9.5), three 60 min practices each (12 AIs, 11 AIs, 12 AIs with another seed), counted as incidents: before (main) 1, 8 and 10 (10 of a car in state 8 beside a car of the track on the branch along the main straight); with the line requests before the traffic 4 and 11 in the first two; with the game's order 4, 5 and 0 (7 in state 8). 031 (313 s, no AI stop seen in the port before 1,200 s of practice) does not reach that case: not settled against the real game.

### 9.5 Port (rfvita, branch `pitlane`, 21 November 2026)

`track.c` reads `pitlanepaths` (`TrackAi.pit_path`); `ai.c`: `choose_line` (the line off the main loop: state 8 on the branch, state 6 on branch 1, nothing otherwise), `line_request` (the fade on any branch, its offset only on the same branch), the `XPITIN` request, `exit_line` (state 19), `plant` (the placement's line 8), `plan_walk` (no lane cap for the safety car: `walk_sc_lane` removed), `traffic_step` (the track's peloton past `XPITOUT`, V_c × 0.75 on branch 1), `aim_prepare` (the lane's ± 100 m range only in the state 9). Then (§9.6): `ai_tick` calls `choose_line` after the traffic and the pedals. Measures: `docs/PORTING.md`, "AI: the pit lane's driving lines, the safety car in the lane and the state 6 past XPITOUT (the game's rule)".

## 10. Complement of 23 November 2026: the stall waypoint without a stub, the stop past it, the service's start, the `wp_wpse` point and the walk's first point (copy `p2_pit`) [H]

Found by comparing the real game's recordings 035, 037 and 039 (the player's car handed to the AI in its garage at
Brianza_JR, practice: the BMW F1 2007 and the Hammer) with the port's telemetry.

### 10.1 The stall waypoint (`sub_430000`, `sub_41B2B0`, `sub_41B170`, `sub_41AEE0`, `sub_4242B0`)

- At each session's AI set-up (`sub_430000` with its flag, from `sub_480D90` at the session's restart, `sub_461680`),
  every car, the player's included, gets its stall waypoint (0x56EC): the waypoint of the branch pit +
  `dword_74B51C` nearest its PitPos (`sub_41B2B0` without a start → `sub_41B170`: the nearest waypoint of that branch;
  one behind the point gives its next). `dword_74B51C` is the track's +0x7C: 105 + pitlanes, the first stall branch
  after the lanes' and the grid slots' (grid number + pitlanes). Without one (the AIW has no stall stub for that pit):
  the waypoint nearest PitPos (`sub_41AEE0` without a starting point: main loop and lanes, the waypoint's cell rule with
  the collision widths). After the AIW's load `sub_4242B0` sets the stub alone (none without it); the session's set-up
  adds the fallback.
- The stub's link (+0x19C, wp_ptrs' third value) is the lane point beside the stall; a lane point has none.
- The installed AIWs: every pit has its stub (branch 106 + pit; Lienz_* 107 + pit), linked to a lane point, but all of
  Brianza_JR's (its only branches are the main loop and the lane), 3 of Barcelona_GP's, one of each Mills AIW and of
  NAS_BritishGP. The link is the lane point nearest PitPos on 20 % to 72 % of the pits, the next or the previous one
  elsewhere.

### 10.2 A waypoint's lane distance (+0x8C, `sub_41BC60`)

0 on the main loop. For each main point whose link reaches a lane (branch 1 to pitlanes): the lane's first point 0, then
each next point the previous one's plus the previous one's line segment (+0x7C), while the next point's previous is the
point (the lane's last point keeps 0). A stall stub: the mean of the lane point at or ahead of it (`sub_41B170` on its
`wp_pitlane` branch) and that point's previous one.

### 10.3 The approach (`sub_429D50`, 0x42A0F0 to 0x42A3B9)

With the approach flag (0x57A0) and a stall waypoint:

- D = the stall waypoint's lane distance less the car's current waypoint's (0x5684, the waypoint ahead of R)
  (`sub_431E90`), stored at 0x597C.
- If −10 < D < 50: with a link, D becomes the horizontal distance from R to the stall waypoint and p = (stall waypoint
  − R) · the link's direction (+0x20, +0x28); without a link, D becomes 100 and p the straight distance (positive).
- D < 30: the walk's factor of the main loop's segments (v264) 0.6.
- D < 0.5 or p < 0: throttle 0 and brake 1 among the walk's own outputs (throttle min, brake max at the end of
  `sub_429D50`); then, the speed (0x57C4) under 0.5 m/s: the approach cleared, `sub_596240` (speeds and wheel spins 0,
  the AI's gear neutral `sub_5952D0(0)`), state 2, the car placed on PitPos / PitOri (`sub_482E30`, `sub_59C540`), D = 0,
  the lateral offset 0: the service follows.
- Otherwise the imposed latitude, K = min(|s| + 10, 28), s the stall waypoint's `wp_path` first value (+0x2C): D < 0.5 K
  s and the aim slot 0; K ≤ D < 1.34 K s ∓ 5; 0.5 K ≤ D < K s ± 3 (§3.6).
- The walk gives the curvature 0.8 to the stall waypoint's link (and to a branch's end, next = itself), never to a lane
  point of a stall waypoint without a link.
- So without a stub nothing happens from 50 to −10 m (no latitude, no stop, no planned braking); once the car's
  waypoint is 10 m or more past the stall waypoint along the lane, brake 1 until it is under 0.5 m/s, then it is set on
  its stall. At Brianza_JR, lane points 5.4 m apart, the brake comes when R passes the second lane point after the stall
  waypoint.
- The brake 1 is the planner's: the pedal passes keep it, then the brake scale (§3.4, f1 + 0.1 per m/s behind above
  20 m/s, 1 at 15 m/s) weighs it: from the lane's speed (22.2 m/s) the brake is f1 = 0.5 (a lane outside a race) down to
  20 m/s, then rises to 1 at 15 m/s.
- Real game (035, 039: the BMW, pit 5, stall waypoint 548; 037: the Hammer, pit 2, waypoint 553): the brake at 0.5 in
  the 1/40 s after R passes waypoint 549 (the Hammer 554), the car at 22.04 m/s (22.07) on the lane's line, the brake
  rising to 1 below 20 m/s, stopped at x 312.8 (258.6), 15 m (44 m) past PitPos, and set on PitPos with the gear 0 in
  the next 1/40 s.
- The race's segment factor of the walk on a branch (1.0 if 0x597C ≥ 35 m, otherwise 0.75; 0.5 outside a race) reads
  this stored D; it is 0 after a placement and after the stop (`sub_4304B0`, `sub_430000`, the stop). Ported on 23 November
  2026 (§10.7; the port measured each walk point's distance to PitPos).
- **A race does not change the approach** (read again on 23 November 2026, copy `p2_crew`) [H]. The approach
  (0x42A0F0 to 0x42A3B9) reads neither the session nor the car's type: its only tests are the approach flag, the stall
  waypoint, its link and D. Every write of 0x597C is the AI's: `sub_427C50` (leaving the garage, 0), `sub_429D50` (D,
  then its correction from −10 to 50 m, then 0 at the stop), `sub_42B5B0`, `sub_430000` and `sub_4304B0` (the
  placements). The one session test that reads D is the segment factor above (0x42AE53), on a segment of the braking walk
  whose point is on a branch: it sets the deceleration the walk plans towards the points after it; it adds no stop
  point, no curvature, no latitude. So no rule of a race brings a car to a stall without a stub: in a race as in a
  practice it drives past its stall, stops once its waypoint is 10 m past the stall's and is set on PitPos. The user's
  race of 23 November 2026 (the Hammer of SRGrandPrix05 handed to the AI, Brianza_JR): the port's stop at x 259.82, the
  real game in a practice (recording 037) at 258.58. The factor is ported since 23 November 2026 (§10.7).

### 10.4 The service's start (`sub_563750`, `sub_562CA0`, `sub_560670`)

The pit object's state 3 (`sub_563750` → `sub_562CA0`): for a car of the AI's type `sub_5952D0(0)` (neutral) and the
arrival (`sub_4278F0`), then `sub_560670`: each changed wheel's tyre new (`sub_5A0870`), the menu's values, the repair;
the fuel's flow and the jacks run in `sub_563220` until the end time (`spec_stands` §11.3). Real game (035, 037, 039):
the four tyres' wear at 1.0000 in the 1/40 s the car is set on its stall, the fuel 1.9 to 2.4 s later at 12 L/s, the
front jacks from 0.2 s, the rear ones from 1.0 s, the garage 6.95 to 8.3 s after the stop.

### 10.5 The `wp_wpse` point and the walk's first point (correction of §3.10.5)

The speed pointer (+0x1C8) and its deadline (+0x74) are read in the walk's loop only, for the points after the first.
The walk's first point (the current waypoint's previous one, the waypoint just passed) takes its corner speed less the
front tyres' use (or the slot's threshold), never the pointer: once R is past the `wp_wpse` point, nothing in the walk
slows the car for it. Real game (035, 037, 039): the brake let go in the 1/40 s R passes the point (the BMW at 23.1 m/s,
the Hammer at 22.8, Vp 22.2), then the throttle to the line.

### 10.6 Port (rfvita, 23 November 2026)

`ai.c`: `Bot.stall_g`, `Bot.stall_lk` (`stall_wp`), `lane_dist_build` (the lane distances), `approach_stall` (the stall
waypoint without a link), `WalkIn.stall_lk` (the curvature 0.8 at the link), the stall's brake among the planner's
pedals (before the brake scale), the gear neutral in the stop's tick, `service_start` (the tyres and the repair at the
stop's start, every AI car), the walk's first point without the `wp_wpse` limit, the target 0x5AAC held to the
lane-limited B (`spec_speed` §3.3 g).

**The port's choice (23 November 2026, the user's request)**: the real game does not turn its cars into their stall (at
Brianza_JR at least), but the port keeps the approach it had as an improvement. `~AI Turns Into Its Stall` (`port.h`, 1
by default on the PC and the Vita): a stall without a link is approached as a stub's (the port's approach before
c2303ac: the curvature 0.8 at the lane point nearest PitPos, `stop_wp`, the latitude imposed from 1.34 K, the brake under
0.5 m), the car turns into its box and stops there without a jump; at 0, the game's rule above. The other rules of this
§10 do not change. Test (PC, a race at Brianza_JR, the player's car `ble_01.veh` handed to the AI): at 1 the stop at
(312.17, −249.77), set on PitPos 1.32 m away; at 0 the stop at (259.26, −254.51), set 53.58 m away.

### 10.7 The walk's factors read from the approach's distance (0x597C) (complement of 23 November 2026, copy `p2_pit`) [H]

Read: `sub_429D50` (0x42A0F0 to 0x42A3B9, 0x42AD80 to 0x42AE86, the setting of its loop factor at 0x429EA0), `sub_427C50` (0x427DCD), `sub_42B5B0` (0x42B8B9), `sub_430000` (0x4302A3), `sub_4304B0` (0x43087A).

- **The kept distance** 0x597C: written by the approach (§10.3: D, then its correction from −10 to 50 m: with a link the horizontal distance from R to the stall waypoint, without one 100; 0 at the stop), set to 0 when the car leaves its garage (`sub_427C50`), at the stop of a car that retires (`sub_42B5B0`, the 5 s check) and at the placements (`sub_430000`, `sub_4304B0`). Outside the approach it keeps its last value: on the pit entry, before the approach starts (the XPITIN line), it is 0 since the last stop or placement.
- **The factor of the segments on a branch** (0x42AE42): 0.5 outside a race; in a race 1 if 0x597C ≥ 35 m, else 0.75. One value for every segment of the walk on a branch (it does not depend on the point): 0.75 on the whole pit entry in a race, 1 in the lane far from the stall, 0.75 within 35 m of it.
- **The factor of the main loop's segments** (the variable set at 0x429EB6: min(the track's stiffness for the drive, 1), 0.65 within the margin's delay): 0.6 while the approach runs and its corrected distance is under 30 m (0x42A1C3 to 0x42A1DC).
- **The port before** (until 23 November 2026) took, in a race, each walk point's distance to PitPos (1 beyond 35 m, 0.75 within) and had no factor 0.6.
- **Effect** (the port, races at Brianza_JR and Montreal_GP, the player's car handed to the AI, `~AI Turns Into Its Stall` at 0 and 1): the pit entry is driven with 0.75 of the deceleration instead of 1: from the junction to the XPITIN line 0.1 to 0.3 s more at Montreal, nothing measurable at Brianza_JR; the stops and their places unchanged within 0.1 s and 2 m; no practice session changes (0.5 outside a race).

Port (rfvita, 23 November 2026): `ai.c` `Bot.stall_d` (worked out in `approach_stall`, 0 at the stop `begin_stop`, at the placement and at the garage's placement; leaving the garage follows a garage placement or a stop, already 0; a retirement does not set it to 0, with no effect: the car no longer drives), `approach_on`, `WalkIn.stall_d`, `WalkIn.approach`, the walk's factor on a branch and its factor 0.6.

## 11. Complement of 26 November 2026: a car pushed off its garage's exit (copy `p2_code7`) [H]

What the game does with a car that a car coming down the lane pushes off its garage's exit (the port's case: a test day at Brianza_JR, a car leaving its garage pushed back 6 m, which turned into the next garages and stayed against a parked car for 30 min). Read again: `sub_42C020` (state 11), `sub_4318C0`, `sub_4316E0`, `sub_42B5B0` (the 5 s checks), `sub_429800` (the stuck sample), `sub_5A0DA0` (`Vehicle Removal`).

- **The straight ends at once.** State 11 ends when the car is `G` from its garage spot (3D, §1): a push of a few metres puts the car in state 9 at the next tick. From then on the lane's rules hold: it steers for its current waypoint's line point plus its aim slot (§3.3), whatever its heading; a car turned round by the hit turns back at full lock, and in a lane as narrow as Brianza_JR's its turn can take it into the garages' row.
- **The traffic never stops it.** In the lane the caps' floor is 5 m/s (0x3E70; 0.9 Vp in state 8, §3.4): no traffic rule holds a car of the lane under it. A car blocked by another goes on pushing at the floor.
- **The stuck sample** (`sub_429800`, `spec_erreurs.md` §3.4, §3.5, §10) runs in the lane: under 1 m in 4 s, mode 3 (reverse), which ends as soon as the bearing of the current waypoint's line point is within 0.5 rad of the nose (at once for a car facing it), else at the next 4 s deadline.
- **`Vehicle Removal`** (`sub_5A0DA0`, every 0.125 s; `spec_replacements.md` §3): its count is set to 0 at each call and goes on only while the car is under 2 m/s (any check above starts it again), within 1 + 0.08 VR m of its point (else, with the up axis at 0.5 or more, the point moves there), not an AI car in state 12, after the green (`sub_484360`), out of its service and not within 2 m of its garage (`sub_595840`). Past VR (30 s): the failure smoke goes out, the retirement event is recorded (`sub_467C70`), and near the track (the nearest waypoint of every branch, `sub_41AEE0`: within 7 m beyond the road's edge or on a side whose collision width is the road's) the car is put out of use (mechanical state 2); in a race (session 7) it is also set in its garage.
- **The 5 s checks run in the lane too.** `sub_4318C0` calls `sub_4316E0` for every car whose state is above 4 and which has a current waypoint, whatever the state: the lane's states 9, 10, 11 and 19 and the waiting states 12 and 13 included; every 5 s, except for the local player's car (`sub_47FC20`), `sub_42B5B0` sends a car out of use (mechanical state 2), without fuel (0.001) or with fewer than four wheels to the retirement (state 5, unless it is in state 4); outside a race a retiring car under 1 m/s is put in its garage at once, parked for the rest of the session (§3.6 of `spec_stands.md`).
- **So**: a pushed car rejoins the lane's line under the lane's rules; if it stays 30 s anyway within 3.4 m and under 2 m/s (against a parked car), it is put out of use and its next 5 s check sends it to its garage (outside a race; in a race `Vehicle Removal` puts it there). It stays only while a reverse above 2 m/s starts the count again at every turn of the stuck loop, as the game would too (the manual's car caught at Montreal's pit wall).
- **The port before** (until 26 November 2026): the 5 s checks ran for a car on the track only (`ai.c` `retire_check`): a car put out of use in the lane stayed there for the rest of the session (the 30 min of the test day), and the lane's file with it. Ported: the checks for the lane's cars (`retire_state`). And the port's choice `~AI Careful In Pit Lane` (a ceiling without the 5 m/s floor) took a car ahead along the nose alone: a car turned round in the lane and the car behind it each held for the other at a ceiling of 0; it now takes only a car that is also ahead along the lane.
