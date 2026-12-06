# Clean-room specification — Menu settings without effect (rFactor 1): overall note

12 November 2026. Single behaviour note for the "menu settings" mission of rfvita (audit `menu_audit.md` §6). Read in the exe (working copies under `reglages/`, never the master) and in the player's files. The addresses `sub_XXXXXX` are landmarks; no code of the exe is reproduced.

Parts:
- **A.** Physics of the player: `FWCenter`, `EngineBrakingMap` (below).
- **B.** Inputs: axes, digital controls, `Speed Sensitive Steering`, `Steer Ratio Speed`.
- **C.** Driving camera: looks, lookahead, exaggeration of the yaw, head, far plane.
- **D.** Wear of the tyres, multipliers of wear and of fuel.
- **E.** Weekend: `Starting Pos`, end of the race, season block of the `.cch`, `ConfigOverrides`.

---

# A. Physics of the player: centre of the front wing and engine braking map

## A.1 `FWCenter` (landmark `sub_57F6F0`, preparation of the player's physics)

- The reader of the HDV (`sub_5AB930`) stores `FWCenter`, `RWCenter`, `BodyCenter` (and the diffuser) as they are, in metres.
- At the preparation of the car, the game forms two reference points at the reference plane (height = −offset of the plane): the **middle of the two front wheels** (attachments of wheels 0 and 1) and the **middle of the two rear wheels** (wheels 2 and 3).
- The centre of pressure of the front wing = front middle + `FWCenter` (x, y, z). The centre of the rear wing = rear middle + `RWCenter`, that of the body = rear middle + `BodyCenter`, that of the diffuser = rear middle + its key. That is what ISI's comments of the HDV say ("offset from center of front axle" for `FWCenter`, "of rear axle" for the other two).
- Key absent: null offset, so the centre of the front wing is on the front axle.
- The preparation of the AI (`sub_5A1630`) uses the same convention.

Difference of the port (before correction): the player counted `FWCenter` from the rear axle (z = z_rear + FWCenter.z); the AI already counted it from the front axle.

## A.2 `EngineBrakingMap` (landmarks `sub_5AAD90`, `sub_57F6F0`, `sub_57BE30`)

- The engine file gives `EngineBrakingMapRange=(min, step, n)` and `EngineBrakingMapSetting`; the value of the setting is v = min + step × notch (like any HDV setting).
- At the preparation, the car keeps **κ = v × 30/π / 100**: v is a percentage of throttle per rpm, brought back to a fraction per rad/s. ISI's comment confirms it: "if you want 10% throttle at 6000 RPM, set the middle number to 10/6000".
- At each step, on the player's throttle (stage of the inputs, before the engine, the aids and the idle): q = κ × ω_engine (rad/s) = v × rpm / 100. If q > 0, **throttle ← (throttle + q) / (1 + q)**. The released pedal gives q/(1 + q) (≈ q) and the pedal fully down gives 1: the travel of the pedal is spread again between the floor and 100 %, it is not a simple max.
- The physics of the AI does not have this stage.

Difference of the port (before correction): the floor was v × rpm taken as a **fraction** (100 times too much), applied as max(throttle, floor): with `EngineBrakingMapSetting` ≠ 0 (formulas), the throttle was fully open from ~8,000 rpm.


---

# B. (part "entrees")

## Clean-room specification — Player's input settings: axes, digital controls, steering (rFactor 1)

Source: `rFactor.exe` 1.255, private copy of the IDA database (`reglages\entrees\rf.i64`), decompilation and disassembly read for the behaviour only. The `sub_XXXXXX`, addresses and offsets are **landmarks**, not things to reproduce.
Related notes: `spec_ai_physics.md` (the AI car uses nothing of what follows), `spec_tick.md` (rate of the player's physics).

**Summary.** Between the device and the rack, the command of the human player goes through six stages, in this order:

1. **Raw reading** of the DirectInput axis (`sub_4A5F70`). The dead zone of DirectInput itself is forced to 0 at the opening of the device (`sub_4B3D70`); the game applies its own.
2. **Axis curve** `Center` / `Dead Zone` / `Sensitivity` → x ∈ [−1; 1], then cut into two half-axes (constants precomputed by `sub_4A5DF0`).
3. **Binding** of each command (key, button, half-axis) → value ∈ [0; 1] and "pressed" state (`sub_4A66E0`, `sub_4A6760`).
4. **Sampling at a fixed rate** and interpolation (`Fixed Rate Inputs`), then an optional **analogue filter**, a truncated mean (`sub_4AD200`, `sub_4AD180`).
5. **Digital controls**: `Keyboard …` ramps or weighted method (`sub_4AD200`).
6. **Car side** (`sub_57BE30`, at each physics step of the player): swap of throttle/brake in automatic reverse, effective steering lock L(v) (`Steer Ratio Speed`), speed sensitivity factor φ(v), opposite-lock exception (aid *Opposite Lock*), steering aid (*Steering Help*), then rack.

---

## 1. Keys and locations

The object of the controller file is a **global** (`unk_AAE2D8`, built by `sub_4A3F90`, keys registered by `sub_4A0310`). The current value of a key is at +20 bytes from its object.

| Key (`Controller.ini`) | Default | Bounds | Object | Value | Read by |
|---|---|---|---|---|---|
| `Analog Control Filter` | 0 | 0–31 | +368 | `dword_AAE45C` | `sub_4AD200` |
| `Filter Samples` | 3 | 3–10 | +404 | `dword_AAE480` | `sub_4AD200`, `sub_4AD180`, `sub_4AD040` |
| `Fixed Rate Inputs` | 1 | 0–1 | +476 | `byte_AAE4C8` | `sub_4B3A70` (creation of the thread) |
| `Auto Reverse` | 0 | 0–1 | +500 | `dword_AAE4E0` | `sub_57BE30` |
| `Steer Ratio Speed` | 20.0 (m/s) | 0–9999 | +536 | `flt_AAE504` | `sub_57BE30`, `sub_57EB80` |
| `Speed Sensitive Steering` | 0.6 | 0–1 | +572 | `flt_AAE528` | `sub_5786A0` (copy × 0.95 into the car, field +0x250) |
| `Keyboard Weighted` | 0 | 0–1 | +636 | `byte_AAE568` | `sub_4AD200` |
| `Keyboard Damping` | 1.6 | 0–16 | +696 | `flt_AAE5A4` | `sub_4AD200` |
| `Keyboard Steering` | 0.2 | 0–1 | +732 | `flt_AAE5C8` | `sub_4AD200` |
| `Keyboard Throttle` | 0.5 | 0–1 | +768 | `flt_AAE5EC` | `sub_4AD200` |
| `Keyboard Brake` | 0.5 | 0–1 | +804 | `flt_AAE610` | `sub_4AD200` (brake **and** handbrake) |
| `Keyboard Clutch` | 0.2 | 0–1 | +840 | `flt_AAE634` | `sub_4AD200` |
| `Steering Wheel Range` | 270 | 90–1440 | +972 | `dword_AAE6B8` | visual only (`sub_58F040`: rotation of the 3D steering wheel = Range·π/360 per unit) |
| `Axis [d, a] Dead Zone` | 0.0 | 0–1 | +1676 + 108·k | `unk_AAE978` + 108·k | `sub_4AB100` |
| `Axis [d, a] Sensitivity` | 0.5 | 0–1 | +1712 + 108·k | `AAE99C` + 108·k | `sub_4AB100` |
| `Axis [d, a] Center` | 0.5 | 0–1 | +1748 + 108·k | `AAE9C0` + 108·k | `sub_4AB100` |

For the axes: k = 8·d + a, d = device (0 to 2), a = axis (0 to 7) in the order X, Y, Z, RX, RY, RZ, S0, S1. These are the eight axis fields of the DirectInput pad state.

Aids of the PLR (`[ DRIVING AIDS ]`) concerned: `Opposite Lock` and `Steering Help`. `sub_5786A0` copies them into the aid bytes of the car (+0x9C *Opposite Lock*, +0x9D *Steering Help*), bounded to the aids allowed by the session.

---

## 2. Axes (question 3)

### 2.1 Constants per axis

They are computed at the opening of the device and at each reapplication of the controller file (`sub_4AB100` → `sub_4A8470` → `sub_4A82D0` → `sub_4A5DF0`):

- [r_min; r_max]: range **read on the device** (DirectInput range property). The game imposes no range; the usual default value is 0–65535.
- R = r_max − r_min.
- **Centre**: c = r_min + C·R, with C = `Center` bounded to [0; 1].
- **Half-width of the dead zone**: h = ½·Z·R, with Z = `Dead Zone` bounded to [0; 1].
- **Slopes**: k⁺ = 1 / (r_max − h − c) and k⁻ = 1 / (c − r_min − h). Each is 0 if its denominator is exactly zero.
- **Shape exponent**: s = 2·S, with S = `Sensitivity` (lower bound 0). The game stores 2·S directly.

Before the reading of the file, the device carries Z = 0.05 and s = 1; these values are replaced at once.

### 2.2 Value of the axis (at each reading of the device)

Let r be the raw value (integer converted to float) and g(y) = s·y + (1 − s)·y²:

- **Special case**: r = 0 exactly → x = −1, before any other computation.
- **r ≥ c**: if r − h < c, x = 0. Otherwise y = min(1, (r − h − c)·k⁺) and x = g(y).
- **r < c**: if r + h > c, x = 0. Otherwise y = min(1, (c − r − h)·k⁻) and x = −g(y).

Properties:

- The **dead zone is at the centre** c, of half-width h, that is a total width Z·R (Z = 0.1 gives 5 % of the travel on either side of the centre). The remaining travel is spread again to reach ±1 exactly at the stop. There is **no dead zone at the ends**.
- **Sensitivity**: g(0) = 0, g(1) = 1, g′(0) = s. With S = 0.5, the curve is **linear**. S = 0 gives y² (soft centre); S = 1 gives 2y − y² (sharp centre, slope 2). For y = 0.5: g = 0.25 (S = 0), 0.50 (S = 0.5), 0.75 (S = 1).
- The curve is the same for all the axes: steering wheel, pedals, clutch.

### 2.3 Half-axes and bindings

- Each axis gives two **half-axes**: if x ≥ 0, (a+) = x and (a−) = 0; otherwise (a+) = 0 and (a−) = x.
- A command bound to a half-axis takes the **absolute value** of this half-axis, in [0; 1]. It is "pressed" if this value exceeds 0.5.
- A command bound to a key or to a button (the hat directions count as buttons) is 1 if pressed, 0 otherwise.
- **Steering**: u = (Steer Right) − (Steer Left) ∈ [−1; 1], positive to the right. The analogue path is taken only if **both** steering commands are bound to half-axes. Otherwise both go through the digital path (§4), a half-axis then counting as pressed beyond 0.5.

### 2.4 Steering wheel and pedals

- **Steering wheel (centred axis)**: Steer Left on X−, Steer Right on X+, so u = x. `Center` corrects an off-centre wheel; `Dead Zone` acts around the centre; `Sensitivity` shapes both sides symmetrically.
- **Pedals combined on a single axis** (throttle on one half, brake on the other): with C = 0.5, each pedal covers half an axis. The dead zone is around the common rest position.
- **Pedal on a separate axis**: with C = 0.5, **only half of the travel counts**; the other half falls into the opposite half-axis, not bound. To correct it, C is placed on the **rest position**: 1.0 if the pedal rests at r_max and it is bound to the half-axis −, 0.0 if it rests at r_min and it is bound to the half-axis +. Then:
  - the whole travel is spread over [0; 1];
  - the dead zone becomes a dead travel h = ½·Z·R **at the start** of the pressing, without a dead zone at the end of the travel;
  - g applies to the whole travel.

  No code of automatic calibration of `Center` has been found: the value comes from the file (see Uncertainty 6).
- The special case r = 0 → −1 has no effect in the usual cases. If the range starts at 0, r = 0 is the low stop and the formula already gives −1 for C > 0; for C = 0, only the half-axis − (normally not bound) reads 1. It would become a nuisance for a device with a symmetric range, whose centre would read −1 (Uncertainty 5).

---

## 3. Sampling, interpolation and analogue filter (question 5, input part)

### 3.1 Fixed-rate thread

- **`Fixed Rate Inputs` = 1** (default): a thread (`StartAddress`, `004ABB50`, created by `sub_4B3A70`) reads all the devices and all the bindings about **every 9 ms**, never less than 6.75 ms after the previous reading. It stores the time-stamped samples in a ring of 16 cells (`sub_4AB950`).
  - When the car reads its commands (`sub_4AD200`), each analogue value is **linearly interpolated** between two consecutive samples around the targeted physics instant. The phase is bounded to [−1; 2], so up to one interval of extrapolation. Each interpolated half-axis is then bounded to [0; 1] (`sub_4A7C80`).
  - If the last sample is too old, a reading is forced on the spot. The exact timing (lead of half a mean frame period) is not cleared up (Uncertainty 3).
- **`Fixed Rate Inputs` = 0**: the values are read once per update of the inputs (`sub_4B0DA0`, once per frame), without interpolation.
- In both modes, the **"pressed" state** used by the digital controls is the current state, read once per update of the inputs (`sub_4A66E0`).
- The **hardware plugins** receive the values "Accelerate", "Brake", "SteerLeft", "SteerRight", etc. and can replace them (`sub_4B0DA0`). Not detailed.

### 3.2 Analogue filter

- `Analog Control Filter` is a mask: 1 throttle, 2 brake, 4 handbrake, 8 steering, 16 clutch. Default 0: no filter.
- For each filtered command, the value is replaced by the **truncated mean** of its last N values, N = `Filter Samples` (3 to 10): sorting, removal of one minimum and one maximum, mean of the N − 2 remaining. With N = 3, it is the **median** of the three.
- The steering is filtered on the difference (right − left).
- The N values are taken:
  - with the thread: one per sampling interval (about 9 ms), at the same interpolation phase;
  - without the thread: one per update of the inputs (`sub_4AD040` shifts the history).
- The filter has an effect only on a command **bound to an axis**. The digital controls ignore it.

---

## 4. Digital controls (question 4)

They concern any command that is not bound to a half-axis: **keyboard key or pad button**, despite the name "Keyboard". They are evaluated in `sub_4AD200` at each call, with Δt = physics step of the player: `sub_581500` calls `sub_57BE30` once per step. The state persists from one call to the next. The test screen of the commands (`sub_4C5880`) integrates by sub-steps of about 0.01 s.

Notation: K_s, K_t, K_b, K_c for `Keyboard Steering`, `Throttle`, `Brake`, `Clutch`; D = `Keyboard Damping`.

### 4.1 Linear method (`Keyboard Weighted` = 0, default)

The rate is **10·K per second**.

- **Throttle**: pressed, u ← min(1, u + 10·K_t·Δt). Released, u ← max(0, u − 10·K_t·Δt·m), with m = 1.5 if the brake is pressed, 1 otherwise.
- **Brake**: pressed, u ← min(1, u + 10·K_b·Δt); released, u ← max(0, u − 10·K_b·Δt).
- **Handbrake**: same rule with **K_b**. There is no key of the handbrake's own.
- **Clutch**: pressed, u = 1 **immediately**. Released, u ← max(0, u − 10·K_c·Δt).
- **Steering** (u ∈ [−1; 1], δ = 10·K_s·Δt):
  - left alone: if u > 0, u ← u − 3δ; then u ← max(−1, u − δ);
  - right alone: if u < 0, u ← u + 3δ; then u ← min(1, u + δ);
  - neither of the two, or both: u comes back towards 0 by δ, without passing 0.

  The return is therefore **4 times faster** as long as u is still on the side opposite to the key.
- With the defaults:
  - steering: 2 /s (centre → stop in 0.5 s, return to the centre at 2 /s, crossing to the other side at 8 /s);
  - throttle and brake: 5 /s (0 → 1 in 0.2 s; throttle released during a braking: 7.5 /s);
  - clutch: instantaneous declutching, re-engaging at 2 /s (0.5 s).

### 4.2 Weighted method (`Keyboard Weighted` = 1)

Each command has a position u and a speed w, persistent. Stiffness k = **40·K** (s⁻²). At each call, in this order (semi-implicit Euler):

1. **Force.**
   - Pedals, handbrake, clutch: pressed, w ← w + k·Δt; released, w ← w − k·u·Δt.
   - Steering: d = (right pressed) − (left pressed) ∈ {−1, 0, 1}. If d ≠ 0, w ← w + k·d·Δt; if d = 0, w ← w − k·u·Δt.
2. **Damping**: w ← w − D·√k·w·Δt.
3. **Position**: u ← u + w·Δt.
4. **Stops**: below 0 (steering: below −1), u is set to the stop and w = 0; above 1, u = 1 and w = 0.

Continuous reading:

- **Released**: ü + D·√k·u̇ + k·u = 0. It is an oscillator of angular frequency ω₀ = √k and damping ratio ζ = D/2, hence the comment "2.0 = critical".
- **Pressed**: ü = k − D·√k·u̇. It is a **constant push**, not a spring towards 1; the limit speed is √k / D and the travel stops dead at the stop.
- The weighted method has **neither** the factor 1.5, **nor** the return ×3, and the clutch is **not** instantaneous there.
- With the defaults (D = 1.6, ζ = 0.8):
  - steering: k = 8 s⁻², ω₀ ≈ 2.83 rad/s, limit speed ≈ 1.77 /s, return to the centre with an overshoot of about 1.5 %;
  - throttle and brake: k = 20 s⁻², ω₀ ≈ 4.47 rad/s, limit speed ≈ 2.8 /s;
  - clutch: k = 8 s⁻².

### 4.3 Analogue controls

For a command bound to an axis, the output is **directly** the value of §2, possibly interpolated and filtered (§3). There is **no ramp**.

---

## 5. Car side: steering lock, speed sensitivity, aids (questions 1 and 2)

`sub_57BE30` runs on the player's car at each physics step; the AI car does not use it. Notation:

- u: steering coming from §2 to §4, in [−1; 1].
- **V**: linear speed of the body, world vector in m/s. v = |V|, **3D norm**, all components included.
- V_x, V_z: components of V in the frame of the body (x lateral, z longitudinal, nose towards −z).

### 5.1 Reference steering locks

`sub_571F60` computes them at the application of the setting:

- **L_set** = value of `SteerLockSetting` = min + notch × step, on the range `SteerLockRange` of the HDV, in radians (degrees × π/180).
- **L_max** = maximum of the range = min + (n − 1) × step.

### 5.2 Extra steering lock at low speed — `Steer Ratio Speed` (question 2)

At each step, with V_r = `Steer Ratio Speed`:

- if v ≥ V_r: **L(v) = L_set**;
- otherwise: **L(v) = L_set + (L_max − L_set) · ½ · (1 + cos(π·v / V_r))**.

Properties:

- At a standstill, L = L_max. At V_r/2, it is the mean of the two. The transition is a half cosine, with a zero derivative at both ends.
- With V_r = 20, the weight of L_max is 0.854 at 5 m/s, 0.5 at 10 m/s, 0.146 at 15 m/s and 0 at 20 m/s.
- V_r = 0 disables the extra lock: L = L_set always.
- **No pit lane condition**: the rule depends on the speed alone and applies everywhere, including in a slow hairpin.
- Without effect if the setting is already at the maximum of the range (L_set = L_max).

### 5.3 Speed sensitivity — `Speed Sensitive Steering` (question 1)

- The car carries **S = 0.95 × the key** (default 0.6, so S = 0.57). `sub_5786A0` makes the copy at the initialisation of the car (`sub_581220`) and at each switch of an aid (`sub_4610D0`).
- If S > 0:
  - **φ(v) = 1 − S · ½ · (1 − cos(π·v / 64))** for v < 64 m/s;
  - **φ = 1 − S** for v ≥ 64 m/s.

  The constant π/64 is 0.0490873852 per m/s. If S = 0, φ = 1.
- **u₁ = u · φ(v)**.
- φ applies to the **command**, after the axes, the filter and the ramps. It therefore acts **in the same way on an analogue steering wheel and on keys**. As the angle of the wheels is roughly u₁·L(v) (§5.6), this amounts to reducing the available steering lock by the factor φ. The speed v is the same as in §5.2.
- Values for S = 0.57:

| v (m/s) | 0 | 5 | 10 | 20 | 30 | 40 | 50 | ≥ 64 |
|---|---|---|---|---|---|---|---|---|
| φ | 1.000 | 0.991 | 0.966 | 0.873 | 0.743 | 0.606 | 0.495 | 0.430 |

### 5.4 Opposite-lock exception (aid *Opposite Lock*)

It applies just after §5.3, if the aid byte *Opposite Lock* ≠ 0, V_z < 0 (the car goes forward) and V_x² + V_z² > 9 (more than 3 m/s in the plane of the body):

- **b = atan2(−V_x, −V_z) / L(v)**: the slip angle of the body expressed in command units, that is the command that would align the front wheels with the speed.
- If the command **before φ** (u) and b have **the same strict sign** and |b| > φ, then **u₁ = u · min(|b|, 1)** instead of u·φ.

With this aid, the speed sensitivity therefore never prevents countersteering up to the slip angle. Without the aid, there is no exception. The exact sign of V_x relative to the sign of the command is not cross-checked (Uncertainty 1).

### 5.5 Steering aid (*Steering Help*, levels 1 to 3)

It applies after §5.4 and **replaces** u₁. It starts again from u (before φ) and from the multiplier φ′ kept in §5.3 and §5.4 (φ, or min(|b|, 1)).

- **Target**: a point of the AI line (waypoints of the AIW) located about **D = 3 + 0.29·max(0, V·t)** metres ahead of the nearest waypoint, t being the direction of the line. This point is shifted by **half** the current lateral gap of the car, for a progressive convergence (exact walk: Uncertainty 2).
- ψ = angle, in the horizontal plane, between the direction of the nose and the direction of the target, brought back to [−π; π]. **h = bound(ψ / L(v), −1, 1)**.
- **Low speed or reverse**: if V_z > −1 m/s, h ← −h·V_z when V_z ≤ 1, otherwise h ← −h. The aid fades out under 1 m/s forwards and is reversed when going backwards.
- **Levels 1 and 2**: a = min(θ / L(v), φ′), with θ = **9.5°** at level 1 and **6.5°** at level 2.
  - If u and h have the same strict sign: u₁ = u · max(|h|, a).
  - Otherwise: u₁ = u · a.

  The player's own authority is brought down to θ of wheel angle (or less with φ′). It extends up to what the line requires when the player turns in that direction.
- **Level 3, on the track**: u₁ = h + u·ρ, with ρ = max(φ′, h + 0.15) if u < 0 and ρ = max(φ′, 0.15 − h) if u ≥ 0, then u₁ is bounded to [−1; 1]. A full command therefore reaches at least ∓0.15 / ±0.15.
- **Level 3, in the pit lane**: the steering is entirely automatic (h multiplied by a distance factor in [0; 1], not cleared up).

### 5.6 Rack

- **f = u₁ · L(v) / L_max** drives the two front tie rods. The offset of each tie rod is neutral + G_i·f, where G_i depends on the suspension geometry and on |sin L_max| (computation in `sub_571F60`).
- f = 1 therefore gives L_max, and the wheel angle is **≈ u₁·L(v)**, up to the geometric non-linearity (Uncertainty 7).
- **No smoothing** has been found between u₁ and the rack: the command is applied as it is at each physics step.
- `Steering Wheel Range` sets only the rotation of the 3D steering wheel shown.

---

## 6. Other stages that modify the command (question 5, summary)

- **No inputs accepted** (flag +0x94 of the car null; presumed meaning: human commands inactive): steering 0, throttle 0, brake 1, clutch 0.
- **`Auto Reverse` = 1**, automatic shifting at level 3 and **reverse gear engaged**: the throttle takes the input value of the brake and the brake that of the throttle. The automatic shift into reverse is handled elsewhere (not detailed).
- **Throttle floor**: if q = (car+0x2784) × (car+0x2790) > 0, throttle ← (throttle + q) / (1 + q). Quantities tied to the engine, meaning not cleared up (Uncertainty 8).
- **Braking aid** (levels 1 and 2): can raise the brake and cut the throttle according to a target speed computed on the line ahead of the car. Not detailed.
- **Automatic pit lane**, **launch control**, **control by the AI**: replace pedals and steering. Not detailed.
- **Traction control, ABS, limiter, automatic clutch**: they act further on, in the transmission. Outside the scope of this note.
- **`Mimic Steering`** (force feedback only): `sub_57EB80` inverts the axis curve by bisection (on `sub_4A61D0`, a copy of the curve of §2.2) to place the steering wheel at the steered angle. It uses the same L(v) and φ, without effect on the command.
- In a particular state of the interface (`sub_4B0DA0`, condition not cleared up, probably a text input), all the commands are read at 0.

---

## 7. Current values of the player `xfg` (read, not modified)

- `Controller.ini` (designated by `Current Control File="Controller"` of the PLR): `Speed Sensitive Steering` 0.6; `Steer Ratio Speed` 20; `Keyboard Weighted` 0; `Keyboard Damping` 1.6; `Keyboard Steering/Throttle/Brake/Clutch` 0.2 / 0.5 / 0.5 / 0.2; `Analog Control Filter` 0; `Filter Samples` 3; `Fixed Rate Inputs` 1; `Auto Reverse` 0.
- Axes of device 0: `Dead Zone` 0, `Sensitivity` 0.5, `Center` 0.5 everywhere.
- Bindings: Accelerate "(1, 6)", Brake "(1, 5)", Steer Left "(1, 2)", Steer Right "(1, 1)", Clutch In "(0, 16)", Handbrake "(0, 89)". The first number seems to designate the type or the device, the second the element. Probable reading but not checked: 1 = X+, 2 = X−, 5/6 = the two halves of Z, so combined pedals (Uncertainty 9).
- PLR: `Steering Help` 0, `Opposite Lock` 0. For this player, only §5.2, §5.3 and §5.6 apply.

---

## 8. Differences found in rfvita (read only, nothing was modified)

| Place | Current port | Real game |
|---|---|---|
| `game/physics.c` l. 3233 | steering lock / (1 + 0.02·v·Speed Sensitivity/50) | L(v) of §5.2 (with `SteerLockRange` max and `SteerLockSetting`) and factor φ(v) of §5.3 applied to the command (S = 0.95 × key) |
| `game/physics.c` l. 3235 | first-order smoothing of the steering (10 /s) | no smoothing between command and rack for the player |
| `game/main.c` l. 501 | power curve |x|^e | g(y) = s·y + (1 − s)·y², s = 2·Sensitivity, dead zone centred (§2.2) |
| `game/main.c` l. 494 and 588–595 | fixed ramps at Δt = 1/60 s (steering 4/6 /s, pedals 6/10 /s), applied also to the stick when it is at the stop | rates 10·K /s integrated with the real Δt, return ×3 on countersteering, throttle released ×1.5 when braking, instantaneous clutch; no ramp on an analogue command |
| `game/physics.c` l. 1149 | a single steering lock value (`SteerLock`) | the player needs L_set **and** L_max |

---

## 9. Uncertainties

1. **Sign of V_x** in the opposite-lock exception (§5.4) and in the steering aid (§5.5): the structure (same strict sign, |b| > φ) is sure; the left/right orientation of the local x relative to the sign of the command is not cross-checked.
2. **Steering aid**: the walk of the waypoints up to the distance D is approximate in the decompilation (a segment length seems counted twice at the first step). The distance factor of level 3 in the pit lane is not cleared up.
3. **Timing of the sampling thread**: lead of about half a mean frame period, conditions of a forced reading (> 6.75 ms and > 2.25 ms). Without consequence for a port that reads the inputs once per frame.
4. **Physics Δt of the player**: `spec_tick.md` gives steps of 1/360 s for the player's car, not checked again here. The formulas of §4 depend on it only through the integration.
5. **r = 0 → −1**: certain special case. The presumed meaning ("axis absent from the device") is not proven.
6. **`Center`**: no other writer found (no interface slider, no automatic calibration). An indirect writing through the generic object of the keys is not excluded.
7. **Rack**: the exact relation f → wheel angle goes through the suspension geometry (outside the scope). "Angle ≈ u₁·L(v)" is an approximation.
8. **Throttle floor** (car+0x2784 × car+0x2790): formula sure, meaning unknown.
9. **Coding of the bindings** "(type, index)" of the controller file: not decoded.
10. **Time of the copy of S** into the car: only two callers are known (initialisation of the car and switch of an aid). A key modified while driving is perhaps taken into account only at one of these times.

---

# C. (part "camera")

## Clean-room specification — Settings of the driving camera (rFactor 1)

Source: `rFactor.exe`, working copy `reglages/camera/rf.i64` (decompilation and disassembly read for the behaviour only; raw outputs `reglages/camera/o1.txt` … `o16.txt`, `rng_out.txt`, `calls_out.txt`, `disp2_out.txt`). The addresses `sub_XXXXXX` are landmarks. Data consulted: `xfg.PLR`, `AE86_N2_Cams.cam`, `AE86_N2_Cockpitinfo.ini`, `ADVAN_L25.veh`, `GameData\Vehicles\HeadPhysics.ini`, `Brianza_JR.SCN`. Written on 12 November 2026. Completes `spec_cameras.md` (to be read first; its conventions and its numbering are taken up here).

---

## Conventions

- **Object of the graphics options of the PLR**: base `0x7525D8`. A float key is an object of 0x24 bytes; its current value is at +0x14, its minimum at +0x18, its maximum at +0x1C (`sub_446FD0`, parameters in the order name, default, min, max, comment). The addresses of the values are given in the table of §1.
- **Watched car** (`dword_756A64`, record of 0x5F48 bytes in the table `unk_756CA0`): position, 3×3 orientation matrix at +0x28, world speed at +0x4C, **shown steering value s** at +0x175C. This field is the same as the value `s` of `spec_cameras.md` §5.1.2 (it coincides with the field +0xCA8 of the graphics object, which `sub_47F580` bounds to [−1; 1]): local player → steering input of the physics; AI → steering command of the AI; remote or replay → value of the packet (`sub_480F30`). It is **never** a yaw rate nor the angle of the wheels.
- **Car frame**: +x left, +y up, +z back; a driving camera looks towards −z. The matrices of the engine (`sub_60BE80`) are R = R_y(H)·R_x(p)·R_z(r), stored by rows, columns = local axes expressed in world; the camera aims at −(column 2), its +x axis (column 0) is the left of the picture.
- **Commands**: each command has a value c ∈ [0; 1] (probably 1 pressed / 0 released for a key, the position for an axis; see Uncertainties). The names used are those of the controller file: Look Left/Right/Up/Down, Look Roll Left/Right, Cam Tilt Up/Down/Left/Right, Cam Turn Left/Right.
- **dt_r** = `dbl_9D5C70`: duration of the frame (real time), the same as for the LocalCams in `spec_cameras.md`.
- All the angles are in **radians**, the distances in metres.

---

## 1. Registration of the keys (`sub_446FD0`, from the code 00456263…00456431)

| PLR key | Value at | Default | Min | Max | Registered comment |
|---|---|---|---|---|---|
| Glance Rate | `flt_754CBC` | 7.0 | 0 | +FLT_MAX | Rate to follow controller for glancing |
| Look Up/Down Angle | `flt_754CE0` | 0.4 | −FLT_MAX | +FLT_MAX | Angle to look up/down (pitch) w/ controller in radians (= degrees / 57) |
| Leanahead Angle | `flt_754D04` | 0 | −FLT_MAX | +FLT_MAX | Angle to lean head (roll) w/ steering in radians (= degrees / 57) |
| Look Roll Angle | `flt_754D28` | 0.75 | −FLT_MAX | +FLT_MAX | Angle to lean head (roll) w/ controller in radians (= degrees / 57) |
| Glance Angle | `flt_754D4C` | 0.75 | −FLT_MAX | +FLT_MAX | Angle to look left/right (yaw) w/ controller in radians (= degrees / 57) |
| Lookahead Angle | `flt_754D70` | 0 | −FLT_MAX | +FLT_MAX | Angle to lookahead (yaw) w/ steering in radians (= degrees / 57) |
| Head Physics | `flt_754D94` | 1.0 | 0 | 256 | Fraction of head physics movement applied to cockpit view (position AND rotation) |
| Head Rotation | `flt_754DB8` | 1.0 | 0 | 256 | Additional head physics multiplier affecting rotation only |
| Exaggerate Yaw | `flt_754DDC` | 0.2 | −2 | 2 | Visually exaggerates the heading angle of the vehicle by rotating the head (which may improve "feel") |

FLT_MAX = 3.4028·10³⁸ (no practical bound). The sliders of the menu have their own ranges (see `menu_audit.md`): Look Ahead 0 to 0.2, Head Movement 0.5 to 1, Exaggerate Yaw −1 to 1. The test PLR (`xfg.PLR`) contains the default values.

Notations used next: ρ = Glance Rate, A_ud = Look Up/Down Angle, A_lean = Leanahead Angle, A_roll = Look Roll Angle, G = Glance Angle, A_la = Lookahead Angle, k_HP = Head Physics, k_HR = Head Rotation, E = Exaggerate Yaw.

---

## 2. Look angles: Glance, Look Up/Down, Lookahead, Leanahead, Exaggerate Yaw

All these settings feed **three look angles** of the vehicle's camera set itself: a pitch θ_L, a heading ψ_L and a roll φ_L (fields +0x4C, +0x50, +0x54 of the object `sub_4338E0`). They are computed by `sub_4390B0`, then applied by `sub_43A4C0`.

### 2.1 When

- **Once per frame**, on dt_r. The computation is skipped (the angles stay frozen) when the global state `sub_53F8C0(&unk_ADDEF8)` is 2 or 3 (probably pause or menu).
- The **targets** are computed only if the current vehicle camera is of type 0, 1 or 2, that is **nosecam, cockpit or TV cockpit**. For the swingman, the onboards and the internal types, the targets are 0, unless an internal flag (`dword_75599C`) is raised; this flag is not a key of the PLR and seems tied to a developer mode (see Uncertainties). In normal play, it is 0.
- The ramp of §2.4 runs in every case. When going from the cockpit to the swingman during a side look, the angle therefore comes back to 0 at the speed ρ instead of disappearing at once.

### 2.2 Targets

c(X) denotes the value of the command X. The "Cam" terms count only if the free movement of the camera is **disabled** (`byte_74EF8D` = 0, command Toggle Free Move); otherwise these commands serve the free view.

- Aimed pitch: θ* = A_ud · [c(Look Up) − c(Look Down) + c(Cam Tilt Up) − c(Cam Tilt Down)].
- Aimed heading: ψ* = E·Y + G · [c(Look Right) − c(Look Left) + c(Cam Turn Right) − c(Cam Turn Left)] + A_la · s.
- Aimed roll: φ* = A_lean · s + A_roll · [c(Look Roll Right) − c(Look Roll Left) + c(Cam Tilt Right) − c(Cam Tilt Left)].

Here s is the shown steering of the **watched car** (0 if there is none) and Y the term of exaggeration of the yaw (§2.3). No term depends on the yaw rate, on the acceleration or on the speed, except Y.

Consequences:
- **Look Left / Look Right** aim at ±G (0.75 rad ≈ 43° by default) as long as the key is held, then come back to 0 at the release. With both keys pressed, the contribution is null (and the look back can activate according to the option, `spec_cameras.md` §1.4).
- **Look Up / Look Down** aim at ±A_ud (0.4 rad ≈ 23°).
- **Lookahead** is a look proportional to the **steering**: ψ* = A_la·s, at most ±A_la at the stop. There is neither a filter of its own nor a dependence on the speed. It is 0 by default.
- **Leanahead** leans the head in proportion to the steering (0 by default).
- With an analogue axis assigned to Look Left/Right, the look is proportional to the axis.

### 2.3 Exaggerate Yaw (term Y)

Computed only if E ≠ 0 and if there is a watched car.

1. Speed of the watched car expressed in its frame: u = Rᵀ·V, with R its orientation (+0x28) and V its world speed (+0x4C).
2. Slip angle β = atan2(u_x, −u_z): the angle between the forward axis (−z) and the speed, positive when the speed goes towards the **left** of the nose (+x).
3. "Tent" function g, continuous:
   - g(β) = β if |β| ≤ 0.175 rad (10°);
   - g(β) = (π − β) · 0.0589902 if β > 0.175;
   - g(β) = (−π − β) · 0.0589902 if β < −0.175.
   The constant is 0.175 / (π − 0.175). g therefore grows up to 0.175 rad for 10° of slip, then goes down linearly to 0 for a car that goes straight backwards (β = ±π).
4. Fade at low speed: with v_h = √(u_x² + u_z²) (speed in the plane of the car, without the vertical component), it is multiplied by min(1; v_h / 10). The term dies out linearly under 10 m/s.
5. Y = g(β) · min(1; v_h/10), and the contribution to the aimed heading is E·Y.

As a positive look heading turns the view towards the right (§2.5), a speed directed to the left of the nose (β > 0, nose pointed to the right of the trajectory) turns the look **even more to the right**. The rotation of the car relative to its trajectory therefore looks amplified by a factor of about 1 + E, up to 10° of slip. With E = 0.2 and a slip of 5° above 10 m/s, the look turns by 1°. Beyond 10° of slip, the effect decreases and is 0 when going purely backwards.

### 2.4 Glance Rate: linear ramp

At each frame, each of the three angles x ∈ {θ_L, ψ_L, φ_L} moves towards its target x* by at most ρ·dt_r:

  x ← x + max(−ρ·dt_r; min(ρ·dt_r; x* − x)).

It is a **constant rotation speed**, without a spring, without overshoot and without exponential smoothing. The same bound applies to the three axes and to **all** the terms (glance, lookahead, leanahead, exaggeration). With the defaults (ρ = 7 rad/s), a side look of 0.75 rad settles in 0.107 s and a look upwards of 0.4 rad in 0.057 s. The lookahead and the exaggeration are therefore limited to 7 rad/s, but not filtered otherwise. With ρ = 0, the angles stay frozen.

### 2.5 Application to the view (`sub_43A4C0`)

At each frame, for the current vehicle camera:
1. the LocalCam computes its position and its angles (base point, OrientationRate, PositionOffset, Radius; `spec_cameras.md` §4);
2. the matrix M of these angles is formed, then turned **in the frame of the camera**, in this order: M ← M·R_y(ψ_L), then M ← M·R_x(θ_L), then M ← M·R_z(φ_L) (`sub_60C910`, `sub_60C890`, `sub_60C980`). Then come, in the same order, the offsets of the free view (`flt_74EF9C`, `flt_74EF94`, `flt_74EFA4`);
3. the angles are extracted and given to the main view with the position, which is **not** modified. The look pivots about the viewpoint.

Directions, deduced from the matrices:
- ψ_L > 0 turns the view towards the **right**. Look Right therefore gives a positive target and looks to the right;
- θ_L > 0 raises the view (Look Up);
- φ_L > 0 tilts the up axis of the camera towards the right (head leaning to the right, Look Roll Right).

These rotations are applied **after** the OrientationRate smoothing: they are filtered only by the ramp of §2.4. They are also added on top of the look back, which turns the base orientation round (`spec_cameras.md` §4.1). They apply to all the cameras of the vehicle set (cockpit, TV cockpit, nosecam, and return to 0 on the others). The track cameras do not use them.

### 2.6 Summary per camera

| Camera | Glance, Look Up/Down, Look Roll | Lookahead, Leanahead | Exaggerate Yaw | Head Physics / Head Rotation |
|---|---|---|---|---|
| Cockpit (type 1) | yes | yes | yes | **yes** (§3) |
| TV cockpit (type 2) | yes | yes | yes | no |
| Nosecam (type 0) | yes | yes | yes | no |
| Swingman, onboard | no (return to 0) | no | no | no |

---

## 3. Head movement: Head Physics and Head Rotation

### 3.1 Where it acts

Only the **COCKPIT** camera uses it. Its base point is computed by `sub_58E2B0`:

- base point: B = O + R·(Eyepoint + Δp + (0; h_seat; z_seat));
- base orientation: Q = R ∘ Rot(ϑ), followed by the vibration of the cockpit (`sub_58E190`, off topic here).

Here O and R are the graphics origin and orientation of the car, Eyepoint comes from the cockpitinfo, h_seat and z_seat are the seat settings (`flt_7545C0`, `flt_75459C`), Δp is the displacement of the head and ϑ its rotation vector (axis × angle), both in the car frame. Rot(ϑ) is the rotation of angle |ϑ| about the axis ϑ (`sub_60C4F0`).

As PositionOffset is then turned by Q (`spec_cameras.md` §4.2), the rotation of the head also moves the eye about the base point. For the AE86 (Eyepoint = 0, PositionOffset ≈ (−0.37; 0.85; 0.14)), 2° of head pitch move the eye by about 3 cm.

Neither the TV cockpit (`sub_5889C0`: CameraTarget + TVOffset), nor the nosecam, nor the swingman, nor the onboards (`sub_588980`) have a head movement.

Δp and ϑ are written (`sub_5927C0`, fields +0xBE4 and +0xBF0 of the graphics object) only for the **car of the local player**, at each graphics frame (`sub_5A6500`, branch "local player", which calls `sub_57EB20`). The head is simulated only in the full physics of the player. An AI watched in cockpit keeps the initial value of these fields, probably zero (see Uncertainties).

### 3.2 Physics model of the head (HeadPhysics file)

The VEH names the file (`HeadPhysics=`, read by `sub_47D9D0`). The AE86 gives `Headphysics.ini`, which does not exist in its folder: the file found is probably `GameData\Vehicles\HeadPhysics.ini`. Reader: `sub_56D3D0`.

- **Rigid body** of mass m (`HeadMass`) and diagonal inertia (`HeadInertia`). Its reference position h₀ is a fixed point of the frame of the body, its reference orientation is that of the body. It undergoes **gravity** m·g (g = 9.81 m/s² towards world −y) and the forces of the springs. It exerts **no reaction** on the car.
- **Springs** (`Spring=Sliding|Normal|FreeDamping`, as many as wanted). Each has an attachment point on the head a_h (`SpringHead`, head frame) and an attachment point on the body a_c (`SpringBody`, converted at the loading into a fixed point of the body frame), a direction u (`SpringDir`, body frame, Sliding only), a contact length L_c (`SpringCollLen`, default 0), a stiffness k and a damping c (`SpringParams=(k, c)`), and "squared" terms k₂ and c₂ (`SpringSquared=(k₂, c₂)`). If `SpringParams` is read without a prior `SpringSquared`, k₂ = (20/3)·k; c₂ is 0 by default.
- **Force of a spring** (`sub_56D990`), at each evaluation of the physics:
  - world points P_h = p_head + R_head·a_h and P_c = p_body + R_body·a_c; gap d = P_c − P_h; relative speed w = v(P_c) − v(P_h), with the rotation of each body;
  - direction n = R_body·u for Sliding, n = d/|d| for Normal and FreeDamping;
  - extension x = n·d and x̂ = max(−0.05; min(0.05; x));
  - effective stiffness and damping: k_e = k + k₂·x̂, c_e = c + c₂·x̂. It is **not** symmetric in x: with k₂ = (20/3)·k, the stiffness is 1.33·k at +5 cm and 0.67·k at −5 cm;
  - if L_c > 0 and |x| < L_c: no force;
  - Sliding and Normal: f = k_e·x + c_e·(n·w), force F = f·n. If L_c > 0, the force is removed when f has the opposite sign to x (the spring only pulls back);
  - FreeDamping: F = k_e·x·n + c_e·w (the damper acts on the whole relative speed, in all directions);
  - F applies to the head at the point P_h, with the torque that results from it.
- **Integration**: the head is integrated in the step of the full physics of the player (`sub_581500`, forces accumulated by `sub_57B8C0`), at the nominal step of 1/360 s (`sub_581220`) with an adaptive subdivision. It is not a computation per frame: the camera reads the most recent state.
- **Settling at the loading** (`sub_57F5B0` → `sub_57F1B0`): the head is left to settle under 1 g, body still, by steps of 1/720 s then 1/360 s, until the speeds and the forces are negligible (65,536 iterations at most). The sag is then measured (Δp_s, ϑ_s, by the same function as in §3.3, **without** bounds). The body attachment points are moved and turned by this sag, then the head is put back at h₀. At rest under 1 g, Δp = 0 and ϑ = 0: the camera moves only under the effect of the accelerations, brakings, turns, bumps and rotations of the body.

### 3.3 Output to the camera (`sub_5784D0`, active bounds)

At each frame, for the player's car:

- Δp = k_HP · [R_bodyᵀ·(p_head − p_body) − h₀], then each component is bounded to [MinPos_i; MaxPos_i];
- ϑ = k_HP · k_HR · rotvec(R_bodyᵀ·R_head), then each component (pitch x, heading y, roll z) is bounded to [MinOri_i; MaxOri_i]. The bounds `MinOri`/`MaxOri` are read in degrees and converted to radians.

The bounds apply **after** the multipliers. Head Physics = 0 therefore freezes the head, and Head Rotation = 0 keeps only the translation. There is neither gain nor additional filter on the camera's side. The cockpit then smooths its orientation by OrientationRate (999 for the AE86, almost rigid).

**Peculiarity.** The settling of §3.2 uses the same function, so values already multiplied by k_HP (and by k_HP·k_HR for the rotation). With Head Physics ≠ 1 at the loading of the car, the sag is compensated only in part: the head keeps a rest offset of (1 − k_HP)·Δp_s, multiplied then by k_HP at the display. With the generic file (vertical spring of 1,000 N/m, 6 kg), Δp_s,y is about −5 cm before bounding. Direct reading of the code, visual effect not checked.

### 3.4 Values of the AE86 (generic file `GameData\Vehicles\HeadPhysics.ini`)

- m = 6.0 kg; inertia (0.032; 0.028; 0.029) kg·m².
- MinPos (−0.03; −0.08; −0.05) m, MaxPos (0.03; 0.08; 0.015) m; Min/MaxOri ±7° on the three axes.
- Sliding springs: vertical (0; 1; 0), k = 1,000 N/m, c = 225 N·s/m; fore/aft (0; 0; −1), 1,700 / 382; lateral (1; 0; 0), 8,500 / 351. The three are attached at (0; −0.05; 0.01) on the head side and on the body side.
- FreeDamping springs: attachments at (2; 0; 0), k = 63.9, c = 1.31 (yaw and roll); attachments at (0; 0; 2), k = 21.3, c = 1.52 (yaw and pitch).
- The `HeadMaxPos` / `HeadMaxOri` of the cockpitinfo concern only the helmet seen from the outside (comment of the file, reader `sub_5641F0`). They play no part in the camera (not traced further).

---

## 4. Far plane of the driving cameras

### 4.1 Rule

At each frame, after the computation of the vehicle's camera (`sub_43A4C0`), the **main view** (`MAINVIEW`) receives (`sub_5CC330`):

  near = the near plane of the active camera;
  far = f_AD × the far plane of the active camera.

In the same call, the LOD multiplier of the view becomes LODMultiplier × f_AD. The track cameras do exactly the same with their own planes (`sub_43ACC0`).

**Where a vehicle camera's planes come from** (corrected on 28 November 2026, see 4.5):

- The `LocalCam` blocks of the car's `.cam` (file `Cameras=` of the VEH) are read as they are (`sub_43F6B0`; a block without `ClipPlanes` gives 0 and 0, none of the 660 installed `.cam` lacks it).
- At the session's loading, `Game::Init` (`sub_463B40`) loads the scene (`VidMan::Init`, `sub_4900B0`: the SCN's `View=` blocks create the views with their `ClipPlanes`, `sub_5DE600`), then the vehicles (`DynMan::Init`, `sub_4612F0`), then the cameras (`CamMan::Init`, `sub_43C690`). No frame is drawn in between.
- `CamMan::Init` finds the view `MAINVIEW` (by its name, `sub_5CC420`) and, for **every loaded vehicle** (`sub_475FD0`), replaces the far plane of each of its cameras (the four fixed ones and the onboard list) by **the far plane the main view has at that moment**: the one of the SCN's `View=mainview`. The near plane of the `.cam` is kept.
- The camera set the frame draws with (`sub_43C2F0`: the default cameras `sub_434F80`, then the player's car's `.cam`, then a `cams.cfg`, each through the set's loading method `sub_437F20` → `sub_434370`) gets the same treatment at each loading: every camera of the set, the internal types 5 to 8 included (`2SEATER`, `3SEATER`, `LEFT_OF_PITS`, `RIGHT_OF_PITS`, `spec_cameras` §7.1), takes the far plane the main view has at that moment (at `CamMan::Init`, `sub_43C2F0`, the SCN's).
- When the watched car changes (`sub_436620`, `CamMan::Restart` `sub_43B610`), the set copies the cameras of that vehicle, already set at `CamMan::Init`.
- **Result: a vehicle camera's far plane is the SCN's `View=mainview` far plane** (× f_AD at each frame); its `.cam` gives only the near plane. Only a scene without a view `MAINVIEW` leaves the `.cam`'s far planes (no copy is made). A vehicle loaded after `CamMan::Init` (a driver joining a multiplayer session) would keep its `.cam`'s; the port has no such vehicle.
- The track cameras (`TrackingCam`, `StaticCam` of the track's `.cam`, readers `sub_440050`, `sub_43DC30`) keep their own `ClipPlanes` (no copy: the two readers of the main view's far plane in the exe are the two above).
- There is **neither minimum nor maximum** between the two: the SCN's value is the vehicle cameras' plane, a track camera's is its own.
- The view recomputes its projection and its clipping planes with these values (`sub_5CBB10`). An object whose bounding sphere begins beyond the far plane is not drawn (`sub_5CDE10`).
- The fog of the `.scn` (FogIn/FogOut) plays no part in this plane.

### 4.2 Global factor f_AD (`flt_9D5C34`): Auto Detail Framerate

`flt_9D5C34` is the field +0x3C of the video manager (object `unk_9D5BF8`). It is set to 1.0 by its constructor (`sub_48DBC0`) and at each video restart (`sub_48EB50`). It is then updated once per frame by `sub_48F190` (called by `sub_48F620`), which depends on the PLR key **`Auto Detail Framerate`** F (integer, default 0, "0 to disable", value at `dword_755070`):

- in an "outside driving" situation (`byte_AB8ADC` ≠ 0): f_AD = 1;
- otherwise, the last 4 frame durations dt_r are kept, sorted, and t̃ = mean of the two medians is taken. If F·t̃ ≤ 1 (rate at least equal to F), the target is 1. Otherwise it is max(0.5; 1/(F·t̃));
- f_AD joins its target: going up, by 0.2·t̃·(|gap| + 0.01) per frame; going down, by t̃·(|gap| + 0.01) per frame, but only if the gap exceeds 0.05; without passing the target.

The factor therefore stays in [0.5; 1]. **With `Auto Detail Framerate` = 0 (test PLR), f_AD = 1 permanently.** The same factor reduces the number of visible cars (`sub_496C40`).

### 4.3 Result for the AE86 at Brianza_JR

`AE86_N2_Cams.cam`, `Brianza_JR.SCN` (`View=mainview`: `ClipPlanes=(0.50, 1500.00)`):

| Camera | ClipPlanes of the `.cam` | Planes applied (f_AD = 1) |
|---|---|---|
| COCKPIT | (0.075; 700) | near 0.075 m, **far 1,500 m** |
| TVCOCKPIT | (0.305; 700) | near 0.305 m, far 1,500 m |
| NOSECAM | (0.30; 700) | near 0.30 m, far 1,500 m |
| SWINGMAN | (0.50; 500) | near 0.50 m, far 1,500 m |
| ONBOARD001/002/003/005/006/007 | near 0.075 to 0.305; far 700 | the `.cam`'s near, far 1,500 m |
| ONBOARD004 | (0.30; 500) | near 0.30 m, far 1,500 m |

Conclusion: in every vehicle camera, the AE86 cuts at **1,500 m** at Brianza_JR in the real game (750 m at worst if Auto Detail Framerate is active and the rate collapses); its `.cam`'s 700 m and 500 m are not used. The near plane of the cockpit is 0.075 m, and not 0.5 m. The far plane of each track and view is in the port's survey (`PORTING.md`, "The view distance of the track's SCN").

### 4.4 The other views

- **Rear view and mirrors** (`sub_437F90`, at the mirror's setup `sub_43A380`): the planes of the SCN's view `REARVIEW` (`ClipPlanes`), replaced by the PLR's `Rearview_Front_Clip` and `Rearview_Back_Clip` when they are above 0. f_AD does not apply (`spec_perf` §2.5). The virtual mirrors and the look back in a vehicle camera draw this view.
- **Side views of the multiview** (`LEFTVIEW`, `RIGHTVIEW`: `sub_4379A0`, `sub_436320`): the main view's planes, copied at each frame.
- **Free view** (the mouse and the Cam commands): an offset of the current camera; the planes are that camera's.
- **Monitor** (`sub_4C8510`): the main view drawn in the monitor's rectangle, its field adapted to the rectangle; its planes stay those of the current camera, by the rule above.
- **Grid walk of a cinematic script** (`sub_55BAF0`, `spec_mods_seuls` §6): the planes of its `TrackingCam`, **without f_AD** (and its `LODMultiplier` without f_AD either).
- **Showroom** (`sub_500C90`): the first view of its scene (`Vview.scn`'s `mainview`: 0.05 m and 150 m; the view named `SPINNERVIEW` is looked for only without one, `spec_interface_restante` §5.2) keeps that SCN's planes; nothing changes them afterwards.

### 4.5 Correction of 28 November 2026

The reading of 12 November (4.1 and 4.3 before this date) took the `.cam`'s far plane for the vehicle cameras' and said the SCN's value was only the view's creation value. It missed the copy that `CamMan::Init` makes into the vehicles' cameras (`sub_475FD0`) and that the camera set's loading makes (`sub_434370`): the only two readers of the main view's planes by the camera code. The player's report (27 November 2026: "the view distance of a map's SCN file is ignored") is what this copy explains.

---

## 5. Points of comparison for the port

- Glance, Look Up/Down and Look Roll are **linear ramps** at ρ rad/s towards ±angle, and not springs. They apply in nosecam, in cockpit and in TV cockpit, after the OrientationRate smoothing, as a local rotation heading → pitch → roll.
- Lookahead and Leanahead use **the shown steering s** of the watched car (fraction of travel ±1), neither the yaw rate nor the angle of the wheels. They go through the same ramp.
- Exaggerate Yaw depends on the slip angle (tent at 10°, fade under 10 m/s), and not on the yaw rate.
- Head Physics and Head Rotation multiply the output of a **head simulation with springs**, integrated at the step of the player's physics and bounded by Min/MaxPos and Min/MaxOri. They apply only in cockpit, on the player's car.
- The far plane of a vehicle camera comes from the `.scn`'s `View=mainview` (× f_AD), never from the car's `.cam`, which gives only the near plane; a track camera keeps its own (§4.1, corrected on 28 November 2026).

---

## Uncertainties

1. **Sign of s (shown steering).** The code is sure: the heading target contains +A_la·s and the roll target +A_lean·s, and a positive look heading turns the view to the right. The lookahead therefore looks towards the inside of the turn if s > 0 corresponds to steering **to the right**. It is the hypothesis of `spec_cameras.md` §5.4, and the public interface of rFactor's plugins also describes the steering from −1 (left) to +1 (right). On the other hand, `spec_steer.md` concludes that a positive AI steering turns towards the left (increasing latitudes). If that note were right, the lookahead would look towards the outside of the turn. **To be settled by eye** with Lookahead = 0.2 in a right turn. Without effect with the defaults (A_la = A_lean = 0).
2. **Identity of the commands.** Look Left, Look Right and Look Behind are the entries 25, 26 and 27 of the state table of the commands (step of 0x74 bytes from `byte_AB3A10`). Look Up, Look Down, Look Roll Left and Look Roll Right are the entries 47 to 50. The internal order of each group is deduced from the order of the names; it is consistent with the look back by left + right and with natural directions. The entries Cam Tilt and Cam Turn line up exactly with the list of names (Swingman Up = 100). High confidence.
3. **Value of a command.** 0 or 1 is assumed for a key and 0 to 1 for an axis. The code that fills the analogue value (+4 of each entry) has not been read.
4. **`dword_75599C`** (looks allowed outside the driving cameras): field of the PLR object without a registered key, normalised to 0 or 1 at the loading (`sub_45C070`). It also serves for developer-type behaviours (mouse of the showroom, displays of numbers). In normal play, it is assumed to be zero.
5. **Head movement of the other cars.** The fields Δp and ϑ of the graphics object are written only for the local player (`sub_5A6500`); other writes exist in the initialisations (`sub_590450`, `sub_590CB0`), probably to zero. An AI watched in cockpit would therefore have no head movement. Medium to high confidence.
6. **HeadPhysics file of the AE86.** The VEH names `Headphysics.ini`, absent from the folder of the car; the usual search of files is assumed, which finds `GameData\Vehicles\HeadPhysics.ini`. Not checked in the search code.
7. **Physics and graphics frames.** It is assumed that the physics body and the graphics object have the same axes (x left, y up, z back). Δp is passed as it is from one to the other.
8. **`SpringDir`**: the comment of the file says "automatically normalized", but no normalisation was seen in the reader nor in the force computation. Without consequence for the generic file (unit directions). With a non-unit direction (for example FBMW07, (0; 0.15; −0.90)), the effective stiffness would be multiplied by |u|².
9. **Non-symmetric squared term** (k₂·x̂·x, and not k₂·|x|·x): it is a direct reading of the decompiled code; the disassembly of this passage has not been read again.
10. **Step of the player's physics**: 1/360 s at the initialisation (`sub_581220`), with adaptive subdivision in `sub_581500`. Whether it changes during a session has not been checked.
11. **State `sub_53F8C0` = 2 or 3** (frozen looks): assumed to be the pause or a menu.

---

# D. (part "usure")

## Clean-room specification — Wear of the tyres, multipliers of wear and of consumption (rFactor 1)

Block analysed: wear keys of the TBC, accumulation of the wear in the full physics of the player, effect on the grip, puncture, multipliers `Tire Wear Multiplier` / `Fuel Consumption Multiplier` (PLR, championship, GDB, TDF), display of the wear, fuel consumption of the player and of the AI, wear of the AI (briefly).
Source: `rFactor.exe` 1.255 (decompilation and disassembly read for the behaviour only) and files of the game (AE86_N2, Brianza, `xfg.PLR`). The addresses `sub_XXXXXX` are **landmarks**, not things to reproduce.
Related notes: `spec_hdvkeys.md` (AIWear, detail of the AI's wear), `spec_stands.md` (planned fuel, threshold `AIPitThreshold`), `spec_hud.md` §7.4 (picture of the damage), `spec_tick.md` (rates 1/360 s, 40 Hz, 1 Hz), `spec_ai_physics.md` §2.5 (AI grip).

---

## 0. Summary

- The wear of a tyre is a **fraction of remaining tread** `W`: 1 = new, 0 = worn. It starts from 1 at the fitting of a compound and only decreases.
- Physics of the player: `W` decreases **at each step of 1/360 s**, in proportion to the **vertical load**, to a **slip fraction** taken from the tyre curve, to the **square of the grip of the surface**, to the **square of the tread temperature relative to the optimum**, to a small term of camber and pressure, and to the factor `Wear` of the TDF material. There is **no** term of sliding speed.
- `W` ≤ 0 → `W` = 0 and **puncture** (only once): pressure ≈ 10 kPa, stiffness and dry grip collapsed.
- The grip is multiplied by `WG(W)`, linear interpolation of a curve of 17 points (1, then `WearGrip1` ×8, then `WearGrip2` ×8). The wear touches neither the radius, nor the stiffness, nor the temperature, nor the pressure (except at the puncture).
- PLR multipliers: integers **0..7**, labels `Off`, `Normal`, `X2`…`X7`, applied **as they are** (factor = the integer value). 0 cuts the wear / the consumption.
- The "vehicle status" page of the MFD draws the raw `W` (bar of 29 px × `W`, green > 0.8, yellow > 0.5, red otherwise).

Main landmarks:
`sub_584160` (reading of the TBC) and `sub_583AE0` (defaults of a wheel block);
`sub_57AC20` (fitting of a compound on a wheel of the player); `sub_5811E0` (change of compound, called from `sub_5A0870`);
`sub_581500` (physics step of the player) → `sub_56DD80` (tyre forces) → `sub_571920` (thermals, wear, wear grip);
`sub_56C8B0` (wear curve, double) / `sub_597640` (same curve, float, AI); `sub_569260` (puncture); `sub_569300` (pressure and stiffness);
`sub_572E80` (consumption of the player); `sub_57F6F0` (preparation of the player's physics);
`sub_5A0870` (fitting on the AI's side); `sub_59E800` (AI wear, grip and fuel); `sub_5A1630` (AI preparation);
`sub_49EEB0` (GDB keys `PlayerTireWear`…); `sub_49A1E0` / `sub_499F90` (TDF material, key `Wear`);
PLR register `00457510`–`004575A3`; `sub_453AB0` (mode prefixes); `sub_459AA0` / `sub_459140` (copy of mode);
`sub_458CE0` / `sub_458FD0` (championship ↔ PLR); `sub_46DB00` / `sub_46DFD0` (`.cch`);
`sub_4DAFD0`, `sub_4E53C0`, `sub_4E49BD` (value boxes of the interface); `sub_4B8570` / `sub_4B7780` (wear bar of the MFD).

---

## 1. Wear keys of the TBC

### 1.1 Storage

`sub_584160` reads each `[COMPOUND]`. The lines `FRONT:`, `REAR:`, `LEFT:`, `RIGHT:`, `FRONTLEFT:`, `FRONTRIGHT:`, `REARLEFT:`, `REARRIGHT:`, `ALL:` (and `NONE:`) open a wheel block. The keys that follow fill a working record; at the next block (or at the end of the compound), the record is **copied** into the targeted wheels, then **reset to the defaults** (`sub_583D80` → `sub_583AE0`). Each block therefore starts from the defaults, not from the previous block. The keys are read line by line: a repeated key overwrites the previous one.

### 1.2 Keys

| Key | Format | Default if absent | Handling at the reading | Meaning |
|---|---|---|---|---|
| `WearRate` | 1 real | **1.1904·10⁻⁷** (already "internal", not multiplied) | value read **× 3.2** | wear speed of the player (§3) |
| `WearGrip1` | 8 reals | see default of the curve | points C₁…C₈ | grip at 1/16 … 8/16 of wear |
| `WearGrip2` | 8 reals | see default of the curve | points C₉…C₁₆ | grip at 9/16 … 16/16 of wear |
| `WearGrip` | 8 reals (old form) | — | see below | grip at 1/8 … 8/8 of wear |
| `AIWear` | 1 real | **1·10⁻⁸** | none | wear speed of the AI (§8) |
| `AIPitThreshold` | 1 real | 0.85 | none | threshold of `WG` for the AI's stop (`spec_stands.md`) |
| `Softness` | 1 real | 0.5 | none | **not used** by the wear (no reader found) |

Keys that enter the wear formula without being "wear" keys (same wheel block):

| Key | Default | Role in the wear |
|---|---|---|
| `Temperatures=(T_opt, T_dép)` or `OptimumTemp=T_opt` | (90, 86.7) °C | T_opt sets the temperature term; T_dép is the temperature at the fitting |
| `OptimumPressure=(P_b, P_m)` (or `OptimumPressureBase` / `OptimumPressureMult`) | (139; 0) | optimum pressure P_opt(Fz) = P_b + P_m·Fz (kPa, Fz in N) |
| `HeatDistrib=(D_c, D_p)` | — | D_c in degrees (converted to radians), D_p in kPa: scales of the camber and of the pressure gap |
| `GripTempPress=(g_cold, g_hot, g_press)`; `TempAndPressGrip=(g_T, g_press)` gives (g_T, g_T, g_press) | (0.9; 0.9; 0.6) | loss of grip by temperature / pressure (§4.2) and overheating threshold (§3.6) |
| `HeatBasePeak=(h₀, h₁)` | (0.15; 0) | reference slip of the slip fraction (§3.3) |
| `Heating`, `Transfer`, `AirTreadRate` | — | thermal model, hence T̄ (annex A) |
| `LatCurve` (lateral slip curve) | — | normalisation K (§2) |

**Wear curve.** 17 points C₀…C₁₆; C₀ = 1 is implicit (new tyre), Cₙ is the grip when the wear is n/16, that is at `W = 1 − n/16`. An 18th point C₁₇ = C₁₆ serves as a guard for the interpolation.

- Default (no key): Cₙ = 1 − n·0.0625·0.3125 = 1 − 0.01953125·n, that is a straight line from 1 to **0.6875** at total wear.
- `WearGrip=(v₀…v₇)` (old form, ISI comment "grip fraction at 13 %, 25 %, … 100 % wear, tire will burst at 100 %"): C₂ⱼ₊₂ = vⱼ and the odd points are the middles, C₂ⱼ₊₁ = (vⱼ₋₁ + vⱼ)/2 with v₋₁ = 1. Thus C₁ = (1 + v₀)/2, C₃ = (v₀ + v₁)/2, …
- `WearGrip1` / `WearGrip2` are read **after** `WearGrip`: if both forms exist, the new one wins.
- AE86_N2 front: `WearGrip1=(0,996 … 0,967)`, `WearGrip2=(0,964 … 0,715, 0,7)`; `WearRate=5,495·10⁻⁷` (so 1.7585·10⁻⁶ internally); `AIWear=1,4·10⁻⁷`; `Temperatures=(95, 20)`; `GripTempPress=(0,9 ; 0,9 ; 0,1)`.

Uncertainty: if a list has fewer than 8 values, the points not supplied probably keep the previous value (default); not checked.

---

## 2. Fitting of a compound on a wheel of the player (`sub_57AC20`)

When: at the loading of the player's physics (`sub_57F6F0`, four wheels), and at each change of compound of a wheel (`sub_5811E0`, called from the common fitting `sub_5A0870`, so at the pit service as at the choice of tyres). The front compound serves wheels 0–1, the rear one wheels 2–3.

The fitting resets **all** the wear state to new:
- `W ← 1`;
- curve C₀…C₁₇ copied (C₀ = 1, C₁₇ = C₁₆);
- `WG ← WG(1) = 1`;
- "punctured" flag cleared; spring, damper, dry grip and pressure taken back from the compound (which cancels a puncture);
- temperatures of the three tread zones and of the carcass ← T_dép + 273.16 K.

It also computes two constants of the wheel:

**Normalisation K** (without unit):

  K = 1 / ( 4 × 2500 × C_lat(10⁻⁴) )

where C_lat(x) is the **lateral** slip curve of the compound evaluated by the curve function of the tyre model (`sub_583A60`) with a peak of 1 and a slip of 10⁻⁴. The code makes the sum of three evaluations (2× + 1× + 1×, all on the lateral curve), hence the 4. As C_lat(10⁻⁴) ≈ initial slope × 10⁻⁴, K ≈ 1 / (initial slope of the normalised lateral curve): it is the inverse of the slip stiffness of the curve. K also multiplies the heating by sliding (annex A).

**Wear speed of the wheel**:

  R = M_t × P_TW × (3.2 × WearRate) × K

- M_t: current integer wear multiplier (§5), **read at this instant**: a change of setting takes effect only at the next fitting;
- P_TW: GDB key `PlayerTireWear` (§5.3), 1 by default;
- 3.2 × WearRate: internal value of the TBC (or 1.1904·10⁻⁷ if the key is absent).

---

## 3. Accumulation of the player's wear (`sub_571920`)

### 3.1 Rate

`sub_581500` advances the physics of the player by a fixed step **dt = 1/360 s** (constant of the physics, see `spec_tick.md`). After the integration of the step (tyre forces `sub_56DD80` included), it calls `sub_571920` for each of the 4 wheels with dt. The order in `sub_571920` is:

1. thermal update of the three tread zones and of the carcass (annex A);
2. pressure and vertical stiffness recomputed from the carcass temperature (`sub_569300`);
3. **wear** (§3.2–3.5);
4. `WG ← WG(W)` (§4.1);
5. overheating test (§3.6);
6. total grip factor of the wheel (§4.2).

The tyre quantities (load, slip, surface) are those computed by `sub_56DD80` at the same step.

### 3.2 Formula

For each wheel, if `W > 0`:

  ΔW = dt × R × (T̄ / T_opt)² × (4 + |c| + |p|) / 6 × σ × Fz × μ_s² × M_sol

  W ← W − ΔW; if W ≤ 0: W ← 0 and puncture (§3.5).

If `W` is already 0, nothing is removed.

### 3.3 Terms

- **T̄**: mean of the three tread temperatures (K), **after** the thermal update of the step.
- **T_opt** = OptimumTemp + 273.16 K. If OptimumTemp ≤ 0, the internal factor 1/T_opt is 0: **no wear at all** (and no thermal loss of grip). At the optimum, (T̄/T_opt)² = 1; a tyre 10 % hotter in kelvins wears 21 % faster.
- **c** = clamp(γ / D_c, −1, 1): γ = camber of the wheel relative to the ground (radians, arc sine computed in `sub_56DD80`), D_c = `HeatDistrib[0]` in radians (0 if the key is ≤ 0, in which case c = 0).
- **p** = clamp((P_opt(Fz) − P) / D_p, −1, 1): P = current pressure (kPa), P_opt(Fz) = P_b + P_m·Fz, D_p = `HeatDistrib[1]` (0 if ≤ 0 → p = 0).
  The factor (4 + |c| + |p|)/6 is **2/3** for a straight tyre at the right pressure and goes up to **1** when both gaps saturate.
- **Fz**: vertical load of the tyre (N), spring × deflection − damper × deflection speed (plus the rim term). If Fz ≤ 0 (wheel in the air), σ·Fz is taken as 0: no wear.
- **μ_s** = grip of the surface under the wheel: `Dry − w·(Dry − Wet)` of the TDF material, w = wetness seen by the wheel. It enters **squared**.
- **M_sol** = key `Wear` of the block `[FEEDBACK]` of the TDF for the material touched (default **1.0**, `sub_499F90`); applied only if a material is known under the wheel.
- **σ** = slip fraction:

  σ = 1 − √(min(u, 1))

  u = K × (s_ref / s_p) × F(x) / x

  - x = |s| / s_p: normalised combined slip; s = longitudinal and lateral sliding speeds of the contact divided by max(planar speed of the hub, `MinSpeed`) — the lateral one is therefore the **sine** of the slip angle, not its tangent (correction, `spec_pneu_joueur.md` §3.4); s_p = peak slip at the current load (blend of `LatPeak`/`LongPeak` according to the direction of the slip);
  - F(x) = normalised value of the force given by the slip curves, with the **same blend** as the force of the tyre (lateral, and braking / traction according to the direction);
  - s_ref = (1 − h₁)·s_p + h₀·h₁ with (h₀, h₁) = `HeatBasePeak`; with h₁ = 0 (default and AE86), s_ref = s_p.

  Reading: F(x)/x is the "secant" slope of the curve; multiplied by K (inverse of the initial slope), it is ≈ 1 as long as the tyre grips (small slip) → σ ≈ 0, then falls beyond the peak → σ rises towards 1. The wear is therefore **zero in pure rolling**, and produced above all in sliding. The same value u also serves (bounded to 1, and with s_p instead of s_ref) in the force model (effect of the camber).

### 3.4 Units and order of magnitude

`W` is without unit. R has the unit 1/(N·s). With M_t = 1, P_TW = 1 and T̄ = T_opt, the time of total wear of a wheel is 1 / (R × ⅔ × σ × Fz × μ_s²). This number depends on K (to be computed with the curve function of the port); I give no numerical value so as not to mislead.

### 3.5 100 % wear: puncture (`sub_569260`)

The first time `W` reaches 0 (and only if the wheel is not already punctured), the wheel stays fitted but becomes punctured:
- `SpringBase` × 0.18;
- vertical damper × 4;
- `DryLatLong` lateral and longitudinal × 0.7 (the dry–wet gap is not modified);
- pressure: the ratio pressure/temperature is set again to min(0.25 × P₀; 10) / T_dép, P₀ = cold pressure of the setting (kPa), T_dép = starting temperature (K). The pressure is therefore ≈ min(P₀/4; 10 kPa) × T_carcass / T_dép, and the stiffness follows (`sub_569300`).

`WG` goes on being evaluated: at `W = 0`, it is C₁₆ (last point of `WearGrip2`). The puncture is cancelled only by a new fitting (§2). The same puncture can come from a hit (`sub_5A5250`, off topic) or from the overheating (§3.6).

### 3.6 Overheating (same step)

If g_hot > 0 and T̄ > T_opt × (1 + 1/g_hot), the wheel bursts (same effect). For the AE86 (T_opt = 368.16 K, g_hot = 0.9) the threshold is ≈ 777 K: unreachable in practice. If g_hot ≤ 0, there is no threshold.

---

## 4. Effect on the grip

### 4.1 Wear grip WG(W) (`sub_56C8B0`, at each step, after the wear)

Let x = 16·(1 − W), i = integer part of x, f = x − i:

  WG = Cᵢ + f·(Cᵢ₊₁ − Cᵢ)

It is a piecewise linear interpolation between the 17 points (the code rounds 16·W to the nearest then interpolates towards the neighbour on the right side; the result is the same piecewise linear function). W = 1 → 1; W = 15/16 → C₁; W = 0 → C₁₆.

### 4.2 Total grip factor of the wheel

  Φ = (1 − ½·g²) × WG

  g = min(1; g_T·|T̄ − T_opt| / T_opt + g_press·|P − P_opt(Fz)| / P_opt(Fz))

with g_T = g_cold if T̄ < T_opt, g_hot otherwise; the pressure term is 0 if P_opt(Fz) = 0. Φ multiplies the maximum force of the tyre at the next step, in the same way as the coefficient of the tyre (`DryLatLong`/`WetLatLong` according to the wetness, with its load sensitivity) and the grip of the surface μ_s: peak force ∝ μ_tyre(Fz) × μ_s × Φ × Fz.

### 4.3 Other effects

None other: the wear modifies neither the radius, nor the stiffness, nor the pressure, nor the temperature, nor the rolling resistance. Only WG (so Φ) changes and, at W = 0, the punctured state (§3.5).

---

## 5. Multipliers

### 5.1 PLR keys and interface

PLR register (`00457510`–`004575A3`): two tables of 7 options, one per mode, prefixes `sub_453AB0`:

| Index | Prefix | Use |
|---|---|---|
| 0 | `CURNT ` | **current** value, read by the physics |
| 1 | `PRACT ` | practice (test day) |
| 2 | `QUICK ` | quick race / single player game |
| 3 | `GPRIX ` | Grand Prix |
| 4 | `CHAMP ` | championship |
| 5 | `MULTI ` | multiplayer |
| 6 | `RPLAY ` | replay playback |

- `Fuel Consumption Multiplier` and `Tire Wear Multiplier`: integer, **default 1, minimum 0, maximum 7**. Only modes 2 and 5 are written into the file (`QUICK …` and `MULTI …`; `xfg.PLR`: all four are 1).
- Labels of the value boxes (`sub_4DAFD0`, `sub_4E53C0`): 0 → `Off`, 1 → `Normal`, n ≥ 2 → `X%d` (`X2` … `X7`). The buttons scroll **in a loop** (after 7 comes 0, before 0 comes 7; `sub_4E49BD`).
- Changing the value in mode 2 (QUICK) also copies it into PRACT and GPRIX (`sub_4E49BD`, seen for the wear; probably the same for the fuel, not checked).
- At the choice of a game mode (`sub_459AA0`): for PRACT, GPRIX and RPLAY, the options of the QUICK mode are first copied into the mode; then the options of the mode are copied into CURNT (`sub_459140`), except in some network states (multiplayer client, not looked into).
- Value applied: **the integer itself**. 0 = no wear / no consumption, 1 = normal, n = n times faster. No correspondence table.

### 5.2 Championship

The `.cch` carries `GAMEOPT_fuel_mult=%d` and `GAMEOPT_tire_mult=%d` (`sub_46DB00` reading, `sub_46DFD0` writing). At the creation of a championship, the CHAMP values of the PLR are copied into it (`sub_458FD0`); at the loading, they are copied into the CHAMP mode of the PLR (`sub_458CE0`), then into CURNT at the start of the session (§5.1). The multiplier of a championship is therefore the one recorded in its save.

### 5.3 GDB keys of the track (`sub_49EEB0`)

Read in the key store of the track (same source as `AIDryGrip`), default **1.0** if absent (no installed track gives them):

| Key | Use |
|---|---|
| `PlayerTireWear` | multiplies R of the player (§2) |
| `AITireWear` | multiplies `AIWear` at the AI fitting (§8) |
| `PlayerFuelMult` | multiplies the consumption of the player (§7.1) and the estimate of laps (`spec_stands.md`) |
| `AIFuelMult` | multiplies the AI consumption (§7.2) |

### 5.4 Where each multiplier applies

| Factor | Player | AI |
|---|---|---|
| M_t (`Tire Wear Multiplier`, CURNT) | in R, **at the fitting** (§2) | at each evaluation of the AI wear (§8) |
| M_f (`Fuel Consumption Multiplier`, CURNT) | in the consumption factor, at the preparation of the physics (§7.1) | in c, at the preparation of the AI (§7.2) |
| `Wear` of the TDF | at each step | at each evaluation |

The two integers are also written into the results (`<FuelMult>`, `<TireMult>`), sent to the network clients in the session settings, and used by the AI's pit strategy (`spec_stands.md`).

---

## 6. Display of the wear

**"Vehicle status" page of the MFD** (`sub_4B8570`, value `sub_4B7780`, layer `DAMAGE_13`): for each wheel present, the bar has a height of **29 px × W**, where W is the raw wear of the full physics of the player (not WG). Colour: W > 0.8 green `0xFF00FF00`; 0.5 < W ≤ 0.8 yellow `0xFFFFFF00`; W ≤ 0.5 red `0xFFFF0000`. Torn-off wheel: bar at 0, red / black blinking at 1 Hz. The three temperature bands are described in `spec_hud.md` §7.4.

When the AI drives the player's car, the state is copied between the AI object and the full physics (`sub_59F670`, W in both directions), so the bar stays right.

**Elsewhere.** The telemetry journal (`sub_581FF0`) declares a channel `Tire Wear` per wheel (exact value not traced). I found no display of the tyre wear in the garage (only the brake wear has fields there) nor in the pit menu.

---

## 7. Fuel

### 7.1 Player (`sub_572E80`, at each step of 1/360 s)

Factor set at the preparation of the player's physics (`sub_57F6F0`):

  E = PlayerFuelMult × M_f × dt

Consumption at each step, if the fuel F > 0:

  F ← F − E × FuelConsumption × a × |ω_e| × (1 + b·B₁) × (1 + v_r·R₂)

- a = effective throttle of the engine (after aids, limiter, cuts; `sub_577170`), 0..1;
- ω_e = engine speed in rad/s;
- `FuelConsumption` (ENG, ISI comment "affected by throttle position and engine speed"): litres per (rad/s · s) at full throttle; AE86 3.193·10⁻⁵ → ≈ 0.023 L/s at 7000 rpm full throttle;
- b = chosen engine boost notch (integer; it stays at **−1** if the car has no boost setting, without effect when B₁ = 0; default of B₁ if the key is missing not checked), B₁ = `BoostEffects[1]` ("fuel increase per setting");
- v_r = speed of the air at the intake (ram effect, with `RamDraftMult`), R₂ = `RamEffects[2]`.

If F falls to 0 or below: F = 0 and, if the car does not yet have a reason for stopping, the reason goes to 9 (out of fuel). M_f = 0 → E = 0 → no consumption. The factor M_f is therefore exactly the integer of the setting.

Uncertainty: E is frozen at the preparation of the physics; I have not checked whether a change of M_f during a session is taken into account without reloading the car.

### 7.2 AI

Coefficient set at the preparation of the AI (`sub_5A1630`):

  c = a_AI × AIFuelMult_GDB × FuelConsumption × M_f

with a_AI = `AIFuelMult` of the HDV if it is > 0, otherwise PLR `AI Fuel Mult` (0.99 in `xfg.PLR`) — see `spec_stands.md`.

Consumption in `sub_59E800` (called at 1 Hz with a step of 1 s, `spec_tick.md`): same form as the player, F ← F − c × a × ω_e × (1 + b·B₁) × (1 + v_r·R₂) × dt, identical out of fuel (reason 9). The exact order of the factors engine speed / throttle on the AI's side is read on fields that I have not all named; the structure is the same as that of the player.

---

## 8. Wear of the AI (briefly, detail in `spec_hdvkeys.md` "AIWear")

- Fitting (`sub_5A0870`): W = 1, WG = 1, same curve C₀…C₁₇ as the player (in float), r_w = `AIWear` × `AITireWear`. No × 3.2, no K, no `PlayerTireWear`.
- Evaluation (`sub_59E800`, 1 Hz, dt = 1 s) only if the speed of the body exceeds 1 m/s; for each wheel with Fz > 0:

  ΔW = dt × (1 − 0.2325 × Σⱼ gⱼ) × Fz × r_w × M_t × M_sol; W ← max(0, W − ΔW); WG = curve(W).

  gⱼ: grip quantity of the 4 wheels of the AI (1 = grips), see `spec_hdvkeys.md`.
- No temperature, no camber or pressure, no μ_s, and **no puncture**: W stays at 0 and WG = C₁₆.
- WG enters the AI grip (`spec_ai_physics.md` §2.5) and the decision to stop (`AIPitThreshold`, `spec_stands.md`).

---

## 9. Uncertainties

1. **K**: the form (inverse of the value of the lateral curve at 10⁻⁴, × 10⁴) is sure; its value requires the slip curve function of the port (`sub_583A60`) on `LatCurve`. The fact that the three evaluations bear on the same lateral curve is read in the disassembly (same curve pointer three times), not an assumption. **Resolved on 12 November 2026**: K = 1/((C + C + C + C)·2500), C = lateral curve at (peak 1; slip 10⁻⁴), construction and evaluation of the curve in `spec_pneu_joueur.md` §3.6 (AE86: K = 0.3235 at the front, 0.3457 at the rear).
2. **σ**: the formula is sure; the choice and the blend of the curves (lateral, braking, traction) and the peak slip s_p are those of the force model, not described again here.
3. **w (wetness seen by the wheel)** and the two ambient temperatures of annex A: weather globals identified by their use (track for the conduction at the contact, air for the convection), not by their writing.
4. `Softness`: read but without a reader found.
5. Incomplete `WearGrip1/2` lists: behaviour not checked.
6. Copy QUICK → PRACT/GPRIX at the modification: seen for the wear, assumed for the fuel.
7. Multiplayer: the clients receive the two integers from the server; their copy into CURNT on the client's side has not been followed.
8. Telemetry channel `Tire Wear`: value not traced.
9. Exact time at which a change of M_t / M_f is taken into account: M_t at the next fitting of tyres, M_f at the next preparation of the physics (loading of the car).
10. v_r (ram effect of the consumption): identified as the air speed at the intake from its computation (projected speed, `RamDraftMult`); exact physical meaning not looked into. The term is 1 when R₂ = 0; default of R₂ if `RamEffects` is missing not checked.

---

## Annex A. Thermal model (needed for T̄), quick reading of `sub_571920`

Per wheel and per step dt, with three tread zones T₁, T₂ (centre), T₃ and the carcass T_c (K):

- Rolling heat: Q_r = |ω| × H₀ × δ if the deflection δ > 0 (ω rotation speed of the wheel in rad/s), H₀ = `Heating[0]` × GDB multiplier `FrontTireHeatMult` / `RearTireHeatMult` / `TireHeatMult` (1 by default).
- Sliding heat: Q_g = σ × Fz × μ_s² × H₁ × K, H₁ = `Heating[1]` × the same multiplier.
- Weights of the zones: w₁ = (1.5 + ½p − c)/3, w₂ = (1.5 − p)/3, w₃ = (1.5 + ½p + c)/3 (c, p of §3.3; the sum is 1.5, that is the code).
- Exchange factor: φ = 1 + h + w, h = weather global (rain, not looked into), w = wetness of the wheel.
- For each zone k (all computed from the values at the start of the step):
  - Tₖ += wₖ·dt·(Q_r + Q_g);
  - if δ > 0: Tₖ += wₖ·dt·(T_track − Tₖ)·φ·`Transfer[0]`;
  - Tₖ += (T_air − Tₖ)·(|v|·`Transfer[2]` + `Transfer[1]`)·φ·dt, v = speed of the hub;
  - exchange with the carcass: q = (T_c − Tₖ)·`AirTreadRate`·dt; Tₖ += q; T_c −= q.
- T_c is bounded to [273.16; 546.32] K.
- Then pressure P = (P₀ / T_dép) × T_c (gas law, ratio fixed at the fitting) and vertical stiffness = `SpringBase` + `SpringkPa` × P.

T̄ = (T₁ + T₂ + T₃)/3 after these updates. **Checked again on 12 November 2026** (`spec_pneu_joueur.md` §4, which is authoritative for the porting). Details:
- T_air = `AmbientTemp` and T_track = `TrackTemp` of the block `Weather` of the GDB (defaults 20 °C and AmbientTemp + 1.5 °C);
- the exchange with the carcass takes the value of T_c at the **start** of the function for the three zones;
- the conduction towards the track is weighted by wₖ, the convection is not;
- v is the 3D speed of the centre of the wheel body;
- the zones are not bounded, only the carcass is.

---

## Annex B. To reproduce in the port (advised order)

1. Read `WearRate` (× 3.2; default 1.1904·10⁻⁷ without × 3.2), `WearGrip`/`WearGrip1`/`WearGrip2` (17 points), `AIWear`, `Temperatures`, `OptimumPressure*`, `HeatDistrib`, `GripTempPress`/`TempAndPressGrip`, `HeatBasePeak`, block by block from the defaults.
2. At the fitting: W = 1, R = M_t × PlayerTireWear × 3.2·WearRate × K.
3. At each step of 1/360 s, after the tyre forces: thermals, then ΔW of §3.2, puncture at W ≤ 0, WG(W), Φ = (1 − ½g²)·WG, used at the next step.
4. Integer multipliers 0..7 (`Off`/`Normal`/`X2`…`X7`), value = factor; PRACT/GPRIX/RPLAY take QUICK; championship from the `.cch`.
5. Bar of the MFD: 29 px × W, thresholds 0.8 / 0.5.
6. Fuel of the player: F −= PlayerFuelMult·M_f·dt·FuelConsumption·a·|ω_e|·(1 + b·B₁)·(1 + v_r·R₂).

---

# E. (part "weekend")

## Weekend settings — Starting Pos, end of the race, season block of the .cch, ConfigOverrides

Behaviour note (clean-room) taken from the observation of the exe of rFactor 1 (working copy
`reglages\weekend\rf.i64`) and from the files of the game, read without modification. The addresses
`sub_XXXXXX` and the offsets serve only as landmarks; nothing is to be copied as it is.
The doubtful points are grouped in §5 and marked "(uncertain)" in the text.

---

## 0. Common landmarks: the object of the player's settings

- All the settings of the PLR live in a single global object (base 0x7525D8), filled by a very
  long registration function that begins at 0x454120 (absent from the decompiled dump; read in
  disassembly). Each key is an "entry" that carries: the current value, the registration
  default, the minimum and the maximum (integers: sub_4540C0; floats: sub_446FD0;
  booleans: sub_447020). Every write of a value goes through a setter that bounds it in [min, max].
  The registration default is never rewritten afterwards: the reading of the PLR touches only the
  current value.
- The keys "per mode" exist in 7 consecutive copies, prefixed at the writing (sub_453AB0):
  0 `CURNT `, 1 `PRACT `, 2 `QUICK `, 3 `GPRIX `, 4 `CHAMP `, 5 `MULTI `, 6 `RPLAY `.
  Only QUICK and MULTI are saved in the PLR, and only QUICK carries the comment `// ...`.
  Hence the pairs `QUICK X="v" // comment` then `MULTI X="v"` of the PLR. (Exception:
  `Allowed Vehicles`, written for the 7 modes.)
- CURNT is the set of values really read by the race. `Settings Type` ([ Game Options ],
  default 2, bounds 0..6) contains the current mode.
- Change of mode (sub_459AA0, accepted only for 1..6):
  1. for PRACT (1), GPRIX (3) and RPLAY (6) only, first copies the list below from QUICK
     to this mode: the "Grand Prix" weekend and the test therefore use the QUICK values;
  2. `Settings Type` receives the mode;
  3. except for a network client, copies the same list from the mode to CURNT;
  4. recomputes the laps and the race time of CURNT (§2).
- List copied (sub_459140), in this order. These are exactly the 26 keys of the season block of the
  `.cch` (§3), plus the string `Allowed Vehicles`:

| Key of the PLR (section) | type | registration default (QUICK) | bounds | key of the `.cch` |
|---|---|---|---|---|
| Failure Rate ([ Mechanical Failures ]) | integer | 2 | 0..2 | MECHFAIL_rate |
| Reconnaissance ([ Race Conditions ]) | integer | 0 | 0..12 | RACECOND_reconnaissance |
| Grid Walkthrough | integer | 1 (MULTI: 0) | 0..1 | RACECOND_walkthrough |
| Formation Lap | integer | 3 | 0..4 | RACECOND_formation |
| Safety Car Collidable | boolean | 1 | — | RACECOND_safetycarcollision |
| Safety Car Thresh | float | 1.0 | 0.01..FLT_MAX | RACECOND_safetycar_thresh |
| Flag Rules | integer | 2 | 0..2 | RACECOND_flag_rules |
| BlueFlags | integer | 7 | 0..7 | RACECOND_blue_flags |
| Weather | integer | 0 | 0..1 (uncertain, see §5) | RACECOND_weather |
| TimeScaledWeather | boolean | 1 | — | RACECOND_timescaled_weather |
| RaceStartingTime | integer | 840 | −3..1439 | RACECOND_race_starting_time |
| RaceTimeScale | integer | 5 | −1..60 | RACECOND_race_timescale |
| PrivateQualifying | integer | 2 | 0..2 | RACECOND_private_qual |
| ParcFerme | integer | 3 | 0..3 | RACECOND_parc_ferme |
| AI Driver Strength ([ Game Options ]) | integer | 95 | 70..120 | GAMEOPT_ai_driverstrength |
| FreeSettings | integer | −1 | −1..255 | GAMEOPT_free_settings |
| Damage Multiplier | integer | 50 | 0..200 | GAMEOPT_damagemultiplier |
| Race Finish Criteria | integer | 1 | 0..3 | GAMEOPT_race_finish_criteria |
| Race Laps | integer | 5 | 0..1500 | GAMEOPT_race_laps |
| Race Time | integer (minutes) | 120 | 0..1440 | GAMEOPT_race_time |
| Race Length | float | 0.1 | 0.05..2.0 | GAMEOPT_race_length |
| Opponents | integer | 9 (QUICK, GPRIX, CHAMP; 0 elsewhere) | 0..103 | GAMEOPT_opponents |
| Fuel Consumption Multiplier | integer | 1 | 0..7 | GAMEOPT_fuel_mult |
| Tire Wear Multiplier | integer | 1 | 0..7 | GAMEOPT_tire_mult |
| Speed Compensation | integer | 0 | 0..10 | GAMEOPT_speed_comp |
| CrashRecovery | integer | 3 | 0..3 | GAMEOPT_crash_recovery |

Numbering of the sessions (confirmed by the function of the session names): 0 TestDay,
1–4 Practice1–4, 5 Qualify, 6 Warmup, 7 Race.

---

## 1. `Starting Pos`

### Registration and menu
- [ Game Options ] `Starting Pos`, integer, **a single value (not per mode)**, default 0,
  bounds 0..105, saved, comment "Only used if no qualifying session in single-player".
- Button of the menu (APP_SpinBox_GameOpt_QRStartPos): the value 0 is shown "Random", the maximum
  value 105 is shown "Selected Season", 1..104 are shown in figures. The arrows do ±1
  with a stop (no wraparound); any modification also sets `Basic Rules` back to 0 (preset
  "custom") (sub_4E5580, display sub_4DBCB0).

### When it is used
- At the loading of the weekend (DynMan::Init, sub_4612F0), after the creation of the vehicles, and
  **only if the list of vehicles has just been generated** (case of test / quick race / GP
  weekend; in a championship or when resuming a game the list is already fixed and this code is not
  called).
  - mode ≠ GPRIX, or GPRIX with `Run Qualify` = 0 → construction of the initial grid
    (sub_470B20), which itself acts only if `Settings Type` is 1..5;
  - GPRIX with `Run Qualify` = 1 → Starting Pos ignored; provisional standings by car
    number (see "case with qualifying").
- In a test with `Private Test Day` = 1, the player is alone and therefore receives place 1.

### Rules (N = total number of vehicles, player included)
**Value 1..104 or 0 ("Random")** — only the player is placed, the AIs are never shuffled
by this stage:
1. if there is a player vehicle: P = Starting Pos; if P = 0, P = (rand() modulo N) + 1 with the
   rand of the CRT; then P is bounded to [1, N];
2. the player (slot 0) receives grid = P, place = P, grid time = −1;
3. the AIs, in the order of their slots 1..N−1, receive 1, 2, 3, … skipping P;
   grid time −1;
4. without a player vehicle (spectator), all the slots from 0 on receive 1..N.

**Order of the slots of the AIs** (so order of the grid without qualifying): the opponents are drawn
at random among the allowed vehicles (rand, drawing among the vehicles drawn the fewest times,
with the caps `Max Vehicles Per Class`; detail of the draw off topic, sub_471B20), then the
list is **sorted in increasing order** of a key = `QualifyingAbility` of the first driver of the
vehicle (talent file `.rcd`, "average position in qualifying", smaller = better) + a uniform
noise in [−0.2, +0.2]. The noise comes from the game's shared random table (256 values
rand()/32767 drawn at the loading of the rFm with a seed GetTickCount, index on one byte
incremented at each draw). Driver absent from the talents: key exactly 1.0, without noise.
The sort is a merge sort on a linked list: first half = integer part of n/2 elements,
merge that takes the left element only if it is strictly smaller (in case of a tie,
the right one goes first). Slot 1 receives the smallest key. Result: without
qualifying, the AIs start roughly in the order of their QualifyingAbility, with a slight
shuffling, and the player is inserted at his place P.

**Value 105 ("Selected Season")** — the whole grid, player included:
1. key of each = rank (from 1) of his name in the sub-section `Qualifying` of the GDB block
   of the current track (real example: `Orchard_Lake_Oval.gdb`, lines `Driver Name = 55.669`),
   comparison without case; name not found, no section or no block → 104. Name of the player =
   name of the player of the PLR; name of an AI = its current driver;
2. secondary value = the time read in the list if it is at least 10.0 s, otherwise −1;
3. increasing sort by **selection sort with swap** (for i from 0 to N−1: take the first
   strictly smaller in [i, N−1] and swap it with i) — not stable for the ties
   (key 104); to be reproduced as it is to have the same order;
4. places 1..N in this order: grid = place = rank, grid time = secondary value.

### Case with qualifying (and session transitions in single player, sub_4647E0)
- Entry into P2, P3 or P4, or going from P1–P4 to the qualifying: the places are re-sorted by
  **increasing car number** (number of the VEH converted to an integer; tie → smaller
  slot first; a car whose number is −1 is not re-sorted) (sub_46CE70).
  It is also the initial standings of a GP weekend with qualifying.
- Qualifying → warm-up (5 → 6): if `Run Qualify` = 1 or in a championship, each car takes as
  grid place its place in the qualifying standings and as grid time its best lap
  (except a car with status 3, which keeps its old time). In a championship, the qualifying results
  are also recorded in the season (sub_4596C0).
- Warm-up → race (6 → 7): the grid is renumbered 1..N without a gap, in the increasing order of the
  grid places (tie → first car of the list), and the current place = the grid.
- Championship: the grid does not go through Starting Pos. At the creation of the season, the opponent
  k (order of the sorted draw above) receives OriginalGridPosition = CurrentGridPosition = k
  (base 0) and the player receives the number of opponents (last). What follows not studied.

---

## 2. `Race Finish Criteria`, `Race Laps`, `Race Time`, `Race Length`

### Registration (keys per mode, saved for QUICK and MULTI)
- `Race Finish Criteria`: integer, default 1, bounds 0..3, comment
  "0=percentage,1=laps, 2=time, 3=laps&time".
- `Race Laps`: integer, default 5, bounds 0..1500, without a comment.
- `Race Time`: integer in minutes, default 120, bounds 0..1440, comment "minutes".
- `Race Length`: float (fraction of the reference distance), default 0.1, bounds 0.05..2.0,
  without a comment; written with 5 decimals in the PLR (`0.50000`).

### References of the track
Three keys, read as text: `RaceLaps` (integer), `RaceTime` (minutes, float) and
`RaceTimeScaled` (float; if it exists, it replaces `RaceTime`). Each is looked for, without
case, in this order and the first found wins (sub_5BD840):
1. the GDB block of the current track (all the `.gdb` are loaded into an internal section
   `SeasonRaces` of the document of the rFm at the scan of the tracks);
2. the block `Season = <current season>` of the rFm;
3. the section `DefaultScoring` of the rFm;
4. the root of the rFm.

Absent everywhere: 5 laps and 120 minutes. Real example: Barcelona_GP.gdb gives `RaceLaps = 60`
but no `RaceTime`, which then comes from `DefaultScoring` (120 in SRGrandPrix05.rfm).

### Computation of the CURNT values (sub_459370)
The criterion used is that of CURNT (copy of that of the mode). R(x) = conversion float → integer
by the rounding instruction of the FPU (current FPU mode, normally to the nearest, tie → even;
see §5).
- **0 "% Track Default"**: laps = R(RaceLaps × Race Length), and if this result is lower
  than 2, laps = 2; time = R(Race Length × RaceTime + 0.25) minutes. **Both limits stay
  active.**
- **1 "Laps"**: the CURNT time is forced to 0; the laps = `Race Laps` of the mode (value of the
  player, not the track).
- **2 "Time"**: the CURNT laps are forced to 0; the time = `Race Time` of the mode.
- **3 "Laps and Time"**: laps and time of the mode, both kept.
- The results go through the bounds of the entries (laps 0..1500, time 0..1440).
- Same function, side effect: if `FreeSettings` of CURNT is −1, it is replaced by the
  default value computed from the rFm, the season or the GDB (sub_484690).
- Recomputed at each change of mode (loading of the PLR, validation of a choice of mode,
  start of a championship, multiplayer settings) and at the loading of a championship race
  (sub_470F30); always with the current track.

Examples (RaceLaps 60, RaceTime 120): length 0.5 → 30 laps and 60 min (60.25 → 60);
length 0.05 → 3 laps and 6 min (6.25 → 6). Track with 25 laps with 0.05 → 1.25 → 1 → 2 laps.

### Application in the race
- Setting up of the race session (sub_489470): maximum number of laps = CURNT laps, 0 meaning
  "unlimited" (0x7FFFFFFF); time limit = CURNT minutes × 60 s, 0 meaning
  "unlimited" (very large value). At the green flag, end time = start time + limit.
- End of the race, evaluated at each crossing of the line (sub_46A5C0, session 7):
  1. if the chequered flag is already out (phase 8), any car that crosses the line finishes;
  2. otherwise, if the crossing takes place at the end time or after: if no other car has completed at
     least as many laps, this car is in the lead and receives the chequered flag (which opens
     phase 8); otherwise its counter of crossings after the end of the time increases by 1, and when it
     reaches `TimedRaceNonLeaderLaps` (rFm/GDB key, default 2) it receives the chequered flag all the same;
  3. otherwise, if its completed laps reach the maximum number of laps, it receives the chequered flag.
- So for 3 (and for 0), it is the **first of the two limits reached** that stops the race;
  for 2, it is the time (first crossing of the leader after the end of the time).
- Besides: `FinishUnderCaution` / `CountCautionLaps` can lengthen the maximum number of laps under
  caution; message "One Lap To Go" when laps = max − 1 (player, bit 1 of
  `One Lap To Go Warning`).

### Display
- Button of the criterion: 0 "% Track Default", 1 "Laps", 2 "Time", 3 "Laps and Time".
- Field of the laps: criterion 0 → percentage `N%` (R(length × 100)); 1 or 3 → the number of
  laps; 2 → `N/A`.
- Field of the time: criterion 0 → `N%`; 2 or 3 → `H:MM:00` (minutes/60, minutes modulo 60);
  1 → `N/A`.
- Length slider: `N%` with rounding half up of length × 100.
- Summary page of the weekend: non-zero time → `<t> mins` if less than 60, otherwise
  `<t/60 with 1 decimal> hours`; non-zero laps → `<laps> laps, <duration>`; zero time →
  `<laps> laps`.
- Standings in a session: `laps/max`, with `--` when the max is unlimited. Track info page:
  "Race Laps (100%):" = RaceLaps of the GDB.

### Championship equivalents
`GAMEOPT_race_finish_criteria`, `GAMEOPT_race_laps`, `GAMEOPT_race_time` and
`GAMEOPT_race_length` are the CHAMP values of the same four entries. The computation is identical once
CHAMP is copied to CURNT. `GAMEOPT_race_length` is written as `%f` (6 decimals,
e.g. `0.100000`).

---

## 3. Season block of the `.cch`

### File and place of the block
- Path: folder of the player + name of the rFm without extension + `.cch` (sub_453C30), for example
  `UserData\xfg\SRGrandPrix05.cch`. Text with CRLF line ends; the first line is the commented
  header line that the engine's writer of text files also puts into Config.ini.
- Order of the sections at the writing (sub_46F310): `[CAREER]` and its keys; the `[VEHICLE]` blocks
  (two lists); **one `[CAREERSEASON]` block per season of the career**, in the order of the
  list; then the `[PLAYERTRACKSTAT]` blocks. The three `.cch` present have no season block
  (no championship begun); the format below comes from the writer and the reader.

### Format of a block (sub_46DFD0), line by line
```
[CAREERSEASON]
Name="<season name>"
SeasonStatus=%d
RaceSession=%d
RaceOver=%d                      (0 or 1)
CurrentRace=%d
PlayerVehicleID=%d
// Season championship settings (these override the plr file values)
MECHFAIL_rate=%d
RACECOND_reconnaissance=%d
RACECOND_walkthrough=%d
RACECOND_formation=%d
RACECOND_safetycarcollision=%d   (0 or 1)
RACECOND_safetycar_thresh=%f
RACECOND_flag_rules=%d
RACECOND_blue_flags=%d
RACECOND_weather=%d
RACECOND_timescaled_weather=%d   (0 or 1)
RACECOND_race_starting_time=%d
RACECOND_race_timescale=%d
RACECOND_private_qual=%d
RACECOND_parc_ferme=%d
GAMEOPT_ai_driverstrength=%d
GAMEOPT_free_settings=%d
GAMEOPT_damagemultiplier=%d
GAMEOPT_race_finish_criteria=%d
GAMEOPT_race_laps=%d
GAMEOPT_race_time=%d
GAMEOPT_race_length=%f
GAMEOPT_opponents=%d
GAMEOPT_fuel_mult=%d
GAMEOPT_tire_mult=%d
GAMEOPT_speed_comp=%d
GAMEOPT_crash_recovery=%d
[PLAYER]
Name="..."
VehFile="..."
RCDFile="..."
FinishPosition00=%d               (then FinishPoints00=..., 01, 02… as long as the position is >= 0, 48 max)
SeasonPoints=...
PointsPosition=%d
PolesTaken=%d
OriginalGridPosition=%d
CurrentGridPosition=%d
ControlType=%d
Active=%d
(empty line)
[OPPONENT00]                      (same content; only the active opponents, number on 2 digits)
...
(empty line)
(final empty line of the season block)
```
The floats are in `%f` (6 decimals). The order of the keys is fixed: MECHFAIL, then RACECOND,
then GAMEOPT, as above.

### Reading at the loading (sub_475150 → sub_46DB00)
- A line that contains `[CAREERSEASON]` creates a new season with the values of the
  constructor (sub_470D60), then the following lines are read up to the **first empty line**
  (empty once the comment `//` and the blanks are removed). A line that is only a comment
  is skipped, which lets the line `// Season championship settings…` through.
- Keys compared without case; unknown key ignored; absent key → the value of the constructor stays.
  No bounding at the reading (it takes place at the copy to CHAMP).
- `[PLAYER]` and `[OPPONENTnn]` (nn = integer read after `[OPPONENT`) are handed to a sub-reader
  that consumes up to its own empty line.
- Values of the constructor: for the 26 settings, **the registration defaults of QUICK** (table
  of §0, not the QUICK values chosen by the player), except `race_timescale` forced to 1;
  SeasonStatus 0, CurrentRace −1, RaceSession 1, RaceOver 0.

### When the game writes the block
- The whole `.cch` is rewritten at each saving of the career (sub_4599B0 → sub_474F20),
  that is:
  - at **each saving of the player file** (sub_45C3B0 also saves the career),
    in particular at the exit of a championship weekend (sub_4BDA30);
  - before a change of rFm (sub_4654D0, when the saving flag is passed);
  - at the change of player profile (sub_4EB2B0).
- Just before the writing, the 26 **CHAMP** values of the PLR are copied into the current season
  (`CurSeasIndex` of the career) (sub_458FD0); the other seasons keep their values. The same
  saving also copies the `AI Driver Strength` QUICK and MULTI and `AI Realism` into
  `SinglePlayerAIStrength`, `MultiPlayerAIStrength` and `AIRealism` of `[CAREER]`.
- Creation of a season (sub_472BE0, called when one validates in Championship mode): an existing
  season of the same name with status 2 (under way) is first removed; the new one receives the
  values of the constructor, then (sub_4727F0) the name, PlayerVehicleID, status 2, race 0, a
  number of opponents = **CHAMP** value of `Opponents`, the draw of the opponents and their grid
  places; it is added to the career, the entry fee `EntryFee` of the block
  `Season` of the rFm is debited, and `CurSeasIndex` points to it. Nothing is written to disk at that
  moment: at the next saving, its 26 settings become those of CHAMP.
- Status: 2 = under way from the creation; 3 = finished when the current race reaches the number
  of races (sub_46E7E0).

### Where the values come from
- The CHAMP values are **not** saved in the PLR. They are filled from the current
  season, with bounding by the setters (sub_458CE0), at the entry of the player file
  (PlayerFile::Enter, sub_45F470) and after a reloading of the career during a change of
  rFm (sub_459960). If there is no current season, they receive the values of the
  constructor (QUICK defaults, timescale 1).
- The options page of the championship (widgets `APP_*_CH_*`) modifies these CHAMP values; it is therefore
  what the player sets there that ends up in the `.cch`. No copy QUICK → CHAMP exists.

### What each key replaces during a championship race
At the start of a championship weekend (sub_4BCB60), the mode goes to CHAMP: the 26 CHAMP values
(so those of the season) and `CHAMP Allowed Vehicles` are copied to CURNT, then laps and
time are recomputed for the track of the race (§2). Each key of the `.cch` replaces the key of the PLR
on the same row of the table of §0 (MECHFAIL_rate → Failure Rate, RACECOND_reconnaissance →
Reconnaissance, … , GAMEOPT_crash_recovery → CrashRecovery). Not in the block and still
taken from the PLR (single values): Starting Pos, Run Practice1–4 / Run Qualify / Run Warmup, Race
Timer, Recon Pit Open/Closed, Force Formation, Speed Comp Dist, the start times of the
practice/qualifying/warm-up, Fixed Setups, etc. (not checked session by session in a championship).

---

## 4. `ConfigOverrides` of the rFm

### Syntax (real examples)
Section of the `.rfm` named `ConfigOverrides`, content between braces, one line `Key=Value` per
setting, comments `//`. Real example (AE86CLUB.rfm): `HelmetsDir=GAMEDATA\HELMETS\AE86_N2`,
`MovieDir=MOVIEFILES\AE86CLUB\`, `MusicDir=Music\AE86CLUB\`, and a line `VehiclesDir=…` in a
comment. The other supplied rFm contain only the template, entirely in comments.
Search of the keys without case; if a key appears twice, the first one wins.

### Keys accepted (sub_4654D0, in this order)
SoundDir, VehicleSound, OptionsAnim, OptionsFlags, OptionsSounds, OSCFile, OptionsDir, MovieDir,
TracksDir, PitsDir, VehiclesDir, DriversDir, HelmetsDir, MusicDir, ReplayDir, ReplayPluginsDir,
PluginsDir, LogDir, SaveDir, CameraEditorResourceDir, ShadersDir, ControllerDir, ScreenShotsDir,
SupportDir, LanguagesDir, LanguagesFile.
**Ignored** even if present: `GamesDir` (although listed in the commented template of the rFm),
`CommentaryDir`, `CommentaryFile`, `MasterPlayerFile` and all the video/system keys of
Config.ini. There is no `UIDir`: the interface is `OptionsDir` (+ `OSCFile`).

### Values and paths
- The value entirely replaces that of Config.ini (no concatenation with it).
- For the folder keys, a `\` is added at the end if it is missing (sub_493A10): the AE86
  example becomes `GAMEDATA\HELMETS\AE86_N2\`. `OSCFile` and `LanguagesFile` (file names) are
  taken as they are.
- The readers simply concatenate the folder and the file name (example: MovieDir + name
  of the season + `.bik`). A relative path is therefore relative to the working folder of the game, like
  those of Config.ini (see §5 for the case where Config.ini is in "My Documents").
- Storage: global configuration object (base 0xAAD678), one string field per key.

### Application (sub_4654D0: name of the rFm, name of the season, flag "save the career")
1. The name of the rFm is reduced to the file name, and `.rfm` is added if it is missing; the name of the
   season is reduced to the name without path or extension. A warning is written into the journal
   if one of the two exceeds 19 characters (limit of the multiplayer transfer).
2. If the name of the rFm is empty or identical (without case) to the current rFm: **nothing is reloaded**
   (neither Config.ini nor ConfigOverrides; the folders stay what they are).
3. Otherwise: if the flag is passed, the career of the current rFm is saved first; then
   GamesDir + new name is loaded into the document of the rFm. In case of failure: message "Unable to
   load" in the journal, reloading of the previous rFm, folders unchanged.
4. In case of success: **Config.ini is read again in full** (sub_495250), which sets all the
   folders of `[COMPONENTS]` back to their values of Config.ini; then the keys present in the
   `ConfigOverrides` of the new rFm are applied. The overrides therefore hold as long as this rFm
   stays active; changing rFm first goes back to Config.ini, then applies those of the new one
   (none if it has none).
5. The contents are then read again (sub_464E80, sub_4636A0): language dictionary
   (LanguagesDir + LanguagesFile), new seed for the shared random table, talents
   `*.rcd` (recursive) under DriversDir, scenes `*.scn` under TracksDir (with their `.gdb`),
   vehicles `*.veh` under VehiclesDir, helmets, etc. **If there is no scene or no
   vehicle, the game shows an error and quits.**
6. Then: checksum of the rFm, handling of its content (sub_464F90), reloading of the
   career of this rFm (sub_459960: CHAMP → old season, reading of the new `.cch`, current
   season → CHAMP), restoring of `AI Realism` and of the `AI Driver Strength` QUICK and MULTI
   from `[CAREER]` (if the value read is ≥ 0 for the realism, > 0 for the strengths), then
   check of the filters `Allowed Vehicles` of each mode.
7. Season: if the name differs from the current season, the game looks for `Season = <name>` (without case)
   and reads `SeasonSum` (−99 if absent); season not found → warning in the journal.

Called when the game selects a rFm: at the start, at the change of mod, in multiplayer, and
at the loading of a championship season (sub_470F30, with the flag). (List of the callers
deduced, not followed one by one.)

### Who then reads these folders (references in the exe)
| Key | use found |
|---|---|
| VehiclesDir | scan of the `*.veh` (sub_47E8E0) and some twenty other readers (vehicles, skins, cockpits…) |
| DriversDir | talents `*.rcd` (sub_4636A0), AI dialogues (sub_4209C0) |
| TracksDir | scan of the scenes `*.scn` (sub_47CAF0: "Incorrect season or tracks directory…"), plus a few readers |
| HelmetsDir | list of the helmets `*.dds` / `*.tga` (sub_479FA0) |
| MovieDir | `.bik` videos of introduction of a season / of a track (sub_4BCDD0, …) |
| MusicDir | music `*.mp3` (sub_53FE80, sub_54B3C0) |
| SoundDir / VehicleSound | sound engine (functions 0x54xxxx) / sounds of the vehicles (sub_5B2460) |
| OptionsDir + OSCFile | data and interface file (OptionsDir + OSCFile, sub_4ED750); many pages |
| OptionsAnim / OptionsFlags / OptionsSounds | animations of the menu / flags of the nations / sounds of the interface |
| PitsDir | scripts of the mechanics and `PITS.MAS` (sub_5626D0) |
| ShadersDir / ScreenShotsDir | `CORESHADERS.MAS` and screenshots (sub_48E5E0) |
| ControllerDir | `.ini` files of the controllers |
| ReplayDir / ReplayPluginsDir / PluginsDir | replays / replay plugins / plugins |
| LogDir / SaveDir | journals and results / folder `UserData` (PLR, `.cch`…) |
| LanguagesDir / LanguagesFile | language dictionary (sub_4636A0, sub_4EF050) |
| CameraEditorResourceDir / SupportDir | no direct reader found |

### What a change of rFm reads again, and what it does not (read on 30 November 2026, exe 1.255) (H)

`sub_4654D0` with another rFm (the RACING SERIES spinner, a profile, a championship's season) reads again, after
`Config.ini` and the `ConfigOverrides` (points 4 to 7 above): the language dictionary (`sub_51EB00`), the shared random
tables, the talents `*.rcd` under `DriversDir` (`sub_464E80`), the register of the TBCs under `VehiclesDir`
(`sub_585510`, `spec_shared` §1.1.3), the scenes under `TracksDir` (`sub_47CAF0`), the vehicles under `VehiclesDir`
(`sub_47E8E0`), the AI's dialogues (`sub_4209C0`), the list of the rFm (`sub_479C60`), the helmets of `HelmetsDir`
(`sub_479FA0`), the additional seasons `*.aos` (`sub_464F90`), the career (`sub_459960`), then the filters of the
vehicles (`sub_47C090`, `sub_47C580`) and the RaceCast location (`sub_53B3F0`). The files a reader opens when it needs
them follow the folders of the moment: the showroom's `<VehiclesDir>vview.scn` (staged before each spinner GEN,
`sub_58C300`), the HUD (`RFHUD.MAS`, at each track's load), the flags of `OptionsFlags` (`sub_4D5CE0`, `sub_4E5C10`), the
videos of `MovieDir`, the music of `MusicDir`.

It does **not** read again what the game read once at its start:

- **The shaders.** The engine and its Direct3D device are made once, by `VidMan::Enter` (`sub_48E5E0`, called by
  `Game::Enter`, `sub_463840`): it writes `ShadersDir` (the configuration's field at `+0xE0`, `dword_AAD758`) and
  `CORESHADERS.MAS` into the engine's creation block (`sub_5C9710`, `sub_5C9730`), which the engine keeps as its own
  copy (the shader load reads them at the same distance from each other, engine `+377` and `+121`), then creates the
  device (`sub_5CAB80` ... `sub_5F0830`), whose method `+648` (`sub_607970`, called by `sub_5F0830` only) loads the
  shaders (`sub_5FB460`: every `*.GFX` of that folder, then the core MAS's, `spec_shaders_restes` §2). A device made
  again would read the engine's copy, the start's folder.
  `Game::Enter` calls `PlayerFile::Enter` (`sub_45F470` -> `sub_457A50` -> `sub_4654D0`) before `VidMan::Enter`: the
  shaders are those of the `ShadersDir` of the **profile's series** at the start. A later `sub_4654D0` sets the field
  again (`sub_493DF0`) and nothing reads it until the program ends: the blocks of the first series stay, and a material
  of the new series that names a block only its own folder defines (Shift Street's `SSTRDX9GENERIC01T0S0CUBE`, under
  `GAMEDATA\SHARED\SSTR\`) finds no shader and falls to its lower levels (`spec_shaders` §1.3): a start on F1 2000
  then Shift Street chosen draws Shift Street's cars without their reflections, and a start on Shift Street keeps its
  blocks (some of them under the core's names: the first block of a name wins) for every series chosen afterwards.
- **The menus and their sounds.** The options object is made once (`sub_4EF050`, `Options::Setup` `sub_4BBA90`); it reads
  `OptionsDir` + `ui.osc` (`sub_4ED750`, `sub_510150`), and each sound its pages name is read then from
  `OptionsSounds` (`sub_50F1C0`, `sub_50F9F0` -> `sub_511CC0`) and kept by its name (`sub_5110C0`): a change of series
  sets `OptionsSounds` (`sub_493B00`) and reads none again.

The port reads the shaders and the menus' sounds again at a change of series with its choice `~Series Refresh`
(docs/PORTING.md, "Change of series (port choice)").

---

## 5. Uncertainties

- **Rounding R()**: conversion by the rounding instruction of the FPU, so dependent on the current
  rounding mode. I assume the default mode (to the nearest, tie → even); not checked
  at run time (a graphics library normally changes only the precision).
- **Weather**: registered maximum 1, whereas the interface shows 0..5 (Sunny, Overcast,
  Raining, Monsoon, Changing weather, Selected Season). The real bounding of the values 2..5 is
  not explained.
- **Flag "list of vehicles already fixed"** (byte_756C24): I interpret it from its
  writers (championship, loading of a game, cleaning); the multiplayer case is not studied.
- **Warm-up absent**: the copy qualifying → grid is done at the transition 5 → 6. If the warm-up is
  not run, I have not checked that the game goes through session 6 all the same.
- **Championship grid without qualifying**: only the initialisation (order of the draw, player
  last) has been seen; the later use of CurrentGridPosition has not been followed.
- **TimedRaceNonLeaderLaps**: read by a generic search (sub_484650) whose exact order of the
  sources (GDB, season, rFm) has not been checked; default 2 sure.
- **Relative paths**: Config.ini can be moved into "My Documents\rFactor\" when the game
  is in a protected folder; the possible effect on the base of the relative paths has not been
  followed.
- **Callers of sub_4654D0**: list deduced, not followed one by one.
- The functions located between 0x454120 and 0x4577B0 were not defined in the database; in my
  working copy, the code was recreated by hand for the reading (master not touched).

---

