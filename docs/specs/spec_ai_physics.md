# Clean-room specification — Physics specific to the AI cars (rFactor 1)

Source: `rFactor.exe` 1.255, private copy of the IDA database (decompilation read for the behaviour only). The `sub_XXXXXX` and the offsets are **landmarks**, not things to reproduce.
Related notes: `spec_hdvkeys.md` (AIWear, AISlipReaction, AIDownforceZArm/Bias, AITorqueStab, performance tables, AI Power Calibration), `spec_garage.md` (launch and clutch of the AI, §3.7).

**Summary.** An AI car does **not** drive with the player's physics. It has its own physics object, much simpler, initialised from the same HDV, TBC and setting files (`sub_5A71A0` → `sub_5A1630`, wheels `sub_5A0870`), and integrated by `sub_5A1290`. It does not use the player's tyre curves, has no suspension geometry, no slipping clutch while driving, no steering filter nor driving aids.

---

## 0. Vocabulary

- **AI tick**: exactly 1/40 s. The controller (pedals, steering) is evaluated once per tick; the AI physics does N passes in this tick.
- **Wheel**: four identical blocks (0 FL, 1 FR, 2 RL, 3 RR).
- **Frame**: contact speeds expressed in the body's frame; x lateral, z longitudinal (nose towards −z).
- Notation: `v_c` speed of the contact point, `v_x` its longitudinal component in the wheel's axis, `v_y` its lateral component, `ω` rotation speed of the wheel, `r` effective radius, `Fz` load.

---

## 1. Inputs

| Key | File | Default | AI role |
|---|---|---|---|
| `AIMinPassesPerTick` | HDV | — (AE86: 3) | N, bounded to [1; 64] |
| `AIRotationThreshold` | HDV | (AE86: 0.50 rad/s) | one more pass beyond |
| `AIEvenSuspension` | HDV | — (AE86: 1.0) | brings each spring closer to the mean of the four; same for the bars |
| `AISpringRate` | HDV | — (AE86: 0.9) | multiplies the AI spring (spring and tyre in series) and the bars |
| `AIDamperSlow`, `AIDamperFast` | HDV | — (AE86: 0.8; 0.6) | **their sum** multiplies all the damper slopes |
| `AIDownforceZArm/Bias`, `AITorqueStab` | HDV | 0.225; 1.0; (1,1,1) | see `spec_hdvkeys.md` |
| `SteerLockRange` | HDV | — (AE86: (11, 1, 23)) | **maximum of the range**, in degrees × π/180: it is the AI's steering lock, whatever `SteerLockSetting` is |
| `FrontToeInSetting`/`RearToeInSetting` (through the setting) | setting | — | static toe, half per wheel |
| `DryLatLong`, `WetLatLong` | TBC | — | base AI grip = lat/long mean |
| `AIGripMult` | TBC | 1 | multiplies this base grip (AE86: 1.3 at the front) |
| `LatPeak`, `LongPeak` | TBC | — | **mean** of the two, for the AI peak |
| `AIPeakSlip` | TBC | 0.0625 | AI's own peak |
| `AITireModel` | TBC | −1 | blend AI peak ↔ player peak; if < 0, PLR `AI Tire Model` (default 0.4, ISI comment: "0.0 = use AI peak slip, 1.0 = use player's dynamic slip") |
| `LoadSensLat`, `LoadSensLong` | TBC | — | **mean** of the two, for the load sensitivity |
| `SpeedEffects` | TBC | — | [0]: drop of grip with speed; [1]: speed → load equivalence for the peak |
| `RollingResistance`, `Radius`, `RadiusRPM`, vertical stiffness | TBC | — | resistance, radius, deflection |
| `WearGrip1/2`, `AIWear` | TBC | — | AI wear (`spec_hdvkeys.md`) |
| `Temperatures` and the neighbouring double | TBC | — | AI warming up Θ |
| `RPMTorque`, `IdleRPMLogic`, `LaunchRPMLogic`, gear ratios, inertias | engine/gearbox HDV | — | engine (same table as the player) |
| brakes (torque, drag), bias | HDV + setting | — | AI brakes per axle |
| `Preload`, `Power`, `Coast` | setting | — | locking of the AI differential |
| `AIDryGrip`, `AIWetGrip`, `AITireWear` | GDB | 1 | AI grip according to the wetness |

**Not used by the AI**: the curves `LatCurve`, `TractiveCurve` and `BrakingCurve`, `CamberLatLong`, `PneumaticTrail` (except indirectly, see §2.4), `GripTempPress`, `OptimumPressure`, `Heating`/`Transfer`, the suspension geometry (arms, camber, caster, roll centres), `MinSpeed`, the steering's sensitivity to speed, the aids (ABS, traction control, steering aid).

---

## 2. Behaviour

### 2.1 Clock and sub-steps

- The AI physics advances by **fixed ticks of 1/40 s**.
- In a tick: N passes of duration h = 1/(40·N), N = `AIMinPassesPerTick`. If the body's angular velocity exceeds `AIRotationThreshold` at the start of the tick, N + 1 passes of h = 1/(40·(N + 1)). With the AE86, that gives h = 1/120 s, or 1/160 s when rotating.
- Order of a pass: progress of a gear change, gravity and aero, transmission and brake torques, suspensions and tyres, integration (body, wheels, engine).
- **Sleep**: the computation is skipped only if the engine is stopped, the brake at 1 and speed, rotation, acceleration and weighted torque are all almost zero (squared thresholds: 2.5·10⁻⁷, 4·10⁻⁸, 2.5·10⁻⁵, 4·10⁻⁶).

### 2.2 Steering

- Angle of each front wheel = **L × c + p_i**, where L is the AI steering lock (maximum of `SteerLockRange`, in radians), c the controller's command bounded to [−1; 1] and p_i the wheel's static toe. The rear wheels keep only their toe.
- The command is applied **as it is at every pass**: no steering rate, no filter, no sensitivity to speed, no Ackermann (both front wheels receive the same L·c), no effect of caster or of kingpin inclination.
- The controller computes c with the **same L**: c = wanted angle / L ("arc tangent" branch: / (0.98·L)). So the car steers exactly the wanted angle from the next tick.
- The controller's steering output is not smoothed. The throttle is smoothed (3, 2, 1)/6 and the brake never goes below the tick's demand.

### 2.3 Suspension (per wheel, single contact point)

- **Contact**: point under the wheel centre, ground height read under this point; compression x = radius − height above the ground (x < 0: wheel in the air, load 0).
- **AI spring**: k_s′ = k_s + (k̄ − k_s)·`AIEvenSuspension` (k̄ mean of the four springs of the setting), then **in series with the tyre's vertical stiffness** k_t (§34: at the setup's pressure brought to the optimum temperature): k = `AISpringRate` × k_s′·k_t / (k_s′ + k_t).
- **Damper**: with two slopes in bump as in rebound (slow below the threshold, fast beyond, continuous junction). Each slope is that of the setting × (`AIDamperSlow` + `AIDamperFast`). The speed used is the mean of the normal speed of the contact and of the compression speed (difference of x over the pass).
- **Load**: Fz = k·x − damping, floor 0.
- **Anti-roll bars**: front bar and rear bar of the setting × `AISpringRate` × 0.5, brought closer to their mean by `AIEvenSuspension`. The transfer is (x_g − x_d)·k_bar, it is taken from one wheel and added to the other, capped so as to make no load negative. *Clarified on 23 November 2026 (§36.1)*: the setting's bar is the value of the player's law (`sub_5AA2F0` front, `sub_5AA350` rear), with no division by the track, for a bar by diameter as for one by spring.
- **Compensation if `AISpringRate` ≠ 1**: a share (1 − `AISpringRate`) of the vertical force and of the pitch and roll moments of the body is spread directly onto the wheels (coefficients ±0.25 / distance of the wheel to the centre, computed at the initialisation). It fades out over the last 5 centimetres of extension of a wheel in the air (factor (x + 0.05)·20). See Uncertainty 4.
- **Bump stops and undertray**: check of the ground clearance at the front and the rear (sliding mean over 4 samples), transfer of load if it is exceeded, sparks beyond 25 m²/s² of speed. No bump stop spring per wheel.
- **No geometry**: no dynamic camber, no roll centre. All the tyre's forces apply **at the contact point**.

### 2.4 AI tyre (`sub_592B30`, once per wheel and per pass)

**a) Force available**

  Fmax = μ(min(Fz ; F_sat)) · Fz · G · m_sol · SE / (|v_caisse| + SE)

- μ: load sensitivity **cubic**, built on the mean of `LoadSensLat` and `LoadSensLong` = (a, b, F_sat): μ(0) = 1, μ′(0) = −|a|, μ(F_sat) = clamp(b; 0; 1), μ′(F_sat) = 0. Beyond F_sat, μ(F_sat).
- G: AI grip of the wheel (§2.5), which contains `AIGripMult` × mean(`DryLatLong`).
- m_sol: grip factor of the material under the wheel (1 without a material).
- SE: mean of the `SpeedEffects[0]` of the four tyres (10⁹ if one of them is 0). AE86: 1650, so × 0.986 at 24 m/s.
- **A single Fmax for all the directions**: circle, not a lat/long ellipse.

**b) AI slip peak**

  p(L) = P0 + (P1 − P0)·min(L / P2 ; 1), with L = Fz + |v|·`SpeedEffects[1]`.

- P2 = mean of the third values of `LatPeak` and `LongPeak`.
- Pj = `AIPeakSlip` + m·(mean(LatPeak[j], LongPeak[j]) − `AIPeakSlip`), for j = 0 and 1, where m = `AITireModel` (or PLR `AI Tire Model` = 0.4).
- The **same peak** serves laterally and longitudinally.
- AE86 front: P0 ≈ 0.122, P1 ≈ 0.139, P2 ≈ 13,780 N. Player peak: lateral 0.165–0.195, longitudinal 0.104–0.123.

**c) Slip and demand**

- Slip speed: s_x = v_x − ω·r (longitudinal), s_y = v_y (lateral).
- **Normalisation by max(|v_c|; 13 m/s)**: σ = (s_x; s_y) / (max(|v_c|; 13) · p). Below 13 m/s, a given slip angle therefore produces a demand reduced by a factor |v_c|/13 (× 0.38 at 5 m/s, × 0.77 at 10 m/s). At low speed the AI tyre is **soft**, which strongly damps the yaw when manoeuvring.
- Demand: D = −Fmax · σ (vector), u = |D| / Fmax = |σ|.

**d) Curve and saturation**

- If u ≤ 1: F = D × (u² − 3u + 3), that is |F| = Fmax·(1 − (1 − u)³). Initial slope 3·Fmax per unit of σ, peak **with zero slope** at u = 1.
- If u > 1: F = D / u. The force stays **equal to Fmax** in the direction of the demand, **without a drop after the peak**. The lat/long share follows the slip vector: a wheel that spins (σ_x ≫ σ_y) keeps Fmax longitudinally and loses its lateral share.
- Indicators exported: g = min(1; 1/u) (grip fraction) and u. They are the ones that AISlipReaction, the gearbox, the slide counter, etc. read.
- **Coupling**: longitudinal term added = F_y · (v_y / max(|v_c|; 13)) · (1 − p_player(L)/p), where p_player is the peak without the AI blend (mean LatPeak/LongPeak). It is zero if `AITireModel` = 1. Sign and physical meaning: Uncertainty 5.
- The factor 13 is fixed. ~~The curve (1 − (1 − u)³) is fixed. The code does compute a slope from the player's curves, but with constants that always give 3.~~ **Corrected on 23 November 2026 (§36.2)**: the curve is |F| = Fmax·(S·u + (3 − 2S)·u² + (S − 2)·u³), S the initial slope drawn from the wheel's three slip curves, at most 3; it is 3 for the BMW F1 2007's tyres, 1.99 for the Hammer's.

**e) Wheel stopped (static grip)**

If ω = 0 and the contact point has moved less than 7.5 cm since its anchor, the tyre acts as an anchoring spring-damper (40,000 N/m, 3,000 N·s/m, in the plane). It holds as long as this force stays below Fmax; beyond, return to the normal model and new anchor.

**f) Rotation of the wheel**

- Net torque = engine or differential torque − r·F_x − (brake + rolling resistance), the latter always opposed to ω.
- **Anti-overshoot**: if a pass would make the slip speed s_x change sign, F_x is reduced so that s_x falls just to 0. The brake cannot reverse ω: ω stops at 0, and starts again only if the engine torque exceeds the brake.
- **Brakes released at saturation**: when u > 1, the brake and rolling torque of the wheel is multiplied by **0.25 + 0.75·g**. It is a built-in anti-lock, not an aid.
- Rolling resistance: `RollingResistance` / vertical stiffness × Fz.
- Effective radius r ← r + 0.25·(r₀ + |ω|·`RadiusRPM` − 0.5·Fz/k_t − r) per tick.
- Wheel inertia: that of the TBC, plus for the driven wheels the reflected engine inertia (§2.6).

### 2.5 Grip G of a wheel (`sub_59E800`, at the one-second update)

Corrected on 22 November 2026: this heading said "at every tick"; `sub_59E800` is the AI's one-second update (§24, §27), called every second with a step of 1 s (`spec_tick.md` §4.10).

Formula of `spec_hdvkeys.md` (AIWear):

  G = [Θ₀ + (1 − Θ₀)·Θ] · (D + (H − D)·w) · WG · S · (AIDryGrip + (AIWetGrip − AIDryGrip)·w)

- D = `AIGripMult` × mean(`DryLatLong`); H = the same with `WetLatLong`; w = wetness of the track.
- WG = wear curve; S = AI strength.
- Θ = warming up: rises towards 1 from Θ₀ = 1 − ½·[(T_opt − T_dép)·k/(T_opt + 273.16)]² (corrected on 21 November 2026: the denominator is T_opt + 273.16, `sub_5A0870`, as `spec_ia_pneus.md` §3 has it; the TBC's reader stores `Temperatures` optimum first, §34).
- The performance tables are rebuilt every ~5.5 s.
- No pressure, no temperature per band, no camber.

### 2.6 Transmission

- **In gear, the engine is rigidly tied to the wheels**: revs = |gear ratio| × mean speed of the driven wheels, bounded to the idle and the limiter. There is no clutch slip while driving. Only the launch in 1st slips (`spec_garage.md` §3.7).
- **Torque**: table `RPMTorque` of the engine, throttle, (closed torque + difference × throttle); at full throttle × S^0.45 if AI Power Calibration bit 1. Torque at the wheels = torque × gear ratio × clutch fraction (1 outside the launch). *Clarified on 23 November 2026 (§36.3)*: the free engine (neutral, a change running) also turns on its torque × the clutch fraction, which is 0 during the change into first of a launch; the engine's inertia carried by the driven wheels holds in any gear engaged, the launch's included.
- **Inertia**: the reflected engine inertia (engine + clutch), ratio² × I_m, is added to the driven wheels: half each with 2 driven wheels, a quarter each with 4 driven wheels.
- **Differential** (2 driven wheels): each wheel receives half of the torque, ± a locking torque. This locking is the torque that would equalise the two wheels in one pass (effective inertia / h × speed difference), capped by a limit specific to the gear, computed at the initialisation from `Preload`, `Power` (× torque × ratio × 0.375) and `Coast`. With 4 driven wheels: fixed front/rear split, without locking.
- **Gear change**: during the shift time the torque is cut and the physical throttle becomes a revs regulator towards the revs of the new gear (or of the launch). The logic of the choice of gear is in `spec_garage.md` §3.7.

### 2.7 Brakes

- Torque per wheel = T_max,axle × share × brake + drag, where T_max,axle = mean of the two wheels of the HDV, share = (1 − rear bias) at the front and rear bias at the rear.
- No pressure, no disc temperature, no ABS. Release at saturation: §2.4 f.
- A random failure can divide the torque of an axle by 32.

### 2.8 Body

- Gravity, drag and downforce (C_D, C_L of the setting). Thrust arm according to `AIDownforceZArm/Bias` (`spec_hdvkeys.md`).
- Tyre forces at the contact point.
- Explicit Euler integration: position then velocity.
- Rotation: ω += h·S_a·τ_a/I_a (`AITorqueStab`), then reorthonormalisation.

### 2.9 What is identical to the player

Same data source: mass, inertias, centre of gravity, springs, dampers and bars of the setting (before the AI factors), toe, gear ratios and final drive (÷ S^0.27 if bit 2), engine torque table, consumption (× AI factors), C_D/C_L, tyre radii and stiffnesses, grip `DryLatLong`/`WetLatLong`, load sensitivity, peaks, `SpeedEffects`, wear.

**All the rest is a separate model**: tyre, suspension, clutch, differential, steering and integration.

---

## 3. Comparison with the port

| Subject | rFactor (AI) | Port | Difference |
|---|---|---|---|
| Model | dedicated AI physics | `phys_step_ai` (physics.c l. 3201) calls the **player's** `integrate()` (l. 3067) | Structural |
| **Steering** | angle = L·c, immediate at every pass | l. 3111: `c->steer += (target − steer)·min(1 ; 10·dt)`: **first-order lag, τ ≈ 0.1 s**, also for the AI. At 24 m/s, the wheel reaches the wanted angle ~2.4 m farther | **Probable cause of the heading overshoot** on the way out of the box. For the AI (`direct_steer`), set `steer = in->steer·lock` without a filter |
| Steering lock | maximum of `SteerLockRange` | ai.c l. 819–822 and physics.c l. 1138: `CONTROLS.SteerLock` of the setting | Identical for the AE86 (33°); to be corrected for the cars whose setting is not at the maximum |
| Steering geometry | same angle on both wheels, toe only | camber due to the caster and the kingpin, camber thrust 0.84, toe (l. 2364–2382) | To be neutralised for the AI |
| Sub-steps | 1/40 s in N (or N + 1) passes: h = 1/120 s for the AE86 | `spin_passes` (ai.c l. 2067): N passes **per frame**; h = dt/3 ≈ 1/90 s at 30 fps, whereas the player takes 10 sub-steps (`SUBSTEPS`) | The player's tyre, stiff, is integrated with a step 3 times larger than for the player |
| Normalisation of the slip | max(\|v\|; **13 m/s**) | l. 2400–2404: max(\|v\|; `MinSpeed`), that is **3 m/s** for the AE86 | The port is 4 times stiffer in yaw at low speed |
| Curve | 1 − (1 − u)³, **flat after the peak** | `curve_at` (l. 1838): the player's curves `LatCurve`/`Tractive`/`Braking`, **with a drop** (`DropoffFunction`) | **Probable cause of the spin at 24 m/s**: once the peak is passed, the rear loses force instead of keeping it |
| Grip circle | one Fmax, demand = slip vector normalised by a single peak | lat/long slips normalised by two peaks, separate μ (l. 2414–2436) | — |
| Peak | `AIPeakSlip` ↔ mean LatPeak/LongPeak, weight `AITireModel`; same peak in lat and long | the player's peaks; the blend `AITireModel` exists only in `phys_pace` (l. 3519) | — |
| Grip | `AIGripMult` × mean(DryLat, DryLong) × μ × G | the player's grip; `AIGripMult` only in `phys_pace` (l. 3495) | For the AE86 front, the PC's AI has 1.3 × the mean of the player's grips |
| Load sensitivity | cubic: μ(0) = 1, μ′(0) = −\|a\|, μ(F) = b, μ′(F) = 0 | `load_sensitivity` (l. 1871): quadratic, without zero slope at F | To be checked for the player's tyre too (Uncertainty 6) |
| Camber, pressure, temperature per band | absent | `camber_effect` (l. 1879), `tyre_condition` (l. 1910) | To be neutralised for the AI |
| Brakes | released by (0.25 + 0.75·g) at saturation; no ABS | l. 2235–2240: **the AI inherits the player's aids** (`Antilock Brakes`, `Throttle Control` read in `settings`) | Remove the player's aids for the AI; add the release |
| Clutch | engine tied to the wheels in gear; slip only at the launch | l. 2166–2176: automatic clutch of the player with a locking torque | See `spec_garage.md` (launch already ported) |
| Reflected inertia | ratio²·I_m added to the driven wheels | separate engine inertia, tied by the clutch | Close once the clutch is locked |
| Differential | locking "equalise in one pass", capped per gear | the player's differential | Small difference |
| Springs | k_s′ (averaged) **in series with k_t**, × `AISpringRate` | `apply_ai_rates` (l. 3163): averaged spring × `AISpringRate`, then in series with the tyre in `step` (l. 2297) | Conforms |
| Dampers | each slope × (Slow + Fast) | same (ai.c l. 852) | Conforms; the HDV comment says that `AIEvenSuspension` also averages the dampers, which the port does not do (not checked in the code) |
| Anti-roll bars | × `AISpringRate` × 0.5, averaged | not modified | Missing |
| Compensation (1 − `AISpringRate`) | yes | no | Missing |
| `AITorqueStab`, `AIDownforceZArm/Bias` | yes | no (`spec_hdvkeys.md`) | Missing |
| Lateral point of application | contact | roll centre (l. 2445 and following) | The port rolls less on the AI |
| Controller | c = angle / L | ai.c l. 2044 (÷ 0.98·L) and l. 2053 (÷ L) | Conforms |

**Reading of the two symptoms**
1. *Heading that overshoots the lane's direction at the turn on the way out of the box*: the steering arrives ~0.1 s late (l. 3111). On top of that come a tyre 4 times stiffer in yaw below 13 m/s and the camber due to the caster. The PC steers instantly with a tyre soft at low speed.
2. *Spin at about 24 m/s*: the player's curve drops after the peak, whereas that of the PC's AI stays flat at Fmax. The AI also inherits the player's aids and an integration step 3 times larger than the player's for this tyre. AISlipReaction and the oversteer were tuned by ISI for a tyre that does not let go.

---

## 4. Order of implementation

1. **Immediate AI steering**: in `direct_steer`, angle = `in->steer` × L, without the filter of l. 3111; L = maximum of `SteerLockRange` (and the same L in ai.c). Neutralise caster, kingpin and camber thrust for the AI.
2. **Time step**: fixed AI tick of 1/40 s with N (or N + 1) passes, or at the least h ≤ 1/120 s. Failing that, `SUBSTEPS` like the player as long as the player's tyre is used.
3. **Cut the player's aids for the AI** (ABS and traction control) and add the brake release 0.25 + 0.75·g.
4. **AI tyre** (separate function called for the AI car in `step`): Fmax (cubic μ, `AIGripMult`, SE, G, ground); blended peak; σ normalised by max(|v|; 13); curve 1 − (1 − u)³ flat beyond; circle; coupling; static anchoring; anti-overshoot. *It is the root fix of the spins.*
5. **Transmission rigidly in gear** and reflected inertia; AI differential.
6. **Suspension**: bars × `AISpringRate` × 0.5 averaged, compensation (1 − `AISpringRate`), forces at the contact, no camber.
7. `AITorqueStab`, `AIDownforceZArm/Bias` (`spec_hdvkeys.md`).

Minimal path if a separate AI solver is too heavy: steps 1, 2, 3, then, in the player's tyre and for the AI only, a curve without a drop after the peak, `MinSpeed` raised to 13 m/s and `AIGripMult` applied.

---

## 5. Uncertainties

1. **TBC keys → fields**: `AIGripMult`, `AIPeakSlip`, `AITireModel`, `SpeedEffects[1]`, the temperature and the vertical stiffness are tied by the order of reading and the use, not one by one. The lat/long mean of the grip, of the peak and of the sensitivity is read directly.
2. **Fixed curve**: the slope 3 comes from a computation with constants (result always 3). A version that would draw it from the player's curves would give another shape; not observed here.
3. **Dampers**: the HDV comment speaks of a "simple AI damper" (slow and fast contributions). The code multiplies each slope by the sum Slow + Fast. The port does the same.
4. **Compensation (1 − AISpringRate)**: coefficients and application read, interpretation (preserving the total stiffness by a direct transfer) probable, not measured.
5. ~~**Longitudinal coupling term**~~ (§2.4 d): resolved on 16 November 2026 (evening), §12: on the body only, it pushes forwards when the player's peak exceeds that of the AI.
6. **Cubic load sensitivity**: built by the tyre manager (`tire_manager.cpp`). It is probable that the player's tyre uses the same construction, which the port replaces by a quadratic; to be checked outside the AI.
7. **Limits of the differential per gear**: exact composition (Preload, Power, Coast, factor 2.5 on a setting term) read approximately.
8. **Brakes**: exact HDV keys of the torque and the drag not named; the brake pressure of the setting seems absent from the AI computation.
9. **Ground material** m_sol: field read on the polygon under the wheel (first grip float of the material); assumed equal to the dry grip of the TDF.
10. **Θ**: rate of rise proportional to a product of wheel fields not all identified.
11. **Frequency**: everything above assumes the AI tick of 1/40 s; the controller (bands 2·dt, 0.025) depends on it too.


**Complement of 16 November 2026** (`spec_ia_suspension.md`): §2.3: spring = (`Spring` + `SpringRubber`) × `SpringMult` + ½ third spring, dampers × `DamperMult` + ½ third damper, **without a motion ratio**; "bump stops and undertray" = one bump stop per axle, no undertray force; load without a floor. §2.4 f: the AI's wheel inertia is **2 ×** `SpinInertiaAI` (or `SpinInertia`), plus the engine's share. §2.7: `BrakeTorqueAI` only if both wheels of the axle have a positive one. §2.8: lateral, vertical and longitudinal drags with distinct coefficients, the longitudinal one varying with the ride heights (not ported).

---

## 6. Settings of the AIs (complement of 16 November 2026, evening)

Copy `p2_6` (outputs `r1.txt` to `r26.txt`). Landmarks: `sub_5BC880` (choice of a car's setting file, called at the loading of the cars of each session by `sub_461680`, `sub_480B90` and the garage pages), `sub_5B91C0` (file of an AI), `sub_5BBAD0` (fixed setups), `sub_476440` (search for a file), `sub_5B8C90` (name of the settings folder), `sub_5B9110` (kind of session).

**The player** (`sub_47FC20` true: car of the local player) goes through the garage. **Another car**:
1. with `Fixed Setups` (PLR, `byte_755A44`) and, if the car is driven by the AI (+8116 = 1), `Fixed AI Setups` (`byte_755B58`): the fixed setup of `sub_5BBAD0` (entries of `FavoriteAndFixedSetups.gal`: settings folder of the circuit, class of the vehicle or empty, kind of session, path; the entry of the right kind of session is preferred; a file that does not open is removed from the list). Without an entry: no file, the HDV's setting. No fallback to stage 2.
2. otherwise `sub_5B91C0`:
   - base name N = `SettingsFolder` of the GDB (without this field, the name of the circuit);
   - kind of session: `sub_5B9110` returns "qualifying" for the sessions 3, 4 and 5 (practice 3, practice 4, qualifying), "race" for the others (private test, practice 1 and 2, warm-up, race);
   - file N + `.qual.svm` (qualifying) or N + `.race.svm` (race), searched by `sub_476440` in the folder of the `.veh` then in each parent folder, as long as the folder is not shorter than `VehiclesDir` (same walk as the files named by the `.veh`);
   - otherwise N + `.svm`, same search;
   - otherwise the GDB of the circuit: the value of `SettingsCopy` (the first), replaced by that of `SettingsAI` if it exists, replaced in qualifying by that of `SettingsAIQual` if it exists; the path is `UserData\` + this value, **returned without checking that the file exists**;
   - without a GDB: no file.
3. The name retained is read like the player's file ("setting" read on the HDV's default setting); a missing file leaves the HDV's setting (medium certainty: the reader was not followed to the end, but no other setting is available at that moment).

**Consequences** (high certainty):
- an AI **never** takes the player's garage setting, even with the same HDV (except fixed setups);
- installation: no circuit has a `.qual.svm` or a `.race.svm`; the `.svm` of a car folder are `FormulaIS/Season_2006/Orchard Lake Oval.svm` and `Toban Long.svm`, `rTrainer/Orchard Lake Oval.svm`, `Rayzor/Lienz_RHC.svm`, `Rhez/2006Rhez/Lienz_RHC.svm`, `Venom/Lienz_RHC.svm`; all the GDBs have `SettingsAI`, but none of the files named (`Brianza_JR.svm`, `Orchard Lake.svm`…) is in `UserData`: elsewhere, the HDV's setting;
- the setting changes from one session to the other (qualifying / race) since the choice is redone at each loading of the cars.

Port (16 November 2026, evening): `ai.c` `ai_setup_file` (choice), `physics.c` `phys_def_load_setup` (one definition per HDV, upgrade levels and setting file), `garage.c` `garage_vehicle_setup` ("setting" read on the car being read) and `garage_fixed_setup` (the `.gal` read by the garage since the menus' work item: same choice as for the player, with the class of the AI's `.veh`). An AI of the player's vehicle has its own definition (before: copy of the player's car, with its setting).

## 7. Keys of the AIW read by the game (complement of 16 November 2026, evening)

Reader `sub_41CFE0` (method of the object `AIDatabase`, `unk_74B4A0`, initialised by `sub_41FE10`). Defaults set by `sub_41FE10` and the constructor `sub_41A740` before the reading.

| Key | Field | Default | Effect |
|---|---|---|---|
| `OutsideAdjustment` | +0x44 | −0.5 | **none** |
| `InsideAdjustment` | +0x48 | −1.0 | **none** |
| `SpeedOffset` | +0x68 | 0 | **none** |
| `RaceQualRatio` | +0x19C | 0.995 | **none** |
| `LeftHandedPits` | +0x1FC (byte) | 1 (set just before the reading) | side of the pit crew |
| `PitExtensionsStart` | +0x34 | 999,999 | see below |

**The first four have no reader** (high certainty): neither a direct reference to the addresses of the fields (`74B4E4`, `74B4E8`, `74B508`, `74B63C`), nor an access through `this` in the closure of the 48 functions called on the object (direct calls with `ecx = unk_74B4A0`, then any function that receives `this` or the object as an argument, followed recursively), nor in the pseudo-code of the whole exe filtered on the functions that also touch the number and the table of the waypoints. Only writes: defaults and reading. The 37 installed AIWs all write `OutsideAdjustment=-0.5`, `InsideAdjustment=-1.0`, `SpeedOffset=0`, no `RaceQualRatio`. The port has nothing to port.

**`LeftHandedPits`**: read by `sub_41BDD0`, which returns the key, except in a session (`byte_73476D`) when the player's car has a stall: then "on the left" = the lateral abscissa (+44) of the stall's point (`sub_41B840` / `sub_41B2B0`) ≤ 0, whatever the key. Two readers, both of the animated pit crew: `sub_5626D0` loads `LEFT\PITCREW.SCR` (on the left) or `NORMAL\PITCREW.SCR` (animation scripts of the crew, `PITCREWNORMAL%02d`); `sub_562CA0` posts at the player's arrival at his stall the event 0x13 (left) or 0x12 (right) to the thread `unk_74EF48`. The port has no animated crew (work item 4 of the inventory): nothing to port here; the rule is to be taken up with the crew.

**`PitExtensionsStart`** (Jacksonville500 only: 1249): the waypoints of index ≥ this value are "extensions" of the pit lane.
- At the end of the loading (`sub_41E420`): each point of a pit lane (path ≥ +0x7C of the object) looks for its reference point on its main path among the points of index **< `PitExtensionsStart`** only (`sub_41B170`, nearest in 3D), which gives its latitude (+44, projection on the `wp_perp` of the reference) and the link +412.
- `sub_592910`: a point is an extension if its index ≥ `PitExtensionsStart`; `sub_59D8E0` (replacement of a car in the lane, outside a race) then goes back to the first point of index < `PitExtensionsStart` (400 steps at most).
- Port: the port does not do this geometric attachment of the lane's points (it follows the third number of `WP_PTRS`, `track.c`), and does not have the replacement of `sub_59D8E0`; the key changes nothing of what the port computes. High certainty on the readers.

**`wp_cheat` / `wp_test_speed`**: read into the same float of the waypoint (+0x1C0), reset to 0 by `sub_431CC0` (reset of the point). **No read** of this float in the whole exe (the only `fld [reg+1C0h]` are in objects of the interface, the rendering and the physics preparation, no waypoint; `sub_41C1D0`, cited by the inventory, is the destructor of the point and frees other fields). No effect in a race as in learning (`Autocalibrate AI Mode` writes its own `.ini`). High certainty.

## 8. Speed compensation (complement of 16 November 2026, evening)

`Speed Compensation` (PLR, per mode: option object at +0x3B3C + 0x24 × mode of `unk_7525D8`, integer value at +0x14, 0 to 10) and `Speed Comp Dist` (+0x3C38, float at +0x14; ≤ 2 fraction of the lap, > 2 metres; 500 by default).

**No reader** (high certainty):
- no reference to the values (`756128` for the current mode, `756224` for the distance), neither as an address, nor as an immediate, nor in the bytes of the code;
- the only accesses by offset (`+0x3B3C`, `+0x3B50`, `+0x3C38`, `+0x3C4C`, `+0x3BE0` of the mode CHAMP) are the reading and writing of the PLR (`sub_4572F0`), the copy of a mode to CURNT (`sub_459140`), the destructor (`sub_459B20`), and the copy to and from the championship (`+0xB1C0`: `sub_458FD0`, `sub_458CE0`, `sub_46DB00`, `sub_46DFD0`, `sub_470D60`), which only copy the value;
- same method, control: `Opponents` (current mode `756248`) does have its readers (`sub_4711E0`, indexed in `sub_45C070`).
The speed compensation of rFactor 1.255 is an option without effect on the AI. The port keeps the value (menu, PLR, `.cch`) and does nothing with it: it is the game's rule.

## 9. Reference point of the safety car (complement of 16 November 2026, evening)

`sub_482FD0` (called by `sub_48A3B0`) compares the safety car's lap distance with X − 100 m. X is the float `flt_B1AF14`: **no write** in the exe (a single reference, the read; uninitialised area of the exe; its neighbours are statics of a HUD function). So X is 0: the timing line. Medium to high certainty (a write through a computed pointer cannot be excluded, none was found).

With X = 0: the car is "at the landmark" when its lap distance s exceeds L − 100 m (s − L > −100 after the game's folding, which brings any distance beyond −70 m back into the interval [−L, 0)); the window of the extra lap becomes s₀ > L − 100 − w, w = min(max(200; `AIRaceTimeMid` × V × 1.25); 0.6 L). The port took X = the entry of the pit lane ("point of the game not identified").

## 10. Nearest waypoint for a replacement (complement of 16 November 2026, evening)

`sub_41AEE0` without a starting point (call from `sub_42D560`, flag 1): walk over all the points in the order of the table, paths 0 and 1 (and 2 with two pit lanes or more):
- distance d = dx² + (4 dy)² + dz² to `wp_pos`; the nearest P is kept (strict inequality);
- as long as the best "exit" o* is positive, a point at d < (o* + 30)² computes its exit o (`sub_4322E0`) and becomes the candidate C if o ≤ o* (the last one on a tie);
- at the end: if the exit of P is negative (the position is on its road), P; otherwise C.

Exit of a position relative to a point (`sub_4322E0`, flag 1): latitude l = (pos − `wp_pos`) · `wp_perp`; lateral overflow e = l − `wp_width[1]` if l ≥ 0, otherwise −(l + `wp_width[0]`) (flag 0: `wp_dwidth[0..1]`); towards each neighbour (next and previous) of direction u and distance ℓ: a = (pos − `wp_pos`) · u − 0.51 ℓ; o = max(e, a_next, a_prev), or √(e² + max(a)²) if e and max(a) are both positive; o = max(o, |(pos − `wp_pos`) · `wp_normal`| − 3). A neighbour that coincides with the point returns 50. High certainty (read instruction by instruction).

## 11. Four-wheel drive (complement of 16 November 2026, evening)

`sub_5A1630`: share of each front wheel (+0x3CD8) = 0.5 × (1 − `RearSplit`), share of each rear wheel (+0x3CDC) = 0.5 × `RearSplit` (the value of the setting `RearSplitSetting`, base + step × notch); `sub_597890` gives each wheel its share of the transmission's torque (`WheelDrive` four wheels). With 50/50, the quarter per wheel. High certainty.

## 12. Sleep, engine off, longitudinal coupling (complement of 16 November 2026, evening)

**Sleep** (`sub_5A1290`, the call of 1/40 s). The whole call is skipped (no passes, no update of the effective radius, no damper rate; only the angle of the front wheels is recomputed) when **all** these conditions hold:
- engine revs (+0x3178) exactly 0;
- brake pedal (+0x293C) exactly 1;
- wake-up flag (+0x3CBB) at 0;
- speed of the body² < 2.5·10⁻⁷, rotation² < 4·10⁻⁸, linear acceleration² < 2.5·10⁻⁵, angular acceleration² (torque × inverse of the inertia × `AITorqueStab`) < 4·10⁻⁶ (the values of the last pass).

When the call runs, the flag is reset to 0. It is set to 1 by the reset of the object (`sub_59D490`), any placement (`sub_59C540`) and the position correction of the collision pass (`sub_594850`, two places). High certainty.

**AI engine stopped** (`sub_598880`, `sub_595500`): the revs are computed only if the engine has fuel and is running. Otherwise they come down by its closed torque to 0, if it was running, and stay at 0; no torque goes to the wheels. A placement restarts it at idle. The 5 s check of an AI that retires (`sub_42B5B0`) calls `sub_595500` **in a race**: revs 0 (for the player, ignition off). So an AI that retires in a race has its engine cut; stopped at the edge, brake at 1, it falls asleep. In gear and moving, the revs stay tied to the wheels and held at idle: the engine does not stall. High certainty.

**Longitudinal coupling** (`sub_592B30`, resolves uncertainty 5): with s_y the lateral slip speed (in the wheel's axis), F_y the lateral force after saturation, v_n = max(|v_c|; 13), p the AI's peak (blend `AITireModel`) and p_j the player's peak at the same load L (mean `LatPeak` / `LongPeak`, without blend), the body receives along the wheel, in addition to F_x:

  C = F_y · (s_y / v_n) · (1 − p_j / p).

- C is added to the longitudinal force **transmitted to the body** only: the rotation of the wheel is updated with F_x alone.
- Zero when the wheel is held by its anchor (wheel stopped) and with `AITireModel` = 1.
- F_y opposes s_y. ~~When the player's peak exceeds that of the AI (case of all the installed cars with the blend 0.4 of the PLR), C pushes the car forwards by a fraction of its lateral force: in a corner, the AI loses less speed than without this term.~~ **Corrected on 19 November 2026 (evening), §30**: the axis along the wheel points towards the rear of the car; with the player's peak above that of the AI, C is a **drag** of a share of the lateral force, and the AI loses more speed when sliding.
- High certainty on the formula and its point of application.

## 13. Third pass of the path (complement of 16 November 2026, evening)

`sub_432BC0`, called for each point at loading (`sub_41E420` → `sub_41BD90`) and in the third phase of the recomputation of the wet path (`sub_41B9D0`, 20 points per frame; phases: latitudes `sub_431F50`, geometry `sub_4327A0`, this pass). It writes four turning radii of the point i:
- **+0x108, radius of the racing line**: the line through the line point E of i, perpendicular to the direction of i (+0xF0: `wp_pos` of the next one less its own, unit, taken flat), crosses that of the next point j at P; radius = min(|P − E_i|; |P − E_j|). 999,999 if the two lines are parallel (|cross product| < 10⁻⁵), 0 if the point is its own next one. Nothing is written without a previous, without a next or without a next of the next.
- +0x134 and +0x13C: the same construction on the points of the lines 0 and 1 (`sub_432760`), with their own directions; no float reader found in the AI's code.
- +0x140: towards the reference point of a pit point (+412); read by `sub_4215B0`.

**Reader of +0x108**: the waypoint step of the controller (`sub_425CC0`): reference speed = `sub_59A3B0(radius, 1)` of the car (its table speed at this radius) × pace, 70 m/s at most; r = v / this speed serves the reachable range (`spec_steer.md` §3.1 point 3, §3.5). `spec_steer.md` read there "the speed of the profile": it is the cornering speed at the radius of the third pass, without the braking of the profile. High certainty on the construction; medium on the equivalence of `sub_59A3B0(R, 1)` with the port's flat table speed (`table_speed`).

Port (16 November 2026, evening): `ai.c` `line_radius` (in `geo_point`, therefore also for the wet path), `reach_range`. The radii of the lines 0 and 1 do not serve in the AI: not ported.

## 14. What remains of work item 3, with what the exe says about it (16 November 2026, evening)

**Adjustment of the lines of the AIW** (`sub_41E7A0`, called by `sub_41F0F0`).
- What the game does (read in `p2_6/r9.txt`):
  - for each pass requested by `Auto Line Smooth` (bit 1: dry line, +44; bit 2: second line, +48), the points of the main path that have a previous and a next (+440 = 0, +404 and +408 not zero) are sorted by increasing speed (insertion sort on the cornering speed of the point, `sub_59A3F0(radius +188, +192, +184, +204)` for the dry line, `+280, +296, +272, +204` for the other; `sub_41C290` recomputes the geometry of the point and of its neighbours before each reading);
  - then, from the slowest to the fastest, the latitude of the point is tried from l − 0.045 to l + 0.045 by steps of 0.01 (10 trials); each trial recomputes the point and its two neighbours, and is worth the smallest of the three speeds; the trial kept is the best, with strict improvement;
  - dry line: E = `wp_pos` + perp × l, and +48, +52 go back by the same displacement (the other lines stay in place); second line: +48 = l.
- What for: `sub_59A3F0` is the cornering speed of the car (its tables, the banking and the gravity), called on the physics object passed by `sub_41F0F0`. The displacements add up from one car model to the next.
- The port (`track.c` `refine_lines`) keeps its criterion: the smallest maximum curvature, in the order of the points, once only at the loading of the track.
- To port: the adjustment must come after the building of the vehicles' tables (`ai.c`, `ai_start`), once per model, with the port's cornering speed (`corner_v`, tables, banking, gravity). A function of `track.c` that moves the latitude of a point is also needed.
- Ported on 16 November 2026 (night), with the game's geometry of the points: §15.

**Aerodynamic preparation of the AI** (`sub_5A1630`, l. 1500 to 1790 of `p2_6/r45.txt`).
- Starting ride heights: 0.4 × the static front and rear heights (setting `RideHeight` + height of the points of the floor).
- Three iterations. In the last two: downforce load at 60 m/s (½ × 60² = 1,800), shared between front and rear according to the downforce arm. It gives the compression by the wheel rate (+0x2ACC, +0x2CB4, +0x2E9C…), hence new heights, bounded between the static height less the compression and twice the static height.
- At each iteration: front and rear wings (`sub_5A9AA0`), body (`sub_5AA390`), flat floor or diffuser (`sub_5AA4B0`) and radiator and brakes (`sub_5AB890`), evaluated at these heights. They give:
  - the three drags (+0x3314, +0x3318, +0x331C);
  - the total downforce (+0x3324) and its arm (+0x3328), brought closer to `AIDownforceZArm` by `AIDownforceBias`;
  - the centre of drag (+0x3320).
- Last iteration: base drag of the body = total drag − drag of the floor at the balance heights + drag of the floor at zero height (+0x32E4), with `BodyDragHeightAvg` (+0x32E8) and `BodyDragHeightDiff` (+0x32EC). When driving (`sub_593820`): coefficient = base + mean height × Avg + |difference| × Diff.
- The port evaluates the elements at the static heights and keeps a constant drag.
- Ported on 16 November 2026 (night): §16 (five elements, not four: the two fenders, the wings, the body, the diffuser).

**Fault of Orchard_Lake_Oval** (NSCRS06, race with a formation; tests `or0`, `or2`, `or3`: rfpc main and branch, the same cars spinning, ai1 and ai8).
- In the lane, at 22 m/s (`RacePitKPH` 80), the cars stay in 1st at 6,400 rpm. It is the game's rule: `sub_421E40`, whose `this` is the physics object − 4, upshifts only beyond the upshift revs (+0x3244 = limiter × `UpshiftAlgorithm`), with g > 0.8 at the two rear wheels.
- At the exit of the lane (event 5), the car goes onto the line of its file (line 7, imposed latitude 0), 5.2 m to the side. The steering goes to −0.53 rad at 22 m/s, then the throttle opens wide in 1st. A rear wheel spins: the revs reach the limiter and g < 0.8 blocks the upshift. The oversteer ends in a spin.
- Read again and conforming: gearbox (`sub_421E40`), downshift thresholds per gear (prep. l. 1302 to 1335), limits of the differential (l. 1341 to 1392), limiter of the AI (`sub_5A1290`).
- Established and ported on 16 November 2026 (night): §17 (line of the file on the points of the lane, bound of the aimed latitude in state 17, mark "in the pits").

**Fault of Lienz_GP (RallyCross)**: the gearbox law and the downshift thresholds are those of the game (above). The front / rear share of the torque of the 4 driven wheels now follows `RearSplit` (§11). The locking of the rear under braking has not been matched to a rule of the exe. Taken up on 16 November 2026 (night): §18.

## 15. Geometry of the corners and adjustment of the lines (complement of 16 November 2026, night)

Copy `p2_6` (outputs `a1.txt` to `a5.txt`: `sub_41F0F0`, `sub_41C290` and its disassembly, `sub_59A3F0`, `sub_59A800`, `sub_59A920`, `sub_41A620`, `sub_41A430`, `sub_41A470`, `sub_432510`, `sub_432760`, `sub_431F50`, `sub_5541B0`, `sub_428730`; `r9.txt` for `sub_41E7A0`). Resolves the remark of §14: "the port's cornering speed has not been compared with `sub_59A3F0` on the game's points". The port computed its own geometry (horizontal curvature of the line points, slope of the segment, normal and perpendicular of the AIW); the game draws it from the ground.

### 15.1 Geometry of a point (`sub_41C290`)

Called for one point (and then 1 or 2 lines) or for all (`sub_41C290(0, 0)`: 3 lines as long as the lap estimate of the AIW, +0x1B8 of the base, is ≤ 0, otherwise 1). High certainty (read instruction by instruction for the writes and the tests).
- **Reset** of the line E of the point: lateral curvature +0xB8 = 0, vertical +0xBC = 0, local gravity +0xC0..+0xC8 = (0; −9.81; 0), grip +0xCC = 1.
- **Neighbours**: a previous and a next are needed. Special case: a point of branch 1 (pits) whose next one is on branch 0 takes this next one as the middle (previous = itself, next = the next of the next); the values are written on the point itself.
- **Per line** (0: the point E; 1: the inner line; 2: the outer, `sub_432760` = E + perp × latitude from E, `sub_432510`): the three line points (previous, middle, next) are put on the ground by the game's search (`sub_554130`, from the point, 1 m upwards, the triangle of the last search of each point tried first and replaced by the result); the middle also gives the ground normal n (`sub_5541B0`) and its material. A search without ground leaves the line as it was.
- **Corrected normal**: chord c = previous − next. Two probes A and B at 0.71 m from the middle, at ±45° from the chord (A = middle − (c_x − c_z; 0; c_x + c_z)·0.5/|c|, B = middle + (−(c_x + c_z); 0; c_x − c_z)·0.5/|c|), at the ground height of the middle, trying the middle's triangle (without replacing it). If both find ground and one of their normals makes a dot product < 0.99 with n, n becomes the normalised sum of the two most "upright" (largest y component) among: normal at A, normal at B, normal of the plane (A − middle) × (B − middle). Otherwise n stays.
- **Frame**: L = n × c normalised (across; it is the port's −perp), F = L × n (along the line, towards the rear). |c| = 0 or |L| = 0: nothing is written.
- **Grip** +0xCC = field +16 of the ground material under the middle (0.65 × `Dry` + 0.35); a single field for the three lines: the last line computed wins (under the outer one when all three are done).
- **Curvatures**: circle through the origin and the two neighbours expressed in the frame (`sub_41A620`: 0 if the second coordinate of the previous is zero or equal to that of the next, if the points are aligned; 1/R otherwise). Lateral: coordinates (L·d, F·d), sign − if the sum of the L·d of the neighbours is < 0. Vertical: (n·d, F·d), sign − if the sum of the n·d is > 0 (a crest is > 0).
- **Local gravity**: (L·g, n·g, F·g) with g = (0; −9.81; 0).
- Written: line E (+0xB8, +0xBC, +0xC0..C8), inner (+0x110, +0x118, +0x128..130), outer (+0x10C, +0x114, +0x11C..124).

**When**: at the loading of the AIW (`sub_41E420`, on E blended with the wetness, 3 lines), then in each profile build (`sub_41F0F0`, on the dry line: `sub_41E7A0` puts E back there), and in the adjustment. The passes of the wet path (`sub_41B9D0`: `sub_431F50`, `sub_4327A0`, `sub_432BC0`) do **not** redo it: in the rain, the cornering speeds stay those of the dry line.

### 15.2 Cornering speed, braking and traction (`sub_59A3F0`, `sub_59A800`, `sub_59A920`)

Arguments: vertical curvature, local gravity, lateral curvature, grip of the point. The speed factor is grip × SE/(v + SE); the load m·(−g_n − κ_v·v²) + C_L′·v²; the lateral demand m·(v²·κ − g_lat); the braking adds g_long (+0xC8), the traction subtracts it. It is the form of `spec_speed.md` §3.1, with the geometry above.

### 15.3 Adjustment of the lines (`sub_41E7A0`), in each build (`sub_41F0F0`)

- **Builds**: (1) at the restart of a session, if there is no lap estimate (first session after the loading of the AIW), the player's car in reference mode (`sub_480D90` → `sub_59D750`); (2) `sub_428730`, once per loading of a session (static flag), each distinct vehicle type (name and identifier of 8 bytes; the player's car has an empty name: it is always a type apart), in the order of the cars, in race mode; (3) each time the player takes the track (`sub_4BC3B0` → `sub_59D750`), his car in reference mode. Each build adjusts the lines with the car's tables, then redoes the geometry of all the points (§15.1), the profile, the lap estimate, the wet blend (`sub_431F50`) and the path geometry (`sub_4327A0`). The radius of the third pass (+0x108) is not redone.
- **Adjustment**: passes according to `Auto Line Smooth` (PLR, 1 by default: bit 1 the dry line, bit 2 the inner). E is first put back on the dry line (`wp_pos` + perp × `wp_path[0]`) for all the points.
  - Sorting: the points of branch 0 with a previous and a next, by increasing cornering speed (of the point alone, on the line of the pass; on a tie, the last one examined goes in front).
  - For each, from the slowest to the fastest: geometry of the point and of its two neighbours, m₀ = min of the three speeds; trials of the latitude λ − 0.045 to λ + 0.045 by steps of 0.01 (λ + 0.05 excluded; floating-point arithmetic); each trial redoes the three geometries; it is kept if the min of the three speeds **strictly** exceeds the best. Then: dry line, E and `wp_path[0]` go to the latitude kept and `wp_multipathlat[0..1]` (counted from E) go back by as much (a locked line does not move on the track); inner: `wp_multipathlat[0]` = the latitude kept (an unlocked inner line is recomputed from E at each trial: it does not move).
  - The displacements add up over the whole life of the loaded AIW (each build of each session).
- Certainty: high on the order, the trials, the criterion and the application; medium on the order of the cars of `sub_480D90` (the player assumed first).

### 15.4 Port (16 November 2026, night)

`track.c`: no more adjustment at loading (the port's criterion, the smallest maximum curvature); `track_line_move` (displacement of a point), `track_lines_serial`. `ai.c`: `curv_point` (§15.1), `circle_curv`, `curv_room` (geometry kept as long as the AIW stays loaded), `line_smooth` and `lines_build` (§15.3), called by `bake_speeds` during the loading of the session (`g_build_lines`), by `bh_build(1)` (player without a lap estimate, and `ai_brake_help_build` when the player takes the track); cornering speed, braking and traction with the grip of the point and the gravity along the line, geometry per line for the braking walk. The Brake Help profile at the start of the session stays a port choice (reference mode, without displacement).

Cost measured: PC 13.5 ms for three builds (Brianza_JR, 622 points); Vita3K 315.5 ms for twelve builds (RALLYWORLD4 field), that is about 26 ms per build: held by the loading, no line of `port.h`.

## 16. Aerodynamics of the AI: preparation and pass (complement of 16 November 2026, night)

Copy `p2_6` (outputs `a6.txt` to `a10.txt`: `sub_5A9AA0`, `sub_5AA390`, `sub_5AA430`, `sub_5AA4B0`, `sub_5AB890`, `sub_593820`, the disassembly of the calls in `sub_5A1630` and of the heights in `sub_597FB0`; `r45.txt` l. 1500 to 1800). Resolves "aerodynamic preparation" of §14. High certainty on the formulas and the fields (read instruction by instruction for the positions and the arguments), medium on the physical meaning of the factors 1,800 and 3,600 (read as they are).

### 16.1 Elements (methods of the HDV object, evaluated at front heights h_F and rear heights h_R)

| Element | Function | Active if | Longitudinal drag | Lift | Lateral / vertical drags | Place (frame of the AI, from the CG) |
|---|---|---|---|---|---|---|
| Left fender, right fender | `sub_5A9AA0` (HDV blocks +824, +932) | `FenderCenter` read | `FenderDragParams`(φ) | `FenderLiftParams`(φ) | — | **both at the place of the left fender** (left `FenderCenter` from the middle of the front axle; the game reads the left centre again for the right one) |
| Front wing | `sub_5AA390` | `FWDragParams` read | `FWDragParams`(setting 28) | `FWLiftParams`(setting) + (h_F + `FWCenter`.y) × `FWLiftHeight` | \|`FWRight`.x\| / \|`FWDown`.y\| | `FWCenter` from the front axle |
| Rear wing | `sub_5AA430` | `RWDragParams` read | `RWDragParams`(29) | `RWLiftParams`(29) | \|`RWRight`.x\| / \|`RWDown`.y\| | `RWCenter` from the rear axle |
| Body | `sub_5AA4B0` | always | `BodyDragBase` + `RadiatorDrag`·v_R + `BrakeDuctDrag`·v_BD + ½(h_F + h_R)·`BodyDragHeightAvg` + \|h_F − h_R\|·`BodyDragHeightDiff` | `BodyFore`.y + `RadiatorLift`·v_R + `BrakeDuctLift`·v_BD | \|`BodyRight`.x\| / \|`BodyDown`.y\| | `BodyCenter` from the rear axle |
| Diffuser | `sub_5AB890` | `DiffuserBase` read | — | B₀ + B₁·h_R + B₂·h_R² + F_H·h_F + R₁·r + R₂·r², r = h_R − h_F − R₀ bounded to ±L₂ (without the cap L₁ of h_R, without stall, without yaw factor, applied even when positive) | — | `DiffuserCenter`.z from the rear axle |

The reference plane of the AI is at −(height of the CG); the axles are the middles of the wheel points.

### 16.2 Preparation (`sub_5A1630`), three rounds

- Round 1: h_F = 0.4 × the mean of the front `RideHeight`, h_R likewise at the rear.
- Rounds 2 and 3, with the results of the previous round:
  - front share of the downforce s = (z_rear − downforce arm)/wheelbase; downforce load at 60 m/s: s × downforce × **1,800** at the front, (1 − s) × downforce × 1,800 at the rear;
  - pitch of the drag: m = (height of the CG above the ground at the driven axle + drag height) × drag × **3,600** / wheelbase, the height above the ground being h_CG + h_F in front-wheel drive, h_CG + h_R in rear-wheel drive, their mean with 4 driven wheels (+0x31B0, `WheelDrive`); −½·m on the front, +½·m on the rear;
  - compression of the axle = mean of (load of the axle / AI rate of each wheel) (rate `AISpringRate` × spring and tyre in series, floor 0.001); new height = mean `RideHeight` − compression, bounded to [0; 2 × mean `RideHeight`].
- At each round, the elements at the round's heights give: lateral drag +0x3314 = Σ lateral; vertical +0x3318 = Σ vertical; longitudinal +0x331C = Σ of the five drags; drag height +0x3320 = Σ drag·y / Σ drag (0 without drag); downforce +0x3324 = −Σ lifts; arm +0x3328 = Σ lift·z / Σ lift (0 without downforce), brought closer to `AIDownforceZArm` by `AIDownforceBias`.
- After the last round: drag base +0x32E4 = longitudinal drag − drag of the body at the heights found + drag of the body at zero heights; +0x32E8 = `BodyDragHeightAvg`, +0x32EC = `BodyDragHeightDiff`; C_L′ (+0x37FC) = downforce; places of the points 0-1 and 2-3 of the floor (`FLUndertray`…, frame of §2.2 of `spec_aero_joueur`) between the axles: a = (mean z of the points − z_rear)/(z_front − z_rear) (1 and 0 if the axles coincide).
- The performance tables (`sub_598D90`) read the downforce, the longitudinal drag, the arm and the drag height.

### 16.3 At each pass (`sub_593820`, and the heights in `sub_597FB0`)

- **Heights**: with H_av and H_ar the remaining travels of the axles (mean of the last four passes, `spec_ia_suspension` §3 point 4), h_F = H_ar + a_av·(H_av − H_ar), h_R = H_ar + a_ar·(H_av − H_ar), floor 0 (below −3.3 mm and above 5 m/s on a sparking material: shower, drawing side).
- **Loads**, in the body's frame, u = air speed (speed of the CG less the wake), v = speed of the CG:
  - across: −lateral drag × u_x² if v_x ≥ 0, otherwise +; up: −vertical drag × u_y² if v_y ≥ 0, otherwise + (the sign follows the body's speed, not that of the air);
  - along, v_z ≥ 0 (backwards or stopped): −longitudinal drag × u_z², neither downforce nor torque, C_L′ = downforce;
  - along, v_z < 0 (forwards): drag D = (base + ½(h_F + h_R)·Avg + |h_F − h_R|·Diff) × u_z², towards the rear; downforce A = downforce × u_z², downwards; pitch torque D × drag height + A × arm; C_L′ = min(1; u_z²/v_z²) × downforce.
- The cornering speed, the braking and the traction of the AI (`sub_59A3F0`, `sub_59A800`, `sub_59A920`) read C_L′, not the downforce of the tables: behind a car, the AI expects less downforce.

### 16.4 Port (16 November 2026, night)

`physics.c`: `AiAero`, `ai_aero_read` (the elements, from the player's reading), `ai_aero_at`, `ai_body_drag`, `ai_aero_setup` (redone by `phys_ai_rates`, the heights depending on the AI's rates), heights of the floor and loads in `step_ai`, `phys_ai_lift` / `phys_ai_drag` (downforce and drag of the preparation), `phys_ai_lift_now` (C_L′). `ai.c`: the braking walk reads C_L′ (`plan_speed`, `cl_now`). Before: three elements (body, wings) at the setting's values, without the height term of the front wing, without fenders or diffuser, constant isotropic drag, C_L′ = downforce of the tables. The port's aero damage (`drag_add`, `lift_add`) is added to the longitudinal drag and removed from the downforce, as before.

## 17. Rolling start from the pit lane: exit from the lane in formation (complement of 16 November 2026, night)

Resolves the "fault of Orchard_Lake_Oval" of §14. Copy `p2_6` (outputs `a12.txt` `sub_421FF0`, `a13.txt` `sub_4292C0`, `a15.txt` `sub_422EA0`, `a16.txt` to `a20.txt`: writers of 0x3EA0, table of the states of `sub_42C020`, mark "in the pits" +2032 of the pit object). High certainty (tests read in the code and the disassembly).

1. **Latitude of a line on any point** (`sub_422EA0`): the latitude of the mode (7: inner, 9: outer, 8: dry, 12…) is that of the aimed point, **whatever its branch**; no pit lane test. In a rolling formation (state 17), the mode is the line of the file (7 or 9, rewritten at every step): in the pit lane, the car follows the inner or the outer of the lane's points (the two files of `[ALTGRID]`), then that of the track's points as the aimed point passes onto the track.
2. **States 17, 24 and 25** (`sub_42C020`, cases 17, 24, 25 of the table): the offset o₁ (0x3EA0) is reset to 0 at every step; in `sub_421FF0`, after the push of ±0.1 m, the aimed latitude is **bounded to [λ_min; λ_max]** (0x5700, 0x56FC: the reachable range ± 2 m, tightened by the pack), before the imposed latitude and the shove of the mistake window (`spec_steer` §3.6 point 10).
3. **Event 5 (exit from the lane, `sub_4292C0`)**: in the states 17 and 20, neither line request nor change of state; otherwise, without a caution, request of the line 9 (stall point on the + side) or 7 through `sub_423890` (fade 0.005, forced), state 6; under a caution, state 21. In all cases: line speed 500, deregistration from the lane, imposed latitude 0.
4. **"Exiting Pits Under Red"** (`sub_560490`) is examined only for a car **marked in the pits** (+2032 of its pit object); the mark is set by the placement in the garage (`sub_47FA60` → `sub_55E180`) and the entry into the lane (`sub_560290`), removed by the placement on a grid cell (`sub_55E1A0`) and by the exit itself. A car that left its cell of `[ALTGRID]` in the lane is not marked: no disqualification at the exit.

**Port** (16 November 2026, night, `ai.c`): `line_mode_at` returns the car's mode on any branch (before: the dry line on a pit branch and off the track: the line of the file arrived at once at the exit, 5.2 m to the side); bound of the aimed latitude in the states 17, 24, 25 (`aim_steer`); mark `pit_mark` (garage, entry into the lane; removed at the start from a cell and at the exit) for the disqualification at the exit at red (before: the whole field that left from the lane was disqualified at the exit). The formation lap already reset o₁ to 0.

**Proof** (PC, `race drive log laps=2 track=Orchard_Lake_Oval rfm=NSCRS06.rfm nopad`, 900,000 frames): before (5db9ae4), ai6, ai7, ai8 exceed 0.6 rad of heading difference between the points 302 and 316 (spin), then the whole field is disqualified at the exit and comes back to the pits; after, ai1 leaves the lane already on the line of its file (lateral gap 0.3 m, steering 0.03 instead of −0.46), no car exceeds 0.6 rad, no disqualification, the field drives at 73–77 m/s in the race.

## 18. Braking of the RallyCross cars at Lienz_GP (complement of 16 November 2026, night)

Resolves the "fault of Lienz_GP" of §14 as far as the exe allows saying. Telemetry of the port (PC, `race drive log track=Lienz_GP rfm=Lienz2006.rfm veh=fiestamk6rc_03.veh walldrive nopad laps=2`, wheels, pedals, gear and loads of ai0 to ai3 at every step of 1/40 s, debugging output removed), then `r29.txt` (`sub_597890`), `r48.txt` (`sub_421E40`), `r58.txt` (`sub_598880`).

**What the telemetry shows** (ai3, entry of the corner of the points 26 to 36, before any correction):
1. at 34 m/s, throttle cut, brake 0.05 to 0.1, the inner rear wheel (load 800 N against 5,900 N at the outer front) exceeds u = 1: the AI tyre saturates along the slip vector, the longitudinal share of a wheel that slides mostly sideways is small, and the slightest brake or engine torque slows it (§2.4 d);
2. the mean speed of the driven wheels (4 driven wheels) drops, the revs with it: the gearbox goes down from 3rd to 2nd then to 1st in 0.5 s (`sub_421E40`: downshift below D_g, without another condition);
3. in 1st, the engine braking multiplied by the gear ratio slows the rear wheels further, one of which **turns backwards** (−6 rad/s at 20 m/s), the engine being held at idle above the wheels.

**Rules of the exe read again**: split and torque of the AI's brakes (§2.7, `BrakeTorqueAI`, `RearBrake`: 40 % at the rear for the Fiesta RC, brake pressure of the setting not read), no ABS but the release 0.25 + 0.75·g at saturation (§2.4 f), full brake B_max (the maximum of the four wheels: the most loaded set the pressure, `spec_speed` §3.4), gearbox law (`sub_421E40`), revs tied to the driven wheels (`sub_598880`), aerodynamic preparation (§16). Conforming in the port, except:

**Engine torque transmitted to the wheels** (`sub_597890`, high certainty): the revs are gear ratio × mean speed of the driven wheels, held at idle and at the limiter. If they are equal to the wheels' revs, the engine torque passes; **held at idle above the wheels** (wheels too slow for the idle in this gear, or turning backwards), only a positive engine torque passes, the engine braking is **zero**; held at the limiter below the wheels, only the engine braking passes. The port passed the engine braking at idle (and reversed it when the wheels turned backwards): it drove the locked wheels backwards.

**Port** (16 November 2026, night, `physics.c` `ai_driveline`): the rule above. Lienz_GP: wheel lines with a negative speed 146 → 87 on the same race (some remain when the mean of the driven wheels is above the idle: a wheel of an open differential receives its fixed share, §11); the locking of the rear at a corner's entry remains: it comes from the rules listed above, all read again in the exe (AI tyre, B_max, gearbox, fixed share of the 4 driven wheels). Harness: `aibrake` (end of the stop, the wheels below the idle in 1st) and `hit3nsc` (3 cm) change; smoke: a single difference, ai0 at step 19,680 (revs of 2 rpm); `simlog` identical between `workers=0` and `workers=2`.

**Read, not ported (unrelated to the braking)**: during the second half of an upshift (`sub_597890`, flag +0x3236, timer +0x322C below half of +0x3224), when the revs of the new gear would be below the engine's revs, the game passes to the wheels an engine torque of 1.8 × the full torque at most, bounded by the remaining grip of the driven wheels (√(Fmax² − F_lat²) × radius, the weakest × 4 or × 2, / gear ratio), a quarter or a half per wheel. The port leaves the engine free during the shift. To be ported with the work item of the AI's gearbox.


## 19. Gear shifts and start of the AI (complement of 16 November 2026, evening, work item 10) [H]

**Writer of the flag +0x3236**: `sub_5952D0`, the gear request of the AI (called by the gearbox `sub_421E40`, the pit, the replacement…). Without a stuck gearbox (+0x3235):
- neutral requested: timer, gear engaged, aimed gear and flag at 0;
- otherwise, if no shift is running (timer ≤ 0): a downshift (gear ≤ the one engaged) arms the timer at the **downshift time** (+0x3228) and sets the flag to 0; an upshift arms it at the **upshift time** (+0x3224) and sets the flag to **1**; the gear engaged goes to 0 (neutral) and the aimed gear is stored;
- 1st from neutral: in a race, at the green light and within the second that follows, the timer is 0.22 + 0.03·ν (instead of the upshift time), and the clutch factor of the start starts again from 0 (launch).
- Precision of 22 November 2026 (read again): the launch flag (+0x3237) and the clutch factor 0 come with **every** 1st asked from neutral, in any session (out of a garage too); only the 0.22 + 0.03·ν timer is the race's green. In the launch the engine's speed is never raised: `spec_garage.md` §3.7, correction of 22 November 2026.

**Shift times** (`sub_5A1630`, preparation): upshift = `UpshiftDelay` + `UpshiftClutchTime`/2, downshift = `DownshiftDelay` + `DownshiftClutchTime`/2. During this time no torque passes, except the rule of `sub_597890` (§18: second half of an upshift to a gear > 1, engine faster than the new gear, torque ≤ 1.8 × the full torque at the revs (constant 1.8 at `flt_6AB2D4`), bounded by n × the smallest remaining grip √(Fmax² − Fy²)·r of the driven wheels / gear ratio, shared in equal parts; the engine takes this torque, of opposite sign, instead of its own).

**Start** (`sub_5A1630`): start revs = u·(`LaunchRPMLogic`[1] − [0]) + [0], bounded; clutch rate = `ClutchEngageRate` × `ClutchTorque` / the largest full torque of the table (every 8 rad/s) × (1 + ν/3). `LaunchRPMLogic` absent: (300; 400) rad/s (constructor).

Certainty: strong (disassembly and decompilation read). The timer 0.22 + 0.03·ν of the green light, not ported in the evening, has been since (§20).

## 20. Timer of the 1st gear at the green light (complement of 16 November 2026, night, end of work item 10) [H]

**The game** (`sub_5952D0`, called by the AI's gearbox `sub_421E40`, itself called by `sub_4318C0` in the general
pass `sub_4625A0`, before the cars move on): for a request of 1st when the gear engaged is neutral,
in a race (session type 7), in phase 5 (green), and less than a second from the start of this phase (`flt_9D4B24`, written
by `sub_469940` at the change of phase), the shift timer is **0.22 + 0.03·ν**, ν drawn in the shared table
(`spec_annexes_physique` §13.2), instead of the upshift time; the clutch factor of the start starts again from 0. One draw
per car that starts, in the order in which the general pass calls the controllers. Outside these conditions, no draw.
Certainty: strong (decompilation and disassembly read).

**Port** (16 November 2026, night): the request is made by the AI's controller (`ai.c`), on the steps' thread, in
the order of the cars, before their passes; it is the one that draws ν (`particles_nu`) when the game's conditions are met
and the car's copy is in neutral without a shift under way (`phys_ai_first_gear_ready`), and that passes the
timer to the physics (`PhysInput.ai_first_timer`). The AI's passes on the worker threads still draw nothing
(`tools/simscan.py`); the simulation's journal is identical with 0 and 2 threads. Launch only from
neutral, not from reverse, like `sub_5952D0`. Test: one draw per AI at the first tick after the green, timers
observed from 0.19 to 0.24 s.

## 21. Telemetry of a car of type 1 (complement of 18 November 2026) [H]

Copy `p1_susp` (outputs `tl1.txt` to `tl14.txt`). The general loop (`sub_4625A0`) sends the telemetry to the
plugins (`sub_460E80`, list of the plugins `unk_741628`, methods +0x28 "does it want it", +0x2C or +0x60 according to the
version) at the end of the step: for the player's car in type 0, one step in four (dt 1/90 s); in type 1, at the step where
the general pass takes place (counter ≡ 0 mod 9, dt 0.025). The V2 structure is filled by `sub_596F10`, which calls
`sub_596BA0` for the body and, in type ≠ 0 (+0x1FB0 of the object), `sub_596B60` for each wheel (block of 488 bytes at
+0x2944); in type 0 the wheels come from the globals of the full model (`sub_596AF0`).

- Position: +0x2898 of the object, the **CG** (the point that the integration moves, that of the wheel points); velocity
  +0x28BC and rotation +0x28C8 in the car's axes; acceleration +0x2904 = forces of the pass (car's
  axes, gravity included) × 1/m; orientation matrix +0x2874 by rows; angular acceleration = torque ×
  1/inertia × `AITorqueStab`.
- Throttle +0x2934 (after the controller's smoothing), steering +0x2938 (command), brake +0x293C; clutch 0; revs and
  "clutch revs" = +0x3178 × 9.5493; gear +0x3218; fuel +0x3158; steering force 0; maximum revs not
  written in type 1; water and oil: the globals of the full model (frozen).
- Wheel: rotation +0x30 (rad/s, negative when moving forwards), travel +0x7C (compression of the probe, effective radius −
  distance to the ground, negative in the air, near 10³⁷ without ground), load +0x44, "lateral" force +0x174 (x component, car's
  axes, of the tyre's force, coupling included), grip +0x50 (g), wear +0xEC; ride height, brake,
  pressure and temperatures 0.

## 22. Table of the decelerations of the performance tables (`sub_598D90`) (complement of 18 November 2026) [H]

For each of the 32 points (v = 3·k m/s):
- speed of the driven wheels = v × mean of 1/effective radius (+0xA0 of the wheel's block, 0x29E4 for the first one, updated once per call) of the
  driven wheels (rear, front or all four according to +0x31B0);
- gear: it starts from the highest gear (+0x3220), it goes down as long as the engine would turn below the
  downshift revs of this gear and the gear is above 1st; engine speed bounded to [0; +0x317C, the
  limiter of the setting]; T0 = torque with the throttle closed at this speed (`sub_5974F0`, third argument +0x31D0);
- force = Σ AI brake torque of the wheel / its effective radius − mean(1/radius of the driven wheels) × T0 × gear ratio ×
  (0.91 − 0.26·(1 − g/n)²) (n = number of forward gears);
- mass = m + Σ (base inertia of the wheel + its share of ratio² × engine and clutch inertia +0x316C) / **radius of the
  tyre** (+0x29D8, the constant of the effective radius): the inertia is divided by the radius, not by its square (read in the
  disassembly, 0x599A37–0x599B0A: a single division by +0x29D8, +0x2BC0, +0x2DA8, +0x2F90);
- entry = force / mass, then × `Brake_Power` (race) or × 0.94 (reference).
For the BMW F1 2007, this mass is 673 kg against 745 with the square: the game's braking estimate (42 m/s² at
280 km/h, drag included) is the one the car achieves; the port before, 8 % weaker, braked 4 to 6 m earlier
at each corner of Montreal (telemetry, PORTING "Player's car under the AI compared with the real game").

The acceleration estimate (`sub_59A920`) has the same form: full torque × gear ratio / (ratio² × engine inertia +
+0x3108 + mean radius × m), +0x3108 being the sum of the base inertias of the wheels multiplied by a value of the
preparation (`sub_5A1630`, 0x5A29F3) not identified [M]: not ported.

## 23. Integration of a pass (`sub_5A1290`, `sub_598880`, `sub_5931E0`, `sub_592B30`) (complement of 18 November 2026) [H]

Order of a pass: reset of the forces and torques and of the wheel inertias at a change of gear
(`sub_59D770`), aerodynamics (`sub_593820`, heights of the floor of the previous pass), transmission and brakes
(`sub_597890`), suspension and tyres (`sub_597FB0`), integration (`sub_598880`).

- **Contact speeds**: at the start of `sub_597FB0`, each wheel point (x and z of the point, y of the suspension height
  +0x60) is placed in the world and its speed computed in the car's axes (speed of the CG +
  rotation × point). The tyre reads this speed, that of the wheel point, not that of the contact; the force applies at the
  contact (+0x168: wheel point − n·d).
- **Frame of the tyre**: if the ground normal, in the car's axes, has y > 0.995, the wheel has the axes of the floor
  turned by its angle; otherwise axes laid on the ground.
- **Anchor**: the stopped wheel (ω = 0 exactly) compares x and z (world) of its wheel point with those of the last pass
  where the tyre slid (set at each such pass); within 7.5 cm, spring 40,000 N/m and damper 3,000 N·s/m,
  held if the force stays below Fmax (u = 0, g = 1, no coupling).
- **Cut**: with the net torque of the pass (engine − r·Fx, ± brakes and rolling according to the direction of rotation) and
  d = h × torque × r / I, if s − 2d (s = longitudinal slip) changes sign, Fx decreases towards zero, without
  passing it, by |(s − 2d)/(2d·r) × torque|: the slip of the pass is at most divided by two.
- **Body** (`sub_598880`): acceleration = forces (car's axes) / m; position += h × velocity (that of the start of
  the pass); velocity += h × acceleration; orientation turned by h × rotation (car's axes, exact rotation,
  `sub_60C4F0`) with the rotation of the start of the pass; rotation += h × torque / inertia × `AITorqueStab`; velocity
  in the car's axes recomputed with the new orientation.
- **Wheels** (`sub_5931E0`, after the body): Δω = h × (torque of the pass ∓ brakes and rolling) / I; if ω would pass
  through zero (or starts from zero), it stops there at the time −ω·I/torque, and in the remaining time starts again only if
  |engine torque − r·Fx| exceeds the brakes; the drawn angle turns with the rotation of the start.
- After the passes of the call: 1/h stored for the dampers of the next call, effective radius brought a quarter closer.

Effect measured at Montreal (telemetry of the real game against the port, PORTING): standard deviation of the rear load on a
straight 943 N (game), 740 (semi-implicit port), 924 (explicit port); slip of the front wheels at full brake
−4.4 % at 200–250 km/h (game), −3.3 % (implicit wheel), −4.8 % (the game's rule).

## 24. Fuel of the AI (`sub_59E800`, `sub_5A1630`, `sub_5A1290`, `sub_597890`, `sub_5A0750`) (complement of 18 November 2026) [H]

Copy `p2_3` (outputs `m19.txt`, `m20.txt`, `m21.txt`; preparation read in `p2_6/r45.txt` l. 1080-1090 and 1232-1250).

- **When**: only in the AI's one-second update (`sub_59E800`, the same as the wear and the warming
  up), first, if the tank (+0x3158) is positive. No consumption in the passes.
- **How much**: tank −= dt × (1 + boost notch × `BoostEffects[1]`) × (1 + intake speed × `RamEffects[2]`)
  × engine speed (+0x3178, rad/s) × K (+0x3164) × **pedal** (+0x2934). Floor 0; at 0, the reason for retirement 9
  is set if none is. Then the mass (+0x28D8 = base mass + 0.74 × fuel) and its inverse.
- **K** (preparation `sub_5A1630`, 0x5A2750-0x5A2781): `AIFuelMult` of the HDV if it is positive, otherwise `AI Fuel Mult` of the
  PLR, × a global float (read once only, written outside the exe read: the `AIFuelMult` of the GDB as the port reads it,
  1 without the key) × `FuelConsumption` (+0x978 of the HDV) × `Fuel Consumption Multiplier` (integer, `dword_7564AC`). With bit 4
  of `AI Power Calibration`, `sub_5A0750` multiplies it by (new strength / strength before)^0.25.
- **The pedal**: that of the call (+0x2934, the controller's smoothed throttle), which `sub_5A1290` brings back at the start of
  each pass, if the engine exceeds the bottom of the limiter's range (+0x3180 = limit − ½ `RevLimitLogic`, +0x3184 =
  limit + ½ `RevLimitLogic`, half-range at least 0.01 rad/s), to at most (top − speed) / (top − bottom); `sub_597890`
  sets it to 0 with the tank empty. The value of the last pass stays. **The idle is not in it** (the idle logic acts
  in the torque, `sub_597450`): pedal lifted, nothing burns.
- **Measure** (real game, `rfvita_telem_024.csv`, player's car under the AI): the tank goes down in steps every
  second exactly (t = x.2583 s), each equal to 3.08-3.13·10⁻⁵ × throttle × engine speed **of the same line**
  (`FuelConsumption` 3.11·10⁻⁵ × 0.99 × 1.005 of the boost = 3.094·10⁻⁵); per lap, the drop is 0.99 to 1.05 times
  the integral of this product (sampling of one second). For the player's car handed to the AI, the strength
  factor does not appear (with it, the constant would be 3.05·10⁻⁵).
- Certainty: high (decompilation, disassembly of the preparation, measure).

## 25. Differential of the AI: locking speed (`sub_5A1630` +0x3138, `sub_597890`) (complement of 18 November 2026) [H]

Copy `p2_3` (`m14.txt`, `m15.txt`, `m16.txt`, `m17.txt`) and `p2_6/r45.txt` l. 1341-1395.

- For each gear g (−1 to 7), with R = |overall ratio|, the preparation stores:
  - the limit +0x3114[g] = (T_max × `DiffPower` × R × 0.5 × 0.75 + `DiffCoast` × R × T_closed × (−0.5) × 0.25 +
    `DiffPreload` + `DiffPump` × `DiffPumpTorque` × 2.5) × ½ (two driven wheels; × ¼ with four), T_max the largest
    full torque sampled every 8 rad/s and T_closed the closed torque at the same point (conforming to the port);
  - the speed +0x3138[g] = ½ × (R² × engine and clutch inertia + base inertia of each of the two driven wheels)
    (¼ × (R² × … + the four) in four-wheel drive, unused).
- `sub_597890`, two driven wheels: lock = +0x3138[g] / h × (left ω − right ω), brought back to ±+0x3114[g]; the
  left one receives ½ torque − lock, the right one ½ torque + lock.
- The speed stored is the effective inertia of **one** wheel (base + ½ R² I_engine): the lock is **twice** the
  torque that would equalise the two wheels in one pass. Unbounded, it reverses the difference at each pass (sustained
  oscillation around the balance). The port took the torque that equalises (half).
- **Measure** (024, straight s 3,000-3,600, laps 4-6): the rotation difference of the rear wheels changes sign at
  **every** line of 1/40 s (100 %), mean |difference| 0.73 rad/s, standard deviation 0.75; port before: never (2 %),
  0.12 / 0.09; port after: 100 %, 0.70 / 0.72.
- Certainty: high.

## 26. Last chicane of Montreal, private test and practice of a weekend (complement of 18 November 2026)

- **The roll hit** (measured in the port, read in `sub_592930` and `sub_5531F0`, the game does the same computation): at
  s 3,942-3,946 the left wheels climb onto the face of the kerb, triangles of the ground whose normal has n_y = 0.767
  (40°). The speed of the wheel point (40 m/s) along this normal gives ½ (n·v + Δx/h) ≈ −13 to −19 m/s at
  the damper, hence 35 to 58 kN per wheel, applied along this inclined normal. When both left wheels are on it
  in the same pass, the body takes 3.8 to 4 rad/s of roll. The port's ground at Montreal is the game's to the bit
  (`hatcheck` against `UserData/LOG/HAT/MONTREAL_GP.hat`: 16,803 triangles, heights of the vertices and of the midpoints equal).
- **Private test or practice of a weekend** (`p2_3`, `m09.txt` to `m13.txt`, `m22.txt`, `m23.txt`): in the driving
  code of the AI, the session type (`dword_9C814C`) is compared only with 5 (qualifying) and 7 (race)
  (`sub_422C00`, `sub_422EA0`, `sub_429D50`, `sub_430E40`, `sub_42C020`); the 0 of the test day does not enter it
  (only `Autocalibrate AI Mode`, the end of the session and the pits). `Private Test Day` is read only by
  `sub_472580` (the player alone). The strength (`AI Driver Strength`) is read only in its first entry (0x75560C,
  `sub_4713E0`, `sub_470760`, `sub_4711E0`, `sub_41FE10`), without a session test. `AI Limiter` serves the race form
  (`sub_42D820`), called by `sub_4316E0` only outside the local player's car and in a race (type 7), and without effect
  below 4 vehicles. `AI Realism`: `sub_428B90`, `sub_429D50`, `sub_53B750`, without a session test. So for the
  player's car handed to the AI, a test day alone and practice of a weekend without an opponent are driven the same; with
  opponents, only the traffic changes.

## 27. Player's car under the AI: strength S, regulator of the gear shifts, pedal of the pass (complement of 18 November 2026) [H]

Copy `p2_3` (outputs `cs08.txt` to `cs10.txt`, `cs17.txt` to `cs20.txt`: `sub_430000`, `sub_5A0750`, the start of `sub_5A1630`, `sub_597780`, the loop of the passes of `sub_5A1290`, the accesses to the fields +0x3620 and +0x2934). The main rule of the same study (the use of the front tyres in the walk) is in §7 of `spec_speed.md`.

**The object's strength S** (+0x3620; it multiplies the grip G of the tyres at the one-second update `sub_59E800` and at the fitting `sub_5A0870`, and the tables `sub_598D90`):
- the preparation of any object (`sub_5A1630`, first instruction after the prologue) sets it to **1**;
- only `sub_5A0750` changes it (G × S/S_old, torque, gear ratios and fuel according to `AI Power Calibration`, then the tables); its only caller is `sub_430000`, the setting up of the controller at the loading of the vehicle (`sub_480D90`), and only for a vehicle **already of type 1** (+8116);
- no other write of +0x3620 in the code of the object nor elsewhere (search of the offsets in the whole exe; the two other +0x3620 found are other objects).
So the player's car, loaded in type 0, keeps **S = 1** when the AI takes it (Toggle AI Control), and its tables too. (`spec_controle_ia` §4.2 said so; the port applied the field's strength to its object: 0.967 for `AI Driver Strength` 95 at Montreal.) High certainty.

**The regulator of a gear shift** (`sub_597780`, called by `sub_59D770` at the start of each pass, after the limiter's slope): the shift timer (+0x322C) loses the duration of the pass; at zero or below, the aimed gear (+0x3230) is engaged (+0x3218) and nothing else; otherwise the **pedal** of the pass (+0x2934) becomes (target − engine speed + 50) × 0.01, bounded to [0; 1], **speeds in rad/s** (`flt_673E6C` = 50, `flt_673E14` = 0.01); the target is the launch speed (+0x3174) for a start in 1st with the launch indicator (+0x3237), otherwise the mean rotation of the driven wheels (rear, front or all four according to +0x31B0) × the aimed gear ratio (table +0x31F4), without a bound. The engine torque of the pass reads this pedal.

**The pedal of the pass** (+0x2934): `sub_5A1290` puts back at the start of **each** pass the value of the call (the controller's smoothed throttle), brings it back through the limiter's range (§24), then the regulator above replaces it during a shift; `sub_597890` sets it to 0 with the tank empty. The value of the last pass stays: it is the one that the one-second update reads for the fuel (§24) and that the telemetry sends to the plugins (§21, column "throttle"), with the gear engaged, **0 during a shift**. In the recording 024, each downshift under braking thus shows a throttle blip of 0.9 to 1.0 then about 0.2 over two lines, the gear at 0; the integral throttle × revs under the brake is 1.6 % of that of the lap.

**The memory U_prev** (0x3EAC) of the front predictor of `sub_426D90` receives the front use blend **before** its cap at 1 (0x4274FF).

Port (rfvita, 18 November 2026): `physics.c` `ai_skill_of` (S = 1 for the object of the player's car, `pl_car`), the regulator of `ai_driveline` in rad/s, without a bound on the target, written into `ai_thr_fuel`; `phys_telem` sends this pedal and the gear engaged; `ai.c` `slip_reaction` (U_prev).

## 28. Engine torque of the AI: table every 8 rad/s, `ClutchFriction`, boost and ram air; strength S of the player's car checked on the telemetry (complement of 19 November 2026) [H]

Copy `p2_3` (outputs `m5_01.txt` to `m5_20.txt`: `sub_5A0750`, `sub_59E800`, `sub_5A0870`, `sub_597450`, `sub_5974F0`, `sub_597410`, `sub_597890`, `sub_598880`, the calls of `sub_598D90` (0x599C2B-0x599C71, 0x59A340-0x59A370, 0x5998A9-0x599900), `sub_59A920` (0x59A9C0-0x59AAC8), `sub_593C20`, `sub_593C60`, `sub_593DA0`, the HDV reader (`sub_5AB930`: keys of +0x2328 and +0x2340; `sub_5AAD90`: +0x222C, +0x2234); the preparation `sub_5A1630` already extracted in `p2_6/r45.txt`, l. 1150-1250). Looked for from the telemetry of the real game at Montreal (recording `rfvita_telem_024.csv`, BMW Sauber #09 handed to the AI): at full throttle on a straight, without a saturated wheel, the game accelerates 1 to 3 % less than the port in each gear.

### 28.1 The strength S of the player's car under the AI: the telemetry confirms S = 1 [H]

- Paths read again. S (+0x3620) is written only by the preparation (1) and by `sub_5A0750`, whose only caller is `sub_430000` for a vehicle already of type 1 (§27). `sub_5A0750` does everything in one call: the four G (+0x2A10 + i·0x1E8) × S/S_old, the torque table (bit 1 of `AI Power Calibration`, §28.2), the gear ratios 1 to n (+0x31F8 and following, bit 2: × S^−0.27), the fuel (bit 4: × S^0.25), then the tables. The one-second update (`sub_59E800`) redoes G = [Θ₀ + (1 − Θ₀)·Θ] × (D + (H − D)·w) × WG × S × (`AIDryGrip` + (`AIWetGrip` − `AIDryGrip`)·w), Θ ← Θ + (1.01 − Θ)·c·Fz·u·dt as long as Θ < 1 (Fz +0x44, u +0x54 of the wheel block, c the constant of the slot 62); the fitting (`sub_5A0870`) sets G = D × S, W = WG = 1, Θ = 0 and Θ₀ = 1 − ½·[`GripTempPress[0]`·(T_dép − T_opt)/(T_opt + 273.16)]². Nothing else multiplies the object's grip (`AI Realism`: lateral and talent; `AI Tire Model`: peak; `AI Brake_Grip`, `AI Corner_Grip`, `AI Brake_Power Usage`: tables of the controller).
- **Proof in the recording**: with `AI Power Calibration` = 7, a strength of 0.967 would have multiplied each gear ratio by 0.967^−0.27 = 1.0091. The revs (engine speed of the object × 9.5493) divided by the mean rotation of the rear wheels are in 024 15.9432 / 12.4773 / 10.6643 / 9.5065 / 8.5955 / 7.8804 / 7.1765 from 1st to 7th: the ratios of the setting (15.943 … 7.176) to within 5·10⁻⁵, over 4,000 to 8,000 lines each. So `sub_5A0750` did not touch this object: S = 1, G without a strength factor.
- The "weaker saturated grip" measured in the game does not come from G. Estimated on the saturated front wheels without brake (|lateral force| / (μ(Fz)·Fz·SE/(v + SE)·WG(wear of the recording)) / D): turn 3-4 and entry of 8-9 equal (game 0.997 and 0.996, port 1.000 and 1.001); lower by 1.8 to 2.4 % only at the slow turns where the game slides deeper and steers more (1-2, 6-7, hairpin: g 0.6 to 0.8 against 0.85 to 0.93), where the lateral component loses the cosine of the steering and the longitudinal share of the coupling. The wear follows the same law in both (W after 12 laps: 0.907 / 0.918 / 0.886 / 0.895 in 024, 0.916 / 0.924 / 0.896 / 0.902 in the port, the game having one more lap turned); the warming up too (rule read again).
- Certainty: high.

### 28.2 The object's torque table (`sub_5A1630`, `sub_597410`, `sub_5A0750`) [H]

- The preparation stores at +0x3190 a number n of entries and at +0x3194 n pairs of floats, one every **8 rad/s** (n covers 1.25 times the top of the limiter's range plus the boost notches, and 2 more).
- Entry k (w = 8k rad/s): the engine curve of the vehicle (`sub_5A9E80`, the function that also serves the player's table: speed divided by `TorqueCurveShift`, linear between the points `RPMTorque`, `GeneralEngineBrakeMult`, the bell of `GeneralTorqueMult` and `GeneralPowerMult`; boost and ram air at 0) gives the closed torque C and the full torque F; the entry is **(C − `ClutchFriction`; F − C)**. `ClutchFriction` is the key of the DRIVELINE block of the HDV (+0x2340), the friction of the input shaft of the player's model. Both ends of the curve thus lose `ClutchFriction` (BMW F1 2007: 8.35 N·m, 2.7 % of the full torque from 15,000 to 17,000 rpm).
- Boost (`sub_597410`, called with the notch `EngineBoost` of the setting when it is not −1): +0x31A0 = 1 + notch × `BoostTorque`, +0x31A4 = 8 × notch × `BoostPower` (per rad/s). Ram air: +0x31A8 = `RamEffects[0]`, +0x31AC = `RamEffects[1]` × 30/π. These are the terms of the player's engine (`spec_annexes_physique` §3).
- `AI Power Calibration` bit 1 (`sub_5A0750`): each entry (t₀; d) becomes (t₀; (t₀ + d)·k − t₀), k = (S/S_old)^0.45: the full torque of the table, `ClutchFriction` removed, × k. A partial failure of the engine (`sub_59E800`) multiplies each d by 0.9, an outright failure sets it to 0.

### 28.3 The evaluation (`sub_597450`; `sub_5974F0` is the same without storing anything) [H]

At the engine speed w (rad/s), the pedal p and the intake speed q:
- x = w/8, i = the integer nearest to x − 0.5, t = x − i; t₀ and d interpolated linearly between the entries i and i + 1;
- if t₀ + d > 0: d ← (t₀ + d)·(1 + q·`RamEffects[0]`)·(1 + notch·`BoostTorque`) − t₀;
- d ← d + x·(q·`RamEffects[1]`′ + 8·notch·`BoostPower`′);
- torque = t₀ + d·p; `sub_597450` stores t₀ and d (+0x3198, +0x319C).

The calls and their arguments:
- the pass (`sub_597890`): w = +0x3178, p = the pedal of the pass (+0x2934), q = the intake speed of the pass (+0x31D0, `sub_593820`), the torque × the clutch fraction (+0x323C, 1 outside the launch); `sub_597450`, which stores;
- the second half of an upshift (`sub_597890`, §19): 1.8 × `sub_5974F0`(w; 1; q);
- the launch (`sub_598880`): p = 0;
- the table of the decelerations (`sub_598D90`, §22): `sub_5974F0`(w bounded to [0; limiter +0x317C]; 0; q of the last pass): the engine braking is C − `ClutchFriction`;
- power/mass (`sub_598D90`): `sub_597450`(k·limiter/128; 1; 62.5428) for k = 0 to 127;
- the acceleration estimate (`sub_59A920`, §28.4);
- the "neutral" pedal −t₀/d bounded to [0; 1] (`sub_593C20`, the slip reaction), the holding pedal (`sub_593C60`) and the engine-braking share of B_max (`sub_593DA0`: gear ratio +0x31F0 × t₀ × ½, ¼ in four-wheel drive) read the t₀ and d stored by the last pass;
- `sub_59CC90` (setting of the state from outside) and `sub_59CD80` (engine sound).

Certainty: high (decompilation and disassembly; the pedal 0 of the table of the decelerations and the bounded revs followed in the x87 stack).

### 28.4 The acceleration estimate (`sub_59A920`) [H]

- Gear: the first g whose R_g × 1.015·v / r falls below the upshift revs (+0x3244), the last otherwise; r = +0x37F0, the mean of the effective radii (+0xA0 of the wheel block) of the driven wheels, set at each build of the tables (`sub_598D90`).
- w = R_g × 1.015·v / r; T = `sub_5974F0`(w; 1; 62.5428) if w is below the limiter (+0x317C), otherwise `sub_5974F0`(limiter; 0; 62.5428).
- **a_eng = T·R_g / (I·R_g² + J + r·m)**: I the inertia of the engine and of the clutch (+0x316C), J = +0x3108 = ½ Σ of the inertias of the four wheels (+0x64 of the block), m the mass; the inertias are divided by the radius, not by its square (like the mass of the table of the decelerations, §22), without a revs floor.
- Certainty: high on the formula (disassembly); r = effective radius: medium (the field +0xA0, read by the tyre).

### 28.5 Measure (024 against the port of main f1ef6e9)

Longitudinal acceleration at full throttle (pedal ≥ 0.99), steering < 0.03, without brake, rear wheels not saturated, medians in m/s² (game / port): 2nd at 35-45 m/s 13.28 / 13.74, 12.63 / 12.91, 11.26 / 11.59; 3rd 10.20 / 10.46, 9.22 / 9.44; 4th 7.53 / 7.68, 6.48 / 6.61; 5th 5.72 / 5.85, 4.86 / 4.95; 6th 3.38 / 3.46; 7th 1.74 / 1.81. The recordings 014 and 020 of the game give the same values as 024. The port before did not remove `ClutchFriction` and had neither boost nor ram air in the AI's torque (the points of the file, linear in rpm): at 15,000 rpm, 5.7 N·m too much at 40 m/s, 3.6 N·m at 77 m/s.

### 28.6 The engine speed follows the wheels at the end of the pass (`sub_598880`) [H]

At the end of each pass (after the body and the wheels), tank not empty and engine running: in gear (outside the launch), the engine speed (+0x3178) becomes −gear ratio (+0x31F0) × the mean rotation of the driven wheels **after** the pass (+0x30F0); in neutral (gear shift), it advances by torque/inertia × h; then it is held at the idle (+0x3188, mean of `IdleRPMLogic`) from below and, from above, at limit + ½ `RevLimitLogic` + notch × `BoostEffects[0]` (+0x3184 + +0x31B4 × +0x31BC). The next pass reads this speed for the torque; the telemetry, the one-second update (fuel) and the gearbox read it at the end of the tick. Measure: revs / mean rotation of the rear wheels in 024 equal to the gear ratio to within 10⁻⁵ on each line (p10 = p90); the port before took it at the start of the pass (one pass late: ratio measured 0.999 with ±0.4 %).

### 28.7 Port (rfvita, 19 November 2026)

`physics.c`: `ai_torque_parts` / `ai_torque` (the table of §28.2-28.3 computed on demand from the engine's points and the multipliers kept with the car, `eng_mul`, `ClutchFriction` = `t.friction`), `engine_output` (the pass: the torque and its t₀/d stored in `ai_tq0`/`ai_tqd`), the second half of an upshift and the engine that stops, `phys_neutral_throttle` (−t₀/d stored), `phys_ai_hold` (t₀ and d stored), `phys_ai_brake_max` (t₀ stored), `phys_ai_brake_power` (t₀ at pedal 0), `phys_ai_engine_accel` (§28.4), `phys_power_weight` (the object's table); `ai_engine_follow` and `ai_rpm_top` (§28.6). `torque_at_c` (the points of the file) now serves only the player's estimates (`drive_force`).

Effect measured at Montreal (024 against the port, same conditions): acceleration at full throttle equal to the game to within 1 % in each gear (2nd at 40 m/s: game 12.63, before 12.91, after 12.67 m/s²; 5th at 65 m/s: 4.86 / 4.95 / 4.80); ratio revs / wheels equal to the game line by line; fuel steps per second: constant 3.0997·10⁻⁵ (game, median over 895 steps) against 3.0996·10⁻⁵ (port).

What remains open (quantified): under braking in 2nd, the rear of the port slides more than that of the game (rear / front rotation 0.980 against 0.998; 0.995 before this work); no other reading of the AI's engine braking than t₀ = C − `ClutchFriction` was found (pedal of the pass 0, clutch fraction 1, no engine braking map for the AI: `sub_5A1630` does not read `EngineBrakingMap`).

## 29. The drag of the tables and the rolling of the acceleration estimate (complement of 19 November 2026, evening) [H]

Described in §8 of `spec_speed.md`: k_tr (+0x37F4) = drag +0x331C + rolling of the four tyres at the load of 64 m/s (`sub_598D90`), read by the deceleration of the tables, the pedals' coasting, the draft and the holding throttle; the acceleration estimate (`sub_59A920`) removes Σ cᵢ × ¼ × the load of the speed and the brake drags on the mean radius of the driven wheels, and the drag +0x331C alone. Port: `phys_ai_table_drag`, `phys_ai_roll_parts`, `phys_ai_hold`.

## 30. The longitudinal coupling is a drag (correction of §12, 19 November 2026, evening) [H]

Copy `p2_3` (`w23.txt`, disassembly of `sub_592B30`; decompilation `p1_susp/ia30.txt`). In the AI's tyre, the speed of the wheel point is decomposed on two axes of the floor turned by the wheel's angle: the lateral one and the **longitudinal one (s; 0; c), which points towards the rear of the car** (+z of the car's axes, the heading being −z); the longitudinal slip is s_x = v_long − r ω (ω negative when rolling forwards, as in the telemetry) and the force F_x = −Fmax · s_x / (p v_n) · shape: positive for a tyre that brakes (towards the rear), negative for a tyre that drives. The coupling C = F_y · (s_y / v_n) · (1 − p_j / p) is added to F_x **on this same axis** before going into the world (+0x174 to +0x17C), the wheel keeping only F_x. F_y opposes s_y, so F_y s_y ≤ 0: with the player's peak above that of the AI (p_j > p, case of the installed cars: BMW F1 2007, `AIPeakSlip` 0.06-0.07, `AITireModel` 0.30 of the TBC, p_j from 0.12 to 0.165, 1 − p_j/p ≈ −0.67), C is positive on the rear axis: **a drag** of a share of the lateral force while the tyre slides sideways (at 9° of slip angle, about 10 % of F_y, 400 to 700 N per tyre). §12 read it as a push forwards (axis taken forwards); the port applied it so since 16 November 2026.
Proof in the recording 024: at the exit of turn 3-4 (s 708-716), throttle and slip angle equal (0.13 to 0.38; 8 to 10°), the game's car loses 4 to 7 m/s² more along its path than the port's with the push (121.6 → 115.4 km/h against 121.5 → 119.1); with the drag, the gap closes (119.9 → 116.7 km/h, comparable loss).
Port (rfvita, 19 November 2026, evening): `physics.c` `step_ai`, the force along the wheel (axis forwards in the port) loses C instead of gaining it.

## 31. The side force on the floor's axes (complement of 20 November 2026) [H]

Copy `p2_3` (`w23.txt`, disassembly of `sub_592B30`, 0x592B30 to 0x592B7E and 0x592F25 to 0x592F6D; decompilation `p1_susp/ia30.txt`). When the ground's normal, in the car's axes, has y above 0.995 (the usual case on a track), the AI tyre takes the wheel point's velocity (car axes, x to the left, z to the rear) on the two axes of the floor turned by the wheel's angle a (toe + lock x command, its cosine and sine kept with the wheel): across the wheel along (cos a ; 0 ; -sin a), along the wheel (toward the car's back) along (sin a ; 0 ; cos a). The force along the wheel goes back along that same axis, but the side force goes back along (cos a ; 0 ; **+sin a**): its share along the car has the opposite sign to the one of the axis the slip was measured on. A wheel turned by a and pushed sideways by F_y therefore pushes the car forward by F_y sin a instead of holding it back by as much (2 F_y sin a cos a of difference, in the car's axes). On a ground steeper than that (y at most 0.995) both forces go back along the axes the slip was measured on.

Effects, in the car's axes: a steered front tyre in a corner, under braking or under power, pushes the car forward by about F_y sin a (BMW F1 2007 at Montreal: 1 to 3 m/s^2 less deceleration in curved braking, about 1 m/s^2 more acceleration out of turns 8-9 at 3 g); at full lock and low speed, as out of a garage, the push reaches about 3 m/s^2.

Proof in the real game's recordings (Montreal, BMW Sauber #09 under the AI): `rfvita_telem_015.csv`, the garage exit: at 6 to 10 m/s, steering at -1, pedal 0.8 (the off-road cap), the car accelerates at 6.4 to 7.7 m/s^2 instead of the 4.7 m/s^2 of the same pedal in a straight line a second before; `rfvita_telem_024.csv`: deceleration in curved braking (pedal 0.7 to 0.95, |steer| 0.1 to 0.2) 22.8 / 22.7 / 26.8 m/s^2 at 60 / 100 / 140 km/h (port before 24.0 / 24.3 / 30.1, after 22.9 / 23.0 / 27.9), straight braking unchanged in both (2 % apart).

Port (rfvita, 20 November 2026): `physics.c` `step_ai`, the side force of a wheel on the floor's axes sent along `right x cos a + fwd x sin a` (`lf`) instead of `l`.

## 32. The AI engine in neutral and in the first pass after a change (complement of 20 November 2026) [H]

Copy `p2_3`, decompilations `p1_aero/pcf03.txt` (`sub_598880`), `p1_susp/ia33.txt` (`sub_597890`), `p1_aero/pcf17.txt` (`sub_5A1630`, lines 1150-1160).

- **Inertia of the free engine.** In neutral (a change running) the pass moves the engine's speed (+0x3178) by its torque x h x the object's +0x3170, which the preparation sets to 1 / (`EngineInertia` + `ClutchInertia`) (+0x316C is their sum); the same for an engine with no fuel running down. Port before: `EngineInertia` alone (16 % less on the BMW F1 2007, 0.0518 against 0.0603).
- **The torque of the pass is checked against the coupled speed of the last pass.** At the end of each pass (`sub_598880`) the object keeps +0x30F0 = -(ratio of the pass) x the mean spin of the driven wheels after it, **0 after a pass in neutral**, then sets the engine's speed (in gear: that value held at idle and at the top of the limiter's range; in neutral: free). The next pass (`sub_597890`) takes the torque at the engine's speed so set, then: equal to +0x30F0, the torque passes; above it, no drag (a negative torque becomes 0); under it, no drive. In steady gear this is the rule already ported (held at idle: no drag; held at the top: no drive). Right after a change, the first pass in gear compares the free engine's speed with 0: **no engine braking in that pass**, and a drive torque taken at the free engine's speed. Port before: the coupled speed of the pass itself, the engine braking from the first pass.

Proof in `rfvita_telem_024.csv` (downshifts under braking): engine speed / (ratio x rear wheels' spin) over the two lines in neutral, game 0.9513 / 1.0196 (to 2nd), 0.9855 / 1.0226 (to 3rd), 0.9912 / 1.0206 (to 4th); port before 0.9647 / 1.0235, 0.9982 / 1.0231, 1.0023 / 1.0208; after 0.9509 / 1.0193, 0.9862 / 1.0227, 0.9911 / 1.0205. The regulator's pedal of the second line of a downshift to 2nd: game 0.33, before 0.23, after 0.33. Braking in 2nd gear in a straight line: rear / front wheel spin 0.9865 (game), 0.9811 (before), 0.9864 (after); lines with a rear wheel saturated 49 / 68 / 57 %.

Port (rfvita, 20 November 2026): `physics.c` `ai_driveline` (neutral and run-down over engine + clutch; the torque at `eng_omega` checked against `ai_x`), `ai_engine_follow` (`ai_x`).

## 33. The engine's speed and the coupled speed: units, roundings and the check (complement of 21 November 2026) [H]

Copy `p2_4`: `sub_598880` (end of the pass), `sub_597890` (drive of the pass), `sub_597450` and `sub_5974F0` (the
engine's torque), `sub_597780` (the change's regulator), `sub_5A1630` (preparation), `sub_595480` (starter), `sub_5A1290`
(the pass loop), each read instruction by instruction around the object's +0x3178, +0x30F0, +0x30EC, +0x3184, +0x3188.

- **Units.** The engine's speed +0x3178 and the coupled speed +0x30F0 are floats in **rad/s**. No rpm enters the chain:
  the torque functions take the engine's speed in rad/s and index the table by speed × 0.125 (stored as a float), an
  entry every 8 rad/s (§28); the rpm (× 9.549296585513721, a double) appears only in the readers (the telemetry's
  record, `sub_5962C0`).
- **The mean spin** +0x30EC (`sub_598880`, end of each pass): rear drive (wheels 2 and 3 driven) wheel 3 + wheel 2, front
  drive wheel 1 + wheel 0, × 0.5; four-wheel drive ((wheel 3 + wheel 2) + wheel 1) + wheel 0, × 0.25; stored as a float.
  `sub_597780` forms the same mean in the same order without storing it.
- **The coupled speed** +0x30F0 = −(the pass's ratio +0x31F0) × the stored mean, stored as a float, its value kept in the
  register.
- **The follow** (engine turning, fuel, in gear, out of a launch): the engine's speed is stored from that same register
  value, so the two fields receive one value rounded once: **equal to the bit**. The product of two floats is exact in
  53 bits, so this holds at any precision of evaluation. Then the holds: the idle +0x3188 first (above the speed: the
  speed becomes the idle, nothing else); otherwise the top, step +0x31B4 × +0x31BC + +0x3184 evaluated in the register,
  and when it is below the speed, the speed becomes it (stored as a float). In neutral the speed runs free (§32).
- **The check** (`sub_597890`): the engine stopped (speed not above 0): no torque. Otherwise the two float fields are
  compared exactly, with no tolerance: equal, the torque passes; the engine faster than the coupled speed, a negative
  torque becomes 0; slower, a positive torque becomes 0 (§32 for the first pass after a change).
- **The preparation** (`sub_5A1630`), from the HDV's values in rad/s (the reader converts the rpm keys × π/30, in double:
  `spec_freins_moteur` §2.1): the idle +0x3188 = (`IdleRPMLogic`[0] + [1]) × 0.5; the limit +0x317C = `RevLimitRange`'s
  base + setting × step, stored as a float; the top +0x3184 = the limit (its value before the store) + the larger of
  `RevLimitLogic` × 0.5 and 0.01; +0x3180 = the stored limit − that half; +0x31BC = `BoostEffects`[0]; each worked out in
  double and stored as a float. +0x31B4 is set to −1 there, then to the setting's step (`sub_597410`).
- **Elsewhere in rad/s**: the starter (`sub_595480`: the speed below the idle becomes the idle); the launch (`sub_598880`,
  launch flag +0x3237: the cap (+0x3174 − idle) × pedal + idle, and the launch ends when the computed speed reaches the
  coupled speed, the speed becoming it); the pedal's cut at the limiter (`sub_5A1290`: past +0x3180 the pedal is held to
  (+0x3184 − speed) / (+0x3184 − +0x3180)).

**Port before** (until 21 November 2026): the engine's speed was the coupled speed × 9.5492966 ÷ 9.5492966 (a float off by
its last bit for 14 % of the floats from 50 to 1,200 rad/s), checked against it in rpm (always equal in float over that
range; at 53 bits the two rpm keep the last bit in which they differ: the harness's `drive` 4 % slower), the torque at the
speed's rpm round trip, the idle and the top in rpm, four-wheel drive's mean summed from wheel 0.

Port (rfvita, 21 November 2026): `physics.c` `ai_engine_follow`, `ai_driven_mean`, `ai_driveline`, `engine_output`,
`ai_mark` (`ai_idle_w`, `ai_top_w`, `ai_boost_w`). Not yet: the launch and the pedal's cut (the port's in rpm). The
pedal's cut in rad/s since 23 November 2026 (§37), the launch since 27 November 2026 (§38).

## 34. The AI tyre's vertical stiffness at the hot pressure; the passes of a tick (complement of 21 November 2026) [H]

Copy `p2_3` (outputs `m9_06.txt` to `m9_13.txt`: `sub_5A1290`, `sub_5A0870`, `sub_583D50`, the TBC reader `sub_584160`,
the calls of `sub_583D50`).

- **The stiffness** (`sub_583D50`, a method of the TBC's tyre): k_t = `SpringBase` + `SpringkPa` × P × (T_opt + 273.16)
  / (T_start + 273.16), P the pressure it is given, T_opt and T_start the two values of `Temperatures` (the reader
  `sub_584160` stores the first, the optimum, in the double before the second). It is the pressure at the optimum
  temperature: the AI has no tyre heating.
- **Its uses in the AI**: the preparation `sub_5A1630` calls it with the setup's pressure for the series spring of the
  corner (§2.3) and the static sink of the wheel point; the tyre's fitting `sub_5A0870` calls it with the wheel's
  pressure (+0x1CC) and stores 0.5 / k_t (+0x9C, the deflection of the effective radius: r_eff += 0.25 × (`Radius` +
  |ω| × `RadiusRPM` − 0.5 F_z / k_t − r_eff) at the end of each call, `sub_5A1290`) and `RollingResistance` / k_t
  (+0x140, the rolling resistance × the load, §2.4 f, and the tables' rolling drag, §29). The player's placement
  `sub_578840` calls it too (the provisional k of `spec_pneu_joueur.md` §2).
- **Measure** (real game's recording 024, BMW F1 2007 at 135 kPa: 249 kN/m against 235 at the cold pressure): front
  spin over speed at full throttle 3.0853 / 3.0964 rad/m in 6th at 250-260 km/h / 7th at 290-300 km/h; the port with the
  cold pressure 3.0893 / 3.1012 (the effective radius 0.45 to 0.55 mm short), with the hot one 3.0855 / 3.0965; revs over
  speed 66.077 / 60.274 rpm per km/h against 66.199 / 60.399 and 66.073 / 60.273; top speed 300.0 km/h against 299.2 and
  300.0.
- **The passes of a tick** (§2.1): an AI call of 1/40 s runs N = `AIMinPassesPerTick` passes, N + 1 past
  `AIRotationThreshold` at the start of the step, whatever the evaluation. The measure that shows it: the sign of the rear
  wheels' spin difference (§25) changes from one line of 1/40 s to the next on 75 % of the lines at full throttle in 7th
  and 84 % in 5th in 024 (N = 3, odd: the lock's swap at each pass shows at each line).

Port (rfvita, 21 November 2026): `physics.c` `ai_tyre_rate`; `ai.c` `ai_call_passes_of` (the PC's evaluation in double
had made ceil(0.025 × 40 × 3) = 4 from 21 November 2026). Not taken up: the player's placement (the port's multibody
placement reads the cold pressure).

## 35. The AI's table reads: the segment, and the lateral tables' side in the corner speed (complement of 23 November 2026) [H]

Copy `p2_mtl11` (outputs `m12_a1.txt` to `m12_a9.txt`, `m12_b1.txt` to `m12_b3.txt`: `sub_41C290`, `sub_5541B0`, `sub_554130`, `sub_5533A0`, `sub_5531F0`, `sub_41A620`, `sub_41A430`, `sub_41A470`, `sub_41E7A0`, `sub_41F0F0`, `sub_4215B0`, `sub_424570`, `sub_429D50`, `sub_59A3F0`, `sub_59A800`, `sub_597580`, `sub_5975E0`, `sub_597640`, `sub_433340`, `sub_593DA0`, the margin's history in `sub_4318C0`). Searched from the real game's telemetry at Montreal (recording 024): the port's braking for turns 3-4 starts 1.3 m early, its minimum of turns 8-9 goes on falling in the late laps.

### 35.1 The segment of a table read [H]

- `sub_597580` (the tables A, B, C and D by the load, the speed table by the curvature), the same instructions inline in `sub_598D90` (the search of the curvature table), `sub_59A3F0` (corner speed) and `sub_59A920` (acceleration), and `sub_5975E0` (the deceleration table by the speed): s = scale × x (stored as a float), then the segment k = the conversion to an integer of (s − 0.5), stored as a float, by `sub_433340`.
- `sub_433340` is the x87's integer store (`fistp`) in the current rounding mode: to the nearest, even on a tie (`spec_carriere.md` §2.1 and §8: no `_controlfp` changes the mode, and Direct3D 9 created without `FPU_PRESERVE` leaves the rounding to the nearest). The rounding to the nearest of s − 0.5 is the integer below s: k is the segment that holds s, and the value is T[k] + (s − k)·(T[k+1] − T[k]), the linear interpolation between its two ends (on a tie, s whole, both choices give T[s]).
- Bounds: k < 0 gives T[0]; k ≥ 14 is brought back to 13 (the last segment extrapolates without bound); for the deceleration table (32 points), k ≥ 31 gives the last value.
- `spec_hdvkeys.md` (AITableParams, "Reading of the tables") read the conversion as a truncation, each segment serving up to half a step past its end. Corrected there.
- The port read the four tables by the load and the curvature table that way (on a concave table, the chord of the segment below, above the table, in the first half of each segment); it already read the deceleration table by the integer below.

### 35.2 The lateral tables' side in the corner speed [H]

`sub_59A3F0` reads table B (the left wheels unloaded by the roll, +0x366C) when the lateral demand m·(v²·κ − g_lat) is negative, and table C (+0x36AC, the left wheels loaded) otherwise, κ and g_lat in the game's sign (§15.1: κ > 0 when the neighbours lie on the side of L = n × c, the right of the line; g_lat = L·g). A right-hand corner loads the left wheels: a demand ≥ 0, table C. `sub_59A800` always reads C (the demand as an absolute value), the search of the curvature table (`sub_598D90`) the larger of the two.

### 35.3 Read again and found equal to the port (23 November 2026)

- `sub_41C290`, instruction by instruction: the three line points and their ground probes (`sub_554130`: the point's last triangle first, without a search when it holds (x, z) and is not flagged; `sub_5541B0`: the HAT surface's normal at (x, z), `sub_5531F0`), the two probes 0.71 m away, the sorting of the three normals by their upward part (the two most upright summed; the normal of the plane A, B, middle by `sub_41A430` = (A − middle) × (B − middle), normalised by `sub_41A470`), the frame L = n × c, F = L × n, gravity, the grip of the middle point's material (field +16 of the material of its triangle), both curvatures (`sub_41A620`: the circle's centre by eliminating one unknown of its two equations, the same zero cases as the port).
- The line adjustment (`sub_41E7A0`): E put back on the dry line, the sorting by the point's own corner speed (on a tie the last one examined in front), the tries from λ − 0.045 to λ + 0.045 by 0.01 in float, the strict criterion on the lowest of the three speeds, the move of E and of the two multiple-line latitudes.
- The walk (`sub_429D50`): each next point's curvature, the mean of the three points centred on it (`sub_4215B0`), its corner speed with the geometry of its line E (`sub_424570` always reads +0xBC, +0xC0 and +0xCC, whatever the line followed: no difference on an AIW of one driving line), the segment's factor by the margin at the starting point, the deceleration at the starting point's curvature, not averaged, the equation of the time; the sign damper (no setting to 0 when mode 2 goes to mode 1); the smoothing (2; 1.5; 1)/4.5, its index moved on at each tick by `sub_4318C0`.
- B_max (`sub_593DA0`): for each wheel (radius × F_max, plus on the driven wheels the share of the engine braking, the pass's ratio +0x31F0 × t₀ × ½, ¼ in four-wheel drive) × the wheel's brake coefficient, the largest, held to [0; 1].
- The wear curve (`sub_597640`, called by `sub_59E800`, `sub_59F670` and `sub_5A0870`): 17 points, the point nearest 16 W by the rounding to the nearest, then the linear interpolation toward the neighbour on the side of the difference: the same linear interpolation between the two points around W as the port's.

### 35.4 Port (rfvita, 23 November 2026)

`ai.c`: `tab_read` (the segment by the conversion to the nearest of s − 0.5, `lrintf` in the default mode, the same on both machines); `e_vc_margin` (table B for a demand below 0 in the game's sign, above 0 in the port's). Measures and what is left open: manual, "Player's car under the AI compared with the real game: the tables' read segment and the lateral tables' side (the game's rule)".

## 36. The closed car at Brianza_JR: the AI's anti-roll bars, the AI tyre's curve, the launch from neutral (complement of 23 November 2026) [H]

Copy `p2_pit` (read: `sub_5A1290`, `sub_597780`, `sub_598880`, `sub_5952D0`, `sub_596240`, `sub_421E40`, `sub_430FC0`, `sub_429800`, `sub_480D90`, `sub_461680`, `sub_460C60`, the instructions of `sub_5A1630` around the bars (0x5A2900-0x5A29F5) and the launch (0x5A2E09-0x5A2EDE), `sub_4318C0` (its start, and its end from 0x431B22 to 0x431CBF), `sub_597890`, `sub_5974F0`, `sub_597450`, `sub_5931E0`, `sub_59D770`, `sub_5AA2F0`, `sub_5AA350`, `sub_592B30`, `sub_5A0870` and its disassembly around the curves (0x5A0B4C-0x5A0C40), `sub_583170`, `sub_584100`, `sub_583A60`, `sub_583ED0`, the registration of the setting `AI Tire Model` at 0x456B6F). Searched from the real game's recordings 037 (the Hammer #20, `SRGrandPrix05`) and 039 (the BMW Sauber #09, `OWChallenge06`) at Brianza_JR, the player's car handed to the AI in its garage in practice: the port's Hammer was fast in every corner (T1 49.8 km/h at its lowest against 45.7, T2 88.8 against 86.9, T3 77.2 against 76.4, T4 102.4 against 101.0, the lap 70.54 s against 71.35) and left its garage too quickly; the BMW was right.

**Telling the physics from the decision.** In the recordings, the Hammer's full-throttle acceleration on the straights is the game's within 1 to 3 % in every gear, and so is the highest grip of the saturated wheels (force / load), within 1 %. But at the same slip angle the game's outer rear wheel gives 20 to 40 % less force; at the same tractive effort its rear wheels slip 1.43 to 1.51 times more; its body slides 0.9 degree more in the corners (the slope of the body's slip angle on the lateral acceleration 35 % steeper); and the front carried 68 % of the lateral load transfer at T2 against 63 % in the port. For the BMW the same measures are the game's. Two rules of the AI's physics, which change nothing for the BMW, explain it.

### 36.1 The AI's anti-roll bars [H]

The preparation (`sub_5A1630`, 0x5A2938-0x5A29D5) takes the value of the setting's bar by the same law as the player's physics (`sub_5AA2F0` for the front, `sub_5AA350` for the rear, `spec_suspension_coins` §4): the setting's value v (notch × step + base) plus `Base` with `SpringBasedAntiSway`, else `Rate`[0] × v^`Rate`[1] + `Base`; the front one alone is none at v = 0 with `AllowNoAntiSway` (default 1). Then × `AISpringRate` × 0.5, and each brought closer to the mean of the two by `AIEvenSuspension`. No division by the track: the Hammer's bars by diameter (front 1.11·10¹¹ × 0.028⁴ = 68,236, rear 1.11·10¹¹ × 0.017⁴ = 9,271, then × 0.5) go as they are into the pass and into the front share of the roll stiffness of the tables (ρ, `spec_ia_suspension` §2).

The port divided a bar by diameter by the square of its track (1.4732² for the Hammer: bars 2.17 times too soft) and tested `AllowNoAntiSway` (default 0) on the notch of both bars. With the game's rule the Hammer's lateral transfer is the game's at T2 (the four wheels' loads within 1 to 4 %: 1,114, 7,184, 2,169, 5,053 N against 1,165, 7,190, 2,147, 5,008); alone, the rule lowers its corner speeds by 0.1 to 0.6 km/h.

### 36.2 The AI tyre's curve [H]

When it fits an AI tyre (`sub_5A0870`), the game reads the wheel's three slip curves (`LatCurve`, `BrakingCurve`, `TractiveCurve`, found by their name, `sub_583ED0`) by the player's tyre's read (`sub_583A60`: the abscissa brought to the peak, the cubics of the curve normalised to its maximum) at the slip 0.0001 for a peak of 1: S = 2,500 × (2 × the lateral + the braking + the tractive), at most 3. It keeps S − 2, 3 − 2S and S (as floats); the pass (`sub_592B30`) forms, up to the peak (u ≤ 1), the force over the demand u × ((S − 2) × u + (3 − 2S)) + S, that is |F| = Fmax·(S·u + (3 − 2S)·u² + (S − 2)·u³): the slope S at no slip, Fmax and a zero slope at the peak. Past the peak nothing changes (F = D/u). S is thus the mean initial slope of the player's curves, the lateral one counted twice: a curve rising to its peak as fast as a cubic or faster gives 3, the curve this text took for the only one (§2.4 d; the decompiler had reduced the computation to constants).

- BMW F1 2007 (`LatSlip`, `DecelSlip`, `AccelSlip`): S = 3.
- Hammer (`Default` for the three: step 0.009, first point 0.1748, the peak at the twelfth point): S = 1.9917. At small slips its AI tyre is 1.5 times softer: 1.5 times the slip for the same force, a body that slides more, the inner front more saturated, so the walk's term U² (`spec_speed` §7.1) larger and lower corner speeds.

### 36.3 The launch from neutral [H]

1. **The player's car's object has its launch.** `sub_480D90` prepares each vehicle (`sub_5A71A0` → `sub_5A1630`) whatever its type; at a session's load, `sub_461680` calls it for each vehicle of the list, in the places' order, the player's first. `sub_5A1630` draws for every object the launch speed (the shared table's next u) then the clutch rate (the next ν), and sets the clutch fraction to 1 (0x5A2E09-0x5A2EDE). The player's car handed to the AI thus has a launch, as the others; the port copied the full model's launch speed, 0: no launch, the clutch closed at once.
2. **Every gear request** (`sub_5952D0`) first sets the clutch fraction +0x323C back to 1 and the launch flag +0x3237 to 0; the request of first from neutral then sets them to 0 and 1 (§19).
3. **The pass's torque × the clutch fraction, in neutral too.** `sub_597890` multiplies the engine's torque (at the pass's speed and pedal) by the clutch fraction and keeps the product (+0x318C); the free engine (gear engaged 0: the change running) turns on it (`sub_598880`: speed + +0x318C × 1/(engine + clutch inertia) × h). During the change into first of a launch the fraction is 0: the engine stays at its idle, the regulator's pedal at 1 (`sub_597780`, the target the launch speed). The port ran the free engine up on its full torque toward the launch speed and left at the torque of that speed.
4. **The driven wheels' inertia in the launch.** `sub_59D770`, at the start of each pass where the gear engaged changed, gives each driven wheel its wheel's inertia + ratio² × (engine + clutch inertia) × its share (½, ¼ in four-wheel drive), whatever the clutch: the launch in first too. The port left it out of the launch (the BMW at 8.5 m/s² instead of 7.0 on the launch's clutch).
5. **The pedals of a waiting car.** `sub_4318C0` sends a car of states 0 to 4 (the wait in the garage, the grid) to `sub_430FC0`, without the gearbox (`sub_421E40` is not called: the car stays in neutral until it leaves) nor the driving blocks, then to the same output smoothing as any car: the wait's throttle, brake and steering (0, 1 and 0; on a race's grid, the throttle of the blips) go into the (3, 2, 1)/6 histories, the brake never under the tick's request, and the histories' index moves on (the one the margin's smoothing reads too, `spec_speed` §3.3 e). At the green the brake thus falls to 0.5 then 0.17 (the game, 037 and 039); the port set it to 0 at once.

**Measure** (the port, 4 runs per car, the PC and the float build alike for the Hammer): the Hammer waits 0.4 s in neutral at the green, the engine at 1,100 rpm (the game too), reaches 0.5 m/s 1.19 s after the green (the game 1.23, before 0.15), runs at 3.37 m/s one second after it moves and 7.41 after two (the game 3.31 and 7.36, before 4.76 and 8.25). On its first lap, T1 45.7 km/h in two runs of four, with first gear at the second apex as the game's (48.1 and 48.4 in second in the other two), T2 86.9, T3 76.4, T4 100.9 (the game 45.7, 86.9, 76.4, 101.0); the lap 71.338 s (the game 71.350). The BMW (tyres S = 3, bars by spring) does not change on the track.

**Read, not ported yet: the AI's engine at idle** (ported on 23 November 2026: §37.2). A pass's torque (`sub_597450`, called by `sub_597890`) is the table's at the pass's pedal, with no idle logic (no `IdleThrottle`), and the end of a pass (`sub_598880`) holds an engine running with fuel at its idle (+0x3188, the mean of `IdleRPMLogic`) and at the top of its range, in neutral as in gear. The port takes the object's torque through the player's engine (`IdleThrottle` included) and does not hold the free engine: waiting in its garage, the player's car under the AI turns at 1,146 rpm (Hammer) and 4,083 (BMW) where the game's turns at 1,100 and 4,038, and the launch, which keeps the engine's speed, pulls 2.4 % harder (the BMW at 7.17 m/s² on the launch's clutch against 7.0 in the game, float build).

### 36.4 Port (rfvita, 23 November 2026)

`physics.c`: the bars' value (`arb`, which `ai_bars` and the front share of the tables' roll stiffness take), `ai_shape_set` (each tyre's curve of each compound, when the TBC is read) and `ai_tyre`; `launch_prepare`, `phys_player_launch` and `phys_player_to_ai` (the launch of the player's car's object); `request_gear` (the launch reset at each request); `ai_driveline` (the free engine's torque × the fraction, the engine's inertia on the driven wheels in the launch). `ai.c`: the draws of the player's vehicle at the session's load, before the field's; `wait_pedals` (the player's car waiting in its garage, the grid). Measures and checks: manual, "Player's car under the AI compared with the real game at Brianza_JR: the AI's anti-roll bars, the AI tyre's curve and the launch from neutral (the game's rule)".
## 37. The player's car under the AI at Brianza_JR: the object's pose at the switch, the AI's engine at idle (complement of 23 November 2026) [H]

Copy `p2_pit` (read: `sub_5A1290`, `sub_597890`, `sub_598880`, `sub_597FB0`, `sub_59F670`, `sub_595520`, `sub_595200`, `sub_59C540`, `sub_593310`, `sub_5780E0`, `sub_597450`, `sub_5974F0`, the stretch of `sub_5A1630` from 0x5A1D80 to 0x5A1E8D). Searched from the real game's recordings 039 (the BMW Sauber #09, `OWChallenge06`) and 037 (the Hammer #20, `SRGrandPrix05`) at Brianza_JR, the player's car handed to the AI in its garage.

### 37.1 The object's pose at the switch, and why the PC's object fell asleep [H]

**The fault.** On the PC only, the BMW handed to the AI before its engine had started kept its engine off until the green (then 1.1 s more before it moved): its object fell asleep (§12) at a creep of 0.0002 m/s, where the game's creeps at 0.0010 and the float build's at 0.0013.

**The frozen position.** This is no rule of the evaluation at 53 bits. The object's position (+0x2888, its CG) is a float moved by h × velocity at each pass (`sub_598880`): at x ≈ 328 m the float's step is 3.05·10⁻⁵ m, so a step h·v under its half (v < 0.0018 m/s along x at 1/120 s, 0.0009 along z at 242 m) does not move the CG any more. With the CG frozen, the anchor springs of the stopped wheels (§23, 40,000 N/m) keep their force, and the velocity converges to (slope + springs) / dampers (4 × 3,000 N·s/m): the creep the game shows (0.0009; 0; −0.0005 in the car's axes, the position still to the millimetre) and the port too. Its value depends on the step where the CG froze, so on the transient after the switch.

**The game's rule: the object is posed by its CG at the full model's whole-car CG.**
- `sub_593310`, at each step of the full model, writes the object's position as the body's CG + R × o (o: the car's field +0x1E30, the whole car's CG aimed at less the body's): the whole car's CG, not the AI's own CG.
- `sub_59F670` (the switch to the AI) reads the object's point R (`sub_595520`, `sub_595200`: R.y = the mean over the two front wheels of the wheel's height +0x10 less the loaded radius +0xA0), moves it back by v × ((step + 8) mod 9) / 360 and poses the object by `sub_59C540` without setting it on the ground, which finds the same R again: the object's CG falls on the whole car's CG, moved back.
- The preparation (`sub_5A1630`, 0x5A1E07 to 0x5A1E71) gives an AI vehicle's object the model's offset +0xAF8 = −(its own CG); for the player's vehicle, +0xAF8 less o: the model of the player's car under the AI is drawn at CG − R × (the whole car's CG), where the full model was; the collision segments (`sub_594660`) are expressed in that same frame.
- The object's wheels, body and contacts hang from its CG with the AI's geometry (its own CG): the object therefore starts at its equilibrium, within a few millimetres (the BMW at 0.0128 / 0.0155 m of compression against 0.0157 / 0.0199 at rest, a bounce of 0.03 m/s; the Hammer at 0.0847 / 0.0912 against 0.0861 / 0.0935).
- On the way back (`sub_59F670` to the full model), `sub_59C540` poses the full model as a block on the object's position (`sub_56AF30`): its whole-car CG at the object's CG.

**The port before** (until 23 November 2026) gave the object the full model's frame: its own CG (the AI's) 2.3 cm under the whole car's CG for the BMW F1 2007 (1.6 cm over it for the Hammer), so the object 2.4 cm too deep in its springs, a bounce of 0.37 m/s upward (the game 0.03), and its sideways speeds went over the freezing threshold: on the PC (the full model's velocity at the switch in double: 8.7·10⁻⁴ m/s along x) the CG crossed four steps along x and froze at the springs' equilibrium (0.0002 m/s: asleep); in float (−2·10⁻⁵ m/s) it froze at once (0.0013 m/s: awake). With the game's pose: 0.0018 m/s on the PC, 0.0012 in float, the engine running 1.68 s after the switch in both (the game 1.72).

Left: the Hammer still starts 5 mm above the game's pose (0.0794 / 0.0864 against 0.0847 / 0.0912); the difference lies in the full model's height at rest in the garage, not read.

### 37.2 The AI's engine at idle [H]

- **No idle logic.** A pass's torque (`sub_597450`, called by `sub_597890` at the pass's pedal +0x2934) is the object's table at that pedal: no `IdleThrottle`, no limiter in the torque.
- **The pass's pedal** (`sub_5A1290`): at each pass the call's pedal; above the bottom of the limiter's band (+0x3180: the stored limit +0x317C less the larger of RevLimitLogic × 0.5 and 0.01), held to at most (+0x3184 − speed) / (+0x3184 − +0x3180), never under 0, speeds in rad/s; during a change the regulator of `sub_597780` replaces it. The torque, the tank, the launch and the recorder read it.
- **The hold** (`sub_598880`): an engine running with fuel, in neutral as in gear, is held at its idle +0x3188 (the mean of `IdleRPMLogic`) below and at the top of its range + the boost's step above; in neutral it first turns on the pass's kept torque × h / (engine + clutch inertia). With no pedal it therefore comes back to its idle.

**The port before** took the object's torque through the player's idle logic (`IdleThrottle`) and a limiter of its own (the pedal times the band's share, in rpm), and held the free engine at nothing but 0.3 × the bottom of `IdleRPMLogic`: waiting in its garage the Hammer turned at 1,146 rpm and the BMW at 4,083 (the game 1,100 and 4,038), and the launch, which keeps the engine's speed, pulled harder (the BMW at 7.18 m/s² on its clutch against 7.00).

**Measure** (4 runs a car and a build, the PC and the float build alike): the waiting revs 1,100 and 4,038 rpm as the game's; the BMW at 7.02 m/s² on its clutch (the game 7.00), the Hammer at 2.87 (the game 2.90, before 2.81). The field's cars waiting in their garages: the BMW at 4,037 rpm (4,009 before); on a race's grid the rTrainer is held at its idle, 1,150 rpm, between its blips (1,247 before).

### 37.3 Port (rfvita, 23 November 2026)

`physics.c`: `phys_player_to_ai` (the object posed by its CG at the whole car's CG, `pl_shift`), `phys_player_from_ai` (the way back), `phys_player_shift` and `phys_wheels` (the model drawn in the full model's frame); `engine_output` (the table at the pass's pedal), `ai_call_passes` (the pass's pedal held under the limiter's band in rad/s, `ai_lo_w`), `ai_driveline` (the free engine held at the idle and the top). `ai.c`: `pose_model` (the drawn poses of the player's car under the AI). Measures: manual, "Player's car under the AI at Brianza_JR: the object's pose at the switch (the game's rule)" and "The AI's engine at idle (the game's rule)".

## 38. The AI's launch in rad/s (complement of 27 November 2026) [H]

Copy `p2_pcprec` (read: `sub_5A1630` at 0x5A2E09-0x5A2F65, `sub_598880` at 0x598BCF-0x598CF7, `sub_597780`).

- **The launch speed** (+0x3174), drawn when the object is prepared: the shared table's next u times (the top of
  `LaunchRPMLogic` less its bottom) plus the bottom, both as the engine's reader keeps them (doubles in rad/s: rpm x
  pi / 30; the constructor's 300 and 400 rad/s without the key), stored as a float; then, compared with the idle
  (+0x3188): the idle when it is above it; else, compared with the stored limit (+0x317C): the limit when it is below
  it. The clutch fraction (+0x323C) set to 1, the clutch's rate as §19.
- **The ceiling** (+0x3244): the stored limit (+0x317C) times `UpshiftAlgorithm`'s first value (the reader's double),
  stored as a float; with its second value above a threshold the game takes instead that value plus the `RevLimit`
  setting's steps above its base (step x setting, through base + step x setting - base): not followed further.
- **At the end of a pass in first with the launch flag** (+0x3237, §36.3): c += rate x pass, at most 1; N* = (N_L -
  idle) x pedal + idle, stored as a float; an engine above N*: speed + (T(speed, 0, intake) x max(1 - pedal, c)) x
  (+0x3170 x pass), +0x3170 the object's 1 / (EngineInertia + ClutchInertia) kept as a float, no lower than N*; else the
  speed kept; then the ceiling +0x3244 above it; at or under the coupled speed (+0x30F0) the launch ends (flag 0, c 1,
  the speed the coupled speed). Every speed in rad/s, compared as floats.
- **The change's regulator** (`sub_597780`): into first with the launch flag, its target is +0x3174 itself.

**Port before** (until 27 November 2026): the launch speed drawn in rpm across the file's rpm, held to the idle's rpm then
to the limit's in rpm in turn (both tests), and divided by its float 30 / pi at each use (the launch, the regulator's
target, the grid's wait, `phys_ai_rev_speeds`); the ceiling 0.975 x the limit in rpm over that float; the run-down's
torque x factor x pass over the inertias' sum. In rpm the two speeds part by the last bit of the float in about 29 % of
the draws (the rF3's 300 to 400 rad/s).

**Port** (27 November 2026, both machines): `physics.c` `launch_prepare` (`launch_w` in rad/s, the game's holds),
`ai_mark` (`ai_lim_w` +0x317C, `ai_up_w` from it, `ai_inv_i` +0x3170), `ai_engine_follow`, `ai_driveline`'s regulator,
`request_gear`, `phys_ai_rev_speeds`.

## 39. The braking walk on a line other than the dry one, the walk's line during a line change, the vertical curvature's inputs (complement of 27 November 2026) [H]

Copy `p2_aicurv` (read: `sub_41C290`, `sub_554130`, `sub_5541B0`, `sub_432760`, `sub_41A430`, `sub_41A470`, `sub_41A620`,
`sub_41E7A0`, `sub_41F0F0`, `sub_59A3F0` and `sub_59A800` with their disassembly, `sub_4215B0` and `sub_424570` in
disassembly, `sub_429D50` (its start, 0x429D50 to 0x429EE5, in disassembly, and its loop), `sub_423890`, `sub_425CC0`,
`sub_431EB0`, `sub_431CC0`, the writes of +0xB8 and +0xBC, the tick's store at 0x431A75).

### 39.1 The corner speed of the walk's next points [H]

- **The step to the next point** (`sub_4215B0`; the current point, the walk's line, three outputs, the wanted branch):
  it returns the point's next (+0x198), or its pit branch's point (+0x19C) when the wanted branch is that one's; then the
  lateral output is the current point's own dry line curvature (+0xB8; the float maximum when +0x140 is zero) and the
  two other outputs are not written. Otherwise the lateral output is the mean of three lateral curvatures of the walk's
  line, the next point's next, the next point and the current point (the next point's own when it has no next): the dry
  line's (+0xB8) for the line 8, the outside's (+0x10C) for 9 and 10, the inside's (+0x110) for any other value (6, 7
  and every value the switch does not list). It also writes the current point's vertical curvature and gravity of that
  line (+0xBC and +0xC0 to +0xC8, +0x114 and +0x11C to +0x124, +0x118 and +0x128 to +0x130).
- **The next point's corner speed** (`sub_424570`, with the next point and the lateral output): `sub_59A3F0` on the
  next point's **dry line** vertical curvature (+0xBC), its dry line gravity (+0xC0) and its grip (+0xCC), with the
  line's lateral curvature, whatever the line. The vertical curvature and the gravity `sub_4215B0` returned are not
  read for it (the slot of the vertical one takes the segment's factor further on).
- **The walk's first point** (`sub_429D50` before its loop) reads the line's own three values: for 7 and 6 the inside's
  mean lateral curvature (+0x110; 6 without a neighbour: 1 / (1/κ − 3.5)), vertical curvature (+0x118) and gravity
  (+0x128); for 9 and 10 the outside's (+0x10C, +0x114, +0x11C); for any other line the dry line's (+0xB8, +0xBC, +0xC0).
- **The segments' deceleration** (`sub_59A800`) reads the current point's dry line values (its own lateral curvature
  +0xB8, not averaged, +0xBC, +0xC0, +0xCC), table C (+0x36A8) for the capacity, A (+0x3628) for the braking and the
  deceleration table (+0x3768): the port's.
- So on the inside or the outside only the walk's first point takes that line's crest and banking; every later point is
  planned on the line's corner but on the dry line's ground.

### 39.2 The walk's line during a line change [H]

At its start (0x429E2D to 0x429E61) `sub_429D50` takes the car's line (+0x58F0) and, while a line change fades in (the
weight +0x5AA4 above 0): when the old line (+0x58FC, which `sub_423890` sets to the line it replaces, only when no fade
runs) is 8, the line itself; else, when the line is 8, the old line. Then a line of 12 is walked as 7 (the test is on
the line itself, after the substitution). The walk's learned speed offsets test the line itself (+0x58F0 = 8). A car
coming back to the dry line thus walks the line it leaves until the fade ends; a car leaving it walks the new line at
once. (`sub_423890` refuses, with one driving line, every line but 8 outside the caution's modes 21 and 22 and the
safety car's flag: at Montreal or Brianza_JR a car of the field keeps the line 8.)

### 39.3 The vertical curvature's inputs (read again, measured)

- Read again, equal to the port (§15.1): the three ground searches of `sub_41C290` (`sub_554130` for the previous and
  the next line points, `sub_5541B0` for the middle with its normal; from the point, 1 m up, 10³⁷ down, the point's last
  triangle tried first), the probes at ±45° from the middle's ground height, the frame, the two circles (`sub_41A620` in
  double) and their signs; the line points E from wp_pos + wp_perp × wp_path[0] (`sub_41E7A0`), the inside and outside
  from `sub_432760`. `sub_41F0F0` sets the x87's precision to 53 bits around the line adjustment and the geometry and
  restores it after. The weight: `sub_59A3F0`'s load C_L′ v² − m (κ_v v² + g_n) (disassembly), the whole κ_v.
- Measured in the port (diagnostic build, never committed) at Montreal's turns 3-4: the crest of waypoint 136 (κ_v
  0.00083 1/m) is the ground's own, the road falling 1.39 then 1.87 cm per metre over its two 5.2 m segments; the three
  points on asphalt (no `Sink`), on triangles that overlap no other (no flag); the curvature of the three heights
  0.00071 to 0.00075 1/m with the three points moved from −20 to +20 cm across the line. No reading halves it.

**Port** (rfvita, 27 November 2026): `ai.c` `plan_walk` (the next points' corner speed on the dry line's geometry with
the line's lateral curvature, `line_side_next`), `walk_in` (`WalkIn.gline`, the walk's line during a fade).
