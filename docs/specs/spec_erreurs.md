# rFactor 1 AI — deliberate mistakes, going off the track, spins, getting stuck, recovery, retirement

Clean-room behaviour specification, taken from `rFactor.exe` (IDA 9.4, working copy). It is not code: the person who implements starts from this text, not from the disassembly.
The addresses `sub_XXXXXX` and the offsets `0xNNNN` (in a car's AI object) serve only as landmarks.

---

## 0. Vocabulary and landmarks

- **AI tick**: one pass of the AI loop per car (`sub_4318C0`). `t` is the session clock, `Δt` the duration of the tick. The counters and the rates of change "per tick" below are counted per pass, not in seconds (see Uncertainties).
- **Latitude** `ℓ`: signed lateral offset of the car from the current waypoint (projection of `position − wp_pos` on the waypoint's perpendicular). It is the same quantity as the port's latitude (`car_lat`).
- **Widths**: `W₋`, `W₊` are the track widths on each side (derived from `wp_width`). `D₋`, `D₊` are the drivable widths, run-off included: the "far" widths of `wp_width` (its 3rd and 4th values; Corrected on 22 November 2026: this said "derived from `wp_dwidth`", `spec_steer.md` §6 No. 9). The track goes from `ℓ = −W₋` to `ℓ = +W₊`.
- **Line mode** `m` (field `0x58F0`, the port's `line`): the values 6 to 10 are already ported (6 = inner − 3.5 m, 7 = inner, 8 = dry, 9 = outer, 10 = outer + 3.5 m). 11 = dry − 3.5 m, 12 = inner + 1.75 m, 5 = inner − 6.5 m. **The values 0 to 4 are the recovery modes** described here: 0 braking after a slide, 1 reverse after a spin, 2 realignment, 3 reverse to get unstuck, 4 stop.
- **AI state** (field `0x5908`, set by `sub_4251E0`, which only writes it): 4 = parked in the garage, 5 = retirement under way, 6 = normal race, 8 and 14 = towards the pits, 12 and 13 = waiting in the garage. The other values (pre-race, flags, pit lane) belong to other blocks.
- **Session type**: 0 free practice, 1 to 4 practice, 5 qualifying, 6 warm-up, 7 race (deduced from the use). **Phase**: 3 formation lap, 5 green flag, 8 end of the session (rFactor's usual enumeration).
- Order of a driving tick, useful to know who overwrites whom:
  1. state machine (`sub_42C020`);
  2. arming of the mistakes (`sub_42D0F0`);
  3. line and target speed (`sub_429D50`), where window 1 acts and where the turn indicator `K` is computed;
  4. lateral target (`sub_421FF0`), where window 0 acts;
  5. steering (`sub_421A30`);
  6. pedals (`sub_426D90`), where windows 2 and 3, the off-track cap and the retirement braking act;
  7. gearbox (`sub_421E40`);
  8. detection of a slide or of being stuck, and recovery (`sub_42D260` → `sub_429800`, `sub_429A30`, `sub_4296F0`), which **replaces** the pedals and the steering in the modes 0 to 4;
  9. output smoothing: throttle (3, 2, 1)/6, brake never below the demand. The port already has it.

---

## 1. Triggering

| Mechanism | When it runs |
|---|---|
| Arming of a mistake (`sub_42D0F0`) | At every driving tick, when the state machine returns "I am driving" (state > 4, except 12 and 13 in the garage), the car is not the player's car taken over by the AI, the track learning mode is off, `AI Mistakes > 0,01` and `t > t_next`. |
| Effects of the windows 0 to 3 | At every tick, as long as `t < T_k`. |
| Detection of a slide and of being stuck (`sub_429800`) | At every driving tick of a local car (not a network car), when the line mode is 3 or ≥ 5. |
| Recovery modes 0, 1, 2, 4 | At every tick, according to the current mode. |
| Obstacle warning (`sub_4237E0`) | At every tick where one of the conditions of §3.6 holds. |
| Retirement: fuel or damage | At every tick, at the start of the state machine. |
| Retirement: lost wheels; pit request for damage | Every 5 s (`sub_4316E0` → `sub_42B5B0`). |
| Initialisation | At the start of every session (`sub_4304B0`). |

---

## 2. Inputs

### PLR (`[Game Options]`)

| Key | Default | Bounds | Role here |
|---|---|---|---|
| `AI Mistakes` | **0.0** | 0 to 10 | Frequency and duration of the mistakes. Its description: 0 = none, 1 = sometimes; above 1, the value multiplies the frequency. |
| `AI Realism` | **0.5** | 0 to 1 | Scale of the talent aggression, and attenuation of `slowwhenpushed` (§3.8). |
| `AI Limiter` | **1.0** | 0 to 1 | Outside this block. Cited because the port's default differs. |

The three settings are three neighbouring objects (step 0x24) of the same block of options. Their order in memory (Realism, Limiter, Mistakes) matches the three globals read by the AI (`0x7555A0`, `0x7555C4`, `0x7555E8`). The use confirms Limiter and Mistakes. `AI Aggression` does not exist in the executable.

`Spin Recovery` and `Allowed Spin Recovery` are driving aids of the **player**. No read was found in the AI's decision code (see Uncertainties).

### Talent file (`.rcd`)

- Raw `Composure` `C` (field `0x58A8`): it spaces the mistakes out. Without the key, the field is not written (probably 0, as in the port).
- `Aggression` (field `0x5898`, see §3.8).
- `Crash` and `CompletedLaps`: only for the simulated results (§3.11).

### AIW (header)

- `drivinglines` (number of lines, default to be checked). With the value 1, every request for a mode other than 8 is replaced by 8, except during the formation lap (§3.5, last point).
- `slowwhenpushed` (§3.8) and `AIBrakingStiffness` (three floats, §3.1 window 1).
- Per waypoint: `wp_pos`, `wp_perp`, `wp_width`, `wp_dwidth`, the track's heading at the point, and the curvature term per line that serves the indicator `K`.

### State of the car

Speed `v` (norm), velocity vector `(vₓ, v_z)`, heading `ψ`, position, gear engaged, relative grip of the two rear tyres `g_RL` and `g_RR` (the same quantity as the "rear axle blend" already ported: 1 as long as the tyre is below its peak), damage state `E ∈ {0, 1, 2}` (§3.7), attached wheels, fuel, "gearbox stuck" flag, finish status (0 none, 1 finished, 2 retired, 3 disqualified).

---

## 3. Behaviour

### 3.1 Deliberate mistakes (`AI Mistakes`, `Composure`)

Notation: `M` = `AI Mistakes`, `S = max(M, 1)`, `U{a..b}` a uniform integer.

**Start of a session.** The four windows are closed (`T₀ = T₁ = T₂ = T₃ = −1`).
- If `M > 0,01`, the first mistake cannot come before `t_next = t + U{0..29} + 30/M` (in seconds).
- Otherwise `t_next = t`, but nothing is armed, since `M ≤ 0,01`.

**Arming.** When `t > t_next` (and the conditions of §1 hold):
1. a duration `r = 0,01 · U{0..499}` s is drawn (from 0 to 4.99 s);
2. a type `k = U{0..3}` is drawn;
3. **a single** window is opened:
   - `k = 0`: `T₀ = t + 0,75·S` (lateral offset);
   - `k = 1`: `T₁ = t + r·S` (error of judgement in braking);
   - `k = 2`: `T₂ = t + r·S` (throttle divided by two);
   - `k = 3`: `T₃ = t + r·S` (brake divided by two);
4. the next mistake is set: `t_next = t + ((U{1..25} · C · 0,06) + 50) / M`.

A new mistake does not close the windows already open: it writes only its own. When `M` is large, they can therefore overlap (with `M = 10`, the minimum gap is 5 s and a window can last 49.9 s).

Orders of magnitude with `M = 1`: the gap is 50 s if `C = 0`, from 53 to 125 s if `C = 50` (mean 89 s), from 55.1 to 177.5 s if `C = 85`. The windows 1 to 3 last 2.5 s on average, window 0 lasts 0.75 s.

**Effects (as long as `t < T_k`)**

- **Window 0, lateral offset of 1.5 m.** The line's final lateral target (after the lateral step, the bounds and the possible imposed offset) is shifted by `Δℓ = −1,5·sgn(K)` m when `|K| > 0,01`. Otherwise nothing moves. `K` is a signed indicator of the next turn, recomputed at every tick by the speed planner: it starts from 0, then, for each waypoint walked forwards, the point's curvature term is subtracted from it. This term is the mean over three consecutive points of the field specific to the line: one field for the dry line, one for the outer, one for the others. It is 0.8 on a special point (pit junction or end of a branch). It stops accumulating as soon as `|K| ≥ 0,25`. The car "misses its line" by a step of 1.5 m to a side set by the direction of the coming turn (see Uncertainties for the side).
- **Window 1, judgement in braking.** In the braking walk by segments (the root of `a·t² + b·t + c = 0` already ported), the segment factor of the **main line** is normally `f = max(0,1 ; min(1 ; 0,025·L) · μ)`, with `L ≥ 0` the quantity that `seg_factor` already uses (the segment's length according to PORTING) and `μ = min(AIBrakingStiffness[i], 1)`. `i` is an index specific to the vehicle, to be identified; `μ = 1` if the AIW is neutral. During the window, `μ` is replaced by **0.65**: `f = max(0,1 ; 0,65 · min(1 ; 0,025·L))`. On a pit branch, the factor stays that of the branch (0.5, 0.75 or 1 in a race depending on the distance to the pit) and the window changes nothing.
- **Window 2**: the throttle demand is multiplied by 0.5.
- **Window 3**: the brake demand is multiplied by 0.5.

Windows 2 and 3 act after the two pedal passes and the rear grip factor, before the off-track cap (0.8) and before the smoothing. The recovery modes 0, 1 and 4 then overwrite the pedals: a window open during a recovery does not show in it.

### 3.2 On the track or off the track

`on_track ⇔ −(W₋ + 2,5) < ℓ < W₊ + 2,5` (open margins of 2.5 m), evaluated again at every tick. The port already has it. Off the track, the throttle is capped at 0.8 (already ported). The indicator also serves the recovery (§3.5) and the warnings (§3.6).

### 3.3 Detection of a slide or of a spin

When the line mode is 5 or more, at every tick:
- slip `β = wrap(atan2(−vₓ, −v_z) − ψ)`, brought back into ]−π, π];
- a counter `n ≥ 0` (reset to 0 at the start of a session) follows the rule:
  - if `|β| > 0,5 rad` **and** `v > 0,5 m/s`: `n ← n + 5`;
  - otherwise: `n ← max(0, n − 1)`;
- when `n > 50`: `n ← 0`, the gearbox goes down one gear if the gear engaged is above 2, and the line mode goes to **0**.

So it takes about 11 ticks of sliding beyond 28.6° to trigger the recovery. A short slide dies out by itself.

### 3.4 Detection of being stuck

When the line mode is 3 or ≥ 5, every 4 s (from a deadline `t_s`):
- if the car has moved **less than 1 m** (3D distance) since the previous sample **and** `t > t_h`, the mode goes to 3. It would go to 6 if it were already 3, but this case is in practice unreachable: mode 3 always ends on the same deadline (§3.5);
- then the position is stored and `t_s ← t + 4`.

`t_h` is a guard set by the recovery (`t + 2` or `t + 3`). It avoids triggering again just after a manoeuvre.

### 3.5 Recovery: modes 0 to 4

**Steering and gearbox.**
- The steering normally aims at the mode's lateral point (computation already ported). **In the modes 1 and 3, the steering is inverted** (the port already has this inversion) and the gearbox goes into **reverse** (−1).
- In the other modes, if the gear is −1 or neutral, the gearbox goes up one notch until first gear.
- Mode 4 puts the steering at 0.

**Lateral target of the modes.**
- Modes 0 and 1: the **nearest track edge**. If `|ℓ − W₊| + 1 ≤ |ℓ + W₋|`, the `+` side is aimed at, at `ℓ* = ((D₊ − 1.5) + W₊)/2`. Otherwise the `−` side is aimed at, at `ℓ* = −((D₋ − 1.5) + W₋)/2` (D the far widths of `wp_width`, §0). This target is then bounded to `[−W₋, W₊]`, except in qualifying. Outside qualifying, it therefore falls on the track edge itself.
- Modes 2, 3 and 4: `ℓ* = 0` (the waypoint's latitude), plus the weave of §3.10, bounded in the same way.

**Mode 0, braking after a slide.** Brake 1, throttle 0, at every tick. As soon as `v < 4 m/s` or the two rear tyres are back at `g > 0,9`:
- if `|β| ≤ 1,5 rad`, the car is moving roughly in the direction of its nose: it goes to **mode 2**;
- otherwise, if the nose departs from the track's heading at the current waypoint by more than 1.5 rad: `t_h ← t + 3`, it goes to **mode 1**;
- otherwise it stays in mode 0.

**Mode 1, reverse after a spin.** Throttle 1, in reverse.
- If the nose comes back within 0.5 rad of the track's heading, mode 0 is requested.
- The reverse goes on as long as `t ≤ t_h` (3 s at most) **and** one of the two conditions holds:
  - the car is still at least 1.5 m from `ℓ*` **and** on the track;
  - `v ≥ 4 m/s` **and** a rear tyre is at `g ≤ 0,9`. In that case the brake is set to 1 for the tick.
- Otherwise it goes to **mode 4**. If both requests fall in the same tick, 4 is the one that stays.

In all, the car backs up while steering towards the nearest edge for 3 s at most, then stops.

**Mode 2, realignment.** Immediately, the nearest edge line is chosen:
- mode **6** (inner − 3.5 m) if `|ℓ − ℓ₆| ≤ |ℓ − ℓ₁₀|`;
- otherwise mode **10** (outer + 3.5 m);
- then `t_h ← t + 2`.

This is not done in the retirement state. The car is marked "in recovery" (§3.6).

**Mode 3, reverse to get unstuck.** `n ← 0`. The pedals stay those of the normal logic (the car backs up towards the target speed). It goes to **mode 4**, with `t_h ← t + 2`, as soon as the bearing of the current waypoint (`atan2(−Δx, −Δz)` towards its line point E, +0xE0 of the point: `wp_pos` + `wp_perp` × the line's latitude, `spec_steer`; corrected on 22 November 2026, not `wp_pos` itself) is within 0.5 rad of the nose, or at the next 4 s deadline, **whether the car moved or not**. So the reverse lasts 4 s at most.

**Mode 4, stop.** Steering 0, brake 1, throttle 0, car marked "in recovery". When `v < 0,2 m/s`, the realignment of mode 2 is applied (line 6 or 10, `t_h ← t + 2`).

**Typical sequences.**
- Spin: 0 → (2 → 6/10), or 0 → 1 → 4 → 6/10.
- Stuck car: 3 → 4 → 6/10.

**Case `drivinglines = 1`.** Every request for a mode other than 8 becomes 8, except during the formation lap. The modes 0, 1, 2 and 4 then do not exist: the car keeps the dry line. The switch to mode 3 by the detection of being stuck writes the mode directly, so the reverse to get unstuck still exists. It becomes line 8 again when it ends.

### 3.6 Caution on the way back, warning to the others

**Driving on the edge.** After a recovery, the car sets off again on line 6 or 10, 3.5 m beyond the inner or outer line, that is off the racing line. The return to the preferred line goes through the ordinary mechanism of line change ("lines" block):
- very slow change, blend weight reduced by **0.0005 per tick**;
- at least 5 s after the last choice of line;
- only when the sides are clear.

In a race, the preferred line is drawn again every 360 s among 8, 7, 9 and 10 when `drivinglines > 1`.

**Obstacle mark on the track.** A slow car, or one sideways, puts a mark on the **next waypoint**:
- a lateral interval `[ℓ_c − w, ℓ_c + w]`, where `ℓ_c` is the latitude of its centre and `w` the larger of the two dimensions of the car's outline (length or width);
- a pointer to its speed;
- a deadline `t + 0,25 s`.

If a mark still valid already exists and the new car is going slower or as fast, the intervals are merged and the mark points to the slowest car. In all cases the deadline is pushed back to `t + 0,25`. A waypoint whose deadline is infinite does not accept a mark (the initialisation is done when the AIW loads).

A car puts this mark at every tick:
- **in recovery** (modes 2 and 4), until it is "healthy": `(t − t_ok < 0,5 s and v/v_ref > 0,75)` or `v > 50 m/s`. `t_ok` is the last instant where `v/v_ref > 0,8` (or `v > 40 m/s`), and `v_ref` the waypoint's reference speed (speed block);
- **in the modes 0, 1 and 3**, when it is on the track and its speed projected on the track's axis (at least 0) is below the speed expected at the point (`0x5AAC`, speed block);
- **in retirement**, under the same conditions;
- **in ordinary driving**, when `(t − t_ok > 1 s or |ψ − track heading| > 0,7 rad)` and `expected speed − 5 > v`. A variant on the track uses `t − t_ok > 3 s` and compares the expected speed with the projected speed.

**Reading of the mark by the other cars** (speed planner, `sub_429D50` via `sub_432660`). At the marked waypoint, the allowed speed is that of the marking car (at least 0).
- If the predicted latitude of the arriving car is outside the interval reduced by 0.5 m on each side, this speed is multiplied by `1 + (distance outside the reduced interval)`.
- So a car that passes alongside slows down little. A car that passes inside lines up on the speed of the stopped or slow car.

### 3.7 Retirement, return to the garage, pit for damage

**Damage state `E`**, an integer held by the physics:
- 0 intact;
- 1 damaged (engine overheating, or pieces 4 and 5 hit);
- 2 out of use (pieces 0 to 3 torn off, which corresponds to the wheels).

**Triggering of the retirement** (state 5, unless the state is already "parked"):
- at every tick: `E = 2` or fuel `≤ 0,001`;
- every 5 s: fewer than 4 wheels attached.

**Deliberate exit from the track.** The lateral target is set as follows:
- if `ℓ < −W₋ − 5`, `ℓ − 0,5` is aimed at, and if `ℓ > W₊ + 5`, `ℓ + 0,5` is aimed at: the car is already far, it goes on;
- otherwise `−W₋ − 5` or `W₊ + 5` is aimed at. Only a side that has at least 1 m of run-off (`D > W + 1`, D the far width of `wp_width`, §0) and that is allowed (two side flags, at 1 by default) can serve. If both are suitable, the nearest is taken;
- **if no side has run-off**, the state goes back for this tick to the one before the retirement. The car goes on on its line and tries again at the next tick, until it finds run-off.

During the retirement, the line's lateral step is cut. The pedals go to brake 1 and throttle 0 as soon as `ℓ < −(W₋ − 0,25)` or `ℓ > W₊ − 0,25`: the car brakes on reaching the last quarter of a metre of track. Every 5 s, the garage deadline is pushed to `t + 120 s` and the car warns of the obstacle if it is still on the track and slow (§3.6).

**In a race**, the engine is cut at every 5 s tick (an engine field is reset to 0, probably the ignition). The car stays stopped off the track. When its finish status is "retired" and `v < 1 m/s`, it goes to the "parked" state and the handler of this state **teleports it to its garage place** as soon as it is more than √3 m from it.

**Outside a race**, as soon as `v < 1 m/s`:
- computation of the stint, then the fuel is set back to `clamp(planned stint, ≥ 1 ; ≤ tank)`;
- "parked" state, speeds set to zero;
- garage deadline `t + 180 s`;
- teleport to the garage as above.

No path out of "parked" was found in this block (see Uncertainties).

**Pit request for damage** (every 5 s): `E = 1` **and** gearbox stuck **and** `lap + 2 < race laps` → pit request. The pit decision of every lap also takes up `E = 1` (strategy block). A car that has finished (status 1) or is disqualified (status 3) requests the pits. The request is ignored if the car is already on its way to the pits or if the pits are closed (yellow flag, "pits closed" state).

There is **no** return to the garage nor teleport after N seconds of being stuck: being stuck starts the loop 3 → 4 → 6/10 again.
**Complement of 15 November 2026**: this is true of the AI block read here, but the physics has one, for every car: `Vehicle Removal` (PLR, 30 s; `sub_5A0DA0`, called by `sub_5A6E50` every 0.125 s). A car in a race (status 0) that stayed below 2 m/s within 3.4 m of the same point for 30 s after the green, near the track, goes to mechanical state 2 and, in a race, is placed in its garage (`spec_replacements.md` §3).

### 3.8 `AI Realism`

1. **Talent aggression.** The port already does `A = clamp(Aggression·0,01 + j, 0, 1)·0,95`, with `A = 1` without the key and `j` the driver noise. The PC then applies `A ← A·(R + 1)/2`, then `A ← max(A, 0,01)`, where **`R = AI Realism`**. With the PLR supplied (0.25), the factor is 0.625; with the default (0.5), it is 0.75.
2. **`slowwhenpushed`.** In the speed planner, the speed penalty of a car moved off its line is multiplied by `σ = slowwhenpushed`. When a car is beside it on the side `s = ±1` and the turn indicator satisfies `sgn(K) = s` with `|K| > 0,25`, the PC takes `σ·(1 − R)` instead. This point belongs to the speed and overtaking block.

### 3.9 Field `0x58C8` and messages

`0x58C8` is not a numeric setting. It is a string, the message category `ANGRY`. The neighbouring strings are `SORRY` (`0x58D0`), `TAUNT` (`0x58D8`), `WHINE` (`0x58E0`) and `TAUNT` (`0x58E8`). `sub_425AC0` builds them, `sub_421460` frees them, and the loading of the talent initialises them.

Every 5 s, `sub_423610` handles the message queue:
- it takes the first bit set in the order: free text, ANGRY, SORRY, TAUNT, WHINE, TAUNT;
- it draws a line of this category and sends it to the chat under the driver's name;
- it clears the bits and decrements a chatter counter (minimum 0).

After a contact, with a probability `1/(counter + 5) · 1/N_cars`, the bit ANGRY or SORRY is set according to the sign of the lateral component of the impact (threshold ±0.1). Answering in the chat adds 20 to the counter. This mechanism concerns only multiplayer and has no effect on the driving.

### 3.10 Weave of the path (natural imprecision)

When the latitude of a mode is computed, be it a line or a recovery, `A_w · sin(t / P) · ρ` is added, except in qualifying and in learning, then the result is bounded to `[−W₋, W₊]`.
- `P = 2 + U{0..7}` (period `2πP` between 12.6 and 56.5 s);
- `A_w = 0,1 + 0,01·U{0..89}` m (from 0.10 to 0.99 m);
- these two values are drawn once per session and per car;
- `ρ` rises by `Δt` per tick up to 1 and starts again from 0 at the start of a session.

This point belongs to the "lines" block. It is mentioned here because it is the only other deliberate imprecision found.

### 3.11 Simulated results (for the record)

For a simulated race without driving (`sub_470650`): a missing wheel gives an accident, `E = 2` gives a failure. Otherwise, if the options allow it:
- `P(accident) = Crash·0,01 / N · x`;
- `P(failure) = (1 − 0,01·CompletedLaps) / N · x · k`.

`N`, `x` and `k` come from the simulation. These formulas do not apply on the track.

---

## 4. Outputs

- Four window deadlines `T₀` to `T₃` and the deadline `t_next`.
- The lateral target (offset of ±1.5 m during window 0), the braking factor per segment (window 1), the throttle and the brake (windows 2 and 3, modes 0, 1 and 4, retirement).
- The line mode (0 to 4 in recovery, then 6 or 10) and the gear requested (−1 in the modes 1 and 3, downshift by one gear on entering mode 0).
- The steering: inverted in the modes 1 and 3, zero in mode 4.
- The "in recovery" flag, the guard deadline `t_h`, the position sample, `t_s` and the counter `n`.
- The obstacle marks on the waypoints, read by the other cars.
- The AI state (5 retirement, 4 parked), the teleport to the garage, the fuel topped up, the ignition cut, the pit request.
- The final aggression.

---

## 5. Comparison with `game/ai.c`

| Point | Port | Status |
|---|---|---|
| Read of `AI Mistakes`, default 0 | l. 672 | **Done.** The port does not bound the value to [0, 10]. |
| Arming: draw `r`, type `k`, `S = max(M,1)`, `0,75·S`, next mistake `((U{1..25}·C·0,06)+50)/M` | `arm_mistake` l. 1537-1551, called l. 1746 | **Done, faithful**, including the use of the raw `Composure` (l. 943-947). |
| First delay `U{0..29} + 30/M` at the start of a session | `mistake_next` reset to 0 by the `memset` l. 967 | **Different.** A mistake can be armed from the first tick. |
| Window 0, offset of ±1.5 m according to the coming turn | `shove_until` armed l. 1546, never read | **Missing.** The line of PORTING already says so. The signed indicator `K` is also needed. |
| Window 1, factor 0.65 | l. 567: `factor = 0,65` replaces any `seg_factor` | **Different.** The PC multiplies: `max(0,1 ; 0,65·min(1 ; 0,025·L))`, and only on branch 0. The port also puts 0.65 in the pits. Outside the mistakes, `seg_factor` (l. 524-531) does not apply `μ = min(AIBrakingStiffness[i],1)` (to be confirmed with the speed block). |
| Windows 2 and 3 (× 0.5), placed before the off-track cap and the smoothing | l. 1804-1805, then l. 1806-1817 | **Done, faithful.** |
| Test on the track ±2.5 m, cap 0.8 off the track | l. 1484-1491, l. 1806-1814 | **Done.** |
| Inversion of the steering in the modes 1 and 3 | l. 1503, l. 1512 | Present but **never reached**: the port never enters these modes. Beware, the port's "mode 0" (l. 1358) means "off branch 0": it conflicts with the recovery mode 0. |
| Detection of a slide (`β`, counter +5/−1, threshold 50) | — | **Missing.** `spin_passes` (l. 1527-1535) only sets the physics sub-steps. |
| Detection of being stuck (4 s, 1 m) | — | **Missing.** |
| Modes 0 to 4: braking, reverse, realignment 6/10, stop | — | **Missing.** `choose_gear` (l. 1756) never chooses reverse. It must be checked that `phys` accepts the gear −1. |
| Lateral targets of the modes 0 and 1 (nearest edge, with `wp_dwidth`) | `TrackPoint` (track.h l. 29-36) has only `width_l` and `width_r` | **Missing.** `wp_dwidth` and the track's heading at the point must be added. |
| Obstacle marks and reading by the planner | `traffic_close` (l. 1381) and `yield_slot` (l. 75) follow another principle | **Missing.** |
| Retirement (`E = 2`, < 4 wheels, fuel ≤ 0.001), exit at 5 m from the edge, braking at the edge, garage outside a race | l. 1696: pit with less than 0.3 of fuel; no retirement state | **Missing.** The port's pit stop for fuel is another rule, which can stay. |
| Pit for damage (`E = 1` + gearbox stuck), status finished or DQ → pits | — | **Missing.** It depends on what the physics exposes. |
| `AI Realism` scale of the aggression | `scale_aggression` l. 803-812 reads **`AI Aggression`**, default 0 | **Different.** The right key is `AI Realism`, default **0.5**. Today the factor is always 0.5, whereas it should be 0.625 with the PLR supplied. |
| `AI Realism` on `slowwhenpushed` | `slowwhenpushed` serves the lateral target (l. 1361-1368) | **Missing or different.** To be handled with the speed block. |
| Default of `AI Limiter` | l. 886: default 0 | **Different** when the key is missing (PC 1.0). |
| Weave `sin(t/P)` | — | **Missing** (lines block). |
| `drivinglines` | not read | **Missing** (has an effect only when it is 1). |
| ANGRY/SORRY messages | — | Not applicable outside multiplayer. |

---

## 6. Advised order of implementation

1. **`AI Realism`** instead of `AI Aggression` in `scale_aggression`, with a default of 0.5. Also set the default of `AI Limiter` to 1.0. Small, safe, visible.
2. **First delay of the mistakes** at the start of every session (`U{0..29} + 30/M`), and `AI Mistakes` bounded to [0, 10].
3. **Faithful window 1**: multiply by 0.65 instead of replacing, and only on branch 0. Check at the same time `μ = min(AIBrakingStiffness[i], 1)`.
4. **Indicator `K` and window 0**: add `∓1,5 m` to the final lateral target. Validate the side on a known turn (Uncertainties).
5. **Slide → mode 0 → realignment 6/10**, with mode 4, without reverse. That covers most of the spins. Mode codes that do not conflict with the current "0 = off the line" are needed.
6. **Reverse**: the modes 1 and 3 and the detection of being stuck. Prerequisite: gear −1 in `phys`; the inversion of the steering is already there.
7. **Obstacle marks** put by the car in difficulty and read in `desired()`. It is what gives the "caution" of the other cars.
8. **Retirement**, as soon as `phys` exposes the damage state, the torn-off wheels and the stuck gearbox: running out of fuel first (the simplest), then damage.
9. With the neighbouring blocks: the weave, `slowwhenpushed·(1 − R)`, `drivinglines`.

---

## 7. Uncertainties

- **Rate of the AI tick.** The slide threshold (50, at +5 and −1 per tick), the blend step of 0.0005 and the rise of `ρ` count per pass of the AI loop. This loop is called in the per-car update that precedes the physics; its exact frequency was not measured. The same tick must be used as for the lateral steps 0.025 and 0.07 m already ported "per step".
- **Side of the 1.5 m offset.** (23 November 2026: `K` is the planner's 0x3ED8, `spec_peloton2.md` §7.7; the port reads it since then.) It is given by the sign of `K`, and `K` accumulates the opposite of a curvature field per waypoint and per line: three distinct fields, averaged over three points, whose sign convention is not checked. So it is not yet known whether the offset goes in towards the apex or out towards the outside. It must be tested, for example by logging `K` in a known right-hand bend.
- **Direction of the latitude.** It is not known which of the sides `+` and `−` is the left. The port has already set its convention (`car_lat`); it is enough to keep it.
- **`E`, damage state**: deduced from the places where the physics writes it (pieces 0 to 3 → 2, pieces 4 and 5 or overheating → 1). The correspondence between pieces and wheels is probable, not proven. So is the "gearbox stuck" (a flag that prevents any gear change).
- **Attached wheels**: one byte per wheel in the wheel structure. The value 0 is read as "torn off" by the results simulation.
- **Exit from the "parked" state** after a retirement outside a race: the 180 s deadline is read only by the waiting states 12 and 13. The path back onto the track, if it exists, is in the session and garage block.
- **"Retired" status in a race.** It is not known who sets it after the stop off the track; without it, the car stays on the verge until the end.
- **Possible lock-up of mode 0.** Almost at a standstill, `β` comes from an almost zero speed. If `|β| > 1,5` while the nose follows the track within 1.5 rad, nothing gets out of mode 0: no detection of being stuck in this mode, and brake at 1. To be watched; if needed, leave for mode 2 when `v < 0,2`.
- **Switch 3 → 6**: never reached in practice (§3.4).
- **Default of `Composure`** without the key in the talent: the field is not written (probably 0). The port takes 0.
- **Widths.** The widths used are derived from `wp_width` and `wp_dwidth`, but the loading stores them elsewhere. One place seems to use the 3rd component of `wp_width`. The exact correspondence between `W₋, W₊, D₋, D₊` and the components of the AIW keys remains to be confirmed.
- **Flags of an allowed side** for the retirement, and **waypoints without a mark** (infinite deadline): values set by the AIW or by other blocks, at 1 and allowed by default according to the constructor.
- **`Spin Recovery`** (aid of the player): no link found with this block. Hypothesis: the aid puts the player's car under AI control. The AI loop does have a human → AI transition: line 8, current latitude kept as an offset, which falls back by 0.02 per tick. Not checked.
- **`v_ref` and expected speed**: they serve to decide "slow" and "healthy", but they are defined in the speed block.

---

## Appendix: functions of the list that are not mistakes

- `sub_4251E0`: only writes the AI state.
- `sub_4251F0`: gap behind a given car (overtaking block). The aggression `A` enters it three times: the closing term `−25·(1,35 − A)·v_rel / k`, the threshold `v + A` compared with the gap, and the increment `5·Δt·A` of a timer per opponent. In the same record per opponent, a counter decreases every 5 s (`sub_42B5B0`): × 0.9 above 8, − 0.2 between 4 and 8, − 0.1 below.
- `sub_423890`: request for a line change (blend weight, blend speed). The next change is forbidden for `10,5 − 6,5·A` s, or for the imposed duration if one is passed.
- `sub_425AC0` and `sub_421460`: constructor and destructor of the AI object. They touch `0x58C8` because it is a string.
- `sub_425CC0`: following of the current waypoint, computation of `ℓ`, of the "on the track" flag (§3.2), of `v/v_ref` and of `t_ok`, and first obstacle warnings.


**Complement of 16 November 2026** (`spec_ia_suspension.md` §7): §3.7: in a race, the retirement (state 5) does not change the status of the record; the car stays stopped off the track, still in the race, until the deadline of `Vehicle Removal`, which posts the retirement event and parks it. A stuck gearbox makes the car request the pit at the 5 s checks (state 1, lap + 2 < laps) and finish the race at the stall (`sub_4278F0`, `sub_422C60`).

## 8. Complement of 19 November 2026: the "on the track" flag before each obstacle mark [H]

Copy `p2_3` (outputs `ep02.txt` to `ep06.txt`: callers of `sub_4325A0` and of `sub_4237E0`, `sub_425CC0`, `sub_4296F0`, `sub_429A30`, `sub_42B5B0`, `sub_42D260`, their disassembly). High certainty (tests read instruction by instruction).

- **The flag** (`0x5978`, a byte of the AI object) is written in one place only: the waypoint step (`sub_425CC0`, 0x42686B / 0x426876), in the block that runs only at a new waypoint or when the range flag (`0x3F00`) is set: true if the car's latitude at its current waypoint (`0x5744`, counted from the line point) is strictly between `−(wl' + 2,5)` and `wr' + 2,5` (`+0x90`, `+0x94` of the waypoint: the road ± 1 m counted from the axis). The latitude `0x5744` is written in the same block. Between two waypoints, both keep their value.
- **Marks of the end of the waypoint step** (after the computation of `g`, 0x426C16): if the line is 4 or 0, nothing; if the flag is false, nothing: neither the lane's braking mark (waypoint on branch 1, 0x426C29, full width, 0x426C75), nor the mark of the slow ordinary car. The latter also requires a current waypoint on **branch 0** (0x426CE0), then `t − t_ok > 1 s` or `|ψ − waypoint heading| > 0,7 rad`, then expected speed `0x5AAC − 5 > v` (`0x57C4`), and marks the next waypoint (`sub_4237E0(0)`, 0x426D64).
- **Human car** (type 0, higher up in `sub_425CC0`): its mark (`sub_4237E0(1)`, 0x426112) also requires the flag, the waypoint on branch 0, `t − t_ok > 3 s` or heading > 0.7, and the expected speed above the projected speed.
- **Recovery and retirement**: modes 0 and 1 (`sub_429A30`), 3 (`sub_42D260`, 0x42D430), 2 and 4 (`sub_4296F0`), retirement (`sub_42B5B0`): each mark requires the flag, then a speed projected on the waypoint's direction (at least `flt_74B4F4`) below the expected speed. Only the mark "until it is healthy again" (`+0x3EC4` set in the modes 2 and 4, `sub_42D260` at the end) does not depend on it.
- **Consequence**: a slow or stopped car beyond the road edge + 1 m (grass, wall, pit lane running along the track with a waypoint still on the main path) marks nothing; the cars on the track see it only through the pack.
- **Port** (rfvita, 19 November 2026): `ai.c` `on_track_at` (road ± 1 m at the current waypoint), `warn_behind` (ordinary mark: flag and branch 0; recovery and retirement: flag instead of the road edge itself), `lane_brake_mark` (flag instead of the widths + 2.5 m), mark of the human player (flag). Not taken up: the rate (the port evaluates the flag and `0x5744` at every tick) and the projected speed of the recovery modes.

## 9. Complement of 19 November 2026 (evening): where and when the obstacle mark is put [H]

Copy `p2_3` (`w02.txt`: disassembly of `sub_4237E0`, `sub_4325A0`; `w10.txt`: `sub_425CC0` at 0x426C00-0x426C9A; `ep05.txt`).
- **A car's mark** (`sub_4237E0(0)`): latitude of the **CG** (+0x2898) at the current waypoint W₀, from its line point E along its perpendicular, ± the half-width max(+0x3ECC ; +0x3ED0); put on the **previous waypoint of W₀** (+0x194: the waypoint the car has just passed, behind its nose), and not on the next one as §3.6 wrote (which `spec_formation_stop` had already noted). The human car (`sub_4237E0(1)`): two waypoints before its timing waypoint (0x3354).
- **When**: the lane's braking mark (on W₀ itself, full width) and that of the slow ordinary car are put by the step (`sub_425CC0`, for all the cars before all the ticks); those of the recovery, of the retirement and of the return to health by the car's tick (`sub_42D260`, `sub_4296F0`, `sub_429A30`, `sub_42B5B0`), before the passes of the physics.
- **The "on the track" flag** that these marks and the reverse mode (`sub_429A30`) test is that of the step (0x5978), with the latitude 0x5744 (§8).
- Port (rfvita, 19 November 2026, evening): `ai.c` `step_lat`, `step_marks` (step of each car before the controllers), `warn_behind` (step and not tick), `post_mark` (previous of W₀, CG), `lane_brake_mark` and the reverse at the step's flag.

## 10. Complement of 20 November 2026: the detection and the recovery run in the pit lane [H]

- `sub_4318C0` sends every state above 4 to the driving path; when the state machine (`sub_42C020`) drives the car, the tick runs `sub_42D260`, which runs `sub_429800` (slide counter and stuck sample, line mode 3 or 5 and above) and the recovery modes 0 to 4 (`sub_429A30`, `sub_4296F0`) whatever the state: in the pit lane (9), out of the garage (11), out of the stall (10, 19), as on the track. Nothing in `sub_429800` tests the branch. The states 0 to 4 (`sub_430FC0`) and the waiting states 12 and 13 (`sub_42C020` does not drive) run none of it.
- The stuck sample's deadline is put at t + 4 s by the arrival at the stall or in the garage (`sub_427AC0`), the sample itself being kept.
- Port before (since 10 November 2026): the slide counter alone in the lane, no recovery outside the track: a car pinned against the lane's wall at the way out of its garage stayed there (Brianza_JR practice, 60 min: up to the end of the session).
- Port (rfvita, 20 November 2026): `ai.c` `recover_step` runs for the track and the lane (`ST_TRACK`, `ST_PIT`).
