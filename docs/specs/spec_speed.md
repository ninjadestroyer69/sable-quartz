# Aimed speed, pedals and gearbox of the AI (rFactor 1): behaviour specification

Source: `rFactor.exe` 1.255, private copy of the IDA database. The note describes a behaviour in prose and formulas. The `sub_xxxxxx` and the offsets `0xNNNN` are **landmarks**; the offsets without a prefix are those of the AI controller (the AI physics is 4 bytes further on, see `spec_hdvkeys.md`).
Related notes: `spec_hdvkeys.md` (performance tables, AISlipReaction), `spec_peloton.md` (caps A/B), `spec_garage.md` (pit lane, launch), `spec_ai_physics.md` (AI tyre).

Main landmarks:
- `sub_41F0F0`: speed profile of the waypoints; `sub_428730` and `sub_59D750` trigger it.
- `sub_598D90`: performance tables; `sub_597580` and `sub_5975E0` read them.
- `sub_59A3F0`: cornering speed; `sub_59A800`: deceleration; `sub_59A920`: acceleration.
- `sub_429D50`: aimed speed and "planner" pass of the pedal.
- `sub_4217B0`: one pedal pass; `sub_426D90`: passes B and A, grip, cuts.
- `sub_421E40`: gearbox; `sub_5952D0`: gear request.

---

## 1. Triggering

| What | When |
|---|---|
| Performance tables | At initialisation, at a change of tyres, of difficulty or of aero, and periodically (`spec_hdvkeys.md`). **Race** mode by default, **reference** mode during a call of `sub_59D750`. |
| Profile of the waypoints | `sub_428730`, once per session load: the static guard is set back to 0 by `sub_480B90` and `sub_41FE10`. For each distinct vehicle **type** (same name and same 8-byte identifier), the profile is built with the tables in their current mode (race). `sub_59D750` builds it in reference mode at the initialisation of a vehicle as long as no lap estimate exists, and for the player's car on a session event. The waypoints have **only one** set of profile fields: the last build wins. |
| Aimed speed and planner pass | At each AI tick of **1/40 s** (`sub_429D50`, called by `sub_4318C0`). |
| Passes B and A, grip, cuts | Same tick, after the lateral (`sub_426D90`). |
| Gearbox | Same tick, after the pedals (`sub_421E40`). |
| Output smoothing | Same tick: throttle smoothed (3, 2, 1)/6; the brake does not go below the tick's request (`spec_ai_physics.md` §2.2). |

All the "per tick" constants that follow (bands in 2·dt, +0.02 per tick, 5 ticks of locking, smoothings over 3 ticks, doubling per tick) assume **dt = 0.025 s**.

---

## 2. Inputs

| Data | Origin | Role |
|---|---|---|
| Tables A, B, C, D, speed per curvature, deceleration per speed | `sub_598D90` (`spec_hdvkeys.md`) | capacities of braking, of cornering (two directions), of traction |
| `AIPerfUsage` (HDV) otherwise PLR `AI Brake_Power Usage`, `AI Brake_Grip Usage`, `AI Corner_Grip Usage` | HDV/PLR | race mode: deceleration × Brake_Power, A × Brake_Grip, B and C × Corner_Grip, D × 0.97 |
| Reference mode | constants | A × 0.95/S, B and C × 0.93/S, D × 0.96/S, deceleration × 0.94, maximum deceleration × 0.95 |
| `AIBrakingStiffness` (AIW, 3 values) | AIW (stored at 0x74B4BC) | braking factor of the walk, indexed by the drive: 0 rear-wheel drive, 1 four-wheel drive, 2 front-wheel drive. Shipped AIWs: (1.0; 1.0; 0.9) |
| `UpshiftAlgorithm` (HDV) | default (0.975; 0) | upshift revs |
| `DownshiftAlgorithm` (HDV) | default (0.91; 0.80; 0.60) | downshift revs (high gears, low gears, oval correction) |
| `AISlipReaction` | HDV | R_p, R_t (`spec_hdvkeys.md`) |
| Waypoint +0xB8 / +0x10C / +0x110 | AIW (precomputed) | signed horizontal curvature of the dry line / lines 9-10 / lines 6-7 |
| Waypoint +0xBC, +0x114, +0x118 | precomputed | vertical curvature (crest > 0) of each line |
| Waypoint +0xC0..+0xC8 (and equivalents per line) | precomputed | gravity in the waypoint's frame: g_lat (banking), g_n (normal), g_long (slope) |
| Waypoint +0xCC | precomputed | grip factor of the point (multiplies any capacity) |
| Waypoint +0x7C | precomputed | length of the segment towards the next one |
| Pace P (0x5930), aggression, overtaking side σ (0x5A8C), number of lines N | talent / pack / AIW | pace applied to the cornering speeds |
| Caps A (0x590C), B (0x5848), floor (0x3E70) | pack, pit lane | passes A and B |
| Car state | AI physics | v, revs, gear, g and u per wheel, load per wheel, Fmax per wheel, closed torque T0 and gap T1 at the current revs |

---

## 3. Behaviour

### 3.1 Capacities used everywhere

The waypoint gives the horizontal curvature κ, the vertical curvature κ_v, the local gravity (g_lat, g_n, g_long) and the grip factor w. The car gives the mass m, the speed v, SE (`spec_hdvkeys.md`) and the effective downforce coefficient C_L′ (0x37FC). C_L′ is C_L, minus the loss of downforce in a wake, recomputed at each physics pass.

- Total load: **L(v) = C_L′·v² − m·(g_n + κ_v·v²)**. On the flat, g_n = −9.81. A crest (κ_v > 0) unloads, a dip loads.
- Lateral demand: **Y(v) = m·(v²·κ − g_lat)**. The banking helps in the right direction.
- Speed factor: **s(v) = w·SE/(v + SE)**.
- Lateral capacity: B(L)·s(v) if Y < 0, C(L)·s(v) if Y ≥ 0 (one cornering direction per table).

**Cornering speed** (`sub_59A3F0`). The zero of the margin f(v) = lateral capacity − |Y| is searched:
1. Start: v₀ = speed table(|κ|), capped at 124. Window [v₀ − 4; v₀ + 4], or [0; 8] if v₀ < 4.
2. If f changes sign between the bounds (or vanishes), the result is the linear interpolation low + f(low)/(f(low) − f(high))·(high − low). The midpoint is taken if f(low) = f(high).
3. Otherwise, f has the same sign at both bounds:
   - f > 0 at both bounds and increasing: result 128. It stays positive, but decreasing: the window goes up by 16 (low ← high, high ← min(high + 16; 128)).
   - f ≤ 0 at both bounds, but increasing with the speed (downforce): high ← min(high + 16; 128), low unchanged.
   - f ≤ 0 at both bounds and decreasing: the window goes down by 16 (high ← low, low ← max(low − 16; 0)). It returns 0 if low is already 0.
   - In the first two cases, if high is already 128: result 128.

   **No cap at the top speed**: a straight line returns 128.

**Available deceleration** at the speed v (`sub_59A800`):
- c = C(L)·s(v). It is **always** table C: the demand is taken as an absolute value.
- d_grip = A(L)·s(v)·√(1 − (|Y|/c)²)/m if |Y| < c, otherwise 0. This is the grip ellipse.
- d_power = deceleration table per speed (32 points every 3 m/s, without extrapolation beyond the last point). It contains the brakes and the engine braking.
- **d = min(d_grip; d_power) + k_tr·v²/m + g_long**. k_tr (0x37F4) is the drag coefficient of the table (C_D plus a tyre term). The drag helps the braking, and so does a climb.

**Available acceleration** (`sub_59A920`):
- k = √(c² − Y²)/c.
- a_grip = D(L)·k·s(v)/m.
- a_eng: the gear kept is the first one whose revs at 1.015·v are below the upshift revs. With this gear, a_eng = full torque × ratio / equivalent inertia (engine inertia × ratio² + inertia of the wheels + reduced mass).
- a = min(a_grip; a_eng if k ≥ 1, otherwise (0.6 + 0.4·√k)·a_eng). Then the rolling resistance, the drag of the brakes, C_D·v², **0.03·|Y|** (slip drag) and the slope are removed.

### 3.2 Speed profile of the waypoints (`sub_41F0F0`)

The profile is built in four passes, on the **dry line** only (curvature +0xB8 of the point, not averaged):

1. **Cornering speed of each waypoint**: cornering speed of the point (§3.1) → field +0xD0. The minimum over branch 0 gives the track's **V_min** (AIW +0x28).
2. **Backward pass** (braking). For each point, one goes back towards the previous ones. With v the speed of the arrival point and Δs the **3D** distance between the two points:
   - d₀ = d(v), computed with the geometry of the **starting** point, the previous one;
   - v_m = v + ½·d₀·Δs/v;
   - d₁ = d(v_m);
   - v′ = v + d₁·Δs/v_m.

   It stops if v′ exceeds the value already stored at the previous point, or if a speed becomes ≤ 0. Otherwise the previous one takes max(v′; 0).
3. **Copy** of +0xD0 into +0xD4, then **forward pass** (traction). It has the same form, towards the next ones, with a(v) computed at the starting point. It stops if v′ reaches the value of the next one. The final profile is **+0xD4 = min(braking, traction)**.
4. **Time**: +0xD8 receives the cumulated time, Δs divided by the mean of the two speeds. The largest time of branch 0 is the lap estimate.

Then come the latitude of the line (`sub_431F50`, blend of two latitudes of the point) and the geometry (`sub_4327A0`: direction, length +0x7C, edges −1.5 m, heading, angles towards the next 5 points).

**Outputs for each vehicle** (`sub_428730`):
- **0x5874 = V_min**, if V_min > 0. It is the speed of the slowest corner of the track. **It is not the top speed**: `spec_peloton.md` calls this field "Vt" wrongly.
- 0x5878 = 1.05 × the lap estimate.

**Use of the profile.** +0xD4 serves only the **recorded target** 0x5AAC (§3.4) and the estimates above. **The pedals do not read the profile**: they follow a braking walk redone at each tick on the **live** cornering speeds (§3.3).

### 3.3 Aimed speed of the tick: braking walk (`sub_429D50`)

**a) Line and curvature.** The followed line is taken, or the previous one during a fade; mode 12 counts as line 7. For this line, the curvature of the current point (the waypoint just **behind** the car) is the **mean** of the curvatures of the previous, the current and the next one: field +0xB8 for line 8, +0x110 for lines 6 and 7, +0x10C for lines 9 and 10. Without a neighbour, line 6 takes 1/(1/κ₇ − 3.5).

The lateral offsets of the car (left, right) correct the curvature if v > 15 m/s and outside the special mode of the vehicle:
- they are weighted by `slowwhenpushed`, × (1 − AI Realism) during an engaged overtaking;
- +3.5 m per timed side on a single line;
- × 2.5 in front-wheel drive;
- the radius 1/κ ± offset is recomputed, bounded to ±30 % of the radius.

During the walk, each offset is in addition amplified by (1 + overshoot of the road edge)².

**Clarified on 18 November 2026 (§7.2)**: the radius is always **reduced** by the larger of the two offsets (not "±"), by at most 30 %; offsets taken between the car's latitude, the aimed latitude and the line; at the starting point, only with a single line, × (1 + overshoot); in the walk × (1 + overshoot)² with the road band of the previous tick.

**b) Limit at the current point**:

  L₀ = V_corner(κ line, geometry of the point) × P′ − U²

- P′ = pace P (0x5930), but **1** during an overtaking (σ ≠ 0), if the AIW has more than one line, or in the special mode of the vehicle (0x5F0C).
- U = ~~blend of the use of the front tyres of the previous tick (0x3E7C, ≤ 1). So up to 1 m/s is removed.~~ **Corrected on 18 November 2026 (§7.1)**: U = **mean of the demands u of the two front tyres** at the last pass, **not capped**, which the tick writes into 0x3E7C just before the walk; saturated front tyres (u from 2 to 5) remove from 4 to 25 m/s at each limit.
- Floor 0.
- On branch 0 and line 8, a bonus per waypoint can be added. It comes from an optional file of offsets per waypoint (key `size`, then indexed entries), or from the field +0x0C of the point according to a global flag. Without a file, it is zero.
- On the stall aimed by the approach, L₀ = v_seuil (see c). **Corrected on 19 November 2026** [H]: this point is the **grid cell** aimed by a formation stop (0x57BC, set by `sub_427E40` and the event of `sub_4292C0` with the grid + `pitlanes`, cleared at the arrival; `spec_formation_stop`): `sub_429D50` takes L₀ = v_seuil when the current point **is** 0x57BC. The waypoint of the lane tied to the stall (+0x19C of the stub 0x56EC) only receives the curvature 0.8; the stop at the stall is that of the approach (brake 1 at less than 0.5 m from the stall or beyond, `spec_garage` §3.6), and at less than ½ K the walk sets the slot to 0 (0x581C, at 0x42A32F).

**c) Stop threshold of the walk**: v_seuil = max(0.9·V_min − d_hors, 0). d_hors is the distance of the car beyond the road edge, 0 on the road. v_seuil is 0 on a pit branch or during the approach to the stall.

**d) Walk.** It starts from R = v (0 if v < 0.1), H = 9999, b = −1 and f₁ = 1. If v ≤ v_seuil, the walk is skipped. Otherwise, starting from the current point k = 0, at each point k:

1. **Margin** g_k = L_k − R_k, the limit and the planned speed at the **same** point. H = min(H, g_k) is kept.
2. It stops if the point is an end of branch. Otherwise it moves to the next point of the line and computes its curvature, as in a). The curvature is 0.8 on the waypoint tied to the stall during the approach, and on an end of branch.
3. **Corner indicator** (double, 0x3ED8): −κ is accumulated while |sum| < 0.25. 0x3EE0 = L_{k+1} − L_k.
4. **Limit** L_{k+1}: like L₀ (V_corner × P′ − U², floor 0, bonus). Then:
   - active speed event (`wp_wpse`, until the deadline of the point): L_{k+1} = **Vp** if it is the limit of the pit lane;
   - **mark** of a slow car (speed v_m, widened by (1 + distance outside the band), `sub_432660`): if v > v_m + 1.1, then L_{k+1} = min(L_{k+1}; max(global floor, v − (v − v_m − 1)²/v));
   - first time that L < v: "braking point" 0x56DC = this point, valid for 0.5 s.
5. **Segment factor f_k**:
   - segment on the same branch, branch 0: **f_k = max(0.1; min(1; 0.025·max(g_k; 0)) × k_d)**. g_k is the **speed margin of the starting point**, not a length. k_d = min(AIBrakingStiffness[drive]; 1), or **0.65** during a braking-mistake window. Near its limit (g < 4 m/s), only 10 % of the deceleration is therefore counted; far from it (g ≥ 40 m/s), 100 %;
   - same branch ≠ 0: 0.5 outside a race; in a race, 1.0 if the distance to the stall is ≥ 35 m, otherwise 0.75;
   - change of branch (no previous one on the same branch): 0.25. The length is then the distance to the tied point (+0x80).
6. **Deceleration of the segment**: d_k = d(R_k) at the **starting** point, with the curvature **of the dry line** (+0xB8) of this point, minus the slipstream term of the physics. At the first segment: b (0x3E98) = d_0 and f₁ = f_0.
7. **Time of the segment**: −d_k·f_k·τ² − R_k·τ + Δs = 0 is solved. Δs is the length of the segment; at the first segment, the distance already covered since the current point (0x586C) is removed. The positive root is kept (the smaller one if both are), floor 0. The cumulated time is written into the point (+0x04).
8. R_{k+1} = R_k − τ·d_k·f_k. If R < 2, R = 0. The planned speed is written into the point (+0x00: this is what other blocks read as the "speed of the point").
9. It stops if R_{k+1} ≤ v_seuil (this covers R = 0). There is **no limit in number of points**.

After the walk:
- if b was not set, b = d(v) at the current point;
- if the walk stopped on the threshold, H = min(H, max(v, 10)).

**e) Smoothing of H**: H̃ = (2·H_t + 1.5·H_{t−1} + H_{t−2})/4.5.

**f) Sign-change damper**, with p = the final value of the previous tick and a mode m ∈ {0, 1, 2} (0x3EB0):
- **m = 0**:
  - H̃ < 0 and p > 0: H̃ = 0;
  - H̃ < 0, p ≤ 0, H̃ < p and p > −1: H̃ = −0.01 if p = 0, otherwise max(H̃; 2p);
  - H̃ > 0 and p < 0: H̃ = 0;
  - H̃ > 0, 0 ≤ p < 1 and H̃ > p: H̃ = 0.01 if p = 0, otherwise min(H̃; 2p);
  - H̃ > 0 and p > 1 (whether H̃ went down or up): m ← 2.
- **m = 2** (comfortable margin): no correction. Goes to m = 1 as soon as H̃ < 0 with p ≥ 0. The braking then starts **without delay**.
- **m = 1** (braking): no correction. Goes back to m = 0, with the rules above in the same tick, as soon as H̃ > 0 with p ≤ 0.

Effect: at the end of a braking, the margin starts again from 0 then from ±0.01 and only doubles at each tick (0.01 → 1 in 7 ticks, 0.175 s). Near the limit, this avoids going from full throttle to full brake. The final H̃ is stored at 0x56E4 ("planner margin", read by the pack).

**g) Recorded target** 0x5AAC, which **does not drive** the pedal:
- at the current point, min(L₀; profile +0xD4), capped at **80 m/s**;
- for 1 s after the detection of a braking point by a mark, it is v;
- then × **0.92**;
- its rise is limited to +a_m·dt per tick (a_m = 0x3E9C, the available acceleration).

The tick then caps it at B (`sub_4318C0` at 0x431B6C, after `sub_426D90`), B as the pedals left it: lowered to the line speed 0x5910 there (`sub_422610`), so Vp in the pit lane's state 9. The pack (overtaking candidate, test "the player drives below the target") and the strategies use it, and the next tick's available acceleration a_m (0x3E9C, `sub_425CC0`: at max(0x5AAC, v)) is the throttle's band of the pedal passes (§3.4): in the lane a_m at Vp, a wide band, the lane held 0.15 to 0.18 m/s under Vp (real game 035, 037, 039: 22.04 and 22.07 m/s for 22.22). The port held it to B without the lane's limit until 23 November 2026 (22.18 and 22.12 m/s).

### 3.4 Pedals

**One pass** (`sub_4217B0`) receives an error e (m/s), a throttle scale a₃ and a brake scale a₄. It **can only** lower the current throttle and raise the current brake.

- Outer band: O = max(b; 0.1)·a₄, with b the available deceleration (0x3E98).
- Inner band: I = max(d_coast; 0.05)·a₄, with d_coast = k_tr·v²/m − slipstream term (the drag deceleration). If I > O, then O = I.
- Throttle band: T = max(a_m; 0.1)·a₃.
- Full brake: **B_max**, and not 1. B_max (`sub_593DA0`) is the largest, over the four wheels, of (radius × Fmax + engine-braking share of the driven wheel) × brake coefficient of the wheel, bounded to [0; 1]. The engine-braking share is closed torque × ratio × ½ with two driven wheels, ¼ with four. It is the pressure beyond which the brake only saturates the tyres.
- Holding throttle h (`sub_593C60`): h = (drag(v_rel)·radius/current ratio − T0)/T1, bounded to [0; 1], at the current revs and gear. T0 is negative (engine braking). h = 0 if the ratio or T1 is zero.

| Zone of e | Throttle | Brake |
|---|---|---|
| e < −O | 0 | B_max |
| −O ≤ e < −I | 0 | B_max·(−(e + I))/(O − I) |
| −I ≤ e < 0 | h·(1 + e/I) | 0 |
| 0 ≤ e < T | e/T + (1 − e/T)·h | 0 |
| e ≥ T | 1 | 0 |

In **front-wheel drive** (drive 2), the pass changes:
- e < −1: B_max;
- −1 ≤ e ≤ 0: B_max·(−e);
- 0 < e < 1: h·e;
- e ≥ 1: min(e − 1; 1) + (1 − min(e − 1; 1))·h.

**Order of a tick**:

1. **Planner** (`sub_429D50`): it starts from 1 for the throttle and from 0 for the brake. Pass with e = H̃, a₃ = 0.5 and **a₄ = 2·dt/f₁**. 0x3E78 = f₁ is stored. During the approach to the stall: throttle ≤ 0 or 1, brake ≥ 1 if stopping (`spec_garage.md`).
2. **50 N lock**: if the smallest wheel load is < 50 N, the grip management is frozen until t + 5·dt. *Clarified on 27 November 2026 (§9.2)*: frozen while the clock is at or below that deadline, so the detecting tick and the five after it; the test runs at every tick of the block, the placement's second included; a placement sets the deadline to −1.
3. **Steering cut** (not in front-wheel drive): c = min(|steering|; 0.7) if |steering| > 0.2, otherwise 0. If v > 20 m/s, the throttle ← throttle × (1 − 0.25·c). It is a product on the value out of the planner.
4. If the slide counter is exactly 20 and v < 10: the brake takes a stored value (0x5888).
5. **B ← min(B; line speed 0x5910)**, floor 0x3E70. This is how `Vp` enters the pit lane.
6. Global flag (`byte_B21C94`, mode not identified): if |v − A| < 5, the throttle is brought closer to the holding value, (A − v)·0.2 above or below.
   *Addendum (21 November 2026) [H]*: `byte_B21C94` is the first byte of the safety car's state (active; `spec_safetycar.md`, the state at 0xB21C94): the step runs, for every controller and the safety car's own, while the safety car is out. Exactly: if |v − A| < 5 and the hold throttle h is not above the throttle, x = 0.2·(A − v), and the throttle ← min(throttle ; h·(1 + x)) for x ≤ 0, min(throttle ; h·(1 − x) + x) otherwise; it comes after B ← min(B ; line speed) and before pass B.
7. **Pass B**: e = B − v, a₃ = 0.5, a₄ = 2·dt.
8. **Pass A**: e = A − v, a₃ = 0.5, a₄ = max(dt; 0.5 − 0.02·q), where q is the rank in the queue.
9. **Grip** (`spec_hdvkeys.md`, AISlipReaction), **skipped while t ≤ 0x3E74**. 0x3E74 is 0 at creation and **t + 1 s** at each placement of the car (`sub_42D560`).
   - During the 50 N lock, the oversteer and the predictor are both skipped; U_prev is updated all the same.
   - Oversteer (R < 0.9 and (v > 12 or slide counter ≠ 0)): towards θ₀ = −T0/T1. If the lowering takes place and a byte of the physics is set, 0x3CAC = clamp(4 × lowering; 0; 1): a signal for another block. A counter 0 to 5 and a lateral recomputation flag are set.
   - Traction: if the mean front grip is < 0.9, v > 15 and the mean rear grip > 0.9, the throttle goes to 0.
   - Front predictor: P = 1 − max(U − U_prev; 0)·v/R_p, with **U not capped** in the tests P ≥ U and P − U. U is capped at 1 only afterwards: for 0x3E7C and for the recovery δ = clamp((1 − U)·R_t/max(v; 1); 0.02; 1).
   - The throttle is capped by the throttle cap at each tick, lock included.
10. Mistake windows: brake × 0.5 while t < 0x5928; throttle × 0.5 while t < 0x5924.
11. State 5: outside the edges ±(width − 0.25 m) of the waypoint, brake B_max and throttle 0.
12. **Off road** (flag 0x5978 zero): throttle ≤ 0.8.
13. **Brake scale**: x = min(1; f₁ + 0.1·max(−H̃; 0)), with f₁ from 0x3E78. Above 20 m/s, brake × x. Between 15 and 20 m/s, brake × [(20 − v)/5 + x·(1 − (20 − v)/5)]. Nothing below 15 m/s. **In a corner taken near the limit (f₁ ≈ 0.1), the AI therefore brakes at 10 % plus 10 % per m/s of delay.**
14. Output smoothing (3, 2, 1)/6 of the throttle; brake = max(smoothed brake; request of the tick). *Clarified on 23 November 2026 (`spec_ai_physics` §36.3)*: a waiting car (states 0 to 4, `sub_430FC0` in place of the driving blocks) goes through this smoothing too, its waiting pedals into the same histories, whose index moves on.

### 3.5 Gearbox (`sub_421E40`, then `sub_5952D0`)

**Thresholds**, set at the initialisation of the AI physics:
- Upshift revs N_up: `UpshiftAlgorithm[0]` × limiter (default 0.975 × limiter). If `UpshiftAlgorithm[1]` ≠ 0, N_up = these revs, corrected for the limiter setting.
- Downshift revs per gear g ≥ 2: D_g = N_up × (r_g/r_{g−1}) × [low + (high − low)·φ_g].
  - low = `DownshiftAlgorithm[1]`, high = `DownshiftAlgorithm[0]`;
  - φ_g goes from 0 (small gears) to 1 (last gear) according to the gap of the ratio to the first one, relative to the range of the gearbox;
  - according to a global track flag (probably "oval"), the third term is added and multiplies;
  - all the cells start from 1.03 × reference revs (0x3188) and are compared with this value.

**Decision**, at each tick, only if no shift is in progress (timer ≤ 0):
- line modes 1 or 3 (reverse): request −1;
- neutral or reverse: gear + 1 (−1 → 0 → 1 over two decisions);
- revs ≤ N_up: **downshift** if g > 1 and revs < D_g;
- revs > N_up: **upshift** if the **two rear wheels** have g > 0.8 (whatever the drive) and if a gear remains.

**Request** (`sub_5952D0`):
- timer = upshift or downshift time of the HDV;
- at the start of a race, within the second of the green, neutral → 1st: 0.22 + 0.03·random, then launch mode (`spec_garage.md`);
- the downshift can trigger a throttle blip if the revs exceed half the limiter.

There is no clutch wait: the AI of the PC has a rigid transmission.

### 3.6 What prevents arriving too fast and over-braking

1. **Realistic capacity**: tables A/B/C/D drawn from the AI tyre (Φ = F·μ(F)·G).
   - Cornering: 0.2·ΣΦ + 0.8·min(Φ_f/share_f; Φ_r/share_r), so **limited by the weaker axle**. With `AIGripMult` 1.3 at the front (AE86), it is the rear that sets the speed.
   - Lateral transfer (roll stiffnesses), aero transfer, SE, grip of the point, banking, crests.
   - × Corner_Grip, × AI strength.
2. − U² on each limit; pace P (except during an overtaking).
3. **Braking walk redone at each tick**:
   - deceleration read on the grip ellipse at the planned speed;
   - factor 0.1 to 1 according to the margin at the point (it does not count on braking in a corner taken near the limit);
   - × AIBrakingStiffness; 0.65 during a mistake;
   - minimum margin H.
4. Smoothing and sign damper of H: no sudden switch from throttle to brake near the limit.
5. Pedal:
   - brake band 2·dt/f₁, wide in a corner;
   - full brake = **B_max**, without locking;
   - **brake × f₁** beyond 15 to 20 m/s;
   - holding of the throttle while the gap is below the coasting deceleration.
6. Grip: oversteer towards θ₀, front predictor F²/F⁴, throttle cap and its recovery, steering cut, 0.8 off road.
7. Gearbox: upshift only if the two rear wheels grip.

---

## 4. Comparison with the port

Lines read in `game/ai.c` and `game/physics.c` at the time of the reading.

(Corrected on 22 November 2026: this table and §5 are the port of the time of the reading, kept as history; the rows were not checked again one by one. Since, the controller runs at a fixed 1/40 s (`ai.c` `AI_TICK` 0.025, the accumulator `g_tick_acc`), the walk's factor applies to the margin with `AIBrakingStiffness`, the gearbox reads `UpshiftAlgorithm` and `DownshiftAlgorithm` (`physics.c`), and §7.3 and §8.5 describe later ports. `seg_factor`, `bind_ahead`, `corner_speed`, `mark_limit` and `bake_into` no longer exist under these names; `phys_pace`, `pedal_pass`, `slip_reaction`, `bake_speeds`, `phys_ai_gear` and `phys_hold_throttle` do.)

| Line of the port | PC | Port | Correction |
|---|---|---|---|
| main.c 505-509 → race.c 1100 → ai.c 3094 | Controller at a fixed **1/40 s**; all the bands and rates depend on it | `ai_update` runs at **1/60 s** (dt = 1/60). Smoothings, +0.02/tick, lock of 5 ticks, (3,2,1)/6 and `max(dt, …)` are therefore 1.5 times faster | Accumulator in `ai_update`: controller and physics passes in slices of 0.025 s (N passes of 1/(40N)); interpolated presentation |
| physics.c 3512-3629 `phys_pace` (lateral) | AI tyre: Φ_i = Fz·μ_cubic(min(Fz; F_sat))·`AIGripMult`·mean(DryLat, DryLong)·S. Cornering capacity 0.2·ΣΦ + 0.8·min(Φ_f/share_f; Φ_r/share_r). Two directions. Lateral transfer over two iterations | Sum of the 4 tyres, lateral curve of the player at combined slip, `grip_lat` alone, camber, quadratic sensitivity, without axle blend | Write `phys_pace` from the same formula as the AI tyre of `integrate` (l. 2419-2454: Fmax), plus the blend **0.2/0.8 towards the weaker axle**. Remove curve and camber. For the AE86 (front × 1.3), the port overestimates the capacity by ~12 %, that is ~6 % of cornering speed, set on a front that the rear does not follow |
| physics.c 3622-3628 (`brake`) and ai.c 743-747 | d = min(A(L)·s·√(1 − (Y/c)²)/m; deceleration table(v)) + k_tr·v²/m + slope. A × Brake_Grip, table × Brake_Power, separately | `phys_pace(running, 0)`: lateral demand 0, so **neither ellipse nor curvature**, no drag. `g_brake_use = bp × bg` (product) | In the walk, deceleration with the curvature of the dry line of the starting point and the ellipse (like `remain`). Add k_tr·v²/m. Apply Brake_Grip to the grip share and Brake_Power to the power share, then take the min |
| ai.c 700-707 `seg_factor` | Branch 0: max(0.1; min(1; 0.025·max(g_k; 0))·min(AIBrakingStiffness[drive]; 1)), where g_k = **speed margin** at the starting point. Branch ≠ 0: 0.5 / 1.0 / 0.75 (race, stall ≥ 35 m). Change of branch: 0.25 | 0.025 × **length** of the segment (≈ 5.2 m: factor 0.13 everywhere); 0.5 on any branch ≠ 0 | Replace the length by the margin L_k − R_k. Read `stiff[]` (track.h l. 43) per drive type. Braking mistake: k_d = 0.65 (not × 0.65 on the length). Add 0.25 and 1.0/0.75 |
| ai.c 713-779 `bind_ahead` | Margin **at the same point**: L_k − R_k. First segment: length − distance already covered. Stop at R ≤ max(0.9·V_min − beyond the edge; 0) or R < 2. No limit of points. **Live** limits (§3.3 b, with U², P′, line curvature averaged over 3 points, offsets) | Margin = limit of the **next** point − speed **before** the segment (offset of one segment). 48 points at most. Limits read in the baked profile × pace. `vlim` floor 0.5 | Rewrite the walk as §3.3 d. Compute V_min at the load (minimum of the cornering speeds of branch 0, dry line). Keep H = min of the margins, not "speed + worst gap" |
| ai.c 684-696 `desired` | The pedal follows the **H̃** of the live walk. The profile (+0xD4) serves only the recorded target (× 0.92, ≤ 80 m/s, rise ≤ a_m·dt). `Vp` goes through **B** (line speed) | `want = lim[wp] × pace`. The profile includes the **forward** pass (traction): at a corner exit, a car faster than the model receives a target below its speed and **brakes while accelerating** | Error of the pedal = H̃ of the walk. Keep the baked profile for the recorded target and V_min. `Vp`: B ← min(B; Vp) in `ST_PIT`, pass B |
| ai.c 691-692 | P′ = 1 during an overtaking (σ ≠ 0), if N > 1, or in the special mode | `pace` always applied | Make the pace conditional |
| ai.c 482-507 `corner_speed` | Start table(|κ|) ≤ 124, window ±4, step of 16, 128 if no limit. **No cap at the top speed** (straight line → 128 × P) | Always starts at 0 then 8, 24, …, 128; `return g_top` for κ ≤ 1e-4; result ≤ `g_top` | Return 128 on a straight line and without the `g_top` cap. Otherwise `g_top × pace` < real speed and the AI lifts off at the end of the straight. The port's wider window underestimates by a few %: without gravity |
| ai.c 482-524 (geometry) | Load L = C_L′v² − m(g_n + κ_v v²); demand m(v²κ − g_lat); factor w of the point | Flat: neither crest, nor banking, nor point factor | Add κ_v and the banking from the normals of the waypoints (slope already there for the profile) |
| ai.c 3302-3303 (smoothing) | H̃ = (2, 1.5, 1)/4.5 on **H**, then sign damper (§3.3 f) | Smoothing (2, 1.5, 1)/4.5 on `want − v`, without damper | Add the damper (modes 0/1/2, 0, ±0.01, ×2 per tick) |
| ai.c 3318 | Planner: a₄ = **2·dt/f₁** | 2 × 0.025 fixed | Divide by f₁ |
| ai.c 2180-2219 `pedal_pass` | I = max(**d_coast**; 0.05)·a₄; full brake = **B_max**; front-wheel drive variant | I = max(**b**; 0.05)·a₄, almost equal to O, so an all-or-nothing pedal; full brake = 1 | I on the drag deceleration (k_tr·v²/m). Full brake = B_max (§3.4), computed from Fmax, radius, engine braking and brake torque of each wheel. Add the front-wheel drive variant |
| (missing) after ai.c 3336 | **Brake × x**, x = min(1; f₁ + 0.1·max(−H̃; 0)), above 15 to 20 m/s | Nothing: brake up to 1 in the middle of a corner | Add. It is the most direct gap with "brakes in the corner then goes off" |
| physics.c 3631-3655 `phys_hold_throttle` | h = (drag·r/current ratio − T0)/T1 at the current revs | drag + rolling / best force over all the gears, without T0 | Formula of the PC (T0 and T1 are already in `phys_neutral_throttle`) |
| ai.c 3313-3317 | Steering cut outside front-wheel drive, as a product after the planner | Before the planner (min instead of product), also in front-wheel drive | Apply after the planner pass, × (1 − 0.25c), not in front-wheel drive |
| ai.c 3322-3324 | Pass **B** (B − v, band 2·dt) then pass A (band max(dt; 0.5 − 0.02q), dt = 0.025) | `cap_b` blended into `want` and smoothed; Vp in pass A | Separate pass B, not smoothed; Vp through B; dt = 0.025 |
| ai.c 2121-2174 `slip_reaction` | U capped at 1 **after** the predictor; oversteer also frozen by the 50 N lock; U_prev and cap applied during the lock; everything skipped 1 s after each placement (0x3E74); front-wheel drive branch | U capped first (l. 2130); oversteer not frozen; nothing during the lock; no start window; no front-wheel drive | Follow §3.4 point 9 |
| ai.c 3328-3336 | 0.8 off road; in state 5, B_max outside the edges − 0.25 m | 0.8 off road | State 5 only if an equivalent exists |
| ai.c 736 and 643-680 (`mark_limit`) | Mark: limit = max(floor; v − (v − v_m − 1)²/v) if v > v_m + 1.1 | Cap = v_m·(1 + outside the band) | Formula of the PC |
| physics.c 3079-3111 `phys_ai_gear` | Upshift: revs > `UpshiftAlgorithm` (0.975 × limiter by default) and g > 0.8 at the two rear wheels. Downshift: revs < D_g (`DownshiftAlgorithm`, 0.80 to 0.91 of the revs reached after the upshift). No clutch wait. Reverse → neutral → 1st | Upshift: revs > limiter − `rev_logic`. Downshift: revs < 0.55 × limiter and lower gear < 0.82 × limiter. Wait `ease_timer`/clutch | Read the two keys (defaults 0.975; 0 and 0.91; 0.80; 0.60) and compute D_g. Keep the clutch wait only as long as the port's AI transmission is not rigid (adaptation) |
| ai.c 537-599 `bake_into`/`bake_speeds` | A single profile, dry line, raw curvature +0xB8, **3D** distance, backward and forward passes like the port, tables in race mode (`sub_428730`) or reference mode (`sub_59D750`) | Three profiles (dry, inner, outer), curvature by a three-point circle, horizontal distance | Once the pedal follows the live walk, keep a dry profile for V_min and the target. 3D distance |

---

## 5. Order of implementation

1. **Brake pedal** (direct, against leaving the track): full brake = B_max; scale x = f₁ + 0.1·max(−H̃, 0) above 15 to 20 m/s; inner band on the coasting deceleration; planner band 2·dt/f₁.
2. **Cornering capacity** in `phys_pace`: Fmax formula of the AI tyre and blend 0.2/0.8 towards the weaker axle (then lateral transfer, aero, SE). Braking in the walk with the ellipse and the drag.
3. **Live walk**:
   - limits V_corner × P′ − U² on the curvature of the line, averaged over 3 points;
   - margin at the same point; factor according to the margin × `AIBrakingStiffness`;
   - remaining distance at the first segment; stop at 0.9·V_min or 2 m/s;
   - minimal H; smoothing; sign damper;
   - pedal on H̃; `desired` reduced to the recorded target.
4. **Fixed tick of 1/40 s** for the controller, without which the constants above are wrong by 50 %.
5. Separate pass B (Vp through B), holding throttle of the PC, steering cut after the planner.
6. Grip details: U capped late, full lock, window of 1 s after placement, front-wheel drive branch.
7. Gearbox: `UpshiftAlgorithm`/`DownshiftAlgorithm`.
8. Finishing touches: `corner_speed` without the `g_top` cap, crests and banking, lateral offsets on the curvature, formula of the marks, recorded target (× 0.92, ≤ 80, rise ≤ a_m·dt), single dry profile in 3D distance.

---

## 6. Uncertainties

1. **Segment factor = speed margin, not length.** Checked in the assembly of `sub_429D50`. The stack slot read for 0.025 (0x42AD8A) is written at the head of the iteration by the margin L − R (0x42A9B4, compared with H just after). It is written with the length of the segment only **after** the computation of the factor (0x42AE98), for the time equation (0x42B059). `spec_garage.md` and PORTING.md speak of length: to be corrected.
2. **B_max**: `sub_593D40` returns the **maximum** of the four terms, so the pressure where the last wheel saturates. The wheel field +0x2A0C is read as an inverse of the maximum brake torque, without proof. The radius (+0x29E4) and Fmax (+0x2990) are sure.
3. **Search of the cornering speed**: the exit condition (change of sign) is deduced from the logic; the FPU flags of the decompiled code are unreadable.
4. **Mode of the profile in a race**: `sub_428730` (race mode) probably runs after the initialisation of the vehicles (`sub_59D750`, reference). The final profile would then be in race mode. The exact order of the calls was not traced.
5. **0x5874 = V_min** and not the top speed: sure (`sub_428730` stores there the minimum of +0xD0 over branch 0). `spec_peloton.md` (φ = (v − 0.5·Vt)/(1.5·Vt), "slow waypoint ≤ 0.9·Vt") is to be read again with this meaning.
6. **Factor w (+0xCC) of the waypoint**: role certain (it multiplies any capacity), origin not read (grip of the ground probable).
7. **File of bonuses per waypoint** (0x3E8C/0x3E90, `sub_424F90`) and flag `byte_74B4B8` (bonus = +0x0C of the point): content and use case not identified. Without a file, zero bonus.
8. **Downshift**: track flag (`byte_9D4B56`) that adds the 3rd term of `DownshiftAlgorithm`, direction of the comparison with 1.03 × 0x3188, and nature of 0x3188: not established. The default values (0.975; 0) and (0.91; 0.80; 0.60) are read in the HDV constructor.
9. **State 5**, byte of the physics that conditions 0x3CAC, flag `byte_B21C94`: roles not identified. *(21 November 2026: `byte_B21C94` is the safety car's state, §3.4 point 6.)*
10. **Missing roots**: if the time equation has no real root (the car would stop before the end of the segment), the PC keeps the roots of the previous segment. The port can take τ = Δs/R or stop the walk.
11. **Smoothing (3, 2, 1)/6 and brake rule**: taken from `spec_ai_physics.md`. Their exact place in the tick was not read again here, `sub_4318C0` does not decompile.
12. **Signs**: the convention of κ (left/right → table B or C) is that of the code. The port must choose the direction in the same way as for the lateral, or take min(B, C) if it keeps only one table.

---

## 7. Complements of 18 November 2026: use of the front tyres and gap to the line in the walk

Copy `p2_3` (outputs `cs01.txt` to `cs20.txt`: disassembly of `sub_429D50`, `sub_426D90`, the end of the tick `sub_4318C0` around 0x431A20, `sub_4215B0`, `sub_424570`, the accesses to the fields 0x3E7C, 0x3E80, 0x5724, 0x5728, the reading of `slowwhenpushed`; decompilations already extracted `e15.txt`, `m18.txt`). Searched from the telemetry of the real game at Montreal (recording `rfvita_telem_024.csv`, BMW Sauber #09 given to the AI): at the entry of corner 3-4 and of the hairpin, the game keeps the brake at full (B_max) well after the point where the port's walk lets go, then goes off at full throttle earlier.

### 7.1 The use of the front tyres U removed from the limits (§3.3 b) [H]

- **Who writes it**: the tick (`sub_4318C0`), after the state machine (`sub_42C020`) and **just before** the walk (`sub_429D50`), sets 0x3E7C = ½ (u₀ + u₁) and 0x3E80 = ½ (u₂ + u₃): the mean of the **demands u** (field +0x54 of each wheel block of the physics object, the quantity |σ| of the AI tyre of the last pass, `spec_ai_physics` §2.4) of the two front wheels, and likewise for the two rear ones. No cap.
- **Who reads it**: the walk, for each limit, L = V_corner × P′ − 0x3E7C² (at the starting point at 0x42A88E and for each next point at 0x42ACF1); the pack (`sub_42D9D0`, called by `sub_430A90` after the walk) takes s = max(0x3E80; 0x3E7C) (`spec_peloton` §4.7 point 10: S ×= max(0; 1 − s)).
- **What the pedal block leaves there**: `sub_426D90` (called further on in the same tick) first stores there the blend 0.7/0.3 of the front u (0.7 on the smaller), then this blend capped at 1 (0x427544). Nothing reads this field before the next tick writes it again: the capped value serves only the recovery of the throttle cap, inside `sub_426D90`. The memory of the front predictor (0x3EAC, U_prev) receives the blend **before** its cap (0x4274FF).
- **Effect**: as long as the front tyres slide hard (corner entry on the brakes and the steering: u from 2 to 5), each limit of the walk goes down by U² (4 to 25 m/s); the margin H becomes very negative, the scale factor of the brake (f₁ + 0.1·max(−H̃; 0)) goes up to 1 and the brake stays at full until the front grips again; the car arrives slower at the apex, then goes off at full throttle (large margin). On a straight line (u < 1) the effect stays below 1 m/s.
- **Measurement** (port, same car): at corner 3-4, U is 1.4 to 1.7 during the last braking, the limit of the apex goes down by 2 to 3 m/s; the point where the brake goes below 0.5 goes from s 699.6 to 704.9 (game: 703.6); the minimum speed from 121.7 to 114.6 km/h (game 114.0) before the strength rule of §27 of `spec_ai_physics`.
- Certainty: high (disassembly of the tick, of the two writes and of the two reads; the constant 0.5 is `flt_673910`).

### 7.2 The curvature taken tighter by the gap to the line (§3.3 a) [H]

In `sub_429D50`, before the limit of the starting point (0x42A540 to 0x42A7D8) and for each next point (0x42AB60 to 0x42ACD0).

- **Conditions**: the vehicle does not have the "special" flag (+0x5F0C, the safety car) and the speed (0x57C4) exceeds **15 m/s** (strictly). Otherwise no offset, neither at the start nor in the walk.
- **Gaps** (latitudes counted from the line point E of their waypoint, `spec_steer` §0): d₁ = λ_v (0x5744, the latitude of the car at its current waypoint, from the waypoint step of this tick) − λ_L (0x573C, the latitude of the line at the aimed waypoint, of this tick); d₂ = λ_A (0x56F8, the aimed latitude, written by the lateral `sub_421FF0` at the **previous** tick) − λ_L. **Low** gap o_b = max(0; −d₁; −d₂); **high** gap o_h = max(0; d₁; d₂) (the comparison goes through a stack value that is 0 outside the approach to the stall).
- With **a single line** (`drivinglines` = 1, 0x3EB4): o_h += 3.5 while the timer T_bas (0x5994) runs, o_b += 3.5 while T_haut (0x5998) runs.
- **Front-wheel drive** (+0x31B4 = 2): both × 2.5.
- Both × `slowwhenpushed` of the AIW (0x74B4B0, bounded to [0; 1] at the reading); × (1 − `AI Realism`) only if σ (0x5A8C) < 0 and the corner indicator of the previous walk (0x3ED8, double) < −0.25, or σ > 0 and the indicator > 0.25.
- These two values are kept as they are for the whole walk; if both are zero, no curvature is changed.
- **Starting point** (the waypoint that precedes the current waypoint): only with a single line (otherwise both gaps are 0 at this place); each × (1 + max(0; |o| − w′)), w′ the road width of this point counted from its line point (+0x90 at the low side, +0x94 at the high side; the value of the AIW minus 1.5 m), then the corrected curvature (below); it enters `sub_59A3F0` with the point's own geometry.
- **Each next point**: the averaged curvature of the point (its line, `sub_4215B0`) serves first, **not corrected**, the corner indicator; then each gap × (1 + max(0; |o_b| − min(−B⁻; w′_b)))² at the low side and × (1 + max(0; o_h − min(B⁺; w′_h)))² at the high side, B⁻ and B⁺ (0x5724, 0x5728) the road band of the **previous** tick (`spec_steer` §3.4, set back to their mean by the lateral when they cross, 0x4220DA), w′ the widths of the point; then the corrected curvature enters `sub_424570` (the cornering speed with the point's own geometry).
- **The corrected curvature**: r = 1/κ; M = the larger of the two gaps (after their amplification); if r > 0, r′ = r − min(M; 0.3·r); otherwise r′ = r + min(M; 0.3·|r|); κ′ = 1/r′ if r′ ≠ 0. The radius is **always reduced**, whatever the side of the gap, by 30 % at most (constants ±0.3 in double, `dbl_6741E0`, `dbl_6741D8`).
- **Effect**: a car off its line sees all the corners ahead of it tighter (at 1 m from the line in a corner of 20 m: radius 19 m, speed −2.5 %); beyond the road edge the amplification (1 + overshoot)² slows down strongly.
- Certainty: high on the conditions, the formulas and the fields (read in the disassembly, x87 stack followed instruction by instruction); medium on the zero value of the stack compared with the gaps (deduced from the decompilation: it is something else only in the approach to the stall).

### 7.3 Port (rfvita, 18 November 2026)

`ai.c`: `walk_in` takes U = ½(u₀ + u₁) of the car (`phys_state_tyre_use`, the saved car for a walk done ahead, the car in use otherwise); `lateral_offsets`, `offset_curv`, `road_band` and the fields `lam_car_e`, `lam_line_e`, `lat_e`, `band_lo_e`, `band_hi_e`, `bend_all` of the Bot; `slip_reaction` keeps U_prev before its cap; the decision to overtake takes s = max(½(u₀ + u₁); ½(u₂ + u₃)).

## 8. Complements of 19 November 2026 (evening): the drag of the tables, the acceleration of the step

Copy `p2_3` (outputs `w01.txt` to `w23.txt`: `sub_598D90` around 0x599D19-0x599DFA, `sub_59A800`, `sub_59A920`, `sub_593C60`, `sub_593CF0`, `sub_4217B0`, `sub_5A0870` around 0x5A090C, `sub_593F50`, `sub_41AEE0`, `sub_420DE0`, the calls of `sub_4318C0`, `sub_5A7520`, `sub_443F20`; decompilation of `sub_598D90` already extracted in `p1_susp/ia43.txt`). Searched from the telemetry of the real game at Montreal (recording `rfvita_telem_024.csv`): since the walk measures the car by its point R, the port braked 1 to 2.5 m (one tick) too early at each corner and let go of the brake too early.

### 8.1 What was read again and found equal to the port [H]

Order of the general pass (`sub_4625A0`: step of all the cars, tick of all the cars, then `sub_4441B0` → `sub_443F20` → `sub_5A7520` → `sub_5A1290`, the physics of the AI, then the telemetry at the end of the step); readers of g (0x586C, written only by the step and by the replacement `sub_425AC0`) and of v (0x57C4); first segment of the walk (length +0x7C of the starting point, the previous one of W₀, minus g); factor f (margin of the starting point); solving of the time (`sub_420DE0`: a x² + b x + c, root (√(b² − 4ac) − b)/2a, called with (−d f; −R; Δs)); smoothing (2; 1.5; 1)/4.5 and sign damper; output of the pedals (0x2940 written at the end of the tick, read by the pass: no delay). In the game's telemetry the speed goes down from the row where the brake appears. The steering computed again from the recording with the point of the nose and the point of g separated (local tool) confirms g measured from R (minimum at 1.95-2.1 m ahead of the CG for both; RMS gap 0.066 with g taken 1.5 m further back against 0.020).

### 8.2 The drag of the tables k_tr (+0x37F4) [H]

`sub_598D90`, after the table of the decelerations: k_tr = longitudinal drag of the AI's aero (+0x331C) + [0.225 × (c₀/r₀ + c₁/r₁) + 0.275 × (c₂/r₂ + c₃/r₃)] × (downforce +0x3324 × 4096 + m × 9.81) / 4096, with cᵢ = `RollingResistance` / vertical stiffness of the tyre at its pressure (+0x140 of the wheel block, set at the fitting `sub_5A0870`) and rᵢ the effective radius (+0xA0): the rolling resistance of the four tyres at the load of 64 m/s, split 45/55, brought back to a term in v². Constants: 4096 (`flt_6DD4E0`), −9.81 (`flt_673A08`), 0.275 (`flt_698C80`), 0.225 (`flt_6FA1D8`), 1/4096 (`flt_6A25EC`).
Readers: the deceleration of the walk (`sub_59A800`: min(grip; table) + k_tr × v²/m + slope), the coasting band of the pedals (`sub_4217B0`: k_tr × v²/m − slipstream), the slipstream (`sub_593CF0`), the holding throttle (`sub_593C60`: (k_tr × v_rel² × mean radius / ratio − t₀)/d) and the pack (same field, seen from the vehicle at +0x37F8). The acceleration estimate (`sub_59A920`) takes the drag +0x331C alone.
BMW F1 2007: k_tr = 0.911 against 0.751 for the aero alone (+21 %), that is 1.5 m/s² more in the planned deceleration at 280 km/h (44.3 instead of 42.8). Certainty high (decompilation and disassembly).

### 8.3 The rolling of the acceleration estimate (`sub_59A920`) [H]

a = min(grip; engine) − ([Σ cᵢ × ¼ × load L(v) + 2 × (front brake drag +0x326C + rear +0x3280)] / mean radius of the driven wheels +0x37F0 + drag +0x331C × v² + 0.03 × |Y|) / m − slope. The load is that of the speed (downforce included), not the static load. Certainty high.

### 8.4 The available acceleration a_m (+0x3E9C) [H]

Written by the step (`sub_425CC0`) for a car of type ≠ 0: `sub_59A920` at the larger of the expected speed of the previous tick (+0x5AAC) and of the speed (+0x57C4), at the geometry of the waypoint nearest to the CG (`sub_593F50`: search `sub_41AEE0` from the last one found when the CG has moved by more than 0.25 m: forwards then backwards while the horizontal distance to wp_pos goes down, then the box of the waypoint and, outside it, all the waypoints), floor 0. Certainty high.

### 8.5 Port (rfvita, 19 November 2026, evening)

`physics.c`: `phys_ai_table_drag` (k_tr, kept on the car as the game keeps it on the object, read by `phys_ai_hold`), `phys_ai_roll_parts`; `ai.c`: fields `kt`, `rc`, `fr`, `rbar` of `PerfT`, `e_decel_at`, `accel_at`, the two coasting bands, `cg_waypoint` and a_m in `plan_speed` (the search starts from the current waypoint; the box and the full search, off the track, are not taken up).
Effect at Montreal (024 against the port of 1248596, same conditions, before §30 of `spec_ai_physics`): braking points at 1 m from the game instead of 1 to 2.5 m too early (1-2 160.7 against 160.1; 8-9 1,922.1 against 1,922.5; hairpin 2,587.2 against 2,586.3; chicane 3,811.1 against 3,810.7); releases of the brake at the game's (3-4 704.2 against 704.5; 8-9 1,982.3 against 1,982.6; hairpin 2,677.8 against 2,677.8); hairpin 61.6 → 54.8 km/h (game 53.0); laps 77.07 → 76.63 s (76.90).

## 9. Complements of 27 November 2026: the walk at turns 3-4 read again, the 50 N lock

### 9.1 The walk read again and found equal to the port [H]

Read again for the turns 3-4 of Montreal (`sub_429D50`, its callees): the walk starts from the waypoint before the
current one (+0x194 of 0x5684); each segment's factor comes from the margin at its start point, its deceleration from
`sub_59A800` at the planned speed of that point on the point's own dry line geometry (+0xB8 to +0xCC, not averaged), less
the slipstream term; `sub_59A800` takes the lateral capacity always from table C (the table at 0x36A8, whatever the
sign of the demand) and the longitudinal one from table A (0x3628), the grip ellipse as A(L)·√(c² − Y²)/c·s/m, the
brakes' table read with the game's integer conversion of s − 0.5; the segment's time is the positive root of
d·f·τ² + R·τ = Δs (`sub_420DE0`: a·x² + b·x + c with a = −d·f, b = −R, c = Δs); the first segment's length is the start
point's +0x7C less 0x586C. 0x586C is recomputed at every tick of the waypoint step (`sub_425CC0`): the 3D distance from
the car's point P to Q, the projection of P, when it passed the waypoint, on the waypoint's line across (E + perp·t, t
the horizontal product of P − E with perp); the passing test is (wp_pos − P)·(the waypoint's vector) < 0 in x and z. The
segments' length +0x7C is the 3D distance between the line points E (+0xE0) of the point and of its next one
(`sub_4327A0`). Two cases the port does not take: `sub_420DE0` writes no root when a is 0 or when its discriminant is not
above 0 (the walk then keeps the last segment's time), and a first segment whose length is negative (the car past the
next point's line before the passing test turns) gives two negative roots, a time of 0; the port divides Δs by R in the
first case and floors the first segment at 0.01 m in the second. Neither was met on Montreal's turns 3-4.

### 9.2 The 50 N lock (`sub_426D90`) [H]

At every tick of the pedals' block, before the passes of B and A and whatever the placement's second (§3.4 point 9), the
least of the four wheels' loads under 50 N sets the deadline +0x3E6C to the tick's clock + 5·dt (0x5838 + 5 × 0x583C).
The oversteer branch, the front-wheel drive's cut and the front predictor are skipped while the clock is at or below the
deadline (0x42711F, 0x42735E); the use of the last tick is kept all the same, the ceiling still caps the throttle and
climbs. A placement (`sub_4304B0`) sets the deadline to −1. The clock of the tick five ticks later is the deadline itself
(0.125 s is a whole number of the float clock's steps): the lock holds the detecting tick and the five after it.

### 9.3 Port (27 November 2026)

`ai.c`: `slip_freeze_mark` (the deadline, every tick, before the placement's second), `slip_reaction` (frozen at or below
it), `plant` (−1). Until then the port counted 5 steps from the detecting one, inside the placement's second's test.
