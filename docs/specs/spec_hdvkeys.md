# AI keys of the HDV / TBC / PLR missing from the port: behaviour specification

Source: rFactor.exe 1.255 (32-bit PE, 2007), private copy of the IDA database. This note describes a behaviour, not a listing. The `sub_xxxxxx` and the offsets serve only as landmarks.

## Conventions

- **Car frame** (rFactor): x to the left, y up, z to the rear (the nose points to −z). Wheels: 0 = front left, 1 = front right, 2 = rear left, 3 = rear right. The wheel fields repeat every 488 bytes.
- **AI-physics object**: the simplified car that the PC integrates for each AI. It is initialised by `sub_5A71A0` then `sub_5A1630` (HDV), and by `sub_5A0870` for each wheel (TBC). Its step is `sub_5A1290`.
- **AI controller**: the driver (pedals, line, pits, talent). It is placed **4 bytes before** the AI-physics object. It calls the methods of the physics with its address + 4 (`sub_430000` → `sub_5A0750`). A field of the controller at +X is thus the field of the physics at +(X−4).
- Per wheel, the AI-physics object holds:
  - `Fz`: the vertical load, in N (+0x2988).
  - `Fmax`: the available force (+0x2990).
  - `g`: the **grip fraction** (+0x2994). It is 1 as long as the requested force stays under `Fmax`, otherwise `Fmax / F_requested`. It is the equivalent of `grip_used` in the port.
  - `u`: the **utilisation rate** (+0x2998), equal to `F_requested / Fmax`.
  - `W`: the remaining rubber (+0x2A30). It is 1 when new and 0 when the tyre is worn.
  - `WG`: the wear grip factor (+0x2A34).
  - `r_w`: the AI's wear rate (+0x2A38).
- **Axle blend**: B(a, b) = 0.7·min(a, b) + 0.3·max(a, b).
- **S**: the difficulty multiplier (global `flt_74B62C`). It comes from `AI Driver Strength` via WorstAdjust/MidAdjust/BestAdjust, like `skill_scale()` in the port.

## Summary

| Key | File | Read by | Default | Used in the race | Port |
|---|---|---|---|---|---|
| AICornerReductionBase | HDV | — | — | **no (string missing from the exe)** | nothing to do |
| AISens | TBC | — | — | **no (string missing from the exe)** | nothing to do |
| AIDownforceZArm | HDV | `sub_5AB930` | 0.225 m | arm of the AI's centre of pressure | missing |
| AIDownforceBias | HDV | `sub_5AB930` | **1.0** | blend setting / ZArm | missing |
| AITorqueStab | HDV | `sub_5AB930` | (1, 1, 1) | x/y/z torques of the AI's body | missing |
| AIWear | TBC | `sub_584160` | 1e−8 | wear of the AI's tyres, then pits | ported (`physics.c`, AIWear × AITireWear; manual §14, paragraph **AI: wear, damage, multi-line AIW, physical safety car**; Corrected on 22 November 2026: this said missing) |
| AISlipReaction | HDV | `sub_5AB930` | (500, 60) | throttle handling according to the front grip | missing |
| AITableParams | HDV | `sub_5AB930` | (−1, −1) | replaces AI Max Load / AI Min Radius if > 0 | read as 2 floats, without effect |
| AI Max Load | PLR | PLR registry | 40000 N | load axis of the performance tables | missing |
| AI Min Radius | PLR | PLR registry | 20 m | curvature axis of the speed table | missing |
| AI Power Calibration | PLR | PLR registry | 7 | torque, gearbox, consumption according to S | gearbox only, without condition |
| AI Realism | PLR | PLR registry | 0.5 | **aggression scale** and giving way | ported: `ai.c` `scale_aggression` reads `AI Realism` (default 0.5), and the giving way × (1 − Realism) (Corrected on 22 November 2026: this said the port reads a key `AI Aggression`) |

---

## AICornerReductionBase (HDV)

**Reading.** None. The string does not exist in rFactor.exe, whatever the case, nor in a close form (`cornerreduction`, `reductionbase`). The HDV reader silently ignores an unknown key. The HDV that carry it (AE86_N2 = 80, Panoz 70 to 90, F1 165) come from later tools or versions.

**Use and formula.** None.

**Effect.** Nil in rFactor 1.255.

**State in the port.** Not read, which is correct.

**Priority.** None. Do not implement it.

## AISens (TBC)

**Reading.** None. The string `AISens` is missing from the exe. A single TBC carries it: Rayzor `RC_Tires_lvl2.tbc` with `(0.38, 22000.0)` and the comment "Simplified AI load sensitivity".

**Use, effect.** None.

**State in the port.** Not read, which is correct.

**Priority.** None.

---

## AIDownforceZArm and AIDownforceBias (HDV)

**Reading.** `sub_5AB930`, general section of the HDV. They are two doubles in metres, stored in the HDV object at +0x2E0 (ZArm) and +0x2E8 (Bias). The HDV constructor `sub_5AA540` sets **ZArm = 0.225 and Bias = 1.0**. A car that does not have the key thus uses the hard-coded arm entirely. AE86_N2 has ZArm = 0.305 and Bias = 0.0, most mods 0.150 and 0.0.

**Storage.** `sub_5A1630` first computes, from the aero setting (wings, body, diffuser, ducts):
- C_D, the total drag coefficient (+0x331C);
- h_D, the drag height (+0x3320): average of the elements' heights weighted by their drag;
- C_L, the total downforce coefficient, positive downwards (+0x3324);
- Z_set, the arm of the centre of pressure (+0x3328): average of the elements' z positions weighted by their downforce, or 0 without downforce.

It then replaces this arm by:

  **Z_eff = Z_set + (ZArm − Z_set) × Bias**

Bias = 0 keeps the setting. Bias = 1 imposes ZArm. The aero damage (`sub_59B4F0`) then changes C_D and C_L but not Z_eff.

**Use 1: step of the AI's physics** (`sub_593820`, at each pass). The speeds are expressed in the body's frame and v_z is the longitudinal speed. Going forwards, the downforce C_L·v_z² is applied downwards. The torque around x (pitch) receives, in addition:

  τ_x += drag × h_D + C_L·v_z² × Z_eff

**Use 2: performance tables** (`sub_598D90`, see AI Max Load). A fraction of the load beyond the weight goes from the rear to the front:
- c_z = clamp(2.5·C_L, 0, 0.9);
- c_d = (C_D / C_L)·c_z if C_L > 0, otherwise 0;
- k_aero = clamp(−0.25 × (c_z·Z_eff + c_d·h_D) / wheelbase, −0.1, +0.1).

For a total load L and a mass m (with fuel), **each front wheel** receives +max(0, L − 9.81·m)·k_aero and **each rear wheel** loses the same value. The wheelbase is the average of the |z_front − z_rear| of the wheels.

**Effect.** These keys place the downforce of the AI car between the front and the rear, in its pitch dynamics as in the grip it predicts. A positive arm (centre of pressure behind the CG) loads the rear and unloads the front in fast corners. With Bias = 0, the AI keeps the aero of its setting. The transfer in the tables is capped at ±10 % of the aero load per wheel.

**State in the port.** Not read. The port's AI uses the player's solver, with the real aero of the setting: it is the equivalent of Bias = 0. `phys_pace` spreads the downforce according to the static share of each wheel (`down * share`), without transfer by the centre of pressure.

**Priority.** Low. With Bias = 0 (AE86 and most mods), only the transfer k_aero missing from `phys_pace` counts, small on a lightly loaded car. It becomes medium for a car without the key (Bias = 1) or with high downforce.

## AITorqueStab (HDV)

**Reading.** `sub_5AB930`. Three doubles without unit at +0x2F0, +0x2F8 and +0x300. Default of the constructor: (1, 1, 1).

**Storage** (`sub_5A1630`), in the AI-physics object at +0x2928, +0x292C and +0x2930:
- S_x = first term, as it is;
- S_y = second term, as it is;
- S_z = third term, transformed: **the term itself if it is at least 1, otherwise min(1.5 × term, 1)**.

Examples: 0.5 → 0.75; 0.6 → 0.9; 0.8 → 1.0; 0.4 → 0.6.

**Use and formula** (`sub_598880`, integrator of the AI's body, at each pass of duration dt). On each axis a ∈ {x pitch, y yaw, z roll}:

  ω_a += dt × S_a × τ_a / I_a

τ_a is the total torque in the body's frame and I_a the HDV inertia `Inertia` = (pitch, yaw, roll). The forces do not change, only the rotational response changes. The rest test of `sub_5A1290` also takes the weighted torque: the AI car falls asleep when |(S·τ/I)|² < 4e−6, with the other speed thresholds.

**Effect.** It artificially damps the rotation of the AI car, above all in roll (third term) to keep it from tipping over or oscillating. A value < 1 in yaw makes the AI slower to pivot, thus more stable and less lively.

**State in the port.** Missing. AE86 is (1, 1, 1), so nothing changes for this car. Elsewhere, `phys_step_ai` should multiply the body's torques by S_a, in the body frame, during the AI's step only, as the port already does for `AISpringRate` and the dampers.

**Priority.** Low for AE86. Medium for the mods (rF3 (0.70, 0.75, 0.40), Panoz roll 0.5 or 0.6).

---

## AIWear (TBC)

**Reading.** `sub_584160`, TBC loader, in each wheel block of a compound (FRONT/REAR/ALL…). It is a double, at +0x1E8 in the wheel's block of 696 bytes. Default `sub_583AE0`: **1e−8**. AE86_N2: 1.4e−7 at the front as at the rear. The same default holds AIPitThreshold = 0.85, AIGripMult = 1, AIPeakSlip = 0.0625 and AITireModel = −1.

**Storage.** At the fitting of the tyre (`sub_5A0870`), for wheel i of the AI-physics object:
- r_w,i = AIWear × **AITireWear**;
- W_i = 1;
- WG_i = 1.

AITireWear is the track key of the GDB, read by `sub_49EEB0` in the same block as AIDryGrip, AIWetGrip, AIFuelMult, PlayerTireWear and PlayerFuelMult. It is 1 if the GDB does not give it, which is the case of all the installed tracks. The wheel's wear curve is copied next to it: C_0 = 1, then C_1…C_8 = `WearGrip1` and C_9…C_16 = `WearGrip2`.

**Use and formula** (`sub_59E800`, step of the AI, duration dt). The wear is computed only if the body's speed exceeds 1 m/s. For each wheel i with Fz_i > 0:

  ΔW_i = dt × (1 − 0.2325 × Σ_{j=0..3} g_j) × Fz_i × r_w,i × TireMult × M_sol,i

  W_i ← max(0, W_i − ΔW_i)

- The factor (1 − 0.2325·Σg) is **0.07** when the four tyres grip (g = 1). It goes up to 1 when they all slide completely. The wear thus depends above all on the sliding.
- TireMult is the global integer of the race's wear multiplier (`dword_7565A8`). It is the one the game writes as `<TireMult>` in the results, probably the `Tire Wear Multiplier` of the PLR (xfg: 1). It is 0 without wear.
- M_sol is the wear factor of the ground material under the wheel (float of the TDF material). It is 1 without material.

The wear grip factor WG_i = Curve(W_i) is read by linear interpolation, with C_n placed at W = (16 − n)/16:
- W = 1 → 1;
- W = 15/16 → WearGrip1[0];
- …;
- W = 0 → WearGrip2[7].

**Reading of WG.** Still in `sub_59E800`, at each step, the AI grip of each wheel is recomputed:

  G_i = Θ_i × [ (D_i + (H_i − D_i)·w) × WG_i × S ] × (AIDryGrip + (AIWetGrip − AIDryGrip)·w)

- D_i is the average DryLatLong × AIGripMult, H_i the average WetLatLong × AIGripMult.
- w is the wetness of the track.
- Θ_i is the warming-up factor of the AI tyre, an internal state that rises towards 1.

G_i multiplies `Fmax` in the force of the AI tyre (`sub_592B30`) and the value of the tables (via `sub_598D90`). The tables are rebuilt periodically during the race.

**Reading for the pits** (AI controller):
- `sub_4314E0` decides the stop as soon as a wheel has WG_i < **AIPitThreshold** of its compound (default 0.85; AE86 does not give it, so 0.85).
- `sub_430E40`, without a planned number of stops, decides the stop when the **average of the four WG < 0.815**.

**Effect.** The AI car loses grip over the stint, according to `WearGrip1/2`, all the faster as it slides. It comes in to change its tyres when a tyre goes below AIPitThreshold.

Order of magnitude for AE86: Fz ≈ 2.2 kN per wheel and tyres that grip, that is dW/dt ≈ 2200 × 1.4e−7 × 0.07 ≈ 2.2e−5 s⁻¹, about 4 % of rubber in 30 min. WG goes below 0.85 only after about 90 % of wear (between WearGrip2[5] = 0.88 and [6] = 0.715). The effect is thus small in a sprint and real in a long race or when the AI slides a lot.

**State in the port** (12 November 2026; Corrected on 22 November 2026: since then the AI's wear is ported, `physics.c` AIWear × AITireWear, manual §14, paragraph **AI: wear, damage, multi-line AIW, physical safety car (12 November 2026, afternoon)**, and the player's tyres wear too). Missing, and the port has **no** tyre wear, player included (no WearRate or WearGrip). The port already has `phys_wheel_grip()` (g) and the load of the wheels, so the formula can be written without a new measurement. WG_i must be applied as a grip multiplier of the AI car, in the solver and in `phys_pace`, then the two pit rules added next to the fuel rule.

**Priority.** Medium (long races, strategy), low in a sprint.

---

## AISlipReaction (HDV)

**Reading.** `sub_5AB930`. Two **floats** at +0x2AC and +0x2B0 of the HDV object. Default of the constructor: **(500, 60)**. AE86_N2: (50, 30). According to the HDV comments, the first term is a "prediction factor of the front grip loss" and the second "the speed of the throttle recovery after a grip loss".

**Storage.** At the initialisation of the AI (`sub_5A71A0` → `sub_424530`), in the AI controller:
- R_p = max(1, first term), at +0x5940;
- R_t = max(1, second term), at +0x5944.

**Use and formula** (`sub_426D90`, grip handling of the pedals, at each update of the controller, after the two pedal passes that set the throttle `thr` and the brake). The controller keeps a **throttle cap** `cap` (+0x5798), a memory `u_prev` and a blocking instant.

1. **Blocking.** If the smallest wheel load Fz_i goes below 50 N, the logic freezes for 5 time steps. This is the case of a wheel in the air or on a kerb.
2. **Blends.**
   - Front grip F = B(g_0, g_1).
   - Rear grip R = B(g_2, g_3).
   - Front utilisation U = B(u_0, u_1), capped at 1 at the end.
3. **Oversteer** (R < 0.9, and speed V > 12 m/s or a manoeuvre state). The throttle is pulled towards a holding value of the vehicle:
   - if F < 0.75, it is replaced by the minimum of the two;
   - otherwise, it gets closer to that value in the proportion (1 − R/0.9).

   For a front-wheel drive (transmission type 2), if the average front grip is < 0.9, V > 15 m/s and the average rear grip is > 0.9, the throttle goes to 0.
4. **Front predictor** (outside blocking), with V the speed in m/s:
   - ΔU = max(0, U − U_prev);
   - P = 1 − ΔU × V / **R_p**.
   - **If P ≥ U** (no loss predicted) and V > 10 m/s: thr ← thr × F². If this result is ≤ cap, it is multiplied again by F² (that is thr × F⁴) and cap takes this value. This doubling is checked in the assembly.
   - **If P < U** (the margin 1 − U would be used up), and only if U > U_prev: with m = min(V/60, 1), thr ← max(0, thr + 5·m·(P − U)). If the result is ≤ cap, the same reduction is applied a second time (floor 0) and cap takes the value obtained.
   - Then: U_prev ← U, and thr ← min(thr, cap) if cap < thr.
5. **Recovery.** At each update, cap ← min(1, cap + δ) with

   δ = clamp( (1 − U) × **R_t** / max(V, 1), 0.02, 1 )

**Effect.**
- R_p sets the anticipation of the understeer: the faster the front utilisation rises, the earlier the AI lifts off. In the code, an R_p **that is larger makes the predictor less sensitive**, contrary to the ISI comment. AE86 (50) reacts about 10 times more than the default (500): at 30 m/s, ΔU×0.6 instead of ΔU×0.06.
- R_t sets the speed at which the cap rises again after a cut, faster when the front tyres have some margin. Example AE86 at 30 m/s with U = 0.9: +0.1 per update. With U ≈ 1, the rise falls to the minimum of 0.02.

Without these two keys, the AI does not cut the throttle at the onset of understeer and does not handle the progressive rise at the corner exit.

**State in the port.** Not read (PORTING.md says so). The port already applies a "squared" factor in `ai.c`, around line 1795, but on the **rear blend** (gw[2], gw[3]). In the PC, the squared factor of point 4 is the **front blend F**: the fields read are those of wheels 0 and 1, once the offset of 4 bytes between controller and physics is applied. The rear serves only for the oversteer test (R < 0.9) of point 3. Nor does the port have the cap `cap`, its recovery by R_t, the F⁴ doubling or the blocking below 50 N.

**Priority.** High. It is the throttle handling in corners, and the implementation corrects in passing the axle of the F² factor.

---

## AITableParams (HDV), AI Max Load and AI Min Radius (PLR)

**Reading.**
- `AI Max Load` and `AI Min Radius` are float settings of the PLR, registered at the start. The registered defaults are 40000 N and 20 m, bounded from 0.1 to 3.4e38. xfg: 40000 and 20. The values live in the global PLR object (0x7525D8 + 0x3208 and + 0x322C).
- `AITableParams` (`sub_5AB930`) gives **two doubles** (max load in N, min radius in m) at +0x328 and +0x330 of the HDV object. The constructor sets them to (−1, −1). The port is right to count two values, but they are not free parameters: they are the HDV replacements of the two PLR settings.

**Storage** (`sub_5A1630`):
- L_max = AITableParams[0] if it is > 0, otherwise AI Max Load. Stored at +0x3800 of the AI-physics object; the constructor puts 40000 there.
- R_min = AITableParams[1] if it is > 0, otherwise AI Min Radius. Stored at +0x3804; the constructor puts 20 there.

**Use: performance tables** (`sub_598D90`). They are rebuilt at the initialisation, at a change of tyres, of difficulty or of aero (damage), and periodically. A "reference" mode serves the speed profile of the waypoints (`sub_59D750` → `sub_41F0F0`). L_max and R_min act only in the step of the axes.

1. **Four tables of 15 values indexed by the total vertical load.** The points are L_k = k·L_max/14 for k = 0…14. The stored scale is 14/L_max. For each L_k, each wheel receives its static share s_i·L_k, then:
   - the aero transfer ±k_aero (see AIDownforceZArm);
   - a longitudinal transfer t = ½·h_cg·Ψ/wheelbase, with Ψ the force estimated by taking the average between ½ and 1.5 times the static load of each wheel;
   - or a lateral transfer T_av = ρ·Y·h_cg/t̄ and T_ar = (1−ρ)·Y·h_cg/t̄, with ρ the front share of the roll stiffness (springs plus bar, weighted by track and axle share) and t̄ the **mean of the two tracks** (½(|x₀ − x₁| + |x₂ − x₃|) of the AI wheel points), for both axles. Two iterations: Y starts from Ψ and becomes the lateral capacity.

   *Addendum (22 November 2026), read again in `sub_598D90` and `sub_5A1630`:*
   - s_i is the wheel's share of the **dry** weight, the setup's CGRight and CGRear as they are (FL (1 − CGRight)(1 − CGRear), FR CGRight (1 − CGRear), RL (1 − CGRight) CGRear, RR CGRight CGRear: the object's wheel +0x1AC); the fuel's place does not enter. The same shares give the dry static weights W_i of `spec_ia_suspension` §2 and the ρ above.
   - h_cg is the object's **+0x3CC0**, written once by the preparation (`sub_5A1630`): over the reference plane, the mass-weighted height of the HDV's `Mass` at `CGHeight`, of the fuel of 40 % of the tank (the setup's `FuelRange` at its top, (count − 1) × step + base, × 0.4 × 0.74 kg/l, + 0.5 kg) at `FuelTankPos`'s height, and of the unsprung bodies the PM file names (`fl_wheel`, `fl_spindle` … `rr_spindle`, read by `sub_593A30`; a `rear_axle` at its own PM height above the mean of the rear wheels' PM heights) at the height of their corner's AI wheel point before the static sink (the effective radius at the tyre's mounting, 0.98 × (`Radius` + 50 × `RadiusRPM`′ / `Radius`), less `RideHeight`), these masses being taken out of `Mass`; then **+ 0.75 × Σ s_i·`RideHeight`_i**. It is not the CG over the contact points. BMW F1 2007 (`NH07`): 0.190 m + 0.039 = 0.228 m (the contact-point height at rest is 0.240 m). The other reader of +0x3CC0 is `sub_59C9F0` (a clearance under the car for the drawing, held to h_cg ± 0.075).
   - The lateral tables are two loops: **B** with the left wheels (0 and 2) unloaded by the roll transfer, **C** with them loaded. They are equal only on a car whose left and right wheels are alike.
   - The lateral value is formed as ΣΦ + (min − ΣΦ) × 0.8.

   The force of a wheel is Φ_i(F) = F·μ_i(min(F, F_sat,i))·G_i. μ_i is the AI's load sensitivity polynomial, G_i the current AI grip (see AIWear); a negative load is brought back to 0 in μ.
   - **A** (braking) = Σ of the four forces, with transfer towards the front.
   - **B** and **C** (left and right corner) = 0.2·ΣΦ + 0.8·min(Φ_front/(s_0+s_1), Φ_rear/(s_2+s_3)). The capacity is **above all limited by the weakest axle**.
   - **D** (traction) = Σ over the driven wheels.
2. **One table of 15 cornering speeds indexed by the curvature.** The points are κ_j = j/(14·R_min). The stored scale is 14·R_min. v_j is the speed where max(B, C) at the load L(v) = C_L·v² + 9.81·m, multiplied by the speed factor SE/(v + SE), equals m·v²·κ_j.

   Search: start from 0 and move by steps of ±128, ±64, … ±0.5 (up if the capacity is enough, down otherwise), then do a secant on the ratio capacity/demand towards 1 between the last two trials. The coefficient of the secant is bounded to [−1, 2] and the result to ≥ 0. A zero demand gives the ratio 1024. *Addendum (22 November 2026)*: the ratio is evaluated once more at the speed the step of 0.5 reached (the search stops only once the step left is under 0.4, after that evaluation): ten trials, the secant over the last two (0.5 m/s apart).

   SE is the average of the SpeedEffects[0] of the four tyres, or 1e9 if one is 0.
3. **Scaling**, applied before the speed table:
   - race mode: A × Brake_Grip, B and C × Corner_Grip, D × 0.97, deceleration table by speed (32 points every 3 m/s) × Brake_Power. These are the fractions `AIPerfUsage`, otherwise PLR, already known to the port;
   - reference mode: A × 0.95/S, B and C × 0.93/S, D × 0.96/S, deceleration × 0.94.

**Reading of the tables** (same rule everywhere, `sub_597580` and the following ones). With s = scale × x:
- k = truncation towards zero of (s − 0.5), brought back to 13 if it is at least 14;
- if k < 0, the value is T[0];
- otherwise T[k] + (s − k)·(T[k+1] − T[k]).

As the truncation goes towards zero, each segment serves between s = k + 0.5 and k + 1.5. So one always extrapolates **half a step beyond** T[k+1]. Beyond L_max or 1/R_min, the extrapolation of the last segment is linear and **unbounded**.

*Correction (23 November 2026, `spec_ai_physics.md` §35.1)*: the conversion of (s − 0.5) to an integer is `sub_433340`, the x87's integer store (`fistp`) in the current rounding mode, to the nearest (even on a tie), not a truncation. So k is the integer below s: the segment that holds s, read by linear interpolation between its two ends; there is no half-step bias. The rest holds: k < 0 gives T[0], k is brought back to 13, and the last segment extrapolates without bound beyond L_max or 1/R_min.

**Use in the race.**
- The PC's search for the cornering speed (`sub_59A3F0`, the one the port imitates) starts from v_0 = speed table(|κ|), capped at 124. It opens the window [v_0 − 4, v_0 + 4] (or [0, 8]), moves it by steps of 16 m/s (between 0 and 128) until the change of sign, then interpolates linearly. The sign is that of capacity − demand; the capacity comes from **B or C**, at the load L(v), with the vertical curvature and the slope.
- The braking (`sub_59A800`) reads A and the deceleration table. The traction (`sub_59A920`) reads D.

**Effect.**
- L_max sets the fineness of the load axis. With 40000 N, AE86 (≈ 9 kN) lives between points 3 and 4, with a step of 2857 N. The tables then give the grip of an extrapolated chord, slightly above the real tyre (concave curve). An L_max smaller than the real load, for a car with high downforce, extrapolates linearly and overestimates the grip in fast corners.
- R_min sets only the starting point of the search. It has little influence on the result, except in corners tighter than R_min or when the start is far from the solution, where the interpolation is done over 16 m/s instead of 8 m/s.

**State in the port.** Not used. The port queries the tyre directly in `phys_pace`, at the static load plus the statically spread downforce and the lateral transfer by roll stiffness. PORTING.md says that the 14 samples are a discretisation of the tyre. It is true for the load axis, but the tables also contain:
- the **0.2/0.8 blend towards the weakest axle** (B and C), which `phys_pace` lacks (it sums the four tyres);
- the aero transfer by the centre of pressure;
- both directions of cornering;
- the half-step bias and the extrapolation beyond L_max;
- the waypoint profile computed in reference mode (0.93/0.95/0.96/0.94 divided by S), and not with AIPerfUsage.

**Priority.** AI Max Load, AI Min Radius and AITableParams themselves: low, as long as the port has no tables. The 0.2/0.8 blend and the reference mode of the waypoints, which are effects of the tables: medium.

---

## AI Power Calibration (PLR)

**Reading.** Integer setting of the PLR, default 7, bounds 0 to 7. Comment of the PLR: "1 = power, 2 = gearbox, 4 = fuel". xfg: 7. Global of the value 0x755708.

**Use and formula** (`sub_5A0750`). The call comes from the initialisation of the AI controller (`sub_430000`) for a car controlled by the AI, with the difficulty S. The previous difficulty S_prev is 1.0 at the initialisation (`sub_5A1630`). Let r = S / S_prev.
- **Always**, whatever the value of the setting: the AI grip of the four wheels is multiplied by r.
- **Bit 1 (power)**: at each revs point of the engine table, the full-throttle torque is multiplied by **r^0.45**. The closed-throttle torque (engine braking) does not change. The table stores (closed-throttle torque T₀, difference T₁ = full − T₀); T₁ ← (T₀ + T₁)·r^0.45 − T₀ is recomputed.
- **Bit 2 (gearbox)**: each forward gear ratio is multiplied by **r^−0.27**.
- **Bit 4 (fuel)**: the consumption of the AI is multiplied by **r^0.25**.
- Then S_prev ← S and the tables are rebuilt.

**Effect.** A weaker AI (S < 1) has less torque, longer gears and consumes a little less. For S = 0.97: torque × 0.9864, gears × 1.0083, consumption × 0.9924. The repeated call with the same S changes nothing (r = 1).

**State in the port.** `phys_gear_skill(skill_scale())` always divides the gears by S^0.27, even if bit 2 is missing. There is neither torque × S^0.45 nor consumption × S^0.25, and the key is not read. The grip × S already exists (`phys_pace_skill`).

**Priority.** Medium. The effect is a few percent of torque, which weighs on the gaps on the straights. The condition on bit 2 is trivial.

---

## AI Realism (PLR)

**Reading.** Float setting of the PLR, **default 0.5**, bounds 0 to 1. xfg: 0.25. Global of the value 0x7555A0. The PLR gives no comment. **There is neither a key `AI Aggression` in the PLR, nor a string "AI Aggression" in the exe.** The only accessor that returns the address of this setting (`sub_4DF300`) is in the virtual table of an interface widget. It is very probably the slider `APP_Slider_GameOpt_AIDriverAggression` (displayed in %). The value is also copied into the multiplayer server description (`sub_53B750`) and written as `AIRealism=` (`sub_46F310`).

**Use and formula.**
1. **Aggression** (`sub_428B90`, at the reading of the talent). The driver's `Aggression` talent is `Aggression`/100 plus a small random amount, bounded to [0, 1] then × 0.95, or 1 without a talent file. It is then multiplied:

   aggr ← max(0.01, aggr × (AI Realism + 1) / 2)

2. **Giving way under pressure** (`sub_429D50`). The factor `slowwhenpushed` of the AIW multiplies the lateral offsets taken because of the neighbouring cars. It becomes **slowwhenpushed × (1 − AI Realism)** in one precise case: the car is in an overtaking manoeuvre engaged on one side (state ±1), and its lateral cumulated progress has exceeded 0.25 on that side. Otherwise it is slowwhenpushed alone.

**Effect.**
- 0 → aggression × 0.5, gives way normally;
- 0.25 (xfg) → × 0.625;
- 0.5 (default) → × 0.75;
- 1 → × 1, and no longer gives way at all during an engaged overtaking.

**State in the port** (12 November 2026; Corrected on 22 November 2026: today `scale_aggression` in `ai.c` reads `AI Realism`, default 0.5, the scale (R + 1)/2 floored at 0.01, the slider writes the key from 0 to 1, and the giving way takes × (1 − Realism); what follows is the error of that day). Error. `scale_aggression()` (`ai.c` ~804) reads `settings_value("AI Aggression", 0)`, a key that does not exist in the PLR. The slider of `settings.c` (line 100) registers it as **0 to 100**, default 50. With no slider touched, the scale is 0.5 instead of 0.625 for xfg and 0.75 by default. Slider touched, the scale becomes (50 + 1)/2 = 25.5. The part `slowwhenpushed × (1 − Realism)` is missing.

**Expected correction.**
- Read `AI Realism` (0 to 1, default 0.5).
- Connect the slider to this key, displaying ×100.
- Apply (1 − Realism) during an engaged overtaking.

**Priority.** High: error of key and of unit, direct effect on all the behaviours that read the aggression.

---

## Advised order of implementation

1. **AI Realism**: key, unit, slider, then the rule slowwhenpushed × (1 − Realism). Very little code to correct a visible error.
2. **AISlipReaction**: front predictor, cap `cap` and its recovery. Correct at the same time the axle of the squared factor (front, not rear), keep the F⁴ doubling and the 5-step blocking below 50 N.
3. **AI Power Calibration**: full-throttle torque × S^0.45, gears only if bit 2, consumption × S^0.25 if bit 4.
4. **AIWear + AIPitThreshold**: W per wheel, WearGrip curve, factor 0.07 to 1 according to Σg, TireMult and AITireWear, AI grip multiplier, pit rules 0.85 per wheel and 0.815 on average. The port has no wear yet; it could then serve the player with WearRate.
5. **AITorqueStab**: weighting of the torques in `phys_step_ai`, with the transformation of the roll.
6. **AIDownforceZArm/Bias**: transfer k_aero in `phys_pace`. If the port reproduces the tables one day, add at the same time the 0.2/0.8 axle blend.
7. **AITableParams / AI Max Load / AI Min Radius**: only if the port reproduces the tables (axes, reading rule with a half-step bias, reference mode for the waypoint profile).
8. AICornerReductionBase and AISens: do nothing (dead keys in rFactor 1.255).

## Uncertainties

- **Offset of 4 bytes between controller and physics.** Deduced from the call `sub_5A0750(controller + 4)` and from the consistency of the fields: pit thresholds on WG, load < 50 N, front/rear wheels. The whole front/rear attribution of AISlipReaction and of the squared factor depends on it; the confidence is good.
- **Meaning of R_p.** The code divides by R_p (V/R_p): a larger value makes the predictor less sensitive, while the HDV comment says the opposite. The formula above is the code's.
- **Double application.** The passage to F⁴ when thr·F² ≤ cap is confirmed by the assembly (0x4274BA–0x4274FB). The double reduction in the "loss predicted" branch is read in the decompilation, without checking instruction by instruction.
- **Call frequency of `sub_426D90`.** Once per update of the AI controller, not measured. The constants (0.02 per step, 5 steps of blocking) depend on this rate.
- **g and u** (physics +0x2994 and +0x2998 per wheel) are identified in the force of the AI tyre (`sub_592B30`). Their equivalence with the port's `grip_used` is probable, not proven.
- **Probable identifications**:
  - ~~h_cg = +0x3CC0 (height of the CG)~~ (settled on 22 November 2026, its composition above) and h_D (drag height);
  - exact composition of ρ (springs and anti-roll bars) in the tables;
  - Θ_i (AI warming-up, linked to the double without a key of default 6.6e−6 of the TBC block);
  - M_sol (float of the ground material);
  - TireMult ↔ `Tire Wear Multiplier` of the PLR.
- **Sign of Z_eff.** It follows rFactor's z axis to the rear (positive = centre of pressure behind the CG). The sign of the transfer k_aero is the code's; the physical interpretation (load towards the rear for Z > 0) was not measured in the game.
- **Slider ↔ AI Realism.** Probable link, without direct proof. The effect on the aggression of the value 0x7555A0 is, on the other hand, certain.
- **Dead keys.** AICornerReductionBase and AISens are missing from rFactor.exe 1.255 (2007). A plugin or another version could read them; no installed plugin was examined.


**Addition of 16 November 2026** (`spec_ia_suspension.md` §5): composition of ρ in the tables (`sub_598D90`): per axle, track × (bar + stiffnesses of the two wheels) × share of the axle's weight (`CGRear`). The uncertainty "exact composition of ρ" is resolved.
