# Pack, 2nd reading: braking behind a car and overtaking (rFactor 1)

Clean-room note. It completes and corrects `spec_peloton.md` from a new reading of `rFactor.exe` (private copy of the database). It describes behaviours in prose and formulas. The `sub_xxxxxx`, the instruction addresses and the offsets `0xNNNN` (AI object, waypoint) are only landmarks.
Related notes: `spec_steer.md` (bounds, reachable range, lateral law), `spec_speed.md` (planner, pedals), `spec_tick.md` (order of the tick).

Conventions:
- `v` is the speed and `t` the clock. `dt` = 0.025 s.
- `a` is the aggression (`0x5898`). `L` is the length, `Wc` the width, `W = ½(Wc_me + Wc_o)`.
- **"Line" latitude**: any latitude of the AI code is counted from the line point `E` of the waypoint concerned (`spec_steer.md` §0). The port counts from the centre `wp_pos`. `ℓ = lat_port − dry(wp)` denotes the line latitude of a value of the port.

---

## 0. Exact answers

### 0.1 Brake scale x: it multiplies ALL the brake, without condition

Read in the assembly of `sub_426D90`, from 0x427713 to 0x4277A8, and checked by following the FPU stack:

1. The stack contains `1` and `min(H̃ ; 0)`. The value `H̃` comes from `0x56E4`.
2. `x = 0x3E78 − 0,1·min(H̃ ; 0)` is computed, then `x ← min(x ; 1)`. The result is **written back into `0x3E78`** (fst at 0x42773A and 0x42774D).
3. If `v > 20`: `0x579C ← x·0x579C` (fmul at 0x42776A, fstp at 0x427770).
4. If `15 < v ≤ 20`: `0x579C ← [w + x·(1 − w)]·0x579C`, with `w = 0,2·(20 − v)`.
5. Otherwise, nothing.

`0x579C` is the car's **single brake**, at the moment this scale applies:

- The planner pass (`sub_429D50`, call at 0x42B51B) set it first, from 0. It stores `0x3E78 = f₁` just after (0x42B524).
- Pass B (call at 0x427009, error `0x5848 − v`, band `2·dt`) only increased it.
- Pass A (call at 0x427057, error `0x590C − v`, band `max(dt ; 0,5 − 0,02·q)`) only increased it. `sub_4217B0` does `brake ← max(brake ; request)`.
- Then come `×0,5` during a braking-mistake window (0x427656), then the forcing of state 5 (0x4276D5). After that, nothing touches `0x579C` any more before the output smoothing of `sub_4318C0` (0x431C25–0x431C84: brake sent = max(smoothed; request)).

No test on A, B or `v − A` / `v − B` surrounds this multiplication. The path "grip management skipped" (0x42705C → 0x42763C) joins this block too.

**Conclusion**:

  final brake = x · max(brake_planner ; brake_B ; brake_A),  x = min(1 ; f₁ + 0.1·max(−H̃ ; 0))  (above 20 m/s)

The port (`ai_tick`, pedal block, "Brake scale above 15 to 20 m/s") is **conforming**. It must not be changed.

In a corner taken near the limit, `f₁ ≈ 0,1`. The PC therefore also brakes at 10–20 % of `B_max` behind a car, when the planner margin `H̃` is positive. The brake of 0.10–0.12 read in the journal is the original behaviour.

What avoids the collision on the PC is not the brake: it is **the moment when B goes down**, then the throttle cut by pass B as soon as `B < v`. Three gaps of the port delay this descent or replace it with an overtaking cap (§1.6):

1. The dynamic margin `μ` of the gap keeping is divided by the **deceleration available at the current point, on the grip ellipse** (`0x3E98`). In a corner, it is 2 to 5 times smaller than on a straight line. The port divides by the straight-line deceleration (`phys_pace(v, 0)`). Its safety distance is therefore 2 to 5 times too short in a corner.
2. The port decides to **overtake** in a corner where the PC follows: its free-distance table is not in the right frame (§2.2). During a decided overtaking, B is `v_o + max(10 ; d/2)`, then `v_o + 1 + …` at the contact, instead of the following law.
3. The port believes it can **always** pass the player: `o->v_o < g_lim[wp]` is almost always true. The PC's test is "the player drives below the expected speed *for the player*", and it is low (§1.3). The port does not have the rule "`V_c < −0,1` ⇒ not a candidate" either.

### 0.2 "Off-road" band of `sub_421FF0`, and bounds of the pack outside this band

Read in the assembly from 0x4220B5 to 0x422133.

**Prior merging.** If `B⁺ < B⁻` (`0x5728 < 0x5724`), both take their mean.

**Band [v₋ ; v₊]**:

- `v₋ = R_min` (`0x5720`) and `v₊ = R_max` (`0x571C`);
- **if `0x5ABC < 0x5AB8`** (strictly): `v₋ = max(R_min ; B⁻)` and `v₊ = min(R_max ; B⁺)`.

`0x5AB8` / `0x5ABC` is the interval `[low ; high]` of an obstacle mark. It is set back to the "none" state `(1 ; −1)` (0x426299, 0x42B222). In a normal race, the band is therefore **[R ∩ B]**. With an obstacle mark, it is [R] alone and the steps go to 0.09.

**Priority.** The band rule comes **before** the target. `λ_L + o₁` of the previous tick is tested:

- below `v₋`: `o₁ += p`;
- above `v₊`: `o₁ −= p`;
- otherwise: `o₁` goes towards `o* = clamp(λ_L ; λ_min ; λ_max) − λ_L` at the step 0.025, or 0.07 on the side of σ.

The overtaking side σ creates no exception. A target outside the band therefore gives a back-and-forth at the edge, the one the journal shows.

**Can the pack set bounds outside the band? In a normal race, no.**

- `sub_427F30` starts from `[R⁻ − 2 ; R⁺ + 2]`. It then tightens **with the primitives** `sub_4226D0` (raise λ_min, capped at λ_max) and `sub_422680` (lower λ_max, floor λ_min):
  - towards `[R_min ; R_max]` if the aimed waypoint is on the current branch;
  - then towards `[B⁻ ; B⁺]` if four conditions hold: no obstacle mark (`0x5ABC ≤ 0x5AB8`); line mode ≥ 2; car not destroyed (damage ≠ 2, or empty tank); car less than 2 m beyond the road edge of its side. This edge, `0x5714` or `0x5718`, is **brought in by 3.5 m** when the timer of that side is active. Finally `t > 0x5AB4` is needed.
- The pack (`sub_430A90`, `sub_42D9D0`) writes the bounds only through these two primitives. It therefore cannot go out of what `sub_427F30` left.
- An overtaking towards a side without room therefore puts the bound **at the edge of the band**, and the car goes there without conflict.

**Only case of conflict on the PC**: the reachable range does not overlap the band. The primitives then crush the bounds onto the edge of the range nearest to the band, `R⁻ − 2` or `R⁺ + 2`, which is outside the band. The target then holds at the edge of the band. It is a rare geometric case: the reachable range is ±0.9 + 2 m on a straight line and becomes much wider in a corner.

**Reading of the journal** (`lo = hi = +2,8`, aimed latitude between −0.5 and −0.1).

In the port, `lo = hi` above `bmax` happens only in two ways:

- `aim_bounds` did not apply the band B (condition false);
- or `aim_bounds` crossed its bounds, because it tightens **without the primitives**, then set them back to `t_vel ± 2`. Signature: `t_vel + 2 = 2,8`.

A third source exists: the "two timers" case of `traffic_step` assigns `lo = hi = middle` directly.

The first cause is upstream. The port **decided an overtaking towards a side where the road band (line frame) has no room**, because its free-distance table is in the centre frame (§2.2). The PC would have found `S ≈ 0` on that side and would have stayed in following.

To settle it in the journal, add `r_lo`, `r_hi`, `t_vel`, `rmin`, `rmax`, `bmin`, `bmax` and the condition `lv` / `edge` of `aim_bounds`.

---

## 1. Braking behind a car (formulas)

Order of the tick, reminder (`spec_tick.md`): neighbours → planner (H, f₁, b, and writing of the planned speed into each walked waypoint) → bounds → pack (caps A and B, bounds) → lateral → steering → pedals.

### 1.1 The player as a neighbour

The player is treated exactly like an AI:

- same selection (`sub_422720`: active flag `+0x5F08`, sorted by distance², at most 2 insertions by the backward walk);
- same filters (radius 109.5 m, waypoint of the other, window of interest, heading gap ≤ 0.8 rad, "on the track").

All its quantities come from its own object. The tracking of the waypoint (`sub_425CC0`) runs for it too:

| Quantity | Origin for the player |
|---|---|
| `v_o` | its speed projected on the direction of its waypoint; `+ accel·1 s` only if **my** state is 8 (`sub_4210F0`) |
| `acc_o` (`0x57C8`) | `0,2·(‖V + Γ·1 s‖ − ‖V‖)`, with `V` the velocity and `Γ` the **physical acceleration vector**, at each 40 Hz pass (`sub_425CC0`). Never exactly zero in practice. |
| `L_o`, `Wc_o` | its collision box (`0x3ECC`, `0x3ED0`) |
| `q_o`, `n_b(o)`, `T_bas(o)`, `T_haut(o)`, `σ_tick(o)` | never written (it does not run the pack): 0 or initialisation value |
| `F_o` (`0x37FC`), `P_o` (`0x5930`) | its own fields |

Differences of processing specific to the player, and only these:

1. **Classification**: nose alongside, behind me (`−L_me < d ≤ 0`). The player is classified "behind" (relation 3) as long as `d ≥ −K·a·L_me`. `K` is a double constant at `0x6742C8`, 0.8 according to the previous note (not read again as a double). It then triggers neither "no-drift" cap, nor bound, nor timer: the AI does not make room for it.
2. **Overtaking candidate**: §1.3.
3. **Very slow player** (`r_o = 0x57D0 ≤ 0,4`): score bonus `+200·(1 − r_o)` on both sides, `V = max(5 ; V_c)` (`spec_peloton.md` 4.7, step 7).
4. **Marks**: the player also sets obstacle marks (§1.5).

### 1.2 Classification and car "ahead"

Unchanged with respect to `spec_peloton.md` 4.3:

- relation 2 if `d > L_o`, or if `0 ≤ d ≤ L_o` and `|y| < 0,6·W`;
- relation 0 (alongside, nose ahead) if `0 ≤ d ≤ L_o` and `|y| ≥ 0,6·W`.

**In relation 0, no cap B is set.** Only these act:

- the dropping back `A ≤ v_o − 0,2` when there is no more room;
- the lateral bounds and the timers.

The protection against a car whose rear one overlaps is **lateral**.

### 1.3 Overtaking candidate (read again at 0x42E8CD–0x42E943 and in the decompiled code of `sub_42D9D0`)

In this order:

1. `cand = 0,96·F > F_o`; `K = 2·F/F_o − 1`.
2. If `0,99·F > F_o` **and** `0,92·P > P_o`: `cand`.
   - With equal cars and no wake model, `F = F_o`, and this test is **always false**. The pace alone does not make a candidate.
3. If `t < R.t_opportunity`: `cand`, `K = 5`.
4. **Player**: if the player's speed along its track (`0x57C0` of the player) is lower than **its expected speed** `e_p` (`0x5AAC` of the player): `cand`.
5. If `H̃ < 5`: not a candidate.
6. `V_c` is computed (§1.4), with its adjustments (state 8, slipstream).
7. **If `V_c < −0,1`: not a candidate** (decompiled code of `sub_42D9D0`, just after the slipstream adjustment; rule missing from the port).

**Expected speed of the player** `e_p`. It is updated at 40 Hz in `sub_425CC0` ("not AI" branch, 0x425F9E–0x4260BC), only if it is on the track. With `W₀p` the player's current waypoint:

1. `s = max(e_p ; v_p)`;
2. `a_p = max(0 ; available acceleration(s) at the point W₀p)` (`sub_59A920`);
3. `e_p ← e_p + 0,7·a_p·dt`;
4. `e_p ← max(e_p ; 0,8·v_p)`;
5. `e_p ← min(e_p ; 0,7·V_corner(W₀p))` (`sub_59A3F0`, dry-line curvature of the point).

Effect: a player who drives at the limit is **not** a candidate.

- In a corner, `e_p ≤ 0,7·V_corner < v_p`.
- On a straight line at full throttle, `e_p` rises at `0,7·a` while the player accelerates at about `a`.

It becomes one if it lifts off for a long time, or if it drives below 70 % of the cornering speed.

### 1.4 Closing speed

  V_c = ½·(min(R(wp_o) + H̃ ; v) + v) − v_o

`R(wp_o)` is the field `+0x00` of the waypoint of the other. It is the **speed planned by the braking walk** (`spec_speed.md` §3.3 d, step 8), written by the last car whose walk went over this point: normally mine, in the same tick. It is **not** the limit speed of the profile.

### 1.5 Marks set by the player (`sub_425CC0` → `sub_4237E0(1)`)

At each pass, the player sets a mark if five conditions hold:

- it is on the track;
- its waypoint is on branch 0;
- `t − t_ok > 3 s` (`t_ok` = last instant where `v_p / v_ref > 0,8`, or `v_p > 40`), **or** its heading departs by more than 0.7 rad from that of the track;
- `e_p > 0x57C0` of the player.

The mark is set on the next waypoint. Its interval is `[λ_p − w ; λ_p + w]`, with `w = max(L ; Wc)`. It points to the player's speed and lasts 0.25 s (`spec_erreurs.md` §3.6).

Effect: the planner limit of the AIs that arrive falls towards the player's speed. This negative `H̃` makes **x rise**, by 0.1 per m/s of delay.

### 1.6 Cap B behind a car ahead (relation 2)

**Decision 16 (follow), a single line**: gap keeping `sub_4251F0`, towards B. Margin `m = (4 − a)·φ`, with `φ = clamp((v − 0,5·V_min) / (1,5·V_min) ; 0 ; 1)` and `V_min = 0x5874`. Lateral weight 1.

- `Δv = v_o − v`.
- Queue: `n = max(q_o + 1 ; −0,75·acc_o)`.
- `f = n·(1 − d/v)` if `v > 1` and `v > d`, otherwise `f = 1`.
- **`β = 25·(1,35 − a)·(−Δv) / b`, with `b = 0x3E98`**. It is the deceleration of the **first segment of the braking walk**, taken on the grip ellipse with the dry-line curvature of the current point (`spec_speed.md` §3.1 and §3.3 d, step 6). It has no floor.
- `μ = f·β` if `Δv < 0`, and `μ = β − f` otherwise.

**If `Δv ≤ 0`**: `e = d − (L_o + μ + m)`.

**Too close** (`e < 0`):

- `V* = v + e`;
- the clock `t_tight` advances by `5·dt`.

**Not too close** (`e ≥ 0`): `τ` is the root `(√Δ − (v − v_o)) / (−2·acc_o)` of `acc_o·τ² − (v − v_o)·τ + e = 0`. It is returned by `sub_420DE0`.

- There is **no target** if `acc_o = 0` exactly or if `Δ < 0`.
- Otherwise, it walks on the waypoints from W₀:
  - remaining time `τ_r = τ − len(W₀)/v`;
  - at each next point W: stop if `R(W) ≤ 0,9·V_min` (end of my braking walk);
  - estimated speed `u = R(W) + H̃` if it is below `v`; *(21 November 2026 [H]: otherwise u keeps its previous value, not v; `sub_4251F0`, the running margin H̃ − v + R(W): u changes only while it is negative.)*
  - `τ_r −= len(W) / (½·(u_prev + u))`, until `τ_r ≤ 0`.
- If it stops on a point where `R(W) > 0,9·V_min`:

  **V* = v_o − 1 + (v − R(W))**

  In a corner, the walk brakes little (factor 0.1). `R(W)` then stays close to `v`, so `V* ≈ v_o − 1`. It lifts off as soon as it catches up.
- If in addition the brake of the tick is 0 and `B < v`: `t_tight += 5·a·dt`.

**Application**:

- If `V* < v`: `t_tight` advances by `5·dt`, and `q ← max(q ; q_o + 1)`.
- `B ← min(B ; max(V* + 5·max(0 ; |y| − 1,25)/3 ; 5))`. The lateral term is 0 under a "pending" caution.
- Advantage memory and opportunity: `spec_peloton.md` 4.9, with the same `b`.

**If `Δv > 0`**: `ov = L_o + m − d`. If `ov > 0`: `B ← min(B ; v + Δv − ov + 6,667·max(0 ; |y| − 1))`.

**Decision 1 or 2 (overtake)**: gap keeping replaced by the overtaking cap, if `λ + Δλ` is on the track:

- if `d ≤ L_o·(1 − 0,5·Δv)`: `B ≤ v_o + 1 + κ_l·(½d + 10)` on the low side (`κ_l = max(0 ; Δλ/C)`), or `v_o + 1 + κ_l·(d + 10)` on the high side (`κ_l = max(0 ; −Δλ/C)`);
- otherwise: `B ≤ v_o + max(10 ; ½d)`.

As long as the car has not started to move sideways (`κ_l = 0`), B is `v_o + 1` in the near zone, and `v_o + 10` beyond.

**Order of magnitude**: `a` = 0.7, `Δv` = −3 m/s, `d` = 12 m, `v` = 25 m/s, at 95 % of the cornering speed.

| | PC | Port |
|---|---|---|
| `b` | ≈ 5.8 m/s² (`√(1 − 0,81)` ≈ 0.44 of the braking grip, plus the drag) | ≈ 12.5 m/s² (straight line) |
| `β` | 8.4 m | 3.9 m |
| `μ` | 4.4 m | 2.0 m |
| Safety distance | 10.5 m | 8.2 m |

At 98 % of the limit with `Δv = −6`, `μ` is 13 m on the PC against 4 m in the port.

### 1.7 Cap A (car alongside)

`spec_peloton.md` 4.5 stays exact:

- relation 1: no-drift `A ≤ v + Δv_h + 10 + 1,25·|lat|`;
- relation 0: dropping back `A ≤ v_o − 0,2` if `λ_o ∓ ρ·C` leaves `[R_min ; R_max]`.

**Correction**: in these two relations, the PC touches **neither** `R.manoeuvre` **nor** `R.t_decision`. It only writes the "beside" flag and the relation there.

### 1.8 Pedals (reminder, `spec_speed.md` §3.4)

Pass B:

- error `B − v`, outer band `O = max(b ; 0,1)·2·dt`, inner band `I = max(d_coast ; 0,05)·2·dt`;
- throttle cut as soon as `B < v − I`;
- brake `B_max` as soon as `B < v − max(O ; I)`.

Pass A: the same with the band `max(dt ; 0,5 − 0,02·q)`.

Then brake × x (§0.1). In a corner, the PC "brakes" mostly by **cutting the throttle early**, engine braking included. The brake itself stays at 10–20 % of `B_max`.

---

## 2. Overtaking (formulas)

### 2.1 Holding of the decisions (corrects `spec_peloton.md` 4.7)

The refresh flag `0x5850` is the "new waypoint" flag.

- `sub_425CC0` raises it, then **lowers it itself** at the end of the waypoint step (0x4267A6, 0x4267B3, 0x42688E).
- The waypoint step of all the cars precedes all the AI ticks.
- Only a special path of `sub_429D50` raises it again (0x42A309, at the end of the function, just after a call to `sub_59C540`, path not identified and outside ordinary driving).

In a normal race, the condition "flag raised and `t > R.t_decision`" is therefore **always false**. A decision is re-evaluated only if `R.t_decision < 0`. This happens in five cases:

- the decision was 16 and (I am a candidate or `Δv < 0`);
- the manoeuvre is 0 or 5 (the other has gone behind);
- multi-line abandon (`Δv > 1`);
- `ρ ≤ 0,6` on the side of the overtaking;
- `σ_tick` conflict: 16 held 1 s, then the rule of 16.

The durations `5a` (codes 1 and 2) and `1 s` (code 16) are written but **inert** outside this rare path. A decided overtaking is therefore held until the other is behind, or until an abandon.

### 2.2 Free distance: frame and waypoint (corrects `spec_peloton.md` 4.7, step 5)

**Build** (`sub_431FC0`, once per waypoint `W`). Two tables of 7 values, low side at `+0x15C`, high side at `+0x178`. The entry `k` (1 to 7 m) is the cumulated distance, from `len(W)`, up to the **first next waypoint** whose half-width on that side is at most `k`. It is capped at 500.

- The half-width is `wl'` (`+0x90`) on the low side, `wr'` (`+0x94`) on the high side.
- It is **counted from the line `E`, reduced by 1.5 m**: `wl' = width_low − 1,5 + dry` and `wr' = width_high − 1,5 − dry`, in the port's centre frame.

**Reading** (`sub_431E40`). It is done **on my current waypoint W₀** (`ecx = [0x5684]` at 0x42EB8D and 0x42ED25), and not on that of the other. `k = trunc(λ_target)` is taken, truncated towards 0, with `λ_target` as a **line latitude**:

- `k = 0` → 500;
- `k > 0` → **high** table, `min(k ; 7)`;
- `k < 0` → **low** table, `min(−k ; 7)`.

It is **the sign of `k` that chooses the table**, not the side of the overtaking.

If `λ_o` is off the road at the waypoint of the other (probable: `ecx` is there a local variable that seems to be this waypoint; `sub_420D50`: beyond `wr' + 1,5` or `−(wl' + 1,5)`, that is the AIW edge), the distance is 550.

Consequence in a corner: where the line hugs an edge, the room on that side is zero in both frames. The PC returns `S ≈ len` (< 10) for that side and follows (16). This is **consistent with the band B** of the lateral law: the PC does not decide an overtaking that the band will forbid.

### 2.3 Decision

`spec_peloton.md` 4.7 stays exact, with three clarifications:

- `λ_low = min(λ_o' − C ; λ)` and `λ_high = max(λ_o' + C ; λ)`. `λ_o'` is the **predicted** latitude of the other: `+ τ·λ̇_o` if `τ = d_e/V_c < 1 s`.
- Crossing penalty: `Δλ' = λ_o' − λ` (predicted).
- Times and ratios: `τ_high = (max(0 ; Δλ₀ + C') + d_e)/V`, `τ_low = (max(0 ; C' − Δλ₀) + d_e)/V`, `ratio = S/max(0,001 ; v ∓ Δλ₀)`. They use **`Δλ₀ = λ_o − λ` not predicted**, as does the test of the own timers (`Δλ₀ > −2` / `< 2`).

All these latitudes are line latitudes:

- `λ` is read at W₀;
- `λ_o` is read at the waypoint of the other;
- they are compared as gaps to the racing line.

### 2.4 Execution and interaction with the lateral law

At each tick as long as the decision is 1 (high) or 2 (low) and the relation is 2:

1. `σ = ±1`, valid until `t + a + 1`. The lateral law takes 0.07 m per tick towards this side (2.8 m/s), and 0.025 in the other direction.
2. Yielding (`sub_422CC0`, zero effect in practice).
3. **Conflict**: if the other has `σ_tick` on the same side, `R.manoeuvre = 16` and `R.t_decision = t + 1`. The cap B and the bound of this tick **are set all the same** (no early return). Then the following 16 runs in the same tick.
4. Cap B (§1.6), if `λ + Δλ₀` is on the track.
5. **Bound, in non-predicted line latitude**:
   - low side: `lower_λmax(λ + Δλ₀ − C)`;
   - high side: `raise_λmin(λ + Δλ₀ + C)`;
   - if the bound changes, `n_b += 1`.
6. Abandon (`R.t_decision = −1`) if `ρ_side ≤ 0,6`, or if several lines and `Δv > 1`.

**With the lateral law of `spec_steer.md` §3.6**:

- The target is `λ* = clamp(λ_L ; λ_min ; λ_max)`, and `o₁` goes there at 0.07 m per tick.
- The bound `λ_o ± C` (`C = 1,5·W + 1 − a + 10·|κ_dry(wp_o)|`, about 2.6 to 3 m) is already cut **at the edge of the band [R ∩ B]** by the primitives (§0.2). The offset obtained is therefore `min(C − |Δλ₀| ; room in the band)`.
- The band B is the road room (minus 1.5 m) from the line, at its tightest over a window from `0,5·v + 10` to `1,5·v + 20` m **from W₀**.
- On a straight line and at the entry of a braking, the line is on one side: there are 3 to 8 m of room on the other side. The full offset of about 2.7 m takes about 1 s.
- In a corner, the room is often zero on one side. The free distance has already seen it: no decision on that side.
- During an engaged overtaking, the planner takes `P' = 1` (`spec_speed.md` §3.3 b). It also adds the possible `slowwhenpushed` offset to the curvature.

### 2.5 Side by side (reminder and clarification)

Relation 0 or 1, car clearly alongside (`0,5·W < |lat| < 2,75·W`):

- timer of the side;
- on a single line, bound `λ_o ∓ ρ·C` (line latitude);
- **cap of the offset** `o₁ ≤ y + λ − λ_L` (other on the high side) or `o₁ ≥ y + λ − λ_L` (low side). It never aims beyond the neighbouring car.

---

## 3. Comparison with `game/ai.c`

Corrected on 22 November 2026: today `ai.c` has some 13,300 lines and the pack is ported (manual "AI: ported blocks", **Pack**): `traffic_step` (one step of traffic per car: ceilings and bounds reset, then each neighbour by its place), `keep_gap` (the gap keeping of 4.9, with the walk of `spec_peloton2.md` §1.6), the overtaking with the free distance per side and per lateral step, the side by side, the pit lane and the multi-line AIW (`aiw_lines`); the line numbers and verdicts below are those of the time of the reading, kept as history; the function names that still exist (`pace_now`, `scale_aggression`, `ai_tick`) are authoritative.

The lines are those read during the writing (file of about 4,600 lines, being edited elsewhere at the same time). The function names are authoritative.

| Port line(s) | PC | Port | Exact correction |
|---|---|---|---|
| `ai_tick`, pedal block (≈4517–4525) | `brake = x·max(planner ; B ; A)`, without condition | identical | **Change nothing** (§0.1) |
| `keep_gap` (≈3533–3538) | `β = 25(1,35 − a)(−Δv)/0x3E98`, deceleration of the 1st segment of the walk, on the ellipse, line curvature at the current point | `ab = phys_pace(v, 0)`, straight line, floor 1 | `ab = max(b->b_dec ; 0,1)`; same `ab` for `adv += 0,01·ab` and `adv = 0,2·ab`. **Main cause of point 2** |
| `traffic_step` ≈3808 | candidate: `0,96F > F_o`, or (`0,99F > F_o` and `0,92P > P_o`); with equal `F`, never by the pace alone | `0,92·pace_now > o->pace` is enough | Remove the pace test, or make it conditional on an `F` ratio (port: `F` = 1 everywhere ⇒ false) |
| ≈3809 | player: `v_along(player) < e_p` (§1.3) | `o->v_o < g_lim[o->wp]`, almost always true | Keep `e_p` at 40 Hz: `e_p ← min(0,7·V_corner(W₀p) ; max(0,8·v_p ; e_p + 0,7·max(0 ; accel_at(max(e_p ; v_p)))·dt))`; candidate if `v_p·dir < e_p` |
| after ≈3815 | `V_c < −0,1` ⇒ not a candidate | missing | Add after the computation of `vc` (before `decide`) |
| ≈3812–3813 | `V_c = ½(min(R(wp_o) + H̃ ; v) + v) − v_o`, `R` = speed planned by the walk | `prof = g_lim[o->wp]` (limit) | In `plan_speed`, store `R_{k+1}` in an array per waypoint (last writer, like the PC); use it here |
| `keep_gap` ≈3555–3577 | walk on `R(W)`: stop if `R ≤ 0,9·V_min`; `u = min(v ; R + H̃)` for the time; `V* = v_o − 1 + (v − R(W_end))` | `g_lim`, distance `v·τ`, `V* = v − (g_lim − v_o) − 1` | Redo §1.6 with the array `R` above |
| `ai_update` ≈4655 | `acc_o = 0,2·(‖V + Γ‖ − ‖V‖)`, physical acceleration, 40 Hz | difference of scalar speed per frame, noisy, can be 0 | Per tick: `Γ = (V_player − V_player,prev tick)/0,025`, `acc = 0,2·(‖V + Γ·1 s‖ − ‖V‖)`; keep the previous value if the player has not moved |
| `warn_behind` (AI only) | the player also sets marks (§1.5) | missing | Apply §1.5 to the player (`t_ok` of the player, `e_p`, heading) |
| `free_ahead` / `build_free` ≈3395–3422, call ≈3824 | table per waypoint in **line latitude**, half-widths `−1,5 m`; start at the next one (`len(W)`); read **on W₀**; table chosen by **the sign of `k`**; 550 if the other is off the road | widths from the **centre**, without −1.5; start on `W` itself; read on `o->wp`; table chosen by the side and `\|lat\|` | Build with `wl'_j = width_l − 1,5 + dry_j` and `wr'_j = width_r − 1,5 − dry_j`; read `free(b->wp, k = trunc(λ_target − dry_o))` (λ_target in line latitude) with the table of the sign of `k`. **Main cause of point 1, and of point 2 in a corner** |
| `traffic_step` ≈3704, 3715, 3766, 3794–3797, 3886 | **line** latitudes: `λ` at W₀, `λ_o` at wp_o; bounds in line at W_c | **centre** latitudes at three different waypoints: error `dry(W_c) − dry(wp_o)` on the bounds, `dry(wp_o) − dry(W₀)` on `Δλ` | `lamL = lam − me.dry`; `latL = o->lat − o->p.dry`; `dc = dry(aim_wp)`; all the formulas in line; call `lower_hi/raise_lo(x_line + dc)`; store `lo_prev`/`hi_prev` in line (`− dc`) and convert them back with the `dc` of the next tick |
| ≈3815–3816, 3855–3858, 3883–3886 | `τ`, `ratio`, own timers, `κ_l` and execution bounds with `Δλ₀` **not predicted**; targets `λ_low/λ_high` and crossing with the predicted `λ_o` | everything with the predicted value (`o->lat` overwritten) | Keep `latL0` (measured) and `latLp` (predicted) |
| ≈3781 (rel. 3) | `R.manoeuvre = 5` ⇒ re-evaluation at the return to relation 2 | `act = 5`, `act_until = −1` | Conforming |
| ≈3801 (rel. 0 / 1) | touches neither `R.manoeuvre` nor `R.t_decision` | `act_until = −1` | **Remove**: an engaged overtaking is not re-evaluated because the car is alongside for a moment |
| ≈3878–3887 | conflict: 16, but cap B and bound set this tick, then following | conflict: neither cap nor bound | Set the cap and the bound before going to 16 |
| ≈3884–3886 | cap B only if `λ + Δλ₀` on the track; abandon `ρ ≤ 0,6`; abandon `N > 1` and `Δv > 1` | without test | Add the track test; `ρ` = 1 as long as not ported |
| ≈3786–3800 | side by side: cap `o₁ ≤ / ≥ y + λ − λ_L` | missing | Add (in line: `y + lamL − (lam_line − dc)`) |
| ≈3762 | other "on the track": within the AIW edge (`wr' + 1,5`, line frame) | `±(width + 1,5)`, 1.5 m more | `−width_l ≤ o->lat ≤ width_r` (centre) |
| `keep_gap` (opportunity) | cancelled if another neighbour is ahead between 0 and `d + 10` | missing | Add |
| `aim_bounds` ≈2313–2323 | tightening by **primitives** (λ_min ≤ λ_max always); never a reset to `t_v ± 2` here | direct assignments, then `t_vel ± 2` if crossing: bounds outside the band B | Use `raise_lo`/`lower_hi` for R then B; remove the reset `t_vel ± 2` from this function (it exists only at the start of the pack, on crossing) |
| `traffic_step` ≈3700–3703 | two timers and `hi_prev < lo_prev`: the **held bounds** take the mean, then primitives | `lo_b = hi_b = mean` directly | `lo_prev = hi_prev = mean`, then `raise_lo(lo_prev)`, `lower_hi(hi_prev)` |
| `aim_bounds` ≈2257 | `d₀ = (P − wp_pos(W₀))·dir` (negative before W₀) | `(wp_pos − P)·dir`: sign inverted | Invert |
| `aim_bounds` ≈2282–2292 | tightening from **W₀** (W₀, W₁, W₂, …) | from W₃ | Start at W₀ |
| `aim_bounds` (condition B) | edge of 0x5714/0x5718 brought in by 3.5 m on the timed side | not brought in | Bring in `edge_lo`/`edge_hi` by 3.5 m when `side_lo`/`side_hi` is active (at the new waypoint) |
| `aim_steer` ≈2354–2356 | band `[max(R_min ; B⁻) ; min(R_max ; B⁺)]` without an obstacle mark; `[R]` with | `[bmin ; bmax]` | `vlo = max(rmin ; bmin)` and `vhi = min(rmax ; bmax)` |
| `ai_tick` ≈4432–4436 | state 7: zero offset up to the line | `keep_file` sets `off1 = 0` back at each tick as long as the line is not crossed | Check that `keep_file` does drop (line trigger): otherwise the AI never moves sideways |
| `traffic_step` (decision) | `V_c ← ½(V_c + min(adv_max ; H̃))` if `0x3EE0 < −15` or braking point detected | condition `margin_h < 0` | Minor: condition of the PC if available |

---

## 4. Order of implementation

1. **Line frame in `traffic_step`** (`λ`, `λ_o`, bounds `+ dc`, held bounds, cap `o₁`), then **free-distance table in the PC format** (−1.5 m, line frame, reading on W₀, table by sign of `k`).
   - Test 1: behind the player at the entry of a corner, the AI no longer decides to pass on the apex side when the line hugs the edge there. On a straight line, it moves sideways by about 2.7 m in roughly 1 s.
   - Test 2: journal `lo`/`hi` ⊂ `[bmin ; bmax]`.
2. **"Player" candidate**: `e_p`, rule `V_c < −0,1`, removal of the candidate by the pace alone. Test: behind a player at the limit, the AI stays in 16 as long as no opportunity is open.
3. **`keep_gap`**: `ab = b->b_dec`. Array `R` of the planned speeds, written by `plan_speed`, used by `V_c` and by the anticipation walk. Test: in a corner behind a slower car, B goes down from `v` to `v_o − 1` **before** the entry into the safety distance, and the throttle is cut from then on. The brake stays weak (x), that is intended.
4. **Robustness of the bounds**: primitives in `aim_bounds` (no more reset `t_vel ± 2`), "two timers" case through the held bounds, sign of `d₀`, start at W₀, edge brought in by 3.5 m, lateral band `R ∩ B`. Remove `act_until = −1` in relation 0/1.
5. **Player**: acceleration per tick from the velocity vector, marks set by the player (§1.5).
6. Details: track test before the overtaking cap, cap and bound set in case of conflict, `Δλ₀` not predicted, "on the track" filter of the other, 550 off the road, cancellation of the opportunity.

**Do not touch** the brake scale x nor the band rule of `aim_steer`. They are conforming; the gap is upstream.

---

## 5. Uncertainties

1. **`0x5850` never raised during the pack in a race**: deduced from all the write sites (`sub_425CC0` lowers it at the end of the waypoint step, which precedes the AI ticks; `sub_429D50` raises it only at 0x42A309, on a special path that follows a call to `sub_59C540`). It is not traced at run time. If it were wrong, a decision 1 or 2 would be re-evaluated at the first new waypoint after `t + 5a`, and a decision 16 after 1 s.
2. **`R(wp)` = `+0x00` of the waypoint**, "last writer": the car itself in the same tick if its walk reached this point. If the walk is skipped (`v ≤ v_seuil`), the value is that of another car or of an old tick. An array per car is an acceptable approximation.
3. **`e_p` of the player**: the 2nd reading of `V_corner` (after 0x42608E) was not followed to the end. The form `min(e_p ; 0,7·V_corner)` comes from the decompiled code, consistent with the test 0x426075–0x426084.
4. **Constant `K` of the player's classification** (double at `0x6742C8`): not read again as a double. The previous note says 0.8.
5. **`F` (`0x37FC`)**: effective downforce coefficient, wake included (`spec_speed.md`). Without a wake model in the port, `F/F_o = 1`: the "pace" test cannot make a candidate. With a wake, it could when the other is itself in a wake.
6. **`0x5AB4`** (delay before the band B in the bounds): set at the creation (`sub_4304B0`). Its exact value is not read; it is assumed past in a race.
7. **Journal of the port**: `lo = hi = 2,8` above `bmax` comes from the reset `t_vel ± 2` or from a false condition B. Only a journal of `r_lo`, `r_hi`, `t_vel`, `rmin`, `rmax`, `bmin`, `bmax` will tell. Correction No. 4 removes both ways.
8. **Orders of magnitude of `b` in a corner** (§1.6): estimated by the ellipse, with `(v/V)²` as the rate of lateral use. The real value depends on the tables A/C of the vehicle.
9. The rest of `spec_peloton.md` (slipstream, multi-line, caution, pit lane) was not read again here.

---

## 6. Complement of 22 November 2026: what the gap keeping reads, against the real game's recordings [H]

Copy `p2_jerks` (`j1.txt` to `j7.txt`: `sub_4251F0`, `sub_420DE0`, `sub_429D50`, `sub_422720`, `sub_42D9D0`, `sub_425CC0`, `sub_4210F0`, `sub_4212B0`, `sub_422610`), read again for the roadmap item "Brake and throttle jerks behind a car in green-flag running".

### 6.1 The other car's acceleration trend (`acc_o`, 0x57C8)

- Written by the waypoint step `sub_425CC0`, at every 40 Hz step, for every car, the AI's as the player's (§1.1), from its 40 Hz object: `acc = 0.2·(‖V + A·1 s‖ − ‖V‖)`, `V` the object's world velocity (+0x28B0), `A` its acceleration (the force of its last pass over its mass, the field `sub_4210F0` also reads to take the other's speed one second ahead in state 8), `‖V‖` the 3D speed the step stores at 0x57C4. It is not a change of speed over the tick.
- In a corner taken at a steady speed `‖V + A‖ − ‖V‖` is about `a_lat² / 2v` (25 m/s² at 40 m/s: +7.8, `acc` +1.6): the trend is positive. The gap keeping's root (`sub_420DE0`, §1.6) then has a closing time only if `(v − v_o)² > 4·acc·e`; behind a car in a corner at the same speed there is none.
- The same field is read by the queue count `n = max(q + 1; −0.75·acc)` (§1.6), the formation's leader speed (`spec_formation_stop` a_L) and the lane's braking mark (a car on the pit branch with `acc < −1`).
- Port (22 November 2026): `ai.c`, `Bot.acc_trend`, from `b->vel` and `b->acc` after the car's passes. Until then the port took 0.2 × the change of the speed over the tick for the AI cars (the human player's already had the game's form).

### 6.2 The walk's first point and the speed `R(W₀)` the gap keeping reads

- The braking walk `sub_429D50` starts on the waypoint just passed (the previous of 0x5684, `+0x194`), writes there `+0x00 = v` (0 under 0.1 m/s) and `+0x04 = 0`, then at each point `+0x00 = R` and `+0x04` the time summed so far. The first step is `len(previous) − 0x586C` long.
- So `R(W₀)` is the speed after braking over what remains to `W₀`: it goes from `v − d·len/v` (the car just past the previous point) to `v` (the car at `W₀`), then jumps down again at the next waypoint. When the gap closes within `len(W₀)/v` (§1.6, `τ_r ≤ 0` at once), the target is `V* = v_o − 1 + (v − R(W₀))`: it carries this saw-tooth (up to 6 or 7 m/s at 250 km/h on Montreal's waypoints), one period per waypoint, 2 to 4 ticks. The port reads the same (`keep_gap`); not changed.

### 6.3 Read, not ported (ported on 23 November 2026: §7)

- **The opportunity's cancellation** (`sub_4251F0`, after `R.chance ← t + 1`): for each other slot k of the five (k ≠ the followed one), if its distance `d_k > 0` and `d_o + 10 > d_k`, the chance is cancelled (−1). The five slots' `d` are read whatever the slot holds: an empty slot keeps the `d` it had when it last held a car (`sub_422720` resets only the distance² and the pointer).
- **The candidate test by the effective downforce** (`sub_42D9D0`, before the pace test of §1.3): `cand = 0.96·F > F_o`, `K = 2·F/F_o − 1`, then `cand` if `0.99·F > F_o` and `0.92·P > P_o`; ~~`F` = +0x37FC (C_L′ of the last pass, the wake taken off). With the wake ported, `F/F_o` is not 1 in a group: 0.80 to 1.30 in the port at Montreal (BMW, 9 AIs).~~ **Corrected on 23 November 2026** (§7.3): `F` is the AI object's +0x37FC, which is the physics object's +0x37F8 (the physics object starts 4 bytes into the AI object): the car's maximum power over its mass, not the C_L′ (the physics object's +0x37FC). The port has only the opportunity and the player's tests, and `K` = 1.

### 6.4 The real game behind a car (recordings of the `tools/telemetry` plugin)

- Recording 020 (Montreal, BMW `NH07.VEH`, practice with 9 BMWs, the player's car under the AI) is the only one where the car runs near others (021 to 036: test days, or practices alone on the track; manual, "AI: the gap keeping behind a car against the real game's recordings"). The results file's score stream gives the gap at the three timing lines: behind Heidfeld (slot 3) 0.48, 0.25, 0.41, 0.71, 0.35, 0.15 s over two laps, then 0.58, 0.44, 0.10 s before the pass.
- At 0.15 s (12 m at 288 km/h, the line at s 2,507 m) the car is at full throttle the whole back straight, 5 km/h faster than alone (the wake): no cap.
- At 0.10 s (8 m, s 2,230 to 2,560, moving out to pass): brake requests of one tick, 0.21 to 0.54 (0.54, then 0.18 and 0.09: the pedals' output smoothing of a request of one tick), every 0.25 to 1.7 s, the throttle down to 0.22 to 0.35 for 4 or 5 ticks: the law of §1.6 switching at the safety distance, as the port does there.

## 7. Complement of 23 November 2026: the neighbour slots, the candidate and the decision, read again in full [H]

Copy `p2_overtake` (`d01.txt` to `d36.txt`: `sub_4251F0`, `sub_420DE0`, `sub_422610`, `sub_42D9D0`, `sub_422720`, `sub_430A90`, `sub_420E70` to `sub_420FA0`, `sub_4245B0`, `sub_424630`, `sub_4212B0`, `sub_4210F0`, `sub_421210`, `sub_4246B0`, `sub_425CC0`, `sub_429D50`, `sub_422D90`, `sub_423890`, `sub_420D50`, `sub_47FC20`, `sub_45F6C0`, `sub_45F700`, `sub_47FB90`; the disassembly of the comparisons cited). For the roadmap item "Pack: the opportunity's cancellation and the candidate test by the downforce". The offsets are those of the AI object; its physics object starts at its +4 (`sub_425CC0` passes `this + 4` to the physics' functions), so an offset X of the physics object is X + 4 here.

### 7.1 The running order and the five slots (`sub_420FA0`, `sub_420F70`, `sub_422720`)

- **The ring.** A global ring of the session's vehicles (the vehicle list `dword_756A78`, slot order, the player's car among them), made in that order when the list changes (`sub_420F90` empties it at a vehicle's loading or removal); each node holds the car's place on the lap, 0x5974, which the waypoint step writes at each new waypoint: the lap distance (+0x88) of the current waypoint, or of the main loop's point (+0x19C, branch 0) it links to when the current one is on branch 1 (a vehicle with +0x5F0C set is not written). Once a step, after every car's waypoint step and before the controllers, if the session has **6 cars or more**, each node from the one after the head on is moved back past each node before it whose place is lower, the head included (the moved node becomes the head); with fewer the ring keeps the list's order. Toward the node's first link the places fall (the cars behind), toward its second they rise (the cars ahead).
- **The walk** (`sub_422720`, each tick, every car): the five slots' pointers are set to none and their distances² to 999,999; then from its own node, alternately one step behind and one step ahead. A car from behind is taken while fewer than **2** came from behind; a car is taken if it is active (+0x5F08: every local car, the ones in their garage included) and its horizontal distance² (the 40 Hz objects' positions) is under the fifth slot's; it goes into the first slot it is nearer than, the later ones moved down by one when that slot held a car (only the pointer and the distance² move). The walk stops when the fifth slot holds a car, when one way meets the last car of the other, or at the end of a way. The step behind that comes back to the car itself steps the way ahead on once without looking at its car. A car out of the ring (+0x5F0C) starts from the node nearest to it on the lap.
- **What a slot measures** (`sub_430A90`): a slot whose car stands within √3 m (its point R) of its garage spot or its stall (`sub_4245B0`, `sub_424630`), or 109.5 m away or more, or whose waypoint of the other is not found, is not measured: its fields keep what they held, whichever car that was. Otherwise d (along my heading 0x5854, from my CG) and y (across it, y > 0 on the high side; `sub_4212B0`) are written into the slot after the 7 m rule, which reads the slot's **previous** d: a slot is left out this tick when that d was under −7 m and the car's speed along my heading is under mine (its new d and y are still written).
- **The waypoint of the other** (`sub_4246B0`): among my current waypoint and the next 19 of my way, the nearest centre by the 3D distance (none from 109.5 m); that waypoint only if the car is within its road + 2.5 m on its side, else none (not the next nearest).
- **Readers of the slots' kept fields**: the opportunity's cancellation (`sub_4251F0`, §6.3), the free distance's car alongside (§7.3), the line change request (`sub_423890`: a car with |d| under my length on the side of the move, nearer than the move, refuses it), the multi-line follow's car behind (d under −5 m within 2 m across). Each reads all five slots (the followed one excepted where said) as they stand.

### 7.2 The other car's box and the player's car

- `L_o` is the other's own length (+0x3ECC) and `W` half the sum of the two widths (+0x3ED0), in the classification, the safety and the overlap of `sub_4251F0`, C, `d_e` and the overtaking cap.
- **The player's car** is `sub_47FC20`: the vehicle at the index of the local player's car in the vehicle list (`dword_756A68`, set by `sub_45F6C0` and `sub_45F700`), whoever drives it. Its tests (behind down to −0.8·a·L, candidate when slower along its track than its expected speed 0x5AAC, the very slow player's bonus) hold while the AI drives it too; its expected speed is then frozen (the waypoint step updates it only for a car that is not the AI's) and is reset to 0 with its AI (`sub_4304B0`).

### 7.3 The decision, ahead (relation 2), in order

1. With the stall's approach (or a partner under a pending caution): the gap keeping on B (margin 2, weight 2 or 0 by the other's imposed latitude), on the slot's speed difference along my heading.
2. `d_e`, `φ`, the margin 0x5880·φ; the slot's speed difference becomes `v_o − v`.
3. Candidate: `0.96·F > F_o`, K = 2·F/F_o − 1 (`F` the AI object's +0x37FC: the maximum power over mass of the last build of the tables, `sub_598D90`; `spec_carriere` §10); `0.99·F > F_o` and `0.92·P > P_o`; `t < R.chance` (K = 5); the player's car below its expected speed; not with `H̃ < 5`; `V_c`; not with `V_c < −0.1`.
4. The prediction of `λ_o`, the decision's holding (§2.1).
5. The restraint on the stored advantage when `V_c > 0`, `adv_max > 0.1` and **the walk's last step of the limit (0x3EE0, double: the next point's corner speed × the pace less the last point's limit, `sub_429D50` at 0x42ACEB) under −15, or a braking point (0x56DC: the first point of the walk whose limit is under the car's speed, kept 0.5 s)**: `V_c ← ½(V_c + min(adv_max, H̃))`.
6. Free distance low and high (`sub_431E40`), **550** when the other is off its road at its predicted latitude (`sub_420D50` on its waypoint); then for each other slot with |d| under my length: low side shut (0) if y < 0 and the low target is beyond y, high likewise.
7. The very slow player's bonus, else ρ = 1 − max(use), the other's side timers (75 m a second), the crossing, the factor ρ; one line: the corner indicator **0x3ED8** (double) under −0.05 → high × 0.4, over 0.05 → low × 0.4; my own timers; V = max(V_c, K) for a candidate (K when `V_c` is not above it).
8. The other's timers (× 0.5), the lane's quarter and penalties; the times, the ratios and the choice (§2.3).
9. After the decision: a pending caution and the other above 10 m/s → follow (16); the multi-line rules; the execution (§2.4) with its cap B where my latitude plus the gap is on the other's road (`sub_420D50` on its waypoint), its bound, and the abandon (decided again) when **ρ of the side, 0x5840 high or 0x5844 low, is under 0.6** (0x42F6F5, 0x42F882); the follow (16).

### 7.4 ρ, the share of the half road free (`sub_422D90`, at every waypoint step)

`sub_425CC0` (the waypoint step: every tick, every car, before the controllers) calls it after its waypoint's passage and search and **before** it takes a new waypoint's window and the car's latitude: ρ reads the window of the last new waypoint, the latitude of the last measure and the line fade as the last tick left them. With E⁺ (0x5714) and E⁻ (0x5718) the window's road edges from the line point (each brought in by 3.5 m while that side's timer runs), λ = 0x5744 and h = ½(E⁺ − E⁻): ρ⁻ (0x5844) = (λ − E⁻)/h held to [0; 1], ρ⁺ (0x5840) = (E⁺ − λ)/h held to [0; 1], each at least its last value less 0.05; both 1 while a line change fades in (0x5AA4 > 0). Side by side, the bound on the other's side is `λ_o − ρ⁻·C` (other on the high side) or `λ_o + ρ⁺·C` (low side); the overtaking is given up when the ρ of its side is under 0.6.

### 7.5 Side by side (relations 0 and 1)

- The flag "beside" is set in these relations; the clearing (|d| past 0x5880 + L_o) and the side timers from the flag come before, so at the first tick alongside the timer comes from the band below.
- Relation 1 (nose behind): the gap across `Δλ₀` is held to y: min(Δλ₀, y) when Δλ₀ ≥ 0, max(Δλ₀, y) otherwise; cap A ≤ v + Δv_h + 10 + 1.25·|gap| where λ + gap is on the other's road.
- The side is that of y (y ≥ 0: high). Inside the band 0.5 W to 2.75 W of the gap (relation 1) or of y (relation 0): that side's timer (max of t + 1 and the other's + 1), the line requests with several lines, with one line the bound of 7.4, the offset never aimed past the other.
- Relation 0 (nose ahead): the dropping back (cap A ≤ v_o − 0.2) when the bound leaves the far band: on the high side whatever |y|, on the low side only inside the band.

### 7.6 The gap keeping (`sub_4251F0`), details

- `b` (0x3E98) has no floor.
- After the walk of §1.6, V* needs the speed of the point it stopped on above 0.9·Vmin, the current waypoint's too when the gap closes before it.
- The lateral term (|y| − 1.25)/3 is 0 under a pending caution for a car above 10 m/s, whoever calls the function.
- The state 9 file (`sub_42D9D0`, my state 9 and +0x5988): within 1.5 m across, the slot's d becomes the larger of it and the gap along the lane, the opportunity and `t_tight` are reset and cap A ≤ v_o + d − 7; beyond, nothing.
- `t_tight` (R+0) is written by `sub_4251F0`, `sub_42D9D0`, `sub_4304B0` and `sub_430FC0` and read by none of the AI's functions found.

### 7.7 The corner indicator 0x3ED8 in the port

The walk's sum (0x3ED8 = −Σ of the points' line curvatures while |sum| < 0.25, `spec_speed.md` §3.3 d step 3) and the port's former stand-in, the road's own bend summed from the waypoints' directions, have mostly opposite signs (Montreal, the BMW in practice: 19,221 ticks of 26,430 opposite, 3,251 alike): the free distance's × 0.4 and the mistakes' 1.5 m shove (`spec_erreurs.md`, window 0) went the other way in the port until 23 November 2026.

### 7.8 At the start and on the first lap

- `sub_42D9D0` has one caller, `sub_430A90`, which the tick (`sub_4318C0`) calls once `sub_42C020` drives the car and its control type (+0x1FB4) is the AI's, after the walk (`sub_429D50`) of the same tick. Neither the session's phase, the lap, the start lane nor the lights are read on the way: the restraint on the stored advantage, the abandon under ρ 0.6, the slots and the cancellation hold from the first tick after the green.
- What feeds them there: at each placement (`sub_4304B0`, the grid's at a race's start among them) every opponent record is reset (`t_tight`, the decision's time 0x10, the opportunity 0x18, `adv_max` 0x1C and the advantage 0x20 to 0, the stretch's end 0x24 to −1, the decision 0x14 to 0) and 0x3EE0 and 0x56DC to 0; the walk writes 0x3EE0 and 0x56DC again at every tick from the first; `adv_max` grows only in the gap keeping (v + a > V*, `sub_4251F0`) and fades every 5 s; ρ is taken at every tick on the grid too (the waypoint step runs for every car).
- `sub_430FC0`'s start of a session in its phases 1 to 6 (not a race) opens every opponent's opportunity (0x18 = 1) and sets `t_tight` for every fourth car (by its slot); a race's cars take the default case.

### 7.9 Left as read

- The very slow player's bonus needs the player's 0x57D0 (speed over its reference speed of the waypoint step), not ported.
- The partner under a pending caution (0x5ACC) and its gap keeping on A: not ported.
- The held bounds of the side by side (0x5704, 0x5708 written in the branches of 7.5) are kept by the port at the end of its pack step.

All three settled on 23 November 2026 (§8): the partner ported (§8.1), the very slow player's bonus read and not ported (§8.2), the held bounds' writes without effect (§8.3).

## 8. Complement of 23 November 2026 (night): the race 043, the partner under a pending caution, the very slow player and the held bounds [H]

Copy `p2_jerks`, against the real game's race 043 (Montreal, `OWChallenge06`, the BMW `NH07.VEH` handed to the AI on the grid among the 10 BMWs, 5 laps; the telemetry plugin's scoring stream). For the roadmap items "Brake and throttle jerks behind a car in green-flag running" and "Pack: what is left of the game's decision" (§7.9).

### 8.1 The partner under a pending caution (0x5ACC)

- Set in `sub_42D9D0` while a caution is pending with the order frozen (the caution's state 1, `dword_9D4C54`, and the series' `FreezeOrder`, `byte_9D4B5B`) and the car has none: the opponent record of the slot being treated, when its car is in relation 0 (alongside, my nose ahead: 0x42E77C) or 2 (ahead: 0x42E490). The slots are treated in their order: the first such car met.
- Cleared at every AI tick by `sub_42D260` (0x42D2BA) once the caution's state is not 1, and by every placement (`sub_4304B0`, 0x4305D0).
- The slot holding the partner, whatever its relation, keeps the gap (`sub_4251F0`) with the margin 2 m, on the slot's speed difference along my heading, the lateral weight 2 when the other has an imposed latitude (its 0x5740 not 0) else 0, as with the approach of the stall (0x57A0): ahead (relation 2) on B, before the decision; alongside with my nose ahead (relation 0) on A; alongside with my nose behind (relation 1) on A, only without the approach; behind (relation 3) on A, only with my current waypoint off the pit branch (0x5988 = 0). Behind, the slot's d is negative and the gap keeping's e = d − (L_o + μ + 2) is under 0: the ceiling A falls to v + e. A car that got past its partner after the caution was called drops back behind it: the frozen order is given back.
- Only with `FreezeOrder` (among the installed series: `NSCRS06.rfm`, not `OWChallenge06.rfm`).

### 8.2 The very slow player's bonus (0x57D0), read, not ported

- r (0x57D0) is the waypoint step's (`sub_425CC0`, 0x426610–0x42668E, every car, the human player's included): the 3D speed 0x57C4 over the reference speed 0x57D4, set to 1 above 40 m/s and held to 1 at most; the clock 0x57E4 kept while r is over 0.8. The reference speed is the table speed at the waypoint's racing-line radius (+0x108, `sub_59A3B0(radius, 1)`) times the pace 0x5930, at most 70 m/s; in the pit lane 0.75 × the lane's limit; in state 10 or a phase 3 of `dword_9C8150`, 0.9 × another limit; when it rises, by at most half the largest gain of speed in a step above 15 m/s (0x57D8). The placements set r to 1 (`sub_42D560`, `sub_425AC0`).
- In `sub_42D9D0` (0x42EE7E), when the other is the player's car (`sub_47FC20`) and its r is 0.4 or less: each free distance + 200 (1 − r), V = max(5, V_c), and the timers, ρ, the crossing and the corner indicator skipped.
- Not ported: the port runs no waypoint step for the human player (its r has no source). The race 043 does not show it: when the player's car's engine failed on lap 5 the nearest car was 550 m behind.

### 8.3 The held bounds of the side by side (0x5704, 0x5708): no effect

- `sub_4318C0` calls, in each tick, the bounds `sub_427F30` then the pack `sub_430A90`. `sub_427F30` begins by writing the held bounds: the last tick's final bounds 0x56FC + 0.1 and 0x5700 − 0.1 (0x427F36–0x427F5B). `sub_430A90` reads them at its start, before the slots (0x430D38–0x430DA6: crossed with both side timers running, both at their middle; then raised and lowered by the primitives). The branches of the side by side in `sub_42D9D0` write the bound they have just set into them (0x42E2CE, 0x42E42A), after that read; no reader follows before the next tick's `sub_427F30` overwrites them. Those two writes have no effect: the port's held bounds (the step's final bounds ± 0.1) are the game's. Nothing to port.

### 8.4 The gap keeping against the race 043

- The scoring stream's positions are one AI tick ahead of the telemetry's clock: the player's own scoring position is its telemetry position 0.025 s later, in every row of 043. The gaps are measured with the other cars' positions taken 0.025 s earlier.
- Read again: `sub_4251F0` (the disassembly of its root at 0x42534C–0x425477: the root returned into the argument slot, τ_r = τ − len(W₀)/v, V* = v_o − R(W) + v − 1), `sub_420DE0`, `sub_421210` (the slot's acceleration trend is the other's 0x57C8), `sub_425CC0` (0x57C8 = 0.2 (|V + A| − |V|), A the 40 Hz object's acceleration of its last pass: the force summed in the pass over the mass, `sub_598880`), the tick's order (`sub_4625A0`: every car's waypoint step, the running order, every controller `sub_4318C0`, then every car's physics in `sub_4441B0` → `sub_443F20` → `sub_5A7520`): as the port.
- **The drafting term (`sub_593CF0`)**, found: (V_l² − (V_l − W·a)²) k_t / m, V_l the car's speed along its axis a, W its wake (air) vector, k_t the tables' drag coefficient (0x37F4): the drag the wake takes away. The game subtracts it from the deceleration at each step of the braking walk (`sub_429D50` at 0x42B003–0x42B018, so from b = 0x3E98 too), from the coast band of the pedals (`sub_4217B0`) and, with several driving lines, a quarter of it from V_c (`sub_42D9D0`). The port takes none of it (0 alone, so the comparisons with the car alone never showed it). In a wake it lowers the walk's deceleration: the walk brakes sooner and the gap keeping's safety distance (β ∝ 1/b) is longer. Not ported here (the sign convention of W·a and each of its readers to settle).
- **The drafting term settled and ported** (27 November 2026, copy `p2_ai8`, the disassembly of `sub_593CF0` at 0x593CF0–0x593D3A): a is the third column of the object's matrix (+0x287C, +0x2888, +0x2894: the matrix by rows at +0x2874, so the car's z axis in the world), V_l its velocity's component along that axis (+0x28C4, the third of the velocity in the car's axes at +0x28BC), W the mean of its two wake samples (+0x3308, world air speed), k_t × (1/m) the object's +0x37F4 and +0x28DC; V_l and W·a are taken along the same axis, so V_l − W·a is the air's speed along the car and the term, the drag the wake takes away, is positive for a car in another's wake and 0 for a car alone (W = 0). Its three readers: the braking walk's step (0x42B00F: the step's deceleration less the term, the first step's into b at +0x3E98 while it is unset), the pedals' coasting band (`sub_4217B0` at 0x42181E and 0x421858: k_t V_l² / m less the term, at least 0.05) and, with more than one driving line (+0x3EB4 over 1) and V_c over 0.0001, V_c less 0.25 × the term (`sub_42D9D0` at 0x42E9CB). Port: `ai.c` `drafting` (the controller and the walk, through `WalkIn.draft`), `plan_walk`, the pedals' block, the pack's V_c.


## 9. Complement of 23 November 2026 (night): the human player in the pit lane, and the car following a car that slows down in the lane [H]

Seen by the user in the port: "in the pit lane I am often hit when I slow down to turn into my stall; the cars do not
brake soon and hard enough". Copy `p2_jerks` (outputs `lf01.txt` to `lf03.txt`, with `j4.txt`: `sub_42D9D0`, `j5.txt`:
`sub_425CC0`, `st09.txt`: `sub_55D530`).

### 9.1 The human player is seen in the lane as any car

- **Active.** The neighbours' selection (`sub_422720`) takes only the vehicles whose byte +0x5F08 is set. It is 1 when
  the vehicle is made (`sub_481720`) and `sub_441F80` computes it again at every frame: 1, except for a vehicle whose
  driver type (+0x1FB4: 0 the local player, 1 the AI, from `sub_425CC0` and `sub_560290`) is 2 or 3 without +0x5F07
  (`sub_47FB90` sets it). The local human player is therefore always active, in the lane and at his garage included.
- **Waypoint step.** `sub_4625A0` calls `sub_425CC0` for every vehicle of the list (`dword_756A78`), the human player's
  included, before the controllers. For him too: his current waypoint follows the branch he drives on; his current
  branch (+0x5988) is copied; he is registered in the lane's register (`sub_55DA60(1, 1)`) when it goes from 0 to 1 and
  unregistered when it is back to 0; his place on the lap (+0x5974) and his acceleration trend (+0x57C8) are updated.
  The "not the AI" branch (type other than 1) stops before the end of the step: the human player posts neither the
  lane's braking mark (`sub_4325A0`, 0.25 s) nor the AI's slow car mark (`sub_4237E0(0)`).
- **The pack** (`sub_430A90`). A slot is left aside only when its car is within √3 m of its garage spot (`sub_4245B0`:
  `sub_482E80` against the car's point R, `sub_595520`) or of its stall (`sub_424630`: `sub_482E30`), when it has no
  waypoint in my window (`sub_4246B0`: the nearest of the 20, on its road ± 2.5 m), or when it was more than 7 m behind
  at the tick before and is slower. No test of the driver's type nor of the lane. In the lane (my state 9 on branch 1,
  `sub_42D9D0`), the human player ahead of me is therefore followed by the file at 7 m and, during the approach of my
  stall (+0x57A0), by the gap keeping, as an AI car is. His lateral weight is 0 (his imposed latitude +0x5740 is written
  by the AI's controller only), his file counter (q, +0x5AC0) and his bounds counter (n_b, +0x5990) are 0 (he does not
  run the pack).
- **The register** (`sub_55D530`, the permission to leave the stall and to leave the garage). Each entry of the register
  whose current branch is not 0, from −55 to 0 m behind along the lane, in neither state 12 nor 13, above 2 m/s, holds
  the car. The human player is in it while his waypoint is on branch 1, as is the player's car handed to the AI.

### 9.2 Behind a car that slows down or stops in the lane

- **The ceilings' floor** (+0x3E70) is set at every tick by `sub_42C020`: 5.0 (0x42C05A, `flt_674044`), then in the state
  8 only 0.9 × Vp (0x42CA11: `flt_9D4B6C` × `flt_673930` = 0.9). In the lane (state 9) it is therefore 5 m/s.
  `sub_422610` (lower A, lower B) keeps max(x; +0x3E70).
- **The file** (the other ahead, within 1.5 m across): A ≤ max(v_o + d′ − 7; 5), d′ the larger of the straight gap and
  the gap along the lane. **The approach of my stall** (from the branch's first waypoint on, going in) adds the gap
  keeping (`sub_4251F0`) with the 2 m margin, onto B (ahead) and onto A (ahead, and alongside with my nose ahead), at the
  same floor of 5 m/s.
- **The braking walk** reads no other car. The lane's braking mark is posted only by an AI car braking harder than
  5 m/s² above Vf; the human player posts none.
- **The pedals**: pass A, full brake as soon as A < v − max(dt; 0.5 − 0.02 q) (`spec_speed.md` §3.4).
- **Consequence**: an AI car following in the file a car that stops on the lane's line brakes with it as long as
  v_o + d′ − 7 is above 5 m/s, then keeps 5 m/s: nothing stops it behind, it touches it at 5 m/s at most (about 2.5 m
  between the boxes of two cars of 4.5 m at d′ = 7 m). A car turning toward its stall (1.5 m or more across) leaves the
  file: only the approach's gap keeping still holds the follower, ahead; alongside with the nose ahead (relation 0) no
  ceiling B is set.

### 9.3 The port before (rfvita 04f7191)

- `race.c` `step_field` gave the human player's car to the AI only out of the pits (`g_in_pits` 0, from the `XPITIN` line
  to the `XPITOUT` line and at the garage): in the lane no AI car saw him (neither the pack, nor the file, nor the gap
  keeping). That is the collision the user saw: the AI car following him kept Vp up to him.
- The permission to leave the stall and to leave the garage looked at the human player on the track (out of the pits) and
  never in the lane; the player's car handed to the AI was not in it.

### 9.4 Port (rfvita, branch `lanefollow`, 23 November 2026): the game's rule

- `race.c` `step_field` gives the AI the human player's place while he drives, the pit lane and the garage included, and
  `push_race_control` tells it whether he is in the pits (`AiRace.player_in_pits`). `ai.c` `ai_tick` keeps two places:
  the pack's (`drive_pos`, everywhere) and the other rules' (`player_pos`, on the track only, as before: the caution's
  file, the formation, the wake, the slow player's marks).
- The pack (`gather_near`) takes the human player in the lane, except with his point R within √3 m of his garage spot or
  his stall (`pl_parked_now`). His acceleration trend (+0x57C8) is computed in the lane too.
- The lane's register (`lane_busy_behind`, leaving the stall and the garage) takes the human player when the waypoint the
  running order gives him is on branch 1 (`pl_register`), and no longer when he is on the track; the player's car handed
  to the AI enters it as an AI car.

### 9.5 The port's choice `~AI Careful In Pit Lane` (1 on the PC and the Vita; 0 the game's rule alone)

The user's request: that the AI cars pay much more attention to the car ahead of them in the lane. With the game's rule
(§9.4) the following car brakes with the player, but the floor of 5 m/s (0.9 Vp before the `XPITIN` line) still takes it
into a car that stops or turns toward its stall.

- **Where**: an AI car on the pit branch going in before the `XPITIN` line (the game's state 8) or in the lane under its
  limit (state 9), behind any car in its path ahead: AI cars, the safety car, the player's car (human or handed to the
  AI).
- **In its path**: ahead of its place along its heading, within 80 m, and less than the half widths of the two cars plus
  0.5 m apart across the lane (the latitudes at our waypoints). A car within √3 m of its garage spot or its stall (which
  the game's pack ignores) counts only while its side is in the path, without the 0.5 m: a car put away in its box beside
  the lane never holds the lane, a car left across the lane's line is not driven into.
- **The speed** (ceiling A, without a floor): Gipps' safe speed behind a car braking at its limit:
  v ≤ √((b′τ)² + b′(2(s + T) − vτ)) − b′τ, with s = d − 7 m (the game's file distance, place to place), b′ = b/2 (half
  of the deceleration b of the car's walk, at least 6 m/s²), T = min(v_o²/2b; D) the other's stopping distance at the
  deceleration b, or the distance D to its stall's lane point when it heads there (its stop asked, in the lane; for the
  human player, the stop state 2 `race.c` gives), τ = 0.1 s (a tick to read the other, three for the pedals' (3, 2, 1)/6
  smoothing).
- **At a standstill**: the ceiling is 0 at 7 m; under 0.5 m/s the brake 1 holds the car (as the shared stall's wait). It
  goes on when the car ahead goes on or leaves its path.
- **Why these values**: 7 m is the game's file; b/2 leaves the other half of the braking (which pass A of the pedals
  gives in full as soon as the ceiling is under the speed) to a car ahead braking harder, to the reaction and to the
  smoothing; 0.5 m of side clearance; 80 m cover the stop from the lane's limit (27.8 m/s on b/2 ≥ 6 m/s²: 64 m). Gap
  kept at equal speeds: s + T ≥ v²/2b′ + 1.5 vτ, about 1.2 s at 80 km/h and 1.4 s at 100 km/h.

### 9.6 Tests (PC, `--Headless`, sound at 2 %, copies of the smoke's `UserData`, `race drive log nopad steps=1 rfm=OWChallenge06.rfm opponents=21 laps=20 lanelog aifuelat=120,3 lanefollow=B,G,1`)

The word `lanefollow` (a port tool): the player put on the pit branch before the `XPITIN` line when an AI car going to a
stall past his comes behind, then driven as the user drives (the lane at the limit less 0.5 m/s, a hard braking down to
3 m/s, the stall). Before: rfvita 04f7191 with the tool alone; the game's rule: the choice at 0; the choice: at 1.
(gap = between the boxes along the following car's heading; contacts = records of the player's pass with that car.)

| | Brianza_JR (no stubs) | Montreal_GP | Toban_Long |
|---|---|---|---|
| before: gap when he brakes; the follower brakes | 7.6 m; never for him | 3.3 m; already (lane entry) | 3.9 m; 2.25 s later |
| before: first contact | 27.5 on 15.7 m/s; 120 contacts, J 1515 | 19.8 on 12.7; 219, J 2049 | 22.0 on 13.6; 436, J 2632 |
| game's rule: the follower brakes | 0.32 s later, 10.2 m/s² | at once, 8.6 m/s² | 0.12 s later, 9.6 m/s² |
| game's rule: first contact | 4.8 on 2.8 (the floor); 56, J 415 | 19.8 on 12.7 (before `XPITIN`); 84, J 2049 | 4.8 on 2.8; 43, J 431 |
| choice: gap when he brakes; the follower brakes | 33.9 m; 0.57 s, 12.8 at most | 22.2 m; 0.03 s, 13.2 | 24.4 m; 0.68 s, 12.4 |
| choice: smallest gap; contacts | 3.55 m; 0 | 3.23 m; 0 | 3.33 m; 0 |

Before, the AI car pushed the braking player 99 to 212 m past his stall and his stop was never served; with the game's
rule and with the choice he is served at his stall.

Whole races (Brianza_JR, 21 AI, the player at the monitor, before / choice at 1): 30 laps with `aifuelat=300,4` (a stop
each): 21 / 22 stops (the extra car fuels again later, the race having diverged), 21 cars finished and put away in
both, from the `XPITIN` line to the stall 8.3 / 8.5 s on average, 9 / 6 contacts between cars in the lane; 8 laps with
`aipit` (all 21 at once): 21 stops and 21 cars put away in both, from the line to the stall 19.6 / 18.7 s on average
(44.5 / 41.6 at most), but the last ones cross the line up to 8 s later (they space out on the branch before the line)
and two finish a lap down; 48 / 22 contacts between cars in the lane. No car blocked in the lane.
