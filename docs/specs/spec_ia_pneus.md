# Clean-room specification — AI tyres: wear, warming up, suspension compensation (rFactor 1)

Source: `rFactor.exe` 1.255, private working copy of the IDA database (`ai_probe\work_phys\phys.i64`) and decompilation already extracted (`pits\all_dec.txt`), read for the behaviour only. Game files read without modification (TBC of the AE86_N2, TDF of Brianza, HDV of the AE86_N2).
The `sub_XXXXXX` and the offsets are **landmarks**, nothing is to be copied as it is.
Related notes: `spec_ai_physics.md` (§2.3, §2.4, §2.5, Uncertainties 4, 9 and 10), `spec_hdvkeys.md` ("AIWear"), `spec_reglages.md` part D (§1, §8), `spec_tick.md` (§4.10), `spec_stands.md`.

**Summary.**
- The wear, the warming up and the grip G of the AI tyres are updated **once per second** (dt = 1 s), from the **instantaneous** values of the last AI physics pass. There is neither integration nor averaging between two updates.
- Wear: ΔW = 1 s × (1 − 0.2325·Σg) × Fz × `AIWear` × `AITireWear` × wear multiplier × `WEAR` of the TDF. It is computed only above 1 m/s and for a loaded wheel. W has a floor at 0 and **never bursts** the tyre.
- Warming up: Θ starts from 0 at the fitting and rises towards 1.01 (cap 1) at the rate 6.6·10⁻⁶ × Fz × u per second. There is no cooling. The grip factor is Θ₀ + (1 − Θ₀)·Θ, with Θ₀ = 1 − ½·[`GripTempPress[0]`·(T_opt − T_dép)/(T_opt + 273.16)]². **No TBC key sets 6.6·10⁻⁶.**
- Compensation (1 − `AISpringRate`): at each pass, a share (1 − `AISpringRate`) of the external vertical force and of the body's pitch and roll moments goes directly to the wheels. It is computed at the previous pass. The softened springs thus keep the static attitude and the steady-state angles of the full setup.

---

## 1. Triggering

### 1.1 Update at 1 Hz (wear, Θ, G)

- The simulation clock advances by steps of 1/360 s (`sub_4625A0`). Every 9 steps the general pass at 40 Hz takes place: controllers, physics of all the cars, then contacts. Every **360** steps, at the end of this pass, the game calls `sub_5A6490` with **dt = 1.0** for each car of the general list (physics object at +4 of the car).
- `sub_5A6490` calls `sub_59E800` only for a car in "AI physics" mode (mode 1, word at +8112 of the physics object). Then, it raises a bit of the car and adds |v| × 1 s to the distance covered. Mode 0 (the player's full physics) goes through another function, off topic here.
- Internal order of `sub_59E800`: fuel and mass (consumption, mass = dry + 0.74 × litres); **wear**; **Θ then G** of each wheel; possible rebuild of the performance tables; random failures.
- Quantities read: load, grip fraction g and demand u **of the last pass** of the last physics tick of 1/40 s. They are read after the contacts of this tick, which do not modify them. They are thus **samples** taken once per second.

### 1.2 Fitting of an AI tyre (`sub_5A0870`)

The fitting renews the wear, Θ and the wheel constants. It is called:
- at the preparation of the AI car (`sub_5A1630` → `sub_5A0D30`), with the front compound for wheels 0 and 1 and the rear compound for wheels 2 and 3;
- at the change of compound in the garage (`sub_42B940` → `sub_5A0D30`);
- at the change of tyres in the pits, wheel by wheel (`sub_560670`). After the last wheel of the batch, the performance tables are rebuilt.

### 1.3 Change of physics mode (`sub_59F670`)

When a car goes from the full physics to the AI physics, the wear W of each wheel is **copied** from the full physics and WG is recomputed. In the opposite direction, the AI's W is copied to the full physics. Θ is not touched by this change.

### 1.4 Compensation (1 − `AISpringRate`)

- The coefficients are computed once, at the preparation (`sub_5A1630`).
- The compensation applies at **each** AI physics **pass** (`sub_597FB0`, called by `sub_5A1290` N or N + 1 times per tick of 1/40 s).
- It is active only if `AISpringRate` ≠ 1 exactly (indicator at +12556).

---

## 2. Inputs

| Quantity | Source | Default | Role |
|---|---|---|---|
| `AIWear` | TBC, wheel block (cell 61 of the record of 696 bytes) | 1·10⁻⁸ | AI wear rate (AE86: 1.4·10⁻⁷ front and rear) |
| `AITireWear` | GDB (track) | 1 | multiplies `AIWear` **at the fitting** |
| wear multiplier M_t | PLR `Tire Wear Multiplier`, current value (integer 0..7, `dword_7565A8`) | 1 | reread **at each** AI update; 0 = no AI wear |
| `WEAR` | TDF, material under the wheel (+24 of the material's render structure) | 1.0 | M_sol of the wear (Brianza: road 1.00, kerbs 0.95 to 0.98, grass 0.35 to 0.36, gravel 0.40) |
| `DRY` | TDF, same structure | 1.0 | AI ground grip m_sol = 0.65·`DRY` + 0.35 (§3.6) |
| `WearGrip1`, `WearGrip2` (or the old `WearGrip`) | TBC | straight line from 1 to 0.6875 | WG curve with 17 points |
| `Temperatures` = (T_opt, T_dép) or `OptimumTemp` = T_opt | TBC (cells 64, 65) | (90; 86.7) °C | Θ₀ (AE86: (95; 20)) |
| `GripTempPress[0]` (or `TempAndPressGrip[0]`) | TBC (cell 68) | 0.9 | coefficient k of Θ₀ ("grip loss below the temperature", AE86: 0.9) |
| heating rate c | cell 62, **not readable** | 6.6·10⁻⁶ | rising rate of Θ |
| `DryLatLong`, `WetLatLong`, `AIGripMult` | TBC | (1.3; 1.3), (1; 1), 1 | D and H of G (AE86: `AIGripMult` 1.3 at the front, **1.32** at the rear, no `WetLatLong` so (1; 1)) |
| `AIDryGrip`, `AIWetGrip` | GDB | 1 | track factor of G |
| wetness w | track weather (`flt_B2455C`) | — | dry/wet blend |
| AI strength S | difficulty setting (+13856) | 1 | factor of G |
| `AISpringRate` | HDV (+712 of the HDV object) | **0.4** (constructor `sub_5AA540`) | q = 1 − `AISpringRate` (AE86: 0.9, so q = 0.1) |

The other defaults of the HDV constructor, missing from `spec_ai_physics.md` §1, are: `AIMinPassesPerTick` 2, `AIRotationThreshold` 0.03, `AIEvenSuspension` 0.5, `AIDamperSlow` 1.2, `AIDamperFast` 0.5.

**Name of the key of 6.6·10⁻⁶.** The default of a wheel block (`sub_583AE0`) stores 6.6·10⁻⁶ in cell 62, between `AIWear` (61) and `AIPitThreshold` (63). In the reader `sub_584160`, `AIWear` reads **a single** value into cell 61 and `AIPitThreshold` reads cell 63. No instruction of the reader writes cell 62 (checked in the disassembly). The fitting is the only reader of this cell. It is thus a **constant** that the TBC cannot change. The 49 TBC of the game write, moreover, only one value after `AIWear=`. The key `AISens=`, present in a single TBC, is read nowhere by this executable. `Softness` is read (cell 57) without being used.

Layout of the TBC cells read here (for the record): 0–1 `DryLatLong`, 2–3 `WetLatLong`, 41–56 `WearGrip1/2`, 58 `AIGripMult`, 61 `AIWear`, 62 heating constant, 63 `AIPitThreshold`, 64–65 `Temperatures`, 68–70 `GripTempPress`, 71–74 `Rim` (rim radius, stiffness, damping, speed of the sparks).

---

## 3. Behaviour

### 3.1 AI wear (`sub_59E800`, 1 Hz)

**Fitting.** For each fitted wheel:
- W = 1;
- the curve is copied as floats: C₀ = 1, C₁…C₁₆ of the TBC, C₁₇ = C₁₆;
- WG = curve(1) = 1;
- wear rate of the wheel r_w = `AIWear` × `AITireWear`. There is no factor 3.2, no normalisation K, no `PlayerTireWear`.

W is reset to 1 **only at the fitting**. The only other write is the copy at the change of mode (§1.3).

**Global condition.** The wear is computed only if the squared speed of the body exceeds 1 (m/s)², so |v| > 1 m/s, strictly. Below, the wear is skipped, but Θ and G are still updated.

**Common slip factor.** f = 1 − 0.2325 × (g₀ + g₁ + g₂ + g₃) is computed once for the car.
- g_j is the **grip fraction** exported by the AI tyre (`sub_592B30`, field 20 of the wheel block):
  - 1 if the demand u ≤ 1;
  - Fmax/|demand| = 1/u if the tyre saturates;
  - 1 also in static grip, wheel stopped and anchored;
  - **0** if the load of the wheel is ≤ 0, because the tyre is reset.
- A wheel in the air thus counts 0 and speeds up the wear of the three others. f is 0.07 when the four tyres grip, 0.3025 with a wheel in the air, and 1 if nothing grips.

**Per wheel i**, if its load Fz_i > 0 (same load as the one seen by the tyre at the last pass, compensation and bars included):

  ΔW_i = dt × f × Fz_i × r_w,i × M_t × M_sol,i, with dt = 1 s

  W_i ← max(0; W_i − ΔW_i)

  WG_i ← curve(W_i)

- M_sol,i is the key `WEAR` of the TDF material under the wheel. This material is found by the ground search of the last pass (`sub_592930`). Without a material, the factor is 1 (it is omitted).
- M_t is the current integer of the wear multiplier, reread at each update. For the AI, unlike the player, a change takes effect at once.
- A wheel with Fz ≤ 0 is not worn and its WG is not recomputed.

**No puncture.** At W = 0, W stays at 0 and WG = C₁₆ (last point of `WearGrip2`). Nothing in `sub_59E800` bursts the tyre, changes its stiffness or its dry grip. Only side effect: in the pits, the option "change only the damaged tyres" considers as damaged an AI wheel whose W < 0.05 (`sub_596070`).

**Order of magnitude (AE86).** With Fz ≈ 2,400 N and four tyres that grip: ΔW ≈ 0.07 × 2,400 × 1.4·10⁻⁷ ≈ 2.35·10⁻⁵ per second, that is ≈ 8.5 % of rubber per hour. With a wheel at g = 0.8: f = 0.1165, that is 1.66 times faster.

### 3.2 Wear curve WG (`sub_597640`)

Let x = 16·W, n the integer nearest to x and φ = x − n. The wear grip is the linear interpolation between the points C_k placed at W = (16 − k)/16:
- if φ > 0, between C₁₆₋ₙ and C₁₅₋ₙ;
- otherwise, between C₁₆₋ₙ and C₁₇₋ₙ.

One gets the same piecewise linear function as for the player: W = 1 → 1, W = 15/16 → C₁, W = 0 → C₁₆. C₁₇ = C₁₆ serves as a guard.

### 3.3 Warming up Θ (`sub_5A0870` then `sub_59E800`)

**At the fitting**, for each wheel:

  Θ₀ = 1 − ½ × [ k × (T_opt − T_dép) / (T_opt + 273.16) ]²

- T_opt is the first term of `Temperatures` (or `OptimumTemp`) and T_dép the second, in °C.
- k = `GripTempPress[0]`, the "below the temperature" coefficient of the player's model.
- The denominator is **T_opt** in kelvins, not T_dép.
- The square makes the sign of the difference without effect. There is no pressure term and no bound min(1; …) as for the player.
- It is exactly the thermal loss of the player's model, (1 − ½·g²), evaluated at the starting temperature.

The fitting also sets:
- the heating rate c = 6.6·10⁻⁶ (constant, §2);
- **Θ = 0**, so the grip starts from Θ₀.

AE86 (front and rear: (95; 20), k = 0.9): 0.9 × 75 / 368.16 = 0.18334, so **Θ₀ = 0.98319**. A cold tyre loses 1.7 % of grip.

**At each 1 Hz update**, for each wheel and **only if Θ < 1**:

  Θ ← min(1; Θ + (1.01 − Θ) × c × Fz × u × dt), with dt = 1 s

- Fz is the load of the last pass (field 17) and u the **demand** of the AI tyre at the last pass (field 21): u = |σ| = |slip| / (max(|v_c|; 13 m/s) × peak).
- u is 0 if the wheel has no load or is in static anchoring. If the tyre saturates, it is capped at 10⁴. Fz ≤ 0 or a stopped wheel thus move nothing.
- The rise depends on the **load**, the **slip** and dt. It depends neither on the speed (except through u), nor on the track, nor on the weather. There is no speed condition.
- The shape is exponential towards 1.01, truncated at 1. If c·Fz·u ≥ 1 (for example a wheel that spins hard, u ≳ 60 at 2,400 N), Θ goes to 1 in a single step.
- **No cooling**: Θ never goes down, and once at 1 it stays there until the next fitting. It is reset to 0 only at the fitting (start, garage, pits). The change of physics mode does not touch it.

Thermal factor applied to G: Θ₀ + (1 − Θ₀)·Θ, and exactly 1 as soon as Θ ≥ 1.

Order of magnitude AE86 in a corner (Fz ≈ 2,400 N, u ≈ 0.5): c·Fz·u ≈ 0.0079 per second. Θ reaches 0.5 in ≈ 86 s and 1 in ≈ 580 s. On a straight (u ≈ 0.05 to 0.1), it is 5 to 10 times slower. The effect on the grip stays bounded to 1.7 % for the AE86. It is stronger for the cars whose `GripTempPress[0]` is large. Panoz GT1 1997 Goodyear (`GripTempPress=(2,45 ; …)`, `Temperatures=(94,25 ; 20)`): 2.45 × 74.25 / 367.41 = 0.4951, so Θ₀ = 0.8774. An AI on cold tyres loses 12 % of grip there.

### 3.4 AI grip G and its uses

**At each 1 Hz update**, after Θ and for each wheel:

  G_i = [Θ₀,i + (1 − Θ₀,i)·Θ_i] × (D_i + (H_i − D_i)·w) × WG_i × S × (`AIDryGrip` + (`AIWetGrip` − `AIDryGrip`)·w)

- D_i = `AIGripMult` × ½ (`DryLatLong` lat + long);
- H_i = `AIGripMult` × ½ (`WetLatLong` lat + long);
- w = wetness of the track;
- S = AI strength.

**At the fitting**, G_i = D_i × S, without Θ₀, without WG and without the track factor, until the next update (at most 1 s). A change of S (`sub_5A0750`) at once multiplies the four G by S_new/S_old and rebuilds the tables.

**Uses of G**
1. Maximum force of the AI tyre at each pass (`sub_592B30`): Fmax = μ(min(Fz; F_sat)) × Fz × G × m_sol × SE/(|v_caisse| + SE).
2. Performance tables of the controller (`sub_598D90`), which multiply the value of each wheel by G. They are rebuilt:
   - by the 1 Hz update when |t − t_ref| > 5.5 s, with then t_ref = t + 2r, where r is drawn from a pseudo-random table **uniform in [−1; 1]** (`sub_5BD200`). The interval is thus 5.5 + 2r s, between 3.5 and 7.5 s, rounded to the next second since the test is made at 1 Hz;
   - at a change of AI strength;
   - after a change of tyres in the pits or in the garage.
3. WG (and not G) serves the pit stop rules: `AIPitThreshold` per wheel and average < 0.815 (`spec_stands.md`).

### 3.5 Compensation (1 − `AISpringRate`) in the AI suspension

Notations:
- q = 1 − `AISpringRate`;
- (x_i; z_i): position of wheel i in the body's frame, origin at the centre of gravity. x is lateral, z longitudinal, front towards −z (fields 3 and 5 of the wheel block, set at the preparation);
- z_AV = z of wheel 0 (front left) and z_AR = z of wheel 2 (rear left).

**Coefficients, at the preparation (`sub_5A1630`).** For each wheel i:
- vertical share:
  - front wheels: a_i = −½ × q × |z_AR / (z_AV − z_AR)|;
  - rear wheels: a_i = −½ × q × |z_AV / (z_AV − z_AR)|.

  It is half of the axle's static share by the lever rule: b/L at the front and a/L at the rear, a and b being the distances from the centre of gravity to the front and rear axles, L the wheelbase.
- pitch: b_i = +¼ × q / z_i, with z_i signed;
- roll: c_i = −¼ × q / x_i, with x_i signed;
- the compensation force F_c,i is set to 0.

They are thus not distances but **signed coordinates**. It is their sign that spreads front/rear and left/right.

**At each pass (`sub_597FB0`), in this order:**
1. Contact and spring-damper of each wheel (`sub_592930`):
   - x_i = effective radius − distance from the wheel centre to the ground, measured along the normal and bumps included;
   - if x_i ≥ 0: Fz_i = k·x_i − damping;
   - if x_i < 0 (wheel in the air): Fz_i = 0.
2. Transfers of the front and rear anti-roll bars, capped.
3. Bump stops and ground clearance (load transfer).
4. **Addition of the compensation**, if active:

   Fz_i ← Fz_i + e(x_i) × F_c,i × n_y,i

   - n_y,i is the vertical component, in the body's frame, of the ground's normal under the wheel (≈ 1 on the flat);
   - **fade-out** e(x) = 1 if x ≥ 0; (x + 0.05) × 20 if −0.05 m < x < 0; 0 if x ≤ −0.05 m.

   The compensation thus decreases linearly over the first 5 centimetres of extension above the ground. A wheel **up to 5 cm in the air** keeps a load (its share of compensation): it still produces tyre forces and enters G·Fmax, g, u, the wear and Θ.
   No floor is applied after the addition: a negative F_c,i can make Fz_i negative. The tyre then treats the wheel as unloaded (forces, g and u at 0, and also its Fmax and its sliding speed: `sub_592B30` clears them before anything else, so the effects, the upshift's room and the brake estimate see Fmax = 0 at that pass, `spec_effets.md` §3.2), but the vertical force Fz_i·n is still applied to the body.
5. Tyres of each wheel (`sub_592B30`), with this Fz_i, then addition of their force at the contact point to the body's accumulators.
6. **New compensation value**, if active:

   F_c,i ← a_i × F_y + b_i × M_x + c_i × M_z

   F_y, M_x and M_z are read **at this instant** in the body's accumulators (body frame):
   - F_y is the vertical force;
   - M_x is the moment around the lateral axis (pitch);
   - M_z is the moment around the longitudinal axis (roll).

   The accumulators, reset at the start of the pass (`sub_59D770`), then contain:
   - the **gravity**, with the total mass fuel included, without a moment;
   - the aerodynamic drag and downforce, and the aerodynamic pitch moment (`AIDownforceZArm/Bias`);
   - the **four tyre forces** of the pass (braking and traction give the pitch, lateral forces the roll).

   They do **not** contain the suspension forces, added just after. F_c,i serves at the **next pass** (delay of one pass, 1/120 s for the AE86; 0 at the first pass).
7. Application of the vertical forces Fz_i·n_i (spring, damper, bars, bump stops **and** compensation) at the wheel point (x_i; y_i; z_i).

**Net effect.**
- Vertical part: the sum of the a_i is −q, so Σ a_i·F_y = −q·F_y. With the gravity (F_y < 0), it carries q of the weight (and of the downforce), spread by the lever rule. It creates no pitch moment.
- Pitch part: it creates a moment −q·M_x. Braking: more load at the front, less at the rear.
- Roll part: it creates a moment −q·M_z. In a corner, load on the outer wheels.
- Cross effects:
  - the pitch part adds a small net vertical force ½·q·M_x·(1/z_AV + 1/z_AR), zero if the centre of gravity is at mid-wheelbase;
  - the other cross terms cancel out if the car is symmetric left/right.
- Result: the wheels take **directly** (rigid transfer) a fraction q of the external loads and of the load transfers. The springs, of stiffness × `AISpringRate`, see only the fraction `AISpringRate` of these loads.

In steady state, the static deflection, the pitch angle under braking and the roll angle in a corner are **the same as with the full stiffness of the setup**. The sum of the tyre loads stays equal to the weight plus the downforce. Only the dynamics change: natural frequencies × √`AISpringRate`, and a delay of one pass on the compensated share. With the constructor's default 0.4, 60 % of the transfer is rigid. For the AE86 (0.9), it is 10 %.

If `AISpringRate` = 1, there is nothing. If `AISpringRate` > 1, q is negative and the same formulas **remove** the compensated share. The game does not bound it.

### 3.6 Additions resolved in passing

- **m_sol of the AI tyre** (Uncertainty 9 of `spec_ai_physics.md`):
  - at each pass, the wheel's ground search (`sub_592930`) copies into the wheel block the float +16 of the render structure of the TDF material;
  - this float is set at the reading of the TDF (`sub_49A1E0`): **m_sol = 0.65 × `DRY` + 0.35**, and is 1 if the material has no `DRY`;
  - `WET` does not enter it: the rain acts through H/D and `AIDryGrip`/`AIWetGrip` in G;
  - examples: road 1.0 → 1.0; kerb 0.9 → 0.935; grass 0.65 → 0.7725; gravel 0.52 → 0.688;
  - without a polygon under the wheel, the previous value is kept, but the wheel is then in the air.
- **Same material structure**: +8 = `DRY`, +12 = `DRY` − `WET` (for the player), +16 = AI grip, +24 = `WEAR` (wear, player and AI), +48 = `SPARKS`.

### 3.7 Differences with the existing notes

1. `spec_ai_physics.md` §2.5 and §1:
   - the denominator of Θ₀ is **T_opt** + 273.16 (and not T_dép + 273.16);
   - k = `GripTempPress[0]`;
   - the "neighbouring double" of `Temperatures` is not a key: it is the constant 6.6·10⁻⁶;
   - the update is made at 1 Hz, already corrected in `spec_tick.md` §4.10.
2. `spec_hdvkeys.md` (AIWear, "Reading of WG"): the first factor of G is not Θ_i but Θ₀ + (1 − Θ₀)·Θ_i.
3. `spec_ai_physics.md` §1: `AIGripMult` of the AE86 is 1.3 at the front and **1.32** at the rear.
4. `spec_ai_physics.md` §2.5: the tables are rebuilt every 5.5 + 2r s (r in [−1; 1]), not exactly every 5.5 s.
5. `spec_ai_physics.md` §2.3 "Fz … floor 0": no floor appears in `sub_592930` nor after the compensation. It is the tyre that ignores a load ≤ 0 (§3.5).
6. `spec_ai_physics.md` §5, Uncertainties 4, 9 and 10: resolved (§3.5, §3.6, §3.3).

### 3.8 Ground search of each AI wheel (`sub_592930`) — addition of 15 November 2026

> **Corrections of 16 November 2026** (`spec_sol_hat.md`, which describes the building of the ground, its surfaces and its queries, checked to the byte against the game's files): the cell of the grid is found by **rounding to the nearest**, not by truncation (§3.8 of `spec_sol_hat`); **the HAT's flag is identified**: the triangle overlaps in (x, z) another triangle of the ground (`spec_sol_hat` §3.6); the surface of each triangle is **lowered by the `Sink` of its material** at the building (`spec_sol_hat` §3.4): the height that the AI's wheel reads thus contains `Sink`, although the wheel does not add it itself; the heights of the midpoints and of the vertices come from a smoothing bounded to 2.5 cm and a merging at 0.5 mm (`spec_sol_hat` §3.1 to §3.3); the player's probes are detailed in §4.3 of `spec_sol_hat` (the probe of the contact point has a zero reach and tries the triangle of the point (1, 1) of the grid).

Reread on the copy `p1_susp/rf.i64` (raw outputs `p1_susp/ag1.txt` to `ag14.txt`): `sub_597FB0` (the pass), `sub_592930` (one wheel), `sub_5541B0`, `sub_554130`, `sub_5541F0`, `sub_553B20` (the tree), `sub_5533A0` (one triangle), `sub_5531F0` (the normal), `sub_5576D0`, `sub_554420` and `sub_555990` (building of the patches, `htree.cpp`), `sub_554AF0`, `sub_554B80`, `sub_555120`, `sub_5553A0` (the HAT file), `sub_596180` (jacks), `sub_5A0870` (fitting), and the calls of `sub_56DD80` (player). Game files read without modification: `UserData/LOG/HAT/Brianza_JR.hat` and `Orchard_Lake_Oval.hat` (written by the game itself), `Brianza.tdf`.

**When.** At **each pass** of the AI (`sub_597FB0`, called by the car's call `sub_5A1290`, `AIMinPassesPerTick` passes or more per call of 1/40 s), for the **four** wheels, a torn-off wheel included. The pass first sets, for each wheel, the world position of its hub (the wheel point of the body's frame, x and z set at the preparation, y read in the wheel block + 0x60, rotated by the body and added to its position) and the speed of this point; then the four searches; then the bars, the ground clearance, the compensation, the tyres.

**The query** (the same function serves the placement, the aerodynamics and the player's tyres, with other parameters):
1. Origin: the hub (x, y, z), in double precision. **Upward reach: 1.2 m** (a surface more than 1.2 m above y is refused). **No limit downwards** (the best gap starts from 10³⁷).
2. **Previous triangle.** The wheel block keeps the triangle found at the previous pass (+ 0x184 of the wheel). If it exists, if it does not carry the HAT's flag (see below, byte + 0x58 of the triangle) and if the point (x, z) is in its footprint (three edges, bounds included) with a surface no more than 1.2 m above y, **it is kept as it is, without looking at any other triangle**, even if another surface is closer.
3. **Otherwise** the pointer is reset to 0 and the HAT grid's entry that contains (x, z) is walked (grid of 64 × 64 folded entries, index truncated towards 0, one tree per entry): among the triangles whose footprint contains (x, z) and whose surface h is no more than 1.2 m above y, the game keeps the one whose **|h − y| is the smallest**, above or below the hub; an equal gap does not replace (the first met in the tree is kept).
4. The triangle retained is stored in the wheel (the pointer that `CrashRecovery` reads, `spec_replacements` §2.2). No triangle: pointer 0.

**With a triangle.**
- Height: h = the surface of the triangle at (x, z) (its patch, below), plus the **material's relief**: (`BumpAmp`/4)·(sin k·z + sin k·x), with the same two fields of the material as the player's tyre (+ 28 and + 32, k = 2π/max(`BumpWavelen`; 0.4), `spec_pneu_joueur` §3.14). **No `Sink`.**
- Normal n: that of the patch at (x, z), (−∂h/∂x; 1; −∂h/∂z) normalised, so n_y > 0; it is brought back into the body's frame.
- **Distance** d = (y_hub − h_relief − ℓ)·n_y: the vertical gap multiplied by n_y, that is the distance from the hub to the plane **along its normal**; ℓ is the lift of this wheel's jack (wheel block + 0x180, set by the pit service `sub_596180` with the four lifts, 0 outside the service).
- Compression x = r_eff − d (r_eff: wheel block + 0xA0, set at the fitting of the tyre `sub_5A0870`: 0.98·(a + 50·b/a), a and b two fields of the tyre not identified here).
- Contact point (body's frame) = the wheel point minus n·d: **the foot of the normal** dropped from the hub onto the plane. The tyre's forces are applied there; the damper's speed is n·v of the hub (the same as at the foot of the normal).
- m_sol (wheel block + 0x1B0) ← the field + 16 of the material (0.65·`DRY` + 0.35, §3.6).
- x ≥ 0: load k·x minus the damper, the compression kept for the next pass; x < 0: load 0 and the kept compression **reset to 0** (not the negative value).

**Without a triangle.** Distance 10³⁷ (wheel in the air, load 0, kept compression 0), the world's normal (0; 1; 0) brought back into the body; m_sol keeps its previous value.

**The patch of each triangle (for the player as for the AI).** The game's ground is not made of flat triangles: each triangle of the HAT carries a second-degree surface h(x, z) = a·x² + b·z² + c·xz + d·x + e·z + f, fitted on **six nodes** (the three vertices and the three midpoints of the edges, `sub_554420`, "HAT poly"); if the fit does not go back through the six nodes within 1 mm, it is the plane of the three vertices. The heights of the midpoints are computed by the building of the HAT (`sub_555990`, triangles merged by four, `HATFilterMethod` of the TDF, which no installed TDF gives) and kept in a file that the game writes (`UserData/LOG/HAT/<track>.hat`, gzip, header "gMb1.002f … Ver 0.14", then the number of triangles, the vertices as (float x, double y, float z) and the tree with, per triangle, the three heights of the midpoints in double, three vertex indices of 21 bits, a flag bit and the material). **Measured on the game's files** (gap between the height of a midpoint and the average of its two vertices): Brianza_JR, 32,531 triangles, median 1.0 mm, 90 % under 4.9 mm, 99 % under 11 mm, at most 31 mm (9.7 % of the triangles beyond 5 mm). The game's ground is thus slightly domed between the vertices, by a few millimetres to a few centimetres, which flat triangles do not have.

**The HAT's flag.** One bit per triangle, kept in the file; only `sub_554130` reads it (it forbids taking the previous triangle again; `sub_5541F0`, the one of the player's tyres, ignores it). Set on 1,987 triangles out of 32,531 at Brianza_JR and 1,984 out of 28,889 at Orchard_Lake_Oval. It is not "another surface above or below": at Brianza all the triangles overlapped by another surface have it, but at Orchard_Lake_Oval 1,840 overlapped triangles (by 1 to 5 cm) do not have it. Its meaning is not identified.

**What others read in the wheel's triangle.** `CrashRecovery` (wheel without a triangle, `spec_replacements` §2.2), the sparks under the body of `sub_597FB0` (field + 48 of the material of wheel 0 or 1), the surface sounds (`sub_59FCA0` and `sub_5A00F0`, fields + 56 and + 52), the telemetry (`sub_596F10`, name of the material); `sub_5962C0` and `sub_59B9E0` also read it (not followed).

**The player** (`sub_56DD80`, to compare). Same query, but the four probes of the corners of the 3p mesh (`spec_multicorps` §8.3) and the sixteen points of the grid start 0.1 m above the wheel's centre with a **zero upward reach**: "the nearest" is then the highest under the origin. The first probe first tries the wheel's triangle of the previous evaluation (+ 0x2D4), the three other probes and the points of the grid try the triangle of the first probe, and the probe of the contact point tries that of a point of the grid (its reach is not reread). The choice differs from the highest under the origin only where two surfaces of the HAT overlap under the wheel (strips, markings, kerbs laid on the road): measured on the game's files, 3,496 triangles out of 28,889 at Orchard_Lake_Oval (12 %) have another surface 1 mm to 11 cm above or below; 563 out of 32,531 at Brianza_JR (2 %), from 1 cm to 3 m.

**The placement** (setting back on the ground, `spec_placement` §3.5): the same query, reach 1.2 m (the previous triangle that it receives is not reread; the port does not give one).

**The port until 15 November 2026** (`physics.c` `step_ai`): the **highest** surface under the hub + 0.3 m (`GROUND_REACH`), without a previous triangle; a relief of the port (`BumpAmp` × a blend of phase-shifted sines and cosines, wavelength without the floor of 0.4 m) **minus `Sink`**; a distance (y_hub − h)/max(up axis of the body_y; 0.3); a contact point vertically below the hub; `CrashRecovery` did its own search (the highest under the hub + 1.2 m). Consequences: a hub sunk more than 0.3 m under the road (hit, car resting on another, pile-up in a banked corner) no longer found the road and went under it; on a banked corner of slope θ, the body rested closer to the road than in the game (distance to the plane multiplied by cos²θ: 0.25 m instead of 0.30 m on 24°); on a verge or a grass with a non-zero `Sink`, the wheel saw the ground 1 to 2 cm higher or lower; the port's relief had twice the game's amplitude and a twist between the four wheels. What remains of the port, outside this search: a contact of the AI's undertray of its own (`undertray_contact`, a probe 0.3 m above each corner of the undertray, spring and friction), while the game's ground clearance is read on the wheels without probing the ground (§3.5, point 3); the compression kept in the air (the port keeps the negative value); the radius (the port takes the radius of the 3D model); the AI's jacks (missing); the flat triangles.

**Certainty.** High: the reach of 1.2 m upwards, the absence of a limit downwards, the choice of the nearest in absolute value, the previous triangle kept without another search, the pointer at 0 without a triangle, the frequency (each pass), the relief (same fields as the player, without `Sink`), d = vertical gap × n_y, the foot of the normal, the kept compression reset to 0 in the air, the zero reach of the player's probes and their previous triangles, the second-degree patch on six nodes and the gaps measured in the game's files. Medium: the meaning of the HAT's flag (read, not identified), r_eff and the y of the hub (+ 0x60: read at the pass, its writers not followed), the way `sub_555990` computes the heights of the midpoints (read in part: merging by four and refitting; the measured values come from the game's files), the reach of the probe of the player's contact point.

---

## 4. Uncertainties

1. **Frame of the wheel positions**: x_i and z_i are the coordinates used for the lever arms of the moments (`sub_592880`), so relative to the body's origin of rotation. I take them as relative to the centre of gravity (position corrections seen at the preparation), without having followed the whole chain from the HDV.
2. **Net effect of the compensation**: deduced from the form of the coefficients and from the order of the operations, not measured in the game. The small net vertical force due to the pitch (§3.5) is an algebraic consequence, not an observed behaviour.
3. **Domain of the draw r** of the tables' delay: the table is filled by rand()·2/32767 − 1, so [−1; 1]. The exact instant depends on the shared counter of the generator.
4. **Next session**: I did not check whether the AI preparation, and thus a new fitting with Θ = 0 and W = 1, is redone at each session (practice → qualifying → race) or only at the loading of the cars.
5. **Mode 0** (`sub_59D340`, called at 1 Hz for a car in full physics): not analysed.
6. **Random failures and fuel** in `sub_59E800`: seen only for the order of the operations, out of scope.


**Addition of 16 November 2026** (`spec_ia_suspension.md` §2 and §3): the reservations of §3.8 are resolved: the y of the wheel point (+0x60) is set at the preparation (CG, `RideHeight`, `Radius`, static deflection) and the suspension failure raises it by 5 cm; r_eff is set at the fitting of the tyre (0.98 × (`Radius` + 50 × `RadiusRPM`′/`Radius`)) and released at each call; the kept compression and its rate are reset to 0 by any placement; the bars read the spring's share of the compression × n_y and are capped at the smaller of the two loads; the "ground clearance" of §3.5 point 3 is a bump stop per axle (threshold and stiffnesses of the keys `Packer`, `BumpTravel`, `BumpStopSpring`, `BumpStopRisingSpring`) without any undertray force.
