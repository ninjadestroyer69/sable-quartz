# Clean-room specification — Path and steering of the AI (rFactor 1)

Source: `rFactor.exe` 1.255, private copy of the IDA database. The decompilation was read for the **behaviour** only. The `sub_XXXXXX` and the offsets `0xNNNN` (AI object, waypoint) are **landmarks**, not things to reproduce.
Related notes: `spec_peloton.md` (traffic bounds, σ, timers), `spec_erreurs.md` (window 0, recovery), `spec_garage.md` (states 10, 11, 19, imposed latitude), `spec_ai_physics.md` (immediate steering L·c).

**Summary.** The PC's steering is, in both branches, the **angle between the nose's axis and the aimed point**, divided by the steering lock. The "arc tangent" branch of branch 0 is only another way of computing this same angle: it measures, on the perpendicular of the aimed waypoint, the gap between the aimed latitude and **the place where the nose's line crosses this perpendicular**. The port puts the latitude of the car itself there. Its steering therefore no longer depends on the heading: it is an oscillator without damping, hence the zigzag that grows until the car leaves the track. Two other differences make it worse: (1) the port's aiming distance makes a sawtooth of two segments at every waypoint, because the segment fraction is taken the wrong way round; (2) the port's aimed latitude is an absolute latitude, limited to 0.025 m per step. It lags behind the ideal path. The PC follows the line **instantly at the aimed waypoint** and limits only the **offset** from it.

---

## 0. Vocabulary

- **Tick**: exactly 1/40 s (`0x583C` = 0.025, set at the creation). The simulation loop runs at 360 Hz. One time in 9, it first does the **waypoint step** (`sub_425CC0`) for all the cars, the player included, then the **AI tick** (`sub_4318C0`) for all the cars, in the order of their index. The AI physics comes next.
- **Line point** `E` of a waypoint (`+0xE0`): `wp_pos + wp_perp · λp`, with `λp = s·path_dry + (1 − s)·path_wet`. `wp_path` = (dry, wet) and `s` = 1 − mean of the two track wetnesses. In dry weather, `E` is the point of the dry path.
- **Latitude**: abscissa along `wp_perp`, **counted from `E`** in all the AI code. The dry line (mode 8) therefore has the latitude 0. The port counts from `wp_pos`: `path_dry` must be added to the values below to go into its frame. `wp_perp = (dir_z, 0, −dir_x)` (checked on Barcelona_GP). The latitude + is therefore **to the left** of the direction of travel.
- **Heading** `h = (−sin ψ, sin θ, −cos ψ)`, ψ = yaw, θ = pitch (`0x5854..0x585C`).
  - *Addendum (21 November 2026) [H]*: the waypoint step `sub_425CC0` builds h from the angles the AI's body extracts from its matrix after each pass (`sub_593310`): θ = −asin of the nose's height (matrix element 5), ψ = the angle of the nose's horizontal part (elements 2 and 8). The horizontal part (−sin ψ, −cos ψ) is a unit vector whatever the pitch: h is not the nose normalised in 3D. In the arc cosine branch (§3.7) the cosine then reaches 1 when the nose points at T; with a 3D nose it never does, and the angle never falls under |θ| (the port's error until that date: the steering flipping by ±θ/L from tick to tick on a straight).
- **Current waypoint** `W₀` (`0x5684`): the first waypoint ahead of the car. **Slots** `W₀..W₁₉`: `W₀` and the 19 following ones, following `wp_ptrs` (next), or the branch link when the chosen branch (`0x5984`) is that of the link.
- Quantities per waypoint, computed at loading (`sub_4327A0`, `sub_431EB0`, `sub_431F50`):
  - `len` (`+0x7C`) = ‖E_next − E‖ in 3D; `dir` (`+0xF0`) = unit vector from E towards E_next (direction of the path);
  - `dir_int` (`+0xFC`) = unit vector between the points of the inner line;
  - `vect` (`+0x20`) = wp_pos_next − wp_pos, **raw**, on the centre axis;
  - road widths `wl' = wp_width[0] − 1,5 + λp` and `wr' = wp_width[1] − 1,5 − λp` (`+0x90`/`+0x94`), counted from E;
  - "far" widths `fl' = wp_width[2] − 1,5 + λp` and `fr' = wp_width[3] − 1,5 − λp` (`+0xB0`/`+0xB4`). The comments of the AIWs say: "road left, road right, far left, far right";
  - chord angles `θ_k` (`+0x148..+0x158`, k = 2 to 6): horizontal angle between `dir` and the chord E → E of the k-th next waypoint, floor 0.02411 rad. **θ₆** (`+0x158`) serves the reachable range (§3.5).

---

## 1. Triggering

| Stage | When | Landmark |
|---|---|---|
| Waypoint step | every tick, all the cars, **before** all the AI ticks | `sub_425CC0` |
| Aim slot, line latitude and line fade | every tick, in the state machine, for every state that reaches the common end (6 race, 8, 9, 10, 11, 17, 19, 21, 22, 24, 25…) | `sub_42C020` |
| Bounds | every tick, after the line and the speed | `sub_427F30` |
| Pack | every tick, tightens the bounds | `sub_430A90` |
| Lateral | every tick | `sub_421FF0` |
| Steering | every tick, just after the lateral | `sub_421A30` |
| Output to the car | end of the tick: `car steering (0x293C) = 0x575C`, **without smoothing** | `sub_4318C0` |

Order in the AI tick (`sub_4318C0`): resets, human → AI transition (§3.9), 5 s timers, caps A = 500 and B = 999,999, state machine (including slot and line), mistakes, neighbours, line and speed, bounds, pack, lateral, steering, pedals, gearbox, recovery, smoothing of the pedals (3, 2, 1)/6. The steering does not enter this smoothing: the history `0x577C` is written but never read back.

---

## 2. Inputs

| Source | Key | Role |
|---|---|---|
| AIW | `wp_pos`, `wp_perp`, `wp_normal`, `wp_ptrs`, `wp_branchID` | geometry, chaining, branch |
| AIW | `wp_path=(dry, wet)` | line point E |
| AIW | `wp_width=(road l, road r, far l, far r)` | `wl'`, `wr'`, `fl'`, `fr'` |
| AIW | `wp_multipathlat`, `wp_lockedLats`, `LaneSpacing` (4.5 by default) | lines 7 and 9 (§3.3) |
| AIW | `drivinglines` | at 1, only line 8 is accepted (`spec_peloton.md` 4.12) |
| HDV | `AIAimSpeedsPerWP` (8 values) | thresholds of the slot (`0x57F4..0x5810`, via `sub_4244E0`) |
| HDV | `SteerLockRange` (maximum) | steering lock `L` (`0x5894`) |
| Talent | `Aggression` a | hold of a line change (10.5 − 6.5·a s) |
| Session | qualifying (type 5) | no weave |
| Car state | P, speed, ψ, θ, AI state, line mode | — |

---

## 3. Behaviour, in the order of a tick

### 3.1 Waypoint step (`sub_425CC0`, before the AI tick)

1. **Reacquisition**: if the horizontal distance² between the car and `E(W₀)` exceeds **3200** (56.6 m), or if there is no `W₀`, then `W₀` becomes the nearest waypoint (3D distance to E) **on the current branch**, then its next one if the car has already passed it (`(E − P)·dir < 0` in x, z). The "new waypoint" flag is set.
2. **Passing**: if `(wp_pos_raw(W₀) − P)·vect(W₀) < 0` (x, z), the car has passed `W₀` and the flag is set. This test uses the raw centre axis, not the line. During the green, each passing removes `len(W₀)` from the 100 m budget of the start lane (`0x5904`, floor 0).
3. If the flag is set:
   - **New W₀**: it starts from the old W₁. It goes back from waypoint to waypoint as long as the 3D distance to E decreases, then goes forward as long as it decreases (on the branch of W₁). If the car is already ahead of this point, its next one is taken. If the result is the old W₀, a **step is forced** (next, or link of the chosen branch). So this step can skip several waypoints. On failure, the global nearest of the branch is taken.
   - **Memory of the passing**: the point `Q` (`0x5860`) is kept, projection of the car on the line `E + perp·t` of the **old** W₀ (the one just passed), and the length `ℓ_p = len(old W₀)` (`0x5870`).
   - The slots W₁..W₁₉ are rebuilt.
   - Provisional road bounds on W₀..W_{2n} (n = slot of the previous tick): `0x5714 = min wr'`, `0x5718 = max(−wl')`, `R_max = min fr'`, `R_min = max(−fl')`. With a side timer active, the side concerned is brought in by 3.5 m. `R_min`/`R_max` are recomputed at every tick in §3.4; `0x5714`/`0x5718` only here.
   - Reference speed `r = v / min(waypoint speed (+0x108) × pace, 70)` (`0x57CC`). Precision of 16 November 2026 (evening, `spec_ai_physics.md` §13): +0x108 is the radius of the third pass (`sub_432BC0`); the "waypoint speed" is `sub_59A3B0(radius, 1)`, the car's table speed at this radius.
   - **Reachable range**: §3.5.
4. **Latitude of the car** `λ_v` (`0x5744`) = `(P − E)·(dir_z, −dir_x)`, taken on the current waypoint **at the start** of the step.
5. **On the track** (`0x5978`): `−(wl' + 2,5) < λ_v < wr' + 2,5`, with the widths of the new W₀. Referred to the centre axis: **1.0 m beyond the AIW road edge**, not 2.5 m.
6. **Distance travelled since the last waypoint** `g` (`0x586C`) = ‖P − Q‖, recomputed at every tick.

### 3.2 Aim slot (`sub_42C020`, common part)

- `v` = norm of the speed; in state 25, `0,5·v`.
- `n` = number of thresholds `AIAimSpeedsPerWP[k]` ≤ v, stopping at the first threshold > v (0 to 8).
- `b` = position in the band: `v / max(A[0] ; 1)` if n = 0, otherwise `(v − A[n−1]) / max(A[n] − A[n−1] ; 1)`. For n = 8, `A[8]` is 0 and the divisor is 1.
- **`f = g/ℓ_p + b`**, capped at 2. If f > 1: slot `n + 1` and fraction `f − 1`. Otherwise slot `n` and fraction `f`.
- Consequence: the aiming lead, measured from the car along the waypoints, is **(n + 1 + b) segments**. It is **continuous**: it does not depend on the car's position in the segment.

### 3.3 Line latitude `λ_L` (`0x573C`), at the **aimed** waypoint `W_c`

Latitude of a mode m on a waypoint (`sub_422EA0`, default waypoint `W_c`):

| Mode | Latitude (from E) |
|---|---|
| 8 | 0 |
| 7 | inner `I`: `multipathlat[0]` if `lockedLats` has bit 1; otherwise `max(−wl' ; (S ≥ wr' ? wr' − S : 0))` |
| 9 | outer: `multipathlat[1]` if bit 2; otherwise `min(I + S ; wr')` |
| 6 / 10 / 11 / 5 / 12 | I − 3.5 / outer + 3.5 / −3.5 / I − 6.5 / I + 1.75 |
| 0, 1 | recovery: nearest edge, `((fr' − 1,5) + wr')/2` or `−((fl' − 1,5) + wl')/2` (see `spec_erreurs.md`) |
| 2, 3, 4 | 0 |

`S` = `LaneSpacing`. The mode offset `δ_m` is then added: start lane (`0x5938`) or stored offset of a fade.
Outside qualifying, the **weave** `A_w·sin(t/P_w)·ρ` is added, then the result is bounded to `[−wl' ; wr']` of the waypoint considered. A_w is from 0.10 to 0.99 m, P_w from 2 to 9 s, and ρ rises by 0.025 per tick up to 1.

- **Without a fade** (weight `w` = 0): `λ_L` = latitude(mode, δ_m) **at the aimed waypoint**.
- **Fade** (`w` > 0, after a line request `sub_423890`):
  - at every tick, `w ← max(0 ; w − rate)`;
  - `λ_L = (1 − w)·lat(new) + w·lat(old, δ_old)`;
  - **monotone guard**: let `e = |λ_L − lat(new)|` and `e_min` the smallest gap already reached (100 at the request). If `e > e_min` and the two lines differ by at least 0.1 m, `w` is recomputed so that `e = e_min`, otherwise `w = 0`. The blended line never moves away from the new line.
  - If the "blocked" flag (`0x5734`) is set outside the pit lane: 2 s are waited, then the fade is reversed (old and new line swapped, w ← 1 − w).
  - At the start of the fade, `δ_old` is chosen so that `λ_L` **starts exactly from the current aimed latitude** (or from the blended line, or from the car, depending on the progress of a previous fade): no jump.
  - Rate per tick: 0.005 (5 s), 0.0075 (3.3 s), 0.0005 (50 s).
- **Decay of the start lane**: once the 100 m budget is used up, `δ_m` comes closer to 0 by **0.02 m per tick** (`sub_4318C0`, before everything else).
- Mode 8, branch 0, and only if a track learning table exists for the car (.ini file, absent in the normal game): `λ_L` receives the learnt offset of the aimed waypoint. **Ignore** in the normal game.

### 3.4 Bounds of the tick (`sub_427F30`)

1. Bounds held for the pack: `λ_max^prev = λ_max + 0,1` and `λ_min^prev = λ_min − 0,1`.
2. **Starting values**: `λ_max = R⁺ + 2` and `λ_min = R⁻ − 2`, where R± is the **reachable range** (§3.5). It is not "the edge ± 2 m" (correction of `spec_peloton.md` 3.3).
3. Except in the states 22, 17, 21 and 25:
   - `d₀` = longitudinal position of the car relative to `wp_pos(W₀)` along `dir`, bounded to ±25 m;
   - `v_l` = max(speed projected on `dir`; 10);
   - near window `0,5·v_l + 10` and far window `1,5·v_l + 20`;
   - at most `K = min(2n + 5 ; 20)` waypoints.
   - It starts from W₂ and from the line λ₂ (latitude of the mode at W₂, without offset):
     - `a⁺ = fr' − λ₂` and `a⁻ = −fl' − λ₂`;
     - `b⁺ = wr' − λ₂` and `b⁻ = −wl' − λ₂`.
   - Cumulated distance `s = len(W₀) + d₀`. As long as `s` stays in the near window, each Wᵢ tightens a± and b± (minimum of the "+", maximum of the "−", always relative to its own line λᵢ), then `s += len(Wᵢ)`. Then, up to the far window, only b± are tightened.
   - `b⁻ ← min(b⁻ ; 0)` and `b⁺ ← max(b⁺ ; 0)`: the road band always contains the line.
   - It is recentred on the line of the aimed waypoint λ_c: `R_min = a⁻ + λ_c`, `R_max = a⁺ + λ_c`, `B⁻ = b⁻ + λ_c` (`0x5724`), `B⁺ = b⁺ + λ_c` (`0x5728`).
   - If the aimed waypoint is on the same branch as W₀, then `λ_min ← max(λ_min ; R_min)` and `λ_max ← min(λ_max ; R_max)`, with the mutual stop rules of `spec_peloton.md` 3.4.
   - State 22: `λ_max ≤ I + 0,5`.
   - **Without an active obstacle mark**: in mode ≥ 2, with (damage state ≠ 2 or tank empty), a condition read as it is, and the car less than 2 m beyond the road edge on its side (`λ_v < 0` and `λ_v + 2 > 0x5718`, or `λ_v > 0` and `λ_v − 2 < 0x5714`), once a delay has passed (`0x5AB4`): `λ_min ← max(λ_min ; B⁻)` and `λ_max ← min(λ_max ; B⁺)`.
   - **With an obstacle mark** (`spec_erreurs.md` §3.6): the bound of one side is moved to 3 m from the marked interval, choosing the side with the smallest displacement. This path is not detailed here.
4. The pack then tightens (`spec_peloton.md`). If the bounds cross: `t_v ± 2` (§3.5).

### 3.5 Reachable range (in the waypoint step)

Recomputed at every new waypoint, and as soon as the flag `0x3F00` is set. This flag is set when the aimed latitude leaves [R⁻; R⁺] (§3.6, end), by the oversteer reaction of the pedal and by the recovery.

- `k = min(θ₆(W₀) / max(r ; 0,1) ; 1,3)`; half-angle `1,2·k`.
- **R⁺** (`0x570C`) and **R⁻** (`0x5710`) are the latitudes where the rays leaving P at the headings `ψ + 1,2k` and `ψ − 1,2k` cross the line `E(W_c) + t·p̂`, with p̂ = horizontal normalised `wp_perp` of the aimed waypoint. With the game's conventions (heading (−sin, −cos), perp = (dir_z, 0, −dir_x)), ψ + 1.2k does give the highest latitude.
- `t_v` (`0x5730`) = latitude where the **line of the velocity** crosses this same perpendicular:
  - if W_c is on branch 0, on the track, and `n_v·perp > 0,1` (with `n_v = normal(W₀) × velocity`): `t_v = ((P − E_c)·n_v)/(n_v·perp)`;
  - otherwise, plane intersection with the slope of the velocity, or that of the heading below 1 m/s; 0 if the velocity in x is zero.
- If `R⁻ ≤ t_v − 2`, then `R⁺ ← max(R⁺ ; t_v + 2)`. Otherwise `R⁻ ← t_v − 2`. The flag is lowered.
- Orders of magnitude, with r ≈ 1:
  - on a straight, θ₆ = 0.0241, so ±0.029 rad. At 30 m of aim, the band is ±0.9 m around the nose's line, plus 2 m of margin;
  - in a turn where θ₆ = 0.25, the band is ±0.3 rad.

### 3.6 Aimed latitude `λ_A` (`0x56F8`, `sub_421FF0`)

Notation: `o₁` = offset `0x3EA0` (main memory), `o₂` = internal offset `0x3EA4`, and `n_c` = final slot (§3.2).

1. `λ_A ← λ_L`. In state 5 (retirement), it stops there.
2. Bounded target `λ* = clamp(λ_L ; λ_min ; λ_max)`, hence the offset objective `o* = λ* − λ_L`.
3. Base step: up (towards +) 0.025 and down 0.025 per tick.
   - σ = +1 (overtaking on the high side): up **0.07**.
   - σ = −1: down **0.07**.
   - Active obstacle mark: 0.09 in both directions.
   - No other factor. Neither traffic within 30 m, nor `AIBrakingStiffness`, nor a distinction of line 8 against 6/7/9/10.
4. In the pit lane (current branch 1): `o₂ = 0`.
5. **Off-road band** [v₋; v₊] = [R_min; R_max], tightened to [B⁻; B⁺] without an obstacle mark. If B⁺ < B⁻, both take their mean.
6. Return step `p = (n_c + 1)·0,03`. If `λ_L + o₁` (value of the previous tick) leaves the band by `x` m: `p ← max(p ; 0,05·max(1 ; x))`. Same test with `λ_L + o₂`, and in that case `o₂` is brought back by `0,05·max(1 ; x)` towards the inside.
7. **Side-by-side push**:
   - timer `T_bas` active and `λ_L + o₂ < λ_min`: up = `max(0,075·max(1 ; gap) ; p)` and `o₂ ← 0,25·(λ_min + o₂)`;
   - the same with `T_haut`, above `λ_max`, for down.
8. **Update of o₁**:
   - if `λ_L + o₁` (old) is below v₋: `o₁ ← o₁ + p`;
   - if it is above v₊: `o₁ ← o₁ − p`;
   - otherwise `o₁` moves towards `o*` by at most "up" upwards and "down" downwards.
   - Only **the offset** is rate-limited. The line `λ_L` is followed as it is.
9. `λ_A = λ_L + o₁`; if `λ_A < R_min`, `+0,1`; if `λ_A > R_max`, `−0,1`. It is a push of 0.1 m, not a bound.
10. States 25, 24 and 17: `λ_A` is bounded to [λ_min; λ_max]. Ported on 16 November 2026 (night) (`spec_ai_physics` §17).
11. **Imposed latitude** (`0x5740` ≠ 0, way out of the stall, approach): `λ_A` takes it. `o₁` is not touched.
12. **Mistake window 0**: `λ_A` receives +1.5 m if κ < −0.01 and −1.5 m if κ > 0.01. This shove is not stored in `o₁`.
13. If `λ_A ≥ R⁺` or `λ_A ≤ R⁻`, the flag `0x3F00` is set (range recomputed at the next tick). The "new waypoint" flag is lowered. `0x584C = (λ_A − λ_A^previous)/0,025`.

In free driving, without traffic: `o₁` = 0 and `λ_A` = dry line at the aimed waypoint (+ weave). So the PC never "catches up" with the line at 0.025 m per step.

### 3.7 Aimed point and steering (`sub_421A30`)

**Base point** `A = E(W_c) + φ·len(W_c)·d`, with φ the fraction (§3.2) and `d = dir` in mode 8 (`dir_int` otherwise). In mode 8, A therefore slides **on the path segment** E_c → E_{c+1}. The aimed point is `T = A + perp(W_c)·λ_A` (3D perp of W_c).

**Arc tangent branch.** It is taken if:
- W_c is on branch 0;
- the car is on the track (§3.1, point 5);
- `n·perp(W_c) > 0,1`, with **`n = u × h`**, u = `wp_normal` of the waypoint that precedes W₀ (≈ (0, 1, 0)) and h the heading. On flat ground, `n = (h_z, 0, −h_x) = (−cos ψ, 0, sin ψ)`. The condition says in substance that the nose follows the direction of the segment.

Computation:
- **`t = ((P − A)·n) / (n·perp)`**: latitude where **the nose's line** crosses the perpendicular of W_c;
- X = A + perp·t and `D = ‖X − P‖` (3D);
- `α = atan2(λ_A − t ; D)`;
- **steering = α / (0.98·L)**.

When the nose is perpendicular to perp, α is exactly the angle nose → T.

**Other branch** (other branches, pit lane, off the track, or nose sideways):
- `Δ = T − P` (x, z) and `cos α = (h_x Δ_x + h_z Δ_z)/‖Δ‖`;
- if cos α ≥ 1, steering = 0, without inversion;
- otherwise α = arccos, with α ← −α if `h_x Δ_z − h_z Δ_x > 0`;
- **steering = α / L**.

**Then**:
- modes 1 and 3 (reverse): the sign is inverted;
- bound to [−1; 1]; a non-numeric value gives 0;
- AI state 11 (straight line out of the box): 0;
- line mode 4 (recovery stop): 0, set by `sub_42D260`.

The sign is the same in both branches: a positive steering turns towards increasing latitudes. **No yaw anticipation, no yaw rate term, no filter, no steering rate limit.** The physics applies `L·steering` at the next pass.

### 3.8 What stabilises the path on the PC

1. **The heading is in the law**: steering ≈ angle nose → aimed point (pursuit). In kinematics, with a wheelbase Lw and an aim D, the lateral gap obeys ÿ + (v/Lw)·ẏ + (v²/(Lw·D))·y = 0, that is a damping **ζ = ½·√(D/Lw)**. AE86 (Lw ≈ 2.4 m), D = 14 m at 30 m/s: ζ ≈ 1.2, no oscillation.
2. **Continuous aim**: lead of (n + 1 + b) segments, without a jump when a waypoint is passed.
3. **Aimed point on the path**: line read at the aimed waypoint, interpolated along the line, without delay.
4. **Offsets with a limited step** (0.025 m per tick, that is 1 m/s; 0.07; 0.09): only the gaps due to the traffic, the bounds and the mistakes are smoothed.
5. **Reachable range**: the target is brought back, at 1 m/s, towards ±(1.2k rad + 2 m) around the line of the nose and of the velocity. A car far from the line does not ask for a sudden turn.
6. **Monotone line fade** and start of the fade on the current aimed latitude: no jump of the target.
7. **Rounding 0.98**: 2 % more steering on the arc tangent branch only.
8. Fixed step of 1/40 s: all the steps per tick are calibrated for 40 Hz.

### 3.8 bis The car's point P (`sub_595520`) (addition of 19 November 2026) [H]

The P of §3.1 to §3.7 is **neither the CG nor the origin of the model**: it is the **reference point R** of the physics object, that of the placement (`spec_placement.md` §3.3), put into the world by `sub_595520` (physics object at +4 of the controller): `P = CG + M·(0 ; R_y ; z_min)`, M the matrix of the body (+0x2874), CG the point of the object (+0x2898), R_y the mean, over the two front wheels, of the height of the wheel centre less the loaded radius (the level of the front supports), z_min the smallest z coordinate of the car's box, taken as it is in the model's frame (the front tip: nose, front wing). The point is therefore **at the car's nose, at ground level**, on the CG's axis.

Readers of this point in the controller (read again):
- the waypoint step `sub_425CC0`, from one end to the other: distance² 3200 of the reacquisition and nearest waypoint (`sub_41B170`), passing test, search for the new W₀ (`sub_41B2B0`), memory of the passing Q (projection of P), latitude of the car λ_v (0x5744), "on the track" flag, rays of the reachable range and line of the velocity t_v (through P), distance g = ‖P − Q‖ (0x586C) that the slot (§3.2) and the braking walk (`spec_speed` §3.3: the length of the first segment less g) read;
- the steering `sub_421A30`: t (nose's line from P), D = ‖X − P‖, and the arc cosine branch (T − P);
- the garage and stall tests (`sub_4245B0`, `sub_424630`, `sub_42D560`, `sub_427C50`), already described by `spec_placement.md` §3.8;
- in `sub_429D50`, two paths of the pits (distance to the stall, 0x597C), not the ordinary walk.

Read the **CG** itself instead (+0x2898 of the object, read directly): the longitudinal position d₀ of the bounds of the tick (`sub_427F30` at 0x427FCA: (CG − wp_pos(W₀))·dir, **in 3D**, bounded to ±25 m), the pack (`sub_430A90`), the obstacle marks (`sub_4237E0`), and `sub_4210F0`, `sub_4212B0`, `sub_422720`, `sub_423C40`, `sub_4292C0`, `sub_429800`, `sub_42D9D0`.

**Proof in the game's recording** (Montreal, BMW `NH07` under the AI, `rfvita_telem_024.csv`, laps 2 and 4 to 12; the steering of §3.1 to §3.7 recomputed at every line from the recorded position of the CG, P taken c metres ahead of the CG along the car's axis): the RMS gap between the recorded steering and the recomputed steering at the hairpin is 0.168 with P = CG, 0.121 at 0.6 m ahead, 0.072 at 1.2 m, **0.026 at 1.95 m**, 0.029 at 2.1 m, 0.051 at 2.4 m; same minimum at the other turns (1-2: 0.078 → 0.015; 6-7: 0.060 → 0.015; 8-9: 0.032 → 0.020; chicane: 0.049 → 0.018); on a straight nothing changes (0.015). The BMW's nose is about 2 m ahead of its CG.

Effect: at equal speed and slot, the aimed point is farther (passing of the waypoints, Q and g counted from the nose), and the nose's line and the distance D start from the nose. At the slow turns, below the first threshold of `AIAimSpeedsPerWP`, the car steers earlier: it is the "aimed point about 2.5 m farther" measured on 19 November 2026.

**At the stall** ([H], `sub_429D50`, `spec_garage` §3.6): within ½ K of the stall, the walk sets the slot back to 0 (0x581C) after that of the tick: the car aims at the current waypoint (the slot's fraction kept) at the stall's latitude, from its nose.

**Rate** (same function, [H]): λ_v, the "on the track" flag and the reachable range are recomputed only at a **new waypoint** or when the range flag 0x3F00 is set; otherwise the step only redoes g. λ_v is taken on the W₀ of the start of the step (the one just passed when the "new waypoint" flag is set), the widths of the flag on the new W₀. The range is computed only for a car of type 1 (+0x1FB4 of the vehicle); for another, the step stops after the "on the track" flag.

### 3.9 Human → AI transition (`sub_4318C0`)

At the tick where the car goes under AI control:
- `o₁ = t_v − lat(mode)`, kept only if `|λ_v − o₁| ≤ |λ_v|`, otherwise 0;
- request of line 8, rate 0.005, forced, default hold;
- imposed latitude reset to 0.

---

## 4. Comparison with `game/ai.c`

Line numbers taken on 10 November 2026 (file of 3,499 lines). The function names are authoritative.

| Line(s) ai.c | PC | Port | Exact correction |
|---|---|---|---|
| **2041–2050** (`aim_steer`, arc tangent) | `t = ((P − A)·n)/(n·perp)`, n = u × h: latitude of **the nose's line** on the aimed perpendicular; D = ‖A + perp·t − P‖ | `t = (P − A)·perp`: latitude of **the car itself**. The law no longer depends on the heading: ÿ + (v²/(Lw·D))·y = 0, **ζ = 0**, sustained oscillation, then diverging with the tyre's lag | Take `n = (fz, 0, −fx)` (fx, fz = `heading_fwd`, or normal × heading), `den = n·(px, py, pz)` of the aimed waypoint, `t = ((P − A)·n)/den`, `X = A + perp·t`, `D = ‖X − P‖`, `α = atan2(λ_A − t, D)`, steering = α/(0.98·L). **Main cause of the zigzag** |
| 2038–2040 | condition `(u × h)·wp_perp(W_c) > 0,1` | `heading·segment > 0,1` | Equivalent; replace by `den > 0,1` (same quantity as above) |
| **1962** | `g / ℓ_p`: distance travelled **since the passed waypoint**, divided by the length of this segment | `plane_gap(P, W₀)/len`: distance **remaining** to the waypoint ahead. The aiming lead goes from (n + b) to (n + b + 2) segments and jumps by **+2 segments at every passing** | At the passing of a waypoint (in `advance`/`catch_up`), store Q = projection of P on the line `E + perp·t` of the **passed** waypoint and ℓ_p = its length. Then `geo = ‖P − Q‖/ℓ_p`. **Second cause** (gain and aimed heading in a sawtooth, about 4 Hz) |
| **1882, 1892** | `λ_L` = latitude of the mode **at the aimed waypoint** W_c | `want = line_lat(W₀)`: line at the **current** waypoint | Compute the slot first, then read the line on W_c |
| **1935–1938** | only the **offset** o₁ is limited (0.025/0.07/0.09 m per tick); `λ_A = λ_L + o₁` follows the line without delay | `b->lat` **absolute**, limited to 0.025 m per call: the aimed latitude lags (1.5 m/s at most against several m/s for the line at a turn's entry) | `b->lat` becomes o₁ (relative to the line, 0 at the start), moves towards `clamp(λ_L, λ_min, λ_max) − λ_L`. Aimed latitude = `λ_L + o₁`. **Third cause** (shifted path, wide exits) |
| 1884–1886, 1892 | no `slowwhenpushed` in the lateral | `goal = dry + (want − dry)·slow` | Remove `slow` here (it belongs to the speed planner) |
| 1887–1891 | o₁ = 0 at the start (except the human → AI transition, §3.9) | `b->lat = car_lat` (track) or `dry` (pits) | o₁ = 0; keeping `dry` for the pits comes to the same |
| 1914 | 0.025 for all the lines | 0.07 for 6/7/9/10 | 0.025 everywhere; 0.07 only towards σ; 0.09 with an obstacle mark |
| 1917 | up and down separate | one symmetric step | Two steps (up, down) |
| 1918–1919 | test on `λ_L + o₂`, `0,075·max(1 ; gap)` at least equal to the return step, in the direction of the push; `o₂ ← 0,25·(bound + o₂)` | test on `b->lat`, without the floor 1, symmetric | According to §3.6, point 7 (traffic only) |
| **1920–1921** | nothing | ×0.6 if a car is within 30 m; ×`AIBrakingStiffness[0]` | **Remove** both factors |
| 1922–1934 | band [B⁻; B⁺] ∩ [R_min; R_max] over the aiming window; step `(n_c + 1)·0,03`, with n_c = **final slot**; o₁ pushed by ±p **whatever the target** | edge ±(width − 1.5) at the current waypoint; `slot` = number of thresholds (not the final slot); moves towards `goal` | n_c = final slot; test `λ_L + o₁` (old); push o₁ by ±p; band of §3.4 (at the least, keep the road band of the aimed waypoint) |
| 1898–1908 | bound after the weave to [−wl'; wr'] of the **aimed waypoint** | same bound at the current waypoint | Use the aimed waypoint |
| 1939–1940 | recovery: `λ_L` = latitude of the mode 0 to 4 (§3.3); imposed: replaces `λ_A` only | `b->lat = rec_lat` / `force_lat`, **stored** | `rec_lat` becomes `λ_L`; `force_lat` replaces the aimed latitude of this tick without touching o₁ |
| — | `λ_A ± 0,1` against [R_min; R_max]; bound in the states 17/24/25; range flag | absent | Add (§3.6, points 9, 10 and 13) |
| 1980–1984 | mode 8: A = E_c + φ·(E_{c+1} − E_c), length = ‖E_{c+1} − E_c‖ (line) | step on the **centre axis** (`wp_center`), centre length | In mode 8: base `(x, y, z)` of the waypoint (line point) and step next `(x, y, z)` − `(x, y, z)`; `len` on the line. The addition `perp·(λ_A − dry_c)` stays |
| 1985–2006 | other modes: E_c + φ·len_line·dir_int | centre base + inner step × centre len | Comes to the same except the length: take the line's length |
| **2034–2037** (and 3328–3336) | on the track ⇔ **±(AIW edge + 1.0 m)**; λ_v taken on the waypoint of the start of the step, widths of the new W₀ | ±(width + 2.5) | `−(width_l + 1) < λ < width_r + 1` (and the 0.8 cap of the pedal) |
| 2052–2059 | arccos; cos ≥ 1 → 0 without inversion | identical | Conforms |
| 2062–2063 | bound ±1; non-numeric value → 0 | bound only | Add the test of a non-numeric value |
| 1963, `aim_slot` 1826–1850 | identical; v × 0.5 in state 25 | identical without state 25 | Add the half in state 25 |
| 1964–1978 | slots following the link of the chosen branch | `next` only | Follow the link towards the pits when the car has chosen the pits (`spec_garage.md`) |
| `advance` 1624–1653 | new W₀ = locally nearest from the old W₁, then a step if the car has passed it, at least one step; Q and ℓ_p stored | one step, or switch `pit_to` | Store Q and ℓ_p at every step (see line 1962); the rest can stay |
| `segment_dir`/`past_plane` 1660–1679 | passing test on the raw `wp_pos` and the raw `vect` (x, z) | point and direction of the **line** | Small difference; exact: `(wp_pos − P)·(wp_pos_next − wp_pos) < 0`, on the centre axis |
| `catch_up` 1683–1690, `reacquire` 1694–1711 | reacquisition beyond 3200 m² (horizontal, point E), nearest of the branch then next if passed | identical, multi-step | Conforms |
| `car_lat` 1713–1720 | `(P − E)·(dir_z, −dir_x)` from E | from wp_pos along perp | Conforms (frame shifted by `dry`) |
| `line_lat` 456–462 | 0/1 = recovery edge, 2–4 = line; 5, 11, 12 exist; inner/outer by default **relative to E** | 1 → inner, 2 → outer; 5/11/12 absent | No effect with `drivinglines` = 1 (line 8); to be corrected for the ovals |
| `track.c` `resolve_line` 1296–1320 | inner default = `max(−wl' ; S ≥ wr' ? wr' − S : 0)` **from E** | same formula **from wp_pos** | Compute in the frame of E then add `dry` (ovals only) |
| `traffic_step` 2546–2549 | start `λ_max = R⁺ + 2` and `λ_min = R⁻ − 2` (reachable range), then ∩ [R_min; R_max] and [B⁻; B⁺] | edge ± 2 m | Add the range (§3.5) and the bands (§3.4) |
| 3141–3152 | 100 m counted in lengths of waypoints passed during the green, then −0.02 **per tick of 1/40 s** | `speed·dt` then −0.02 **per call (60 Hz)** | Step of 40 Hz |
| 3265 | ρ += 0.025 per tick | ρ += dt | Conforms in value (1 s) |
| **race.c 1100, main.c 507–508, race.c 1103–1106** | controller at a **fixed 40 Hz** | `ai_update` at a fixed 60 Hz when driving, and at the **frame dt** (up to 0.1 s) when the player is in the garage | Accumulator in `ai_update`: one controller tick every 0.025 s, and N (or N + 1) physics passes of 1/(40N) per tick. The steps 0.025, 0.07, 0.02, the fade rates and the smoothing (3, 2, 1)/6 are all "per tick" |
| 2008–2011 | ±1.5 m on λ_A according to the sign of κ | `bend_ahead` | Sign to be validated (`spec_erreurs.md`) |
| 3280 | state 11 → 0 | `leaving` → 0 | Conforms |
| `choose_line` 1755–1801 | a single line → 8 | 8 | Conforms for a single line; with several lines, add the monotone fade (§3.3) instead of an instant change |

**Reading of the symptom.** At 30 m/s, with D ≈ 14 m (slot 1, band 0.8, segments of 5 m), the port steers according to the lateral gap alone. Natural angular frequency v/√(Lw·D) ≈ 5 rad/s (0.8 Hz) and no damping. The tyre's lag makes it negative, the amplitude grows, the car leaves the track. The aiming sawtooth (±1 segment around the PC value, jumping at every waypoint) excites the loop at about 4 Hz. The absolute latitude that lags shifts the target by several metres at a turn's entry.

---

## 5. Order of implementation

1. **Steering law, arc tangent branch**: t taken on the nose's line (n = u × h), D = ‖A + perp·t − P‖, ÷ 0.98·L. Test: straight line, car offset by 2 m and heading parallel. The PC converges without overshooting; the current port oscillates.
2. **Aiming fraction**: memory Q and ℓ_p at the passing, `geo = ‖P − Q‖/ℓ_p`. Plot the aiming lead: it must be continuous.
3. **Relative lateral**: λ_L at the aimed waypoint (line + start lane + weave, bounded at the aimed waypoint), o₁ limited, aimed latitude `λ_L + o₁`. Remove `slow`, ×0.6, ×stiff and 0.07 per line. Mode 8 interpolated on the line (base and step in line points, line length). Recovery and imposed latitude according to §3.6.
4. **Fixed tick of 40 Hz** in `ai_update`, in a race as in the garage.
5. **On the track ±(edge + 1 m)** for the arc tangent branch and the 0.8 cap.
6. **Reachable range** R± (θ₆, r, t_v, flag 0x3F00), starting bounds R± ± 2, bands R/B over the window (the port must keep `wp_width[2..3]`), return step and ±0.1.
7. **Monotone line fade**, human → AI transition, half speed in state 25, test of a non-numeric value.

---

## 6. Uncertainties

1. **u**: `wp_normal` of the waypoint **preceding** the current one (pointer `+0x194`, checked as "previous" by the chaining). With u = (0, 1, 0), the error is negligible outside relief.
2. **Direction of R⁺/R⁻**: the result depends on the conventions (heading (−sin, −cos), perp = (dir_z, 0, −dir_x), checked on Barcelona_GP). If the port had another sign of perp, take the max and the min of the two intersections.
3. **`+0x108`** (reference speed of the waypoint in r): read as the speed of the profile; the function called just before was not opened. θ₆ is the 5th of the chord angles (k = 6), according to the loop of `sub_4327A0`.
4. **`multipathlat`**: the AI code uses it from E. The file does not allow deciding whether it is referred to E or to wp_pos (Barcelona: outer = inner + 4.5 m in both cases).
5. **Defaults of `AIAimSpeedsPerWP`** (10, 35, 45, 60, 70, 1000, 1000, 1000 in the port): the copy to the AI is checked (`sub_4244E0`), not the default values of the HDV structure.
6. `g` is a 3D distance to a fixed point: a lateral movement after the passing increases it a little. Faithful to the binary.
7. `0x5AB4` (delay before the road bands, and refusal of a line in `sub_423890`): meaning not established; assumed passed in a normal race.
8. "Obstacle mark" path (`0x5AB8`/`0x5ABC`) in the bounds: the choice of the side (3 m, extension of 100 m) is read but not detailed.
9. **Correction for `spec_erreurs.md`**: the recovery target and the band `R` use the "far" widths of `wp_width` (3rd and 4th values), not `wp_dwidth`. The "on the track" margin is 1.0 m beyond the AIW edge (2.5 m beyond the edge − 1.5).
10. **Correction for `spec_peloton.md` 3.3**: the starting bounds of each tick are the reachable range ± 2 m, then the bands R and B, not "edge ± 2 m".
11. The decay of the start lane takes place only if the budget `0x5904` is ≤ 0. This budget goes down only in the green phase (phase 5).
