# Behaviour specification: the AI's PACK (rFactor 1, rFactor.exe)

Clean-room note. It describes **what the "pack" block does**: perception of the neighbours, side by side, following, overtaking, slipstream, special cases. It is written in prose and formulas, not in code.
The addresses `sub_XXXXXX` and the offsets `0xNNNN` serve only as **landmarks**. The offsets are those of the vehicle/AI object (the same object).

Main landmarks:

- `sub_4318C0`: AI tick per car.
- `sub_422720`: selection of the 5 neighbours.
- `sub_430A90`: driver of the pack, once per tick.
- `sub_42D9D0`: decision for one neighbour.
- `sub_4251F0`: gap keeping.
- `sub_428A00`: anti-contact in the caution states.
- `sub_425820`: slipstream (multi-line).
- `sub_423890`: line change request.
- `sub_422610`, `sub_422680`, `sub_4226D0`: speed caps and lateral bounds.
- `sub_431FC0` and `sub_431E40`: "free distance" table.
- `sub_422CC0`: yielding.
- `sub_42B5B0` (every 5 s) and `sub_42D260`: preferred line.
- Consumers downstream: `sub_421FF0` (lateral) and `sub_426D90` (pedals).

---

## 1. Triggering

- **Frequency**: the AI tick is fixed at `dt = 0,025 s` (40 Hz, field `0x583C`). All the cars are processed one after the other, in the order of their index. A car processed later therefore sees the state already updated of the cars processed before it in the same tick (timers, overtaking side, etc.).
- **Who**: only the cars driven by the AI (vehicle flag `+0x1FB4 == 1`). The selection of the neighbours (`sub_422720`) runs for any car, but the decision (`sub_430A90`) runs only for the AI.
- **When in the tick** (`sub_4318C0`):
  1. The caps are reset: **cap A** `0x590C` = 500 m/s; **cap B** `0x5848` = 999,999 m/s. The step towards the line recomputes `0x573C`.
  2. Selection of the neighbours (`sub_422720`).
  3. Line and speed (`sub_429D50`).
  4. Lateral bounds of the road (`sub_427F30`).
  5. **PACK** (`sub_430A90`).
  6. If the vehicle has the flag `+0x5F0C` (special mode, see Uncertainties), both caps take back their value from before the pack: the pack has no effect on the speed.
  7. Lateral (`sub_421FF0`), then pedals (`sub_426D90`), then the target `0x5AAC` is capped by B.
- **Per neighbour**: the decision is replayed for each of the 5 slots, **at each tick**. The manoeuvre decisions are however "held" in time (see 4.7).
- **Every 5 s** (`sub_42B5B0`, through `sub_4316E0`): decay of the advantage memory per opponent, and draw of the preferred line (at most every 360 s, multi-line only).

## 2. Inputs

### 2.1 File keys

| Source | Key | Role here | Default (code) |
|---|---|---|---|
| AIW | `AIDraftStickiness` | Bonus of faithfulness to the current slipstream target (4.10) | **4.0** (the shipped AIWs write `(4.0000)`) |
| AIW | `drivinglines` | Number of lines `N` (field `0x3EB4`). `N = 1`: lateral bounds and following by gap. `N > 1`: line changes and slipstream. | **1** (36 AIWs out of 37 are 1; Jacksonville500 is 2) |
| AIW | `ultracarefulyellow` | If 0, a very slow car ahead makes the car go into state 22 under caution (4.13) | **0** |
| AIW | `LaneSpacing` | Gap between lines 7 and 9 (geometry of the lines, outside the block) | 4.5 m |
| AIW | `wp_width` / widths | Left and right road edges of the waypoint (`+0x90` / `+0x94`): off-track test and free-distance table | — |
| AIW | `wp_branchID` | Branch 0 track, 1 pit lane (`0x5988` = branch of the current waypoint) | — |
| Talent | `Aggression` → `a` (`0x5898`) | Everywhere (margins, durations, thresholds) | 1.0 before the reading of the talent |
| Talent / form | current pace `P` (`0x5930`) | Test "I am faster" | — |
| PLR | `AI to AI Collision Rate` | **Not read by this block.** Integer setting 1 to 40, default 20, "Detection rate per second for AI": frequency of AI–AI collision detection on the physics side. | 20 |

### 2.2 Derived quantities (set at the creation or at the reading of the talent)

- `0x5880` = **4 − a** (m). It is the release distance of the side by side and the base of the following margin.
- Floor of the caps `0x3E70` = **5 m/s** at the reset. Other blocks can change it, for example in the pit lane.
- Length `L` (`0x3ECC`) and width `Wc` (`0x3ED0`): longitudinal and transverse extents of the vehicle's box (differences max − min of the collision box).
- `V_min` (`0x5874`): the speed of the slowest corner of the track, set by `sub_428730` (the minimum of +0xD0 over branch 0). Corrected on 22 November 2026: this said "Top speed `Vt`", wrongly (`spec_speed.md` §3.2 and its uncertainty 5; `spec_peloton2.md` §1.6 writes the same formulas with V_min); below, `Vt` reads V_min.

### 2.3 Race state read

- Game phase → AI state (`sub_427E40`):
  - phases 0, 2, 4 → state 0;
  - phases 1, 3 → state 17 (formation) or 25 (rolling start, according to the start type);
  - phases 5, 7, 8 → state **6** (normal race);
  - phase 6 → state 21 (full caution).
- States met here: 6 race; 8 on the way to the pits; 9 in the pit lane; 14, 17, 21, 22 caution or neutralisation; 24, 25.
- Global **yellow flag state** (initialised to −1). Value 1 = "caution pending" (no overtaking), provided that a global flag goes with it. Inferred, see Uncertainties.
- Session type (5 and 7 tested), laps (`0x3CF8`), rank in the standings: used only by the yielding rule (4.14).

### 2.4 Quantities given by the other blocks, read here

| Notation | Field | Meaning |
|---|---|---|
| `v` | `0x57C4` | scalar speed |
| `λ` | `0x5744` | current latitude on the track |
| `λ_line` | `0x573C` | latitude of the followed line |
| `δλ_off` | `0x3EA0` | current lateral offset |
| `H` | `0x56E4` | smoothed speed margin of the planner: target − planned, minimum over the braking walk, smoothed (2; 1.5; 1)/4.5 |
| `b` | `0x3E98` | available braking deceleration |
| `a_m` | `0x3E9C` | available driving acceleration |
| `r` | `0x57D0` | ratio speed / expected speed, ≤ 1, and 1 above 40 m/s |
| `acc` | `0x57C8` | 0.2 × (‖v + accel·1 s‖ − v), an acceleration trend |
| `κ` | `0x3ED8` | signed corner indicator of the planner (double) |
| `s` | max(`0x3E7C`, `0x3E80`) | use of the grip, 0 free, 1 at the limit |
| `F` | `0x37FC` | performance coefficient of the vehicle, physics (see Uncertainties) |
| `d_coast` | `0x28E0 × 0x37F8 × 0x28C8²` | drag deceleration when coasting |
| `A_asp` | `sub_593CF0` | slipstream term of the physics: the part of the drag removed in a wake |
| — | waypoint `+0x00` | profile speed |
| — | waypoint `+0x7C` | segment length |
| — | waypoint `+0x88` | distance on the lap |
| — | waypoint `+0xB8` | curvature of the dry line (1/m) |
| — | waypoint `+0x144` | heading of the waypoint |

## 3. Internal data

### 3.1 The 5 neighbour slots

Each slot is 120 bytes long, from `0x3F08`. It contains:

- the other car;
- the horizontal distance²;
- the other's waypoint;
- its relative geometry (4.1).

### 3.2 The memory per opponent

There is one record **R[o]** per opponent. It is 52 bytes long, at `0x4164 + 52 × index(o)`, and lasts the whole session. Its fields:

| Field | Name | Role |
|---|---|---|
| +0x00 | `t_tight` | clock that advances by 5·dt at each tick where one slows down behind it |
| +0x04 | `beside` | flag "seen side by side" |
| +0x08 | `mode` | 1, or 2 with a 1 % chance at the moment it becomes the slipstream target (glued following) |
| +0x0C | `t_start` | start of the period of continuous advantage |
| +0x10 | `t_decision` | −1 = no decision |
| +0x14 | `manoeuvre` | 0 nothing; **1 overtake on the high side**; **2 overtake on the low side**; 5 it is behind; **16 follow**. The codes 3, 4, 7, 8 are handled if they are present, but no path of this block sets them. |
| +0x18 | `t_opportunity` | overtaking opportunity window |
| +0x1C | `advantage_max` | maximum of the accumulated advantage |
| +0x20 | `advantage` | accumulated advantage |
| +0x24 | `t_cont` / "blocked" counter | see the box below |
| +0x28 | `v_o` | stored speed of the other |
| +0x2C | `d` | stored longitudinal distance |
| +0x30 | `relation` | 0 to 3, see 4.3 |

> **Beware of the field +0x24.** The following by gap (4.9) writes `t + 0,5` there. The multi-line following (4.10) adds and removes `dt` there. The binary really shares this slot: to stay faithful, keep a single variable.

### 3.3 The car's own states

- Lateral bounds `λ_max` (`0x56FC`) and `λ_min` (`0x5700`): recomputed from the road at each tick (edge ± 2 m), then tightened by the pack.
- "Held" bounds of the previous tick `λ_max^prev` (`0x5704`) and `λ_min^prev` (`0x5708`): they are the bounds of the tick before ± 0.1 m.
- Road bounds `R_min` / `R_max` (`0x5720` / `0x571C`).
- Side timers:
  - `T_bas` (`0x5994`): "a car is on my latitudinal left (low λ side) until t";
  - `T_haut` (`0x5998`): the same on the high λ side.
- Overtaking side `σ` (`0x5A8C`, −1, 0 or +1). It expires at `0x5A90`.
- Tick flag `σ_tick` (`0x572C`): set back to 0 at the start of each tick.
- Rank in the queue `q` (`0x5AC0`): set back to 0 at each tick of the pack.
- Counter of tightened bounds `n_b` (`0x5990`): set back to 0 at each tick.
- Caution partner `0x5ACC` (points to an R).
- Slipstream target `0x5AC8`. Associated fields:
  - `0x5AC4` (refresh);
  - `0x5954` (no change of target before);
  - `0x596C` (random delay);
  - `0x599C` (no line change before);
  - `0x5958..0x5964` (4 samples of the player's latitude).
- Free lateral gaps (multi-line): `G_f_high` `0x5AD0`, `G_r_high` `0x5AD4`, `G_f_low` `0x5AD8`, `G_r_low` `0x5ADC`. They are set back to 99,999 at each tick, and the values of the previous tick stay in `0x5AE0..0x5AEC`.

### 3.4 Primitives on the caps and the bounds

- `lower_A(x)`: `A ← min(A, max(x, 5))`.
- `lower_B(x)`: the same on B. The floor of 5 m/s applies to both.
- `lower_λmax(x)`: if `x < λ_max`, then `λ_max ← max(x, λ_min)`. The primitive returns "changed" (1) or "stopped" (2).
- `raise_λmin(x)`: symmetric.
- Each time one of these two bounds changes during an **overtaking execution**, `n_b` increases by 1.

## 4. Behaviour

### 4.1 Perception: who, where, how many (questions 1)

**Selection** (`sub_422720`, at each tick):

- The list of the vehicles is sorted by distance on the lap. It starts from oneself and walks **alternately one car backwards and one car forwards**, in track order.
- Only the active cars (`+0x5F08`) are taken, not oneself.
- Each candidate is inserted into 5 slots sorted by increasing **horizontal distance²** (x, z).
- It stops:
  - when 5 cars are kept;
  - or when the backward walk meets the forward walk, or when a list runs out.
- The backward walk is no longer consulted after **2 insertions** that came from behind. So at most 2 neighbours behind (in the sense of the track order), and the rest ahead.
- **Complement of 23 November 2026** (`spec_peloton2.md` §7.1): every local car is active, the ones in their garage included: a parked car takes a slot (and is not measured, below). The slots' fields (d, y, ...) are written only for a measured slot and are kept otherwise; several readers take all five as they stand.

**Filters** (`sub_430A90`, per slot):

- A slot is ignored if the distance² is at least **12,000 m²** (radius ≈ 109.5 m).
- It is ignored if the other is parked less than √3 m from its garage slot or from its place at the pit.
- It is ignored if the other has no "waypoint of the other". This waypoint is searched among the 20 waypoints of my aiming window (the current one and the next 19): it is the nearest to its position (3D distance to the point `wp_pos`). The other must be laterally within the road ± 2.5 m of this waypoint (`wp_width` on both sides), otherwise no waypoint. A car behind me therefore receives my current waypoint.
- It is ignored this tick if, **at the previous tick**, it was more than **7 m behind** (d < −7) **and** it is slower now (Δv_h < 0).

**Geometry per neighbour** (updated at each tick):

- My unit heading `h = (h_x, h_z)` is `0x5854/0x585C`. With `Δx`, `Δz` = position of the other − mine:
  - `d = Δx·h_x + Δz·h_z`: longitudinal, positive = ahead;
  - `y = Δx·h_z − Δz·h_x`: lateral in my frame, oriented like the latitude (y > 0 ⇔ high λ side).
- `λ_o` = latitude of the other at the **waypoint of the other**: `(pos_o − P_wp)·perp_wp`. `Δλ = λ_o − λ`.
  - Exception: if I am in the pit lane and it is on the track, `Δλ` takes the value `y` of the previous tick.
- `v_o` = speed of the other projected on the track direction of its waypoint.
  - If **my** state is 8 (on the way to the pits), its acceleration × 1 s is added to it.
- `λ̇_o` = lateral speed of the other in the track frame.
- `Δv_h` = (speed of the other projected on my heading) − v.
  - In the "ahead" case (4.6), it is replaced by `Δv_p = v_o − v`.
- `acc_o` = its acceleration trend.
- Notations: `W = ½(Wc_me + Wc_o)`, `L_o` = its length.

**Window of interest** (`sub_42D9D0`, for each kept neighbour):

- Gap along the lap `g` = distance on the lap of its waypoint − mine, brought back into ± ½ lap.
  - If `g ≥ 0`, the distance already covered since my waypoint (`0x586C`) is removed, floor 0.
- Distance of interest:
  `D = max(20 − 10a ; k·(1 − 1,3·(v_o − v))·(2 − a) + 2·n_b(o) + 0,15·v + 5·(2 − a))`,
  with `k = max(1 ; (125 − g)·v·0,00056)`.
  - `n_b(o)` is the other's counter of tightened bounds: a car already in a fight draws more attention.
- The car is processed only if `g ≤ 1,75·D`. The cars behind always pass: g ≤ 0, or g = 0 when they received my current waypoint.
- It is processed only if the headings of the two waypoints differ by at most **0.8 rad**.
- It is processed only if it is **on the track**: `λ_o ≤ right_edge + 1,5` and `λ_o ≥ −(left_edge + 1,5)`, edges read at its waypoint.

**Overtaking constants** (for this neighbour):

- Lateral clearance to take: `C = 1,5·W + 1 − a + 10·|κ_dry(wp_o)|`.
- Short version: `C' = 1,5·W − a`.
- Storage: `R.v_o ← v_o` and `R.d ← d`.

### 4.2 States that short-circuit the pack

- **My state 17, 21, 22 or 14** (caution, neutralisation): only the **anti-contact** (4.13) applies.
- **My state 24 or 25**: nothing at all.
- **If the other is in state 8 (it comes into the pits) and not me**: my preferred line becomes **9** (high λ side, opposite to the pit line 7), and the next random draw of a line is pushed back to **t + 90 s**.

### 4.3 Relative classification (`relation`)

With `d` and `y` above, `L_me` my length and `L_o` its own:

- **3 "behind"**: `d ≤ −L_me`.
- **1 "alongside, nose behind"**: `−L_me < d ≤ 0`.
  - Exception if the other is **the human player**: it is classified 3 (treated as behind) as long as `d ≥ −0,8·a·L_me`, and 1 only beyond.
- **0 "alongside, nose ahead"**: `0 < d ≤ L_o` **and** `|y| ≥ 0,6·W` (the flanks are separated).
- **2 "ahead"**: `d > L_o`, **or** `0 < d ≤ L_o` with `|y| < 0,6·W` (overlap in the axis: imminent contact).

### 4.4 Side by side: side timers and lateral gaps

**Flag `R.beside`**:

- It is set when the relation is 0 or 1.
- It is removed when `|d| > (4 − a) + L_o`.
- As long as it is set, at each tick:
  - if `0,25·W < y < 2,75·W`, then `T_haut ← max(t + 1, T_haut(o) + 1)`. The "+1 on its own timer" propagates the chain: three abreast, the timer of the first lasts longer;
  - if `−2,75·W < y < −0,25·W`, then `T_bas ← max(t + 1, T_bas(o) + 1)`.

**Free lateral gaps** (only if N > 1), for any car such that `0,75·W < |y| < 7`:

- High side if `y > 0,5`, low side if `y < −0,5`.
- Ahead (d > 0):
  - `G_f_side = 0` if `d ≤ L_o` (overlap);
  - otherwise `G_f_side = min(G_f_side, d − L_o)`.
- Behind (d < 0):
  - `G_r_side = 0` if `d ≥ −L_me`;
  - otherwise `G_r_side = min(G_r_side, −L_me − d)`.

**Effects of the timers**, at the current tick and the next ones (consumed by the other blocks):

- **Held bounds** (`sub_430A90`, before processing the neighbours):
  - if `t < T_bas`, then `raise_λmin(λ_min^prev)`: I do not get closer to the car on my left;
  - if `t < T_haut`, then `lower_λmax(λ_max^prev)`.
  - If both are active and `λ_max^prev < λ_min^prev`, both take their mean.
  - If the bounds cross, they are set back to `0x5730 ± 2 m`.
- **Lateral** (`sub_421FF0`):
  - while `t < T_bas` and the aimed position is below `λ_min`, the offset is pushed towards the bound at the rate `max(current step ; 0,075 × gap)`;
  - the same above `λ_max` with `T_haut`.
- **Lines**: a line request towards a timed side is refused, unless it is forced (4.12).
- **The other cars**: an overtaking of this car on the timed side is penalised (4.7).

### 4.5 Car alongside (relation 0 or 1): leaving room, moving aside (question 4)

**Careful lateral measure.** For relation 1, the one of `Δλ` and `y` with the smaller absolute value is taken, with the sign of `Δλ`. For relation 0, `y` is taken.

**"No-drift" cap** (relation 1, if `λ + Δλ` is on the track):
`lower_A(v + Δv_h + 10 + 1,25·|Δλ|)`.
It is not allowed to get away by more than 10 m/s relative to it.

**Not enough room to stay alongside** (relation 0, nose ahead):

- If the other is on the high side and `λ_o − ρ_low·C < R_min`, then `lower_A(v_o − 0,2)`. I drop back behind it.
- Symmetric on the low side, with `λ_o + ρ_high·C > R_max`.
- `ρ_high` (`0x5840`) and `ρ_low` (`0x5844`) are the fractions of available room on each side, from 0 to 1. They are 1 when there is at least the half-road on that side, and they decrease by at most 0.05 per tick. They are 1 during a line change.

**Moving aside**, if the car is clearly alongside: `0,5·W < |lat| < 2,75·W` (with lat = Δλ for relation 1, y for relation 0).

- The timer of that side is restarted as in 4.4.
- What follows depends on N. If the other is on the **high side**:
  - **N = 1**: `lower_λmax(λ_o − ρ_low·C)`.
  - **N = 2**: request of **line 7**, fast (rate 0.005), forced, held 5 s.
  - **N > 2**: according to my nearest line `n`.
    - If `n = 9` and my current line is above 7: line 7 (0.0075, not forced, held 20 s).
    - If `n = 10` and current line > 9: line 9.
  - `λ_max^prev ← λ_max`, and the lateral offset is capped: `δλ_off ← min(δλ_off, λ + y − λ_line)`. It never aims beyond it.
- **Low side**: symmetric.
  - N = 1: `raise_λmin(λ_o + ρ_high·C)`.
  - N = 2: line 9, forced, 5 s.
  - N > 2: `n = 7` and line < 9 → 9; `n = 9` and line < 10 → 10.
  - `λ_min^prev ← λ_min`, and `δλ_off ← max(δλ_off, λ + y − λ_line)`.

**Nearest line `n`** (`sub_4230B0`): the one of the five latitudes nearest to my latitude.

| Line | Latitude |
|---|---|
| 9 | path 1 |
| 7 | path 0 |
| 8 | dry (0) |
| 10 | path 1 + 3.5 |
| 6 | path 0 − 3.5 |

**Additional gap keeping** (4.9, towards A, margin 2 m) in two cases:

- relation 1 and this car is my caution partner;
- relation 0 and (partner, or approaching my stall `0x57A0`).

### 4.6 Car ahead (relation 2): preparation (questions 2, 3, 5)

**Caution partner.** If the yellow flag is "pending" (value 1 + global flag) and I have no partner, this one becomes it.

**Gap keeping towards B, margin 2 m.** It applies if this car is my partner, or if I am approaching my stall.

**Effective gap**: `d_e = d − 0,6·a·L_o`.

**Relative speed**: `Δv_p = v_o − v` (replaces `Δv_h`).

**Overtaking candidate.** I am a "candidate" if one of these conditions is true:

- `0,96·F_me > F_o`;
- `0,99·F_me > F_o` **and** `0,92·P > P_o` (I am 8 % faster in pace);
- `t < R.t_opportunity` (opportunity opened by the gap keeping, 4.9);
- the other is **the player** and drives below the speed that the AI computes for it (`0x57C0 < 0x5AAC`).

Then the candidate status is cancelled if `H < 5` (less than 5 m/s of margin: I am at my limit). It will also be cancelled further down if `V_c < −0,1`.

**Overtaking strength** `K = 2·F_me/F_o − 1`. It is **5** during an opportunity.

**Estimated closing speed**:
`V_c = ½·(min(V_profile(wp_o) + H ; v) + v) − v_o`.

It is the speed I can reach at its place, averaged with mine, minus its own. Adjustments:

- If my state is 8: `V_c ← max(0 ; V_c − 3)`.
- If **N > 1** and `V_c > 10⁻⁴`: `V_c ← V_c − 0,25·A_asp`. It is the slipstream term of the physics (effect of `AIDraftStickiness`: no; effect of the physical wake: yes).

**Lateral prediction.** If `V_c > 0,001` and `τ = d_e / V_c < 1 s`, then `λ_o ← λ_o + τ·λ̇_o`. It aims where it will be.

### 4.7 Decision to overtake (question 3)

**Holding of the decisions.** The stored decision (`R.manoeuvre`) is kept as long as it is "held". It is re-evaluated in three cases:

- `R.t_decision < 0`;
- the refresh flag `0x5850` is raised (set at the change of current waypoint, probable) **and** `t > R.t_decision`;
- the decision was **16 (follow)** and (I am a candidate **or** `Δv_p < 0`). `R.t_decision` is then set back to −1: behind a slower car, it re-evaluates at each tick.

The codes 0 and 5 also force `R.t_decision = −1`.

**Re-evaluation**

1. **Restraint on the stored advantage.** If `V_c > 0`, `R.advantage_max > 0,1` and the planner signals a near braking (`0x3EE0 < −15`, or a detected braking waypoint `0x56DC`), then `V_c ← ½·(V_c + min(R.advantage_max ; H))`.
2. `R.t_decision ← t + 1 s`: a "follow" decision is held 1 s.
3. If I am in state 6 on the pit branch: `V_c ← 0,75·V_c`.
4. **Lateral targets**:
   - `λ_low = min(λ_o − C ; λ)`;
   - `λ_high = max(λ_o + C ; λ)`.
5. **Free distance.** For each side, the **free distance** at the aimed whole latitude `k = trunc(λ_target)` is read at the waypoint of the other. It is the cumulated distance ahead of this waypoint up to the first waypoint where the half-edge of that side is at most `|k|` m. Values:
   - from 1 to 7 m on each side (beyond 7 m, the value of 7 m);
   - **500** for `k = 0`, cap 500;
   - precomputed at the load (`sub_431FC0`);
   - **550** if the other is off the track (edge + 1.5 m).

   Written `D_low` and `D_high`.
6. **Blocked side.** For each other neighbour j alongside me (`|d_j| < L_me`): if it is on the aimed side (`y_j < 0` for low, `y_j > 0` for high) and the move `λ_target − λ` goes beyond it (further than `y_j`), the free distance of that side is 0.
7. **Case of the very slow player.** If the other is the player and `r_o ≤ 0,4` (it drives at less than 40 % of the expected speed):
   - `S_side = D_side + 200·(1 − r_o)`;
   - `V = max(5 ; V_c)`;
   - steps 8 to 13 are skipped and it goes directly to 14.
8. **Score per side**, at the start `S = D`.
   - It is penalised by **the other's timer** on the same side: `S_low −= 75·max(0 ; T_bas(o) − t)`, `S_high −= 75·max(0 ; T_haut(o) − t)`. If it already has a car on that side, I do not go there.
9. **Crossing.** If `Δλ < 0` (it is on my latitudinal left), `S_low ×= 1 − 0,2222·min(−Δλ ; 4,5)`. If `Δλ > 0`, `S_high ×= 1 − 0,2222·min(Δλ ; 4,5)`. At a gap of 4.5 m, that side is zero.
10. **Grip**: `S ×= max(0 ; 1 − s)`.
11. **Side of the corner** (only if the AIW has `drivinglines = 1`):
    - if `κ < −0,05`, then `S_high ×= 0,4`;
    - if `κ > 0,05`, then `S_low ×= 0,4`.

    The side of the curve shown by the sign is avoided; probably the outside, see Uncertainties.
12. **My own timers**:
    - if `t < T_bas` and `Δλ > −2`, then `S_low = 0`;
    - if `t < T_haut` and `Δλ < 2`, then `S_high = 0`.
13. **Closing kept**: `V = max(V_c ; K)` if I am a candidate, otherwise `V = V_c`.
14. **Common penalties.**
    - If the other has one of its side timers active, both scores × 0.5.
    - In **state 9** (pit lane), or approaching my stall on the pit branch: both × 0.25. Then:
      - if there is a target stall: −1000 to the high side if the latitude of the stall is ≥ 0, otherwise to the low side;
      - otherwise −400 to both sides.

**Time needed and choice of the side**

- High side:
  - `τ_h = (max(0 ; Δλ + C') + d_e) / V`;
  - `ratio_h = S_high / max(0,001 ; v − Δλ)`.
- Low side:
  - `τ_b = (max(0 ; C' − Δλ) + d_e) / V`;
  - `ratio_b = S_low / max(0,001 ; v + Δλ)`.
- If `V ≤ 0,001`, no side is accepted.
- **High accepted** if `0 < τ_h < 3,5 s`, `S_high > 10` and `ratio_h > τ_h`: there is more time of free road left than time to pass.
- **Low accepted** if `0 < τ_b < 3,5 s`, `S_low > 0` and `ratio_b > τ_b`. The threshold is 0 and not 10: the asymmetry is in the binary.
- If both are accepted, the side with the larger score is taken (tie → high).
- Code 1 (high) or 2 (low), held **`5·a` seconds**: `R.t_decision = t + 5a`.
- Otherwise, **16 (follow)**, held 1 s.

**Immediate cancellations** (after a decision or a held decision)

- **Yellow flag "pending"** and `v_o > 10`: always 16. No overtaking under caution.
- **State 9** and decision 1 or 2, with the other not clearly slower (`Δv_p > −0,5·v`): it follows this tick, without clearing the decision.
- **N > 1**, the other is not the player, I am not a candidate, `P > P_o` and `|y| < 2`: 16. With multiple lines, a small pace advantage does not make the car pull out, it goes through the slipstream.

### 4.8 Execution of the overtaking (codes 1 / 2) and abandon

At each tick as long as the decision is 1 or 2. Low side (code 2); the high side is the mirror:

1. **Abandon if the other accelerates.** If N > 1 and `Δv_p > 1`, then `R.t_decision = −1`: re-evaluation at the next tick.
2. `σ = −1`, valid until `t + a + 1 s`. Effect downstream: the lateral offset towards this side is made at **0.07** per tick instead of 0.025 (`sub_421FF0`).
3. **Yielding** of the other: see 4.14.
4. **Conflict.** If the other is itself already overtaking by this same side this tick (`σ_tick(o) = −1`), it abandons: `R.manoeuvre = 16`, `R.t_decision = t + 1`. Otherwise `σ_tick = −1`.
5. **Overtaking cap** (towards B), if `λ_o` is on the track:
   - if `d ≤ L_o·(1 − 0,5·Δv_p)`: `lower_B(v_o + 1 + κ_l·(0,5·d + 10))`, with `κ_l = max(0 ; Δλ / C)`;
   - otherwise: `lower_B(v_o + max(10 ; 0,5·d))`.
   - On the high side, the factor becomes `κ_l = max(0 ; −Δλ / C)` and the term `(d + 10)` instead of `(0,5·d + 10)`. This asymmetry is in the binary.
   - Reading: as long as I must cross behind it, I do not go faster than it + 1 m/s.
6. **Lateral bound**: `lower_λmax(λ_o − C)`. High side: `raise_λmin(λ_o + C)`. If the bound changed, `n_b += 1`.
7. **Abandon for lack of room.** If `ρ_low ≤ 0,6` (high side: `ρ_high`), `R.t_decision = −1`: re-evaluation at the next tick.

The high side does the yielding after the cap; the low side before. The order has no effect.

### 4.9 Gap keeping (`sub_4251F0`): the basic following (question 5)

**Parameters**: neighbour `i`, margin `m` (m), lateral weight `w_l`, aimed cap (A or B). The Δv used is that of the slot at that moment: `Δv_p` in the "ahead" case, `Δv_h` otherwise.

**Number of cars in the queue**: `n = max(q(o) + 1 ; −0,75·acc_o)`.

**Time factor**:

- `f = n·(1 − d/v)` if `v > 1` and `v > d`;
- otherwise `f = 1`.

**Dynamic margin**: `β = 25·(1,35 − a)·(−Δv)/b`.

- If `Δv < 0`: `μ = f·β`. It grows with the closing speed and the queue.
- If `Δv ≥ 0`: `μ = β − f`.

**Case A: it is not moving away** (`Δv ≤ 0`). Gap beyond the safety distance: `e = d − (L_o + μ + m)`.

- **Too close** (`e < 0`):
  - target `V* = v + e`, that is slowing down by the deficit in 1 s;
  - `R.t_tight` advances by 5·dt.
- **Not too close** (`e ≥ 0`):
  - `(v − v_o)·τ − acc_o·τ² = e` is solved. If the equation has no real solution, or if `acc_o = 0`: no target.
  - Otherwise, it advances along the waypoints ahead of me, with their profile speed, their length and my margin H, until `τ` is used up. It stops at the first "slow" waypoint: profile ≤ 0.9·V_min (`Vt` before 22 November 2026, §2.2).
  - If it ends on a fast waypoint (profile > 0.9·V_min), then `V* = v − (V_profile − v_o) − 1`. I would catch it on a straight line: I slow down by its deficit on the profile.
  - If a corner comes before, no target.

**Application of the target**, if `V*` exists:

- If `V* < v`:
  - `R.t_tight` advances by 5·dt (from max(t, value)). The 2nd advance of the "too close" case is in the binary;
  - `q ← max(q ; q(o) + 1)`.
- Cap: `lower(V* + 5·w_l·max(0 ; |y| − 1,25)/3)`. The lateral term is 0 under a "pending" yellow flag with `v_o > 10`. It **relaxes** the cap if the car is offset.

**Advantage memory**, if `v + a > V*` (the target really slows me down):

- Continuity window of 0.5 s:
  - if `t ≤ R.t_cont`: `R.advantage ← min(R.advantage + 0,01·b ; H)`;
  - otherwise: new period, `R.t_start = t` and `R.advantage = 0,2·b`.
- `R.t_cont = t + 0,5`.
- **Opportunity**: if `H > 15`, `R.advantage > 3` and `t − R.t_start > 2 s`, then `R.t_opportunity = t + 1 s`. It is cancelled (−1) if another neighbour is ahead of me between 0 and `d + 10` m.
- `R.advantage_max ← max(R.advantage_max ; R.advantage)`.
- **Decay every 5 s**, for all the opponents:
  - `advantage_max ≥ 8`: × 0.9;
  - between 4 and 8: − 0.2;
  - otherwise: − 0.1, without a floor.
- The decay runs in `sub_4316E0` (`sub_4318C0` at 0x431A3F, before `sub_42C020`) for every car under the AI's control type whose state is above 4 and which has a current waypoint, **in any session**, except the local player's car (`sub_47FC20`, under the AI too): its `advantage_max` only falls back at a placement. Its clock (0x56F4) is −1 after every placement (`sub_4304B0`) and at the session's AI setup (`sub_430000`), so the first decay comes at the car's first driving tick, then every 5 s (the same block calls the race's form check, `sub_42D820`, in a race only). Every placement also resets each opponent record: `t_tight`, the decision and its time, the opportunity, `advantage` and `advantage_max` to 0, `t_cont` to −1 (`sub_4304B0` at 0x4308A9).

**Case B: it is moving away** (`Δv > 0`). If `ov = L_o + m − d > 0`, then `lower(v + Δv − ov + 6,667·w_l·max(0 ; |y| − 1))`.

### 4.10 Following after decision 16 (question 5) and slipstream (question 2)

**Special case of the pit lane** (pit branch **and** state 9):

- Gap keeping towards A with margin 2 m, if partner or approach to the stall.
- If `|y| < 1,5`: `d' = max(d ; gap on the track between the two waypoints)`, then `lower_A(v_o + d' − 7)`. Single file at **7 m**.
- `R.t_opportunity = R.t_tight = −1`. End of the processing of this neighbour.

**Outside the pit lane**, the entry into following sets `R.t_opportunity ← −1`. The gap keeping below can reopen it in the same tick; at the next tick, the overtaking is then re-evaluated with the strength 5 (4.6).

**A single line (N = 1, the usual case)**: gap keeping (4.9) towards **B**, margin `m = (4 − a)·φ`, lateral weight 1, with `φ = clamp((v − 0.5·V_min) / (1.5·V_min) ; 0 ; 1)` (V_min of §2.2, written `Vt` before 22 November 2026). At low speed the margin is zero; it grows with the speed.

**Several lines (N > 1)**

- **Margin**: `m = −0.15 m` if `R.mode = 2` (1 % of the slipstream targets: glued to the bumper), otherwise `m = (4 − a)·φ`.
- **Gap to close**: `e = d − (m + ((1,05 − a)·q(o) + 1)·L_o)`.
  - If `e ≤ 0`: `V* = v + Δv + 0,5·e`.
  - If `e > 0`: `V* = v + Δv + acc_o + 0,25·e`.
- **Lateral release**: `ω = min(1 ; 0,6667·max(0 ; |y| − 1,5))`, then `V* ← ω·(v + 10) + (1 − ω)·V*`.
- **No sudden braking**: outside the pit branch, `V* ≥ v − 2·max(0,05 ; d_coast)·dt`. When following, it lifts off the throttle, it does not brake.
- If my state is 8 and `V* < v`, then `q ← max(q ; q(o) + 1)`.
- `lower_A(V*)`.
- **"Blocked" counter** `R+0x24`: it gains `dt` if `V* − v < 0,5·max(a_m ; 0,1)` (the cap holds me back), otherwise it loses `dt`.

**Choice of the slipstream target (`AIDraftStickiness`)**

This test takes place if I have a target C, if `t > 0x5954` and if `R.d < 20 m`. Each candidate receives a score `Σ(x) = 1,5·v_x − max(0 ; d_x − L_o)/max(1 ; L_o − 1)`: fast and close is better. The normalisation uses the length of the current neighbour for both.

- If `Σ(current neighbour) > Σ(C) + AIDraftStickiness`, C is dropped:
  - target = none;
  - new change of target forbidden for 2.5 s;
  - the random delay `0x596C` is restored at the end of the processing.

The AIW is 4.0 by default: 4 more "points" (≈ 2.7 m/s of speed at equal distance) are needed to change the car to draft.

**Slipstream itself**: only in **state 6**, and only if `t > 0x599C`.

- **Without a target** and `d < 20 m`: the slipstream is attempted (below).
  - If it succeeds, the target becomes R. `R+0x24 = 0` is set back, `R.mode = 2` with a 1 % chance (otherwise 1) and 4 latitude samples.
  - Refresh `0x5AC4 = t + 0,5`. Without a refresh, the target is forgotten at the end of the pack's tick.
- **With target = R** and `d < 25 m`: `0x5AC4 = t + 0,5`.
  - The other is clearly slower if it satisfies `P·0,94 > P_o` and `d < 15`.
  - **Not clearly slower and not on the way to the pits**: the slipstream goes on; if it fails, the target is forgotten.
  - **Otherwise** (it is slow, or it comes in), the line changes if the other comes into the pits, or if a car is behind me (`d_j < −5`) within 2 m laterally (`|y_j| < 2`; exact edge not checked). Choice according to my nearest line `n`:
    - `n ∈ {7, 10}` → line **9**;
    - `n = 9` → line **7**;
    - `n = 8` → line 7 if `t > T_bas`, otherwise 9 if `t > T_haut`, otherwise nothing;
    - `n = 6` → nothing.

    All these requests are made at 0.0075, not forced, held 20 s. If the request is accepted, no more line change before `t + 10 s`.

**The slipstream** (`sub_425820`) consists in getting onto the **line of the car ahead**.

- **The other is an AI** (or a player under AI control):
  - Same line as mine: success, it stays in its wake.
  - Otherwise, the room on the side where it must go is checked (line of the other < mine, or line 8 → low side; > mine, or 8 → high side). It needs `G_f_side ≥ 0,1 m` (this tick) and `G_r_side ≥ 3 m` (previous tick), otherwise failure.
  - Aimed line = its own, except in two cases where it becomes 9: it is on 10 and I am not on 9; it is on 7 and I am on 10.
  - A random countdown `0x596C` runs. At the arming, it is a random table value + 0.5 s; it decreases by dt. At zero, the line is requested (0.0075, forced, 5 s).
- **The other is the human player** (no line): the mean of its last 4 absolute latitudes `λ̄` is taken.
  - If `λ̄ > 0` and it is not moving away downwards: `σ = +1` and `raise_λmin(λ̄)`.
  - If `λ̄ < 0` and it is not moving away upwards: `σ = −1` and `lower_λmax(λ̄)`.
  - If the bound could not be set: `σ = 0`, failure.

### 4.11 Car behind (relation 3)

`R.manoeuvre = 5` is marked. If it is my caution partner and I am not on the pit branch: gap keeping towards A, margin 2 m. No active defence.

**Defending / blocking**: there is **no** defence logic against a car behind. A car that arrives alongside only produces the reactions of 4.4 and 4.5:

- side timers;
- lateral bounds;
- line change towards the opposite side;
- "no-drift" cap;
- dropping back if no more room.

The aggression plays on:

- the margins (`C`, `0,6·a·L_o`);
- the holding duration of a decision (`5a` s);
- the duration of the overtaking side (`a + 1` s);
- the distance of interest (`2 − a`);
- the release of the side by side (`4 − a`);
- the gap keeping (`1,35 − a`, `1,05 − a`).

There is no "courtesy" in this block. The Courtesy field of the talent is not read here.

### 4.12 Line change request (`sub_423890`), as used here

**Parameters**: line, fade rate per tick, "forced", hold (s).

**Refusal**, in one of these cases:

- a fade still holds (`t < 0x5A9C`);
- N = 1, for any line other than 8. Exceptions: states 21 and 22, or a global flag `byte_B21C94`;
- the counter `0x5818` is more than 4.

**Refusal if not forced**:

- **N = 1**: refusal if the aimed side is timed (`T_bas` / `T_haut`).
- **N > 1**: refusal if a neighbour alongside (`|d_j| < L_me`) is between me and the latitude of the new line.

**If it is accepted**:

- the old line becomes the starting line of the fade;
- the fade goes from 1 to 0 at the given rate: 0.005 → 5 s, 0.0075 → 3.3 s, 0.0005 → 50 s;
- the hold is `t + hold` if it is > 0, otherwise `t + 10,5 − 6,5·a`.

**Preferred line**, outside this block but fed by it:

- With multiple lines, every 360 s, the preferred one is drawn among `{8, 7, 9, 10}` with `rand() % (N + 1)`: 0 → 8, 1 → 7, 2 → 9, 3 and more → 10.
- In state 6, it is applied very slowly (0.0005, 5 s), and only if:
  - no overtaking is in progress (`σ = 0`);
  - no slipstream target is active;
  - no fade is in progress;
  - the destination side is not timed.
- A car on the way to the pits (state 8, N > 1) takes line 7 (0.005, forced, 5 s).

### 4.13 Other rules of the block (question 6)

**Anti-contact under caution or neutralisation** (states 14, 17, 21, 22, `sub_428A00`). It concerns only a car ahead (`d > 0`) and in the axis (`|y| < 1,1·W`).

- Gap keeping towards **B**, margin 2 m, lateral weight 1.
- Change to **state 22** (overtaking allowed under caution) in two cases:
  - it is behind me in the standings: I am lapping it;
  - `ultracarefulyellow = 0`, `0,6·A_me > A_o` (its cap A is very low: slow car) and `v > B`.
- In state 22, the bound `λ_max` is lowered to the latitude of path 0 + 0.5: it passes on the low side.
- **Avoidance**: if `Δv_h < −1,5` and the contact comes in less than 2 s (`d / (−Δv_h) < 2`), 3 m of flank are kept:
  - if it is on the high side, `lower_λmax(λ + y − 3)`;
  - otherwise `raise_λmin(λ + y + 3)`.

**Pit lane**: single file at 7 m (4.10). Overtaking heavily penalised (×0.25, −400 / −1000) and cancelled if the other is not clearly slower. Clarified on 18 November 2026 (evening, `spec_garage.md` §3.10): the file at 7 m and the cancellation belong to state 9 alone; the penalty also holds in state 8 as soon as the current branch is 1 (the approach is set); a car in state 8 on the branch, before the line `XPITIN`, follows with the gap keeping of the track (margin φ·`0x5880`, `0x5880` being 4 since state 8 on the track), floor 0.9 Vp, speed of the neighbours taken one second ahead.

**Car coming into the pits** (state 8) ahead or around: I prefer line 9 for 90 s (4.2). Its own line goes to 7 (4.12). It counts in the queues: `q`.

**"Pending" caution**:

- no overtaking of a car at more than 10 m/s;
- the first car ahead or alongside-ahead becomes the partner;
- gap keeping (B ahead, A alongside);
- no lateral release.

**Start, first corner**: no rule specific to these phases in this block. The standing start depends on the phase states (17, 25 → pack cut). The normal pack resumes at state 6.

**Complement of 16 November 2026** (read again in the exe, copy `p2_3`: `sub_428A00`, `sub_42D9D0`, `sub_430A90`, `sub_427F30`, `sub_425CC0`, `sub_42C020`, `sub_482360`, `sub_482390`, `sub_481C80`, `sub_4304B0`). Certainty: high.

- **Width**: W is the mean of the widths of the two cars (field `0x3ED0` of each); the test is `|y| < 1,1·W`.
- **First case of the change to 22: the order of the queue, not the standings.** `sub_482360` returns the index of the car in the second file (table `+0x348`), otherwise in the first (`+4`), −2 if it is in neither; `sub_482390` says whether it is in the second file. The rule: the car ahead, in the axis, is in the second file and its index is greater than mine (it is behind me in the order of the queue) → state 22.
- **Second case**: A_me is the A that the processing of the state has just set (queue law, floors of 21 or 22), A_o the A of the other car at its last tick. The player's car that the AI has never driven keeps the 500 of the reset of each car at the start of the session (`sub_4304B0`).
- **Effect of the change to 22**: the processing of the state of this tick has already taken place; it is at the next tick that the processing of 22 sets A = max(queue law; 0.8·Vf) and requests line 7, then goes back to 21 if the car is in the second file. After the processing of 21 or 22: status 10 under yellow state 6, or yellow state 0 → state 7. A car in 21 that keeps the condition is therefore processed in 22 at each tick.
- **States 14 and 17**: the rule runs there too. A car in rolling formation (17) that meets it goes to 22, then to 7 at the next tick (the yellow state is 0): it keeps its file up to the line, then races. A car in 14 loses its pit request state.
- **Dead code**: the sentence "in state 22, the bound `λ_max` is lowered to the latitude of path 0 + 0.5" describes a branch that is never reached: `sub_427F30` returns before for the states 22, 17, 21 and 25.
- **`sub_427F30` in the states 17, 21, 22 and 25**: it only sets the held bounds of the previous tick (λ ± 0.1), `λ_min = R⁻ − 2`, `λ_max = R⁺ + 2` and the road band `[R⁻ − 12 ; R⁺ + 10]` (the low side counted from the bound). The far band (`0x5720`, `0x571C`) stays the one that `sub_425CC0` measured at the last change of waypoint, or the one that `sub_427F30` wrote at its last full run.
- **`sub_425CC0`, at each new waypoint**: road edges (`0x5718`, `0x5714`) and far edges (`0x5720`, `0x571C`) over W0..W2n, from the line point of each waypoint, only for the waypoints of the branch of Wn (±100 m otherwise). With the low-side timer active, the two low edges come in by 3.5 m; with the high-side one, the two high edges. It is done once, at the computation.
- **Yellow state at rest**: 0, not −1. The race direction sets it back to 0 (`sub_487ED0`, `sub_489470`); only the network client writes it separately (`sub_469940`). Outside a caution, and so in formation, it is 0.
- **Mode 7** (`sub_42C020`): offset `0x3EA0` at 0, line set to 9 in the second file otherwise 7, high timer brought back to t + 1 if it runs, low timer set again to t + 1 if it has expired.
- **Obstacle mark** (`0x56D4` waypoint, `0x5AB8`/`0x5ABC` band, `0x3EF0` deadline; `sub_429D50`): during the walk, a point carrying the live mark of another car (not the global speed `flt_9D4B6C`, not for the special car) whose margin is zero or negative and the smallest so far becomes the obstacle, deadline t + 2; seen again, it renews band and deadline; past the deadline, (1, −1); reached (W0), (1, −1) (`sub_425CC0`). With an obstacle, `sub_427F30` takes its side (code read, ported as it is) and `sub_421FF0` goes to the step of 0.09 on the far band alone. The flags `0x57EC`/`0x57F0` are "low/high side free" at the end of the previous tick (`sub_42D260`). The delay `0x5AB4` is −1 since the reset (`sub_4304B0`): always past.
- **Before the routing by state** (`sub_42D9D0`), for any processed neighbour, even in 24 and 25: a neighbour in state 8, me not, makes line 9 preferred for 90 s. The rejection of a car more than 7 m behind and slower, and the memory of its `d`, hold for all the states (`sub_430A90`).

### 4.14 Letting by (yielding, `sub_422CC0`)

When I start or continue an overtaking of a car (code 1 or 2), it is tested whether it must yield to me:

| Session type | Condition |
|---|---|
| 7 | I have **more laps** than it: I am lapping it |
| 5 | I am on a flying lap and it is not |
| others | my value `0x3D6C` is lower than its own (probably best time) |

It must also be driven by the AI and be moving (`0x3834 ≠ 2` and `0x315C > 0,001`).

**Effect**: the latitude of its line `λ_line(o)` is set to **+3.0 m** if I pass on the low side, **−3.0 m** if I pass on the high side.

**Important remark**: its own line computation rewrites this value at each tick. In the binary, the effect is therefore zero or of one tick at most. See Uncertainties.

## 5. Outputs

| Output | Field | Written by | Consumed by |
|---|---|---|---|
| **Cap A** (traffic, side by side, multi-line following, pits) | `0x590C`, 500 at the start of the tick, floor 5 | lower_A | 2nd call of the pedal: gap `A − v`, band `max(dt ; 0,5 − 0,02·q)` (`sub_426D90`) |
| **Cap B** (overtaking, single-line following, partner) | `0x5848`, 999,999 at the start of the tick, floor 5 | lower_B | 1st call of the pedal: gap `B − v`, band `2·dt`. B is also lowered to the line speed `0x5910` in `sub_426D90`. The speed target `0x5AAC` is capped by B at the end of the tick. |
| Lateral bounds | `λ_min` `0x5700`, `λ_max` `0x56FC` | 4.4, 4.5, 4.8, 4.10, 4.13 | The aimed latitude is `clamp(λ_line ; λ_min ; λ_max)` (`sub_421FF0`) |
| Held bounds | `0x5704`, `0x5708` | 4.5 | next tick (4.4) |
| Side timers | `T_bas` `0x5994`, `T_haut` `0x5998` | 4.4, 4.5 | held bounds; lateral push 0.075; refusal of lines; scores of the others (−75/s); flags `0x57EC` / `0x57F0` = "side free" |
| Overtaking side | `σ` `0x5A8C`, end `0x5A90 = t + a + 1` | 4.8, 4.10 | lateral rate 0.07 on that side (otherwise 0.025, and 0.09 in a special case); blocking of the preferred line |
| Overtaking of this tick | `σ_tick` `0x572C` | 4.8 | conflict for the others |
| Rank in the queue | `q` `0x5AC0` | 4.9, 4.10 | margins of the followers; band of pedal A |
| Fight | `n_b` `0x5990` | 4.8 | distance of interest of the others (+2 m each) |
| Lateral offset | `δλ_off` `0x3EA0` | 4.5 | never aims beyond the car alongside |
| Line requests | — | 4.5, 4.10, 4.12 | line, rate, forced, hold |
| Preferred line | `0x58F4`, `0x58F8` | 4.2 | `sub_42D260` |
| State | 22 | 4.13 | — |
| Slipstream target and partner | `0x5AC8`, `0x5ACC` | 4.6, 4.10 | — |
| Memory R[o] | — | the whole block | — |
| Lateral gaps | `0x5AD0..0x5ADC` | 4.4 | slipstream (4.10) |
| Yielding offset | `λ_line(o)` ±3 | 4.14 | — |

The block **never** touches the pedals or the steering directly. It goes through the caps and the bounds.

## 6. Comparison with `game/ai.c`

Corrected on 22 November 2026: today `ai.c` has some 13,300 lines and the pack is ported (manual "AI: ported blocks", **Pack**): `traffic_step` (one step of traffic per car: ceilings and bounds reset, then each neighbour by its place), `keep_gap` (the gap keeping of 4.9, with the walk of `spec_peloton2.md` §1.6), the overtaking with the free distance per side and per lateral step, the side by side, the pit lane and the multi-line AIW (`aiw_lines`); the line numbers and verdicts below are those of the time of the reading, kept as history; the function names that still exist (`pace_now`, `scale_aggression`, `ai_tick`) are authoritative.

Line numbers read during the writing: the file was being edited elsewhere at the same time (2,239 lines at the time of the reading). The function names are authoritative.

### 6.1 Already done (or equivalent)

- **Current pace** `pace_now` (l.60, `form_check` l.949): it is `P`.
- **Aggression** `aggr`: read from the talent with ×0.95 (l.1055-1060), then the PLR scale "AI Realism" (`scale_aggression`, l.923-931). It is ready for `a`, **but is used by no traffic rule**.
- **Lines 6, 7, 8, 9, 10** and latitude of the lines (`line_lat` l.384). The classification on the nearest line exists: `nearest_mode` l.1381, same order as `sub_4230B0`.
- **Pedal with two calls** (l.2086 and l.2092): the structure of the 1st call (band 2·0.025) corresponds to B.
- **Physical collision between cars** (`set_traffic` l.1762-1779): outside this block.
- **Waypoint marks** (`marks_reset` / `post_mark` / `mark_limit`, l.537-604, connected in `bind_ahead` l.655). It is another mechanism of the PC (line block, `sub_42C020`), outside the pack. In the original it feeds **cap A**, not the line target. `post_mark` was called nowhere at the time of the reading.

### 6.2 Missing

1. **Perception**: no 5 sorted neighbours. No filters 109.5 m, 7 m behind, heading ≤ 0.8 rad, off track, parked. No geometry `d`, `y`, `Δλ`, `Δv`, nor window of interest `D`. `choose_line` (l.1404) sweeps all the cars without sorting.
2. **Memory per opponent R[o]**: missing. `yield_slot` (l.82), `side_lo` and `side_hi` (l.101-102) are declared but never used.
3. **Cap A lowered by the traffic**: `err2 = 500 − speed` on the track (l.2091). The band is fixed at 0.5 (l.2092) instead of `max(dt ; 0,5 − 0,02·q)`.
4. **Cap B lowered by the traffic** (gap keeping, overtaking): `desired()` (l.608-619) knows only the line and the marks.
5. **Gap keeping** (`sub_4251F0`), advantage memory, overtaking opportunity, rank in the queue `q`.
6. **Side by side**: flag, timers `T_bas` / `T_haut` (with the chain +1 s), held bounds, push 0.075, "no-drift" cap, dropping back `v_o − 0,2`, capping of the lateral offset.
7. **Traffic lateral bounds** `[λ_min, λ_max]`: `aim_steer` only bounds at the road edge ±1.5 m (l.1522-1530).
8. **Decision to overtake**: candidate, `V_c`, free distance per latitude (table at the load, from the widths of the waypoints and the lengths of the segments), scores, choice of the side, hold `5a`, conflicts, abandon.
9. **Execution**: bound `λ_o ± C`, overtaking cap, side σ and its rate 0.07, counter `n_b`.
10. **Slipstream** (N > 1): target, `AIDraftStickiness`, move onto the other's line after a random delay, single file with the glued margin −0.15 m at 1 %.
11. **Special cases**: pit file at 7 m, "pending" caution, anti-contact and state 22, line 9 for 90 s when a neighbour comes in, yielding.

### 6.3 Different

1. **`choose_line` and `reply_mode`** (l.1397-1446):
   - The port classifies **the line nearest to the other car** (`nearest_mode(&p, olat)` l.1437), in a window −5 / +25 m (l.1431). It chooses a "reply" line and holds it 20 s (l.1442).
   - In the original, the choice 7 / 9 / 10 depends on **my** nearest line. It is triggered only by:
     - a car **alongside** (4.5: N = 2 → forced 5 s; N > 2 → 20 s);
     - a slow slipstream target, or one that comes into the pits, when a car follows me closely (4.10).
   - With **N = 1** (36 AIWs out of 37), no line other than 8 is accepted (4.12): the overtaking is done **by the lateral bounds**, not by a line change. The port changes line even with N = 1.
2. **Lateral rate** (l.1531):
   - The port takes 0.07 on lines 6, 7, 9, 10 and 0.025 on the dry line.
   - The original takes 0.025 by default and **0.07 on the side of the overtaking in progress** (σ), 0.09 in a special case. The push is at least 0.075/m towards a timed bound.
   - The factor 0.6 when a car is within 30 m (l.1532) does not come from this block; to be checked elsewhere.
3. **PORTING.md**, "The PC does not set its speed on the car ahead": this is **inaccurate**. It sets it by two ways:
   - the gap keeping towards B on a single line (4.9), and the following towards A with multiple lines (4.10);
   - plus the caps of overtaking and of side by side.

   The test that "brought the target back to 5 m/s" is consistent with the floor of 5 m/s applied without the conditions that limit it. In particular, on a single line the gap keeping sets **no** target as long as:
   - the gap exceeds `L_o + μ + m`;
   - and either the catching-up equation has no solution, or a corner comes before the contact.

   It must never run for a car outside the window `g ≤ 1,75·D`.
4. **Aggression**: in the port it modulates no distance or duration; in the original, see 4.11.

## 7. Advised order of implementation

1. **Perception without effect**:
   - selection of 5 neighbours (at most 2 behind in track order, sorted by distance², radius 109.5 m);
   - geometry `d`, `y`, `Δλ`, `v_o`, `Δv`, `λ̇_o`;
   - window `D` and classification into 4 relations;
   - memory R[o];
   - debug display (relation, manoeuvre code, bounds, caps).
2. **Caps A and B** with floor 5 m/s, consumed by the two existing pedal calls: B in place of, or as a minimum with, `want`; A in place of 500. Add `q` and the band `max(dt ; 0,5 − 0,02·q)`.
3. **Single-line following**:
   - gap keeping (4.9) called for decision 16, with `m = (4 − a)·φ`;
   - advantage memory and opportunity;
   - decay every 5 s.

   Test behind a slower car: no speed at 5 m/s, stable queue.
4. **Side by side**:
   - flag, timers with chain;
   - bounds `[λ_min, λ_max]` passed to `aim_steer` (min and max with the road edge), held bounds, push 0.075;
   - "no-drift" cap;
   - dropping back `v_o − 0,2`;
   - with N = 1, bound `λ_o ∓ ρ·C`.

   For `ρ_high` and `ρ_low`, the fraction of free half-road on each side is enough at first.
5. **Overtaking**:
   - free-distance table at the load (7 values per side and per waypoint);
   - candidate, `V_c`, scores, choice of the side, hold `5a`;
   - execution (bounds `λ_o ± C`, cap B, σ with rate 0.07, conflicts, abandons).

   Then remove the triggering of `choose_line` with N = 1.
6. **States**: pit file 7 m; "pending" caution (no overtaking, partner); anti-contact and state 22 under the flag; line 9 for 90 s if a neighbour comes in.
7. **Multi-line** (N > 1, Jacksonville500 oval):
   - lateral gaps;
   - forced lines 5 s / 20 s side by side;
   - slipstream with `AIDraftStickiness`;
   - preferred line 360 s;
   - multi-line following towards A (lateral release, coasting deceleration).
8. **Last, optional**: yielding ±3 m (zero effect in the binary), term `A_asp` (the port has no physical slipstream model: set it to 0).

## 8. Uncertainties

**Semantics of fields, inferred and not proven**

- `F` (`0x37FC`): physical performance coefficient (it appears cubed in an "AI / player" ratio elsewhere). In the port, all the AIs have the same car: the ratio is 1 between AIs, and the test reduces to the pace `P`.
- `κ` (`0x3ED8`, double): units and sign direction not established. The rule "×0.4 on the κ side" is given as it is. The same signal serves the "1.5 m flick" of the mistakes: use the same convention as the one already chosen for that flick.
- `s` = max(`0x3E7C`, `0x3E80`): `0x3E80` is the mean of two fields of the rear wheels, `0x3E7C` a blend computed by the pedal block. I interpret it as a use of grip between 0 and 1. Failing that, set `s = 0`. **Resolved on 18 November 2026** (`spec_speed` §7.1): when the pack runs, the tick has just written `0x3E7C` = ½ (u₀ + u₁) and `0x3E80` = ½ (u₂ + u₃), the demands u of the AI tyres of the last pass (front, rear), without a cap; the blend of the pedal block is written only afterwards. s ≥ 1 (a sliding axle, wheels spinning at the start) cancels the score of both sides.
- `0x5850`: refresh flag, probably "new current waypoint".
- `0x3EE0 < −15` and `0x56DC`: condition "braking in sight" of the planner, approximate interpretation.
- **Yellow flag**: the global `dword_9D4C54` (−1 at init, is 1, 2, 4, 6) is read as the yellow flag state (1 pending, 6 restart). The accompanying global flag `byte_9D4B5B` is not identified.
- The session types 5 and 7 (yielding) are not confirmed: 7 would be the race, 5 the qualifying.
- **Sign of `y`**: the formula is given exactly. I assume `y > 0` ⇔ high λ side, which the consistency of the code requires. To be checked in the port with the −Z frame.
- The waypoint `+0xB8` is the curvature of the dry line, according to the access per line (8 → `+0xB8`, 9 and 10 → `+0x10C`, 6 and 7 → `+0x110`).
- The width of the box comes from the extremes of the vehicle's collision box. The port's feelers are a reasonable approximation of it.

**Behaviour**

- **Dead code.** A branch decides "follow or behind" according to `D` against `g` and `n_b(o) > 2`. It is never reached: the code register is never zero there. It is omitted here.
- **Order of the cars.** The sequential processing within a tick makes some readings "of the other" (timers, σ_tick, q) mixed between this tick and the previous one. The port can keep the same order by index.
- The field R+0x24 is shared (see 3.2).
- The test "other cap above 99,999" (`0x56D8`) never seems true: the largest value set is 9,999.
- **Yielding ±3 m**: probably zero effect, overwritten at the other's next tick.
- **Codes 3, 4, 7, 8**: handled (3 and 4 lower B to `v + 1,2·Δv` then become 1 and 2; 7 and 8 behave like 2 and 1). No known path sets them.
- **`AI to AI Collision Rate`**: the reader was not located (indirect access to the options object). It is read by no function of this block.
- **Gap keeping on a fast waypoint**: 1 m/s more is subtracted. If an internal factor `0x579C` is 0 and `B < v`, the clock `t_tight` advances by `5·a·dt` instead of `5·dt`. It is a rare and secondary case.

## Complement of 19 November 2026 (evening): the points of the car that the pack and the lane read [H]

Copy `p2_3` (`w01.txt`, `w02.txt`: `sub_4212B0`, `sub_421210`, `sub_420D50`, `sub_421F70`, `sub_422720`, `sub_4210F0`, `sub_4246B0`; `x01.txt`, `x02.txt`: `sub_430A90`, `sub_42D9D0`).
- **My latitude λ**: everywhere the field of the step 0x5744 (the point R of the nose, at the passed waypoint, recomputed only at a new waypoint, `spec_steer` §3.8 bis): Δλ = λ_o − 0x5744 (`sub_430A90` at 0x430C67, `sub_42D9D0` at 0x42DC64), the bounds and the following in a queue.
- **The other cars**: their CG (+0x2898 of the object): distance² of the selection (`sub_422720`), waypoint of the other (`sub_4246B0`, 3D distance to the centre wp_pos, the other within the road ± 2.5 m), latitude λ_o from the line point E of its waypoint along its perpendicular (`sub_4210F0`, +72 of the record), d and y (`sub_4212B0`: CG of the other − my CG, along my heading, plus two points at ± 2.5 m to the side below 6 m).
- **The window of interest** subtracts from g ≥ 0 the distance g of the step (0x586C, from the point R, that of the slot), not the distance of the car to its current waypoint.
- For the human player's car, the 40 Hz object receives at each step the point of the car body brought back by its matrix (`spec_controle_ia` §10.1: the origin): it is this point that the others read.
  - Correction (21 November 2026, `spec_controle_ia` §16): that point is the body's CG + R·o, the whole car's CG aimed at
    by the placement, not the origin of the model.
- Port (rfvita, 19 November 2026, evening): `ai.c` `gather_near` (CG of each AI, `cgw`), `pit_file` and `traffic_step` (λ of the step, gaps between CGs, g of the step).
