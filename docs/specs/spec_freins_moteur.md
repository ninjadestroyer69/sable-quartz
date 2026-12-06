# Clean-room specification — Brakes, engine and aids on the physics side (the player's car, rFactor 1.255)

12 November 2026. Spec of phase 1 of the plan of `spec_physique_inventaire.md` (§6.2, §7.2) for the components §4.11, §4.15, §4.17 and §4.18. It serves to port the laws into the port's current integrator (a single body, Euler, 360 Hz).

**Sources.**
- `rFactor.exe` 1.255: private copy `p1_frmot/rf.i64`. Queries `p1_frmot/q.py`, outputs `p1_frmot/o1.txt` to `o8.txt`.
- Decompilations already extracted by the inventory, read for the behaviour: `physinv/dec/engine_slow.txt` (`sub_572E80`, `sub_569330`), `prep.txt` (`sub_57F6F0`, `sub_5A9E80`, `sub_56C1B0`), `drive.txt` (`sub_573720`, `sub_56C800`), `inputs.txt` (`sub_57BE30`, `sub_577170`), `eng_read.txt` (`sub_5AAD90`), `hdv_read.txt` (`sub_5A9470`, `sub_5AA540`).
- The player's files, read without modification: `AE86_N2.hdv` and `AE86_N2_Engine304.ini`; `NSC06_Centennial.hdv`, `NSC06_engine.ini` and `NSC06_Upgrades.ini`; `Hammer.hdv`, `Hammer_engine.ini` and `Hammer_Upgrades.ini`; the TBC of these cars.
- Port: `game/physics.c` and `race.c`, read without modification. The functions are cited by their name.

**Conventions.**
- The `sub_XXXXXX`, addresses and offsets are landmarks. No code of the exe is reproduced.
- "Car" = the player's physics object (`dbl_B1AF30`). "Wheel i" = car + 0x448 + 0x600·i; wheels 0 FL, 1 FR, 2 RL, 3 RR.
- Frame of the game and of the port: x to the left, y up, z towards the rear. ẑ is the body's z axis.
- ω_m: engine revs (rad/s). γ: throttle. B: brake. Temperatures in kelvins in the game (T + 273.16); the port keeps the brakes in kelvins too since 27 November 2026 (`spec_multicorps` §27; it held them in °C before).
- dt = 1/360 s, the player's fixed step.

**Notes cited, not copied.**
- `spec_aides.md`: effective levels of the aids (§1.2), penalties (§2), Steering Help (§3), Brake Help (§4), Stability Control (§5), Spin Recovery (§6), Autopit (§7), order in `sub_57BE30` (§12).
- `spec_reglages.md`: A.2 (engine braking map), D §7 (fuel, multipliers `Fuel Consumption Multiplier` and `PlayerFuelMult`).
- `spec_integrateur.md`: §3.5 (brake and clutch locks), §5 (slow quantities).
- `spec_pneu_joueur.md` (written in parallel): outputs of the tyre used here, named without being redefined:
  - **g_i**, the grip share of wheel i (wheel + 0x15C, at most 1);
  - **r_i**, the tyre's base radius (wheel + 0x244);
  - **Fmax_i**, for the launch control only.
- `spec_transmission_joueur.md` (to be written): clutch, input shaft, `ClutchFriction`, lift and blip, differential.

---

## 0. What to remember

1. **Brake fading: the port does not have the game's law.**
   - The useful brake torque is `BrakeTorque` × a factor f(T). f is 1 in the optimum range. It goes down in a half-cosine to 0.5 at the cold and hot bounds, then stays at **0.5** beyond.
   - The 18 HDV that give `BrakeResponseCurve` have **no fading** in the port today. The AE86 is one of them: its cold brakes (below 40 °C) have only **half** the torque in the game.
   - For the 14 others (NSC, Hammer…), the port's law 1/(1 + d⁴) is too gentle. Example NSC and Hammer: 86 % at 20 °C instead of 98.5 %, 72 % at 600 °C instead of 92 %.
2. **Heating and cooling of the brakes.**
   - The heat comes from |ω_wheel| × (applied torque − `FrictionTorque`).
   - The ambient is the air/track mean, not 20 °C. The ducts act **with the speed**, not on the base term.
   - The coefficients are given for the thickest disc. They are divided by the current thickness.
   - Only the **forward** speed cools.
3. **Engine torque.**
   - The game resamples the curve every 8 rad/s (about 76 rpm), from 0 to 2 × the last point. It interpolates in this table and **extends it in a straight line** beyond the last point. The port freezes the value.
   - Near 0 rad/s, the "closed throttle" share is brought linearly to 0.
   - The general multipliers (`GeneralTorqueMult`, `GeneralPowerMult`, `GeneralEngineBrakeMult`, `TorqueCurveShift`) follow a bell law around the revs of maximum power. They come only from the upgrades.
   - The engine torque reacts on the body, around its longitudinal axis. The port does not have this reaction.
4. **Throttle chain, in order:**
   - engine braking map;
   - aids: Brake Help, traction control, floor of Stability Control;
   - rev limiter: a **min**, not a product;
   - speed limiter, on the speed deduced from the engine revs;
   - idle, **without hysteresis**;
   - starter;
   - final factor: ignition, and misfires when less than 0.9 L of fuel is left.
5. **Starter.**
   - At loading, the engine is stopped and the ignition off.
   - Starting has a delay `StarterTiming`. It requires neutral or the clutch fully down. Then the revs rise to idle in 1/9 s.
   - The automatic restart after a stall happens only with `OnboardStarter`, and only if no "Starter" key is bound.
   - The port, for its part, puts the revs back to idle at once.
6. **Aids.**
   - **ABS**: two modes. With `ABS4Wheel=0` (AE86), a single factor for the 4 wheels, drawn from the minimum of the g_i and **not capped at the top**. With 1, one factor per wheel, clamped to [0; 1]. The ABS acts at each step, whatever the sign of the slip.
   - **Traction control**: at level 2, it takes the **mean** of the two levels of the HDV.
   - Stability Control, Spin Recovery, Steering Help and Brake Help are missing from the port (`spec_aides`).
7. **Mass.** Total mass = `Mass` + 0.74 kg/L × fuel + penalties of the aids, recomputed **at each step**.
   - The 0.5 kg of the tank body are already in `Mass`: they must not be added.
   - The port takes 0.742 kg/L, without penalties, and recomputes the mass at 60 Hz.
   - The tank is a body on a spring, far from the CG. Full, it adds about 14 % of yaw inertia to the AE86 (tank behind the rear axle), 7 % to the NSC, 2 % to the Hammer. The port ignores it; a point mass fixed at the anchor approaches it well (§5, §7.2).
8. **Reading.** The engine reader also reads the `[ENGINE]` sections of the merged HDV (base and upgrades, for example `HDV=[ENGINE]` then `GeneralTorqueMult*=1.5`). This remainder of phase 0 conditions the multipliers (§2.1).

---

## 1. Place in the step and rate

Reminder of `spec_integrateur` §1–§5: a step = commands (`sub_57BE30`), midpoint loop, then slow quantities at fixed dt.

| Law | Landmark | Rate | Data read |
|---|---|---|---|
| Torque table, brake constants, penalty masses | `sub_57F6F0`, `sub_5A9E80` | preparation (loading, settings) | files |
| Final throttle, limiters, idle, starter | end of `sub_57BE30` → `sub_577170` | once per step, before the integration | revs, fuel, wheel speeds at the start of the step |
| Brake capacity of each wheel | end of `sub_57BE30` | once per step, frozen for the step | f(T) computed after the previous step |
| Aids (ABS, traction control, Stability, Spin Recovery, Steering and Brake Help) | `sub_57BE30` | once per step | g_i of the last evaluation |
| Engine torque and reaction on the body | `sub_573720` → `sub_56C800` | at each stage, at the revs of the **start** of the step | final throttle |
| Fuel, mass of the tank, oil, water, pressures, life | `sub_572E80` | **after** the loop, fixed dt | final throttle, revs, body speed |
| Temperature, wear, fading and inertia of the brakes | `sub_569330` | **after** the loop, once per wheel, after the thermals of the tyres | torque applied at the last stage, speed of the carrier |

Order after the loop (`sub_581500`): `sub_572E80`, then the thermals of the 4 tyres (`sub_571920`), then the 4 brakes (`sub_569330`).
- For the front brakes, the speed read is that of the wheel's upright.
- For the rear brakes, it is that of the rigid axle if there is one, otherwise of the upright.

---

## 2. Engine

### 2.1 Reading (§4.15.1)

**Reader** `sub_5AAD90`.
- It is called for each `[ENGINE]` section of the merged HDV, in the file's order.
- It reads the same 44 keys as in an engine file.

**Nested loading** (`sub_5A9DA0`).
- The line `Normal=` (without plate) or `RestrictorPlate=` (if the GDB key `RestrictorPlate` is true, yes or 1) opens the engine file (name + `.INI`, searched from the HDV's folder).
- The file is read by this same reader, **at the place of the line**.
- A key written before this line is therefore overwritten by the file; a key written after it wins. A key missing from the file keeps its current value: nothing is reset to the defaults between two loadings.

**`[ENGINE]` sections of the upgrades.**
- The `HDV=` lines of the upgrades carry their own header, for example `HDV=[ENGINE]` then `HDV=GeneralTorqueMult*=1.50` (Hammer, "GT Engine"). The engine reader therefore reads them again with the operators.
- Without `Normal=` in these lines, the file is not reloaded and the table `RPMTorque` stays the same.
- With `Normal=` (NSC "SuperSpeedway": `NSC06_restricted_engine`), the new file is read on top.

**Table `RPMTorque`.**
- Each line adds a point (rpm → rad/s, closed-throttle torque T₀, full-throttle torque T₁), without sorting.
- The number of points is written only if the section contains at least one.

**Units and operators.** The keys in rpm or in °C are converted at the reading (× π/30, + 273.16). With an operator (`*=`, `+=`…), the operation is done **in the file's units**, then the value is converted again. Keys concerned: `IdleRPMLogic`, `LaunchRPMLogic`, `RevLimitLogic`, `LifetimeEngineRPM`, `BoostEffects[0]`, `OptimumOilTemp`, `LifetimeOilTemp`.

**Settings of the engine file** (range reader `sub_5B5140`).
- `RevLimitRange` / `Setting` are converted into rad/s.
- The number of notches is max(1; n): a range with n = 0 counts 1 notch. It is the case of the Hammer (6,200, 100, 0) → 6,200 rpm.
- The notch is clamped to [0; n − 1].
- `EngineBoostRange` / `Setting` and `EngineBrakingMapRange` / `Setting` follow the same rule.

**Defaults of the constructor** (`sub_5AA540`), in internal units:

| Key | Default | Port today |
|---|---|---|
| `EngineInertia` | **none** (field not set; the 29 installed engines give it) | 0.2 |
| `IdleThrottle` | 1.0, clamped to [0; 1] at the reading | 0.5, and × 0.01 if > 1 (no file is > 1) |
| `IdleRPMLogic` | (100; 200) **rad/s**, that is 955 and 1,910 rpm | (900; 1,100) rpm |
| `FuelConsumption` | 4.4·10⁻⁵ | 5·10⁻⁵ |
| `FuelEstimate` | 1.0 | — |
| `RevLimitLogic` | 15.708 rad/s (150 rpm) | 150 rpm |
| `RevLimitRange` | setting without a range: min 0, step 0, 1 notch → 0 | 7,000 rpm |
| `SpeedLimiter` | **1** (the limiter exists) | not read |
| `OnboardStarter` | 1 | not read |
| `StarterTiming` | (1.4; 0.4; 1.5) s | not read |
| `OptimumOilTemp` | 373.16 K | 100 °C |
| `CombustionHeat`, `EngineSpeedHeat`, `OilMinimumCooling` | 75; 0.0017; 0.0007 | the same |
| `OilWaterHeatTransfer` | (0.0055; 0.000055) | the same |
| `WaterMinimumCooling`, `RadiatorCooling` | 0.002; (0.00047; 0.00019) | the same |
| `GeneralTorqueMult`, `GeneralPowerMult`, `GeneralEngineBrakeMult`, `TorqueCurveShift` | 1 | not read |
| `BoostEffects`, `BoostTorque`, `BoostPower` | 0 | not read |
| `RamEffects` (4 values); `RamCenter`; `RamDraftMult` | 0; (0; 0.25; 1.5); 1 | not read |
| `LifetimeEngineRPM`; `LifetimeOilTemp` | (1,750 rad/s; 50); (393.16 K; 4) | not read |
| `LifetimeAvg`; `LifetimeVar` | 10,000 s; 3,600 s | not read |
| `LaunchEfficiency`; `LaunchRPMLogic`; `LaunchVariables` | 0; (300; 400) rad/s; 7 | `LaunchRPMLogic` for the AI |

**`SpeedLimiter` in the installed files.**
- AE86 and NSC write `SpeedLimiter=0` in the `[ENGINE]` section of the HDV, **before** `Normal=`. Their engine file does not have the key: the value stays 0, hence no limiter.
- The Hammer does not have the key in the HDV, and its engine writes `SpeedLimiter=1`.

**Certainty:** high (reader read, constructor read, nested call read).

### 2.2 Torque table (§4.15.2, preparation)

At the preparation of the physics (`sub_57F6F0`), the game builds a regular table.

1. ω_d = ω of the last point of `RPMTorque`.
2. N = 2 + ⌊ω_d / 4⌋ entries. Entry k is taken at ω = 8k rad/s, hence up to about 2·ω_d.
3. For each entry, `sub_5A9E80` gives (T₀, T₁) at the revs 8k, with boost and ram at 0 (§2.3). The table keeps **T₀ and D = T₁ − T₀**.
4. ω_cap = 2·ω_d serves as the cap of the torque computation (§2.4).

**Value (T₀, T₁) at revs ω** (`sub_5A9E80`):
1. ω′ = ω / `TorqueCurveShift` (if the key ≠ 0).
2. Linear interpolation between the two points of `RPMTorque` that frame ω′.
   - Below the first point, the game extends the first segment; beyond the last, the last segment. It is a **linear extrapolation** on both sides.
   - With a single point, the value is constant. Without a point, T₀ = T₁ = 0.
3. If `GeneralEngineBrakeMult` ≠ 1: T₀ × mult if T₀ < 0; T₁ × mult if T₁ < 0 **and** ω′ < 200 rad/s.
4. If T₀ > T₁, both take their mean.
5. General multipliers (§2.3), on T₁ only.

### 2.3 General multipliers, `TorqueCurveShift`, boost and ram (§4.15.3–4.15.4)

Only if `GeneralTorqueMult` (M_T) or `GeneralPowerMult` (M_P) ≠ 1, and only if T₁ > 0.

1. On the **raw** points of the file (revs not shifted), ω_T is the revs of the maximum T₁ and ω_P that of the maximum T₁·ω (maximum power).
2. σ = ½·(ω_P − ω_T + 0.12·ω_P).
3. G = exp(−(ω′ − ω_P)² / (2σ²)), with ω′ the shifted revs of §2.2.
4. Factor:
   - below the revs of power (ω′ ≤ ω_P): 1 + (1 − G)·(M_T − 1) + G·(M_P − 1);
   - above: 1 + G·(M_P − 1).
5. T₁ ← factor × T₁.

M_T therefore acts far from the power peak, on the low-revs side, and M_P around the peak. Above the peak, the effect falls off in a bell.

**Boost and ram** (P4, FBMW07 and Form06 only; the keys are zero elsewhere).
- b is the notch of the setting `EngineBoost`, an integer (`sub_56C1B0`), 0 without a range.
- v_r is the intake speed, car + 0x2900, set by the aero (`sub_5765D0`). It is 0 as long as `RamEffects` is zero.
- At the step (§2.4), if T₀ + D > 0, the full-throttle share becomes D′ = (T₀ + D)·(1 + b·`BoostTorque`)·(1 + v_r·`RamEffects[0]`) − T₀.
- Then D″ = D′ + ω·b·`BoostPower` + (ω/8)·v_r·`RamEffects[1]`. The values are those after the unit conversion of the reading. The ram term keeps this factor 1/8 in the code.
- With b = 0 and v_r = 0, all this is neutral. The port can keep the fields at 0 until phase 4.

### 2.4 Torque at the step, reaction and inertia (§4.15.2)

**Reading of the table** (`sub_56C800`).
- x = ω/8, i = ⌊x⌋ (rounding to the nearest of x − 0.5, which amounts to the floor), t = x − i.
- T₀(ω) and D(ω) are interpolated linearly between the entries i and i + 1.
- Torque = T₀ + γ·D, plus the terms of §2.3.

**Torque at the revs of the start of the step** (`sub_573720`, calls at 0x573859 to 0x5738F0).
- The revs are first capped: ω_c = min(ω_m; ω_cap).
- **ω_c > 2 rad/s**: T = T₀(ω_c) + γ·D(ω_c).
- **0 ≤ ω_c ≤ 2**: T = γ·D(ω_c) + T₀(ω_c)·ω_c/2. Only the closed-throttle share is brought linearly to 0; at ω = 0 γ·D(0) remains.
- **−2 ≤ ω_c < 0**: T = T₀(|ω_c|)·ω_c/2, without throttle.
- **ω_c < −2**: T = −T₀(|ω_c|), which opposes the rotation.

**Reaction on the body.**
- The same torque is added to the body around its z axis: body torque += (T + shaft friction)·ẑ.
- The shaft friction is the term `ClutchFriction` of the input shaft (`spec_transmission_joueur`). Without it, add T·ẑ alone.

**Inertia.** The engine's own inertia is `EngineInertia` alone. `ClutchInertia` belongs to the input shaft, on the gearbox side (`spec_transmission_joueur`).

**Rate.** The torque is read at the revs of the start of the step, for both stages. The revs are then integrated with the clutch, in the system of the locks (`spec_integrateur` §3.5).

### 2.5 Throttle chain (§4.15.5, §4.18)

Order in `sub_57BE30` then `sub_577170`. γ is the value of car + 8, read afterwards by the engine and by the consumption.

1. Pedal after the ramps (`spec_reglages` B), exchange of Auto Reverse and Autopit (`spec_aides` §7–§8).
2. Engine braking map (`spec_reglages` A.2).
3. Brake Help (`spec_aides` §4): can lower γ.
4. Launch control (P4, §2.10).
5. **Traction control** (§4.2).
6. **Floor of Stability Control**: γ ← max(γ; min(1.75|k|; 0.175)) when the correction is active (`spec_aides` §5). It comes after the traction control.
7. Lift and blip during a shift (`spec_transmission_joueur`).
8. **Rev limiter.**
   - ω_lim = value of `RevLimitRange`/`Setting` (rad/s) + b·`BoostEffects[0]`; L = `RevLimitLogic` (rad/s).
   - If ω_m > ω_lim − L/2: γ ← min(γ; max(0; (ω_lim + L/2 − ω_m)/L)).
9. **Speed limiter**, if it is engaged (car + 0x278D) and a gear is engaged.
   - v_m = |r̄·ω_m / ρ|, where ρ is the overall ratio of the engaged gear and r̄ the mean of the r_i of the driven wheels (½ for 2 wheels, ¼ for 4).
   - γ ← min(γ; max(0; (V_p − v_m)/k)), with V_p the lane's limit (`flt_9D4B6C`, `RacePitKPH`/3.6).
   - k = 0.5 m/s if the car has `SpeedLimiter` = 1; k = 1 m/s otherwise. The second case happens only if Autopit forces the limiter on a car that does not have one (`spec_aides` §7.2).
   - The speed is therefore the one the engine revs give, not the body's.
   - The message "Your speed limiter is on but…" is shown once.
10. **Idle**, if ω_m < idle₁:
    - if ω_m ≤ idle₀, floor = `IdleThrottle`;
    - otherwise, floor = `IdleThrottle`·(idle₁ − ω_m)/(idle₁ − idle₀);
    - γ ← max(γ; floor). **No hysteresis.**
11. Starter and stall (§2.6).
12. Partial failure (P4, §2.9): γ multiplied by a noise.
13. **Final factor** (`sub_56BED0`), γ ← γ × φ:
    - φ = 0 if the ignition is off (car + 0x278E);
    - φ = 1 if the fuel F ≥ 0.9 L;
    - φ = 0 if F = 0;
    - otherwise φ = min(1; (F + 0.1) + 1.5·n(t)). n(t) is a noise in [0; 1], interpolated linearly in the table `flt_B23C54` at the session time × 4 (`sub_56BE70`). These are the **misfires** at the end of the tank.

The speed limiter and the idle come after the traction control and Stability Control: an idle floor can exceed a cut of the limiter.

### 2.6 Starter and stall (§4.15.5)

**State at loading** (`sub_57F6F0`):
- revs 0, ignition off, starter timer at 0;
- `OnboardStarter` and `StarterTiming` copied into the car.

**Running the starter** (`sub_56BDD0`, argument "immediate"):
- the ignition goes to 1;
- if ω_m < idle₀:
  - immediate: ω_m ← idle₀;
  - otherwise, the timer starts at t_s = `StarterTiming[0]` + `StarterTiming[1]`·n + `StarterTiming[2]`, where n is a draw from the table `flt_B24054`, centred and probably normal.

**Who runs the starter:**
- getting into the car from the monitor (`sub_4BC3B0` → `sub_595480`): with a delay;
- replacement on the grid in phases 3 and 4 (`sub_47FA60`), and placement of a moving car (`sub_5780E0`): immediate;
- the "Starter" key (`sub_461870`): with a delay, if the condition C below is true.

**Condition C** (`sub_56BD50`), all at once:
- engine life > 0;
- fuel > 0;
- ignition at 1;
- `OnboardStarter` = 1, **or** car in the pit lane (vehicle byte + 10152) at less than 1 m/s.

**Automatic restart**, in `sub_577170`, when ω_m ≤ idle₀/128 and the timer is ≤ 0:
1. It also takes:
   - the session not being in phase 2 (grid cinematic);
   - the global flag `byte_AB8ADC` being zero;
   - the command "Starter" **not being bound** (`sub_4A4C60` on `unk_AB4D70`): a player who has a Starter key must use it;
   - the condition C being true.
2. With the automatic gearbox going down (`Shift Mode` 2 or 3), the game asks for neutral.
3. If a gear is engaged and the clutch is not fully down: the timer goes below 0; at −3 s, message "Select neutral or disengage clutch to start engine". Otherwise, the starter is run with a delay.

**Starter running** (timer > 0), at each step:
- the timer loses dt;
- when it goes below `StarterTiming[2]` with ω_m < idle₀/128, the starting sound plays;
- when it reaches 0:
  - neutral or clutch fully down: the message is cleared and ω_m ← ω_m + 9·idle₀·dt, without exceeding idle₀. The timer stays positive for a moment until idle₀ is reached: the rise takes at most 1/9 s, helped by the engine's torque;
  - otherwise, nothing: it has to go through the stall condition again.

**Stall.** There is no "stalled" state. The engine stalls when the clutch brakes it down to about 0. The threshold idle₀/128 serves only the starter.

### 2.7 Heat: oil, water, pressures (§4.15.7, `sub_572E80`, after the step)

Temperatures in K. T_a = air temperature of the session (`flt_B24564` + 273.16).

1. q = fuel flow of the step, without the session's multipliers: q = `FuelConsumption`·γ·|ω_m|·(1 + b·`BoostEffects[1]`)·(1 + v_r·`RamEffects[2]`). q = 0 if the tank was empty at the start of the step.
2. k_ow = `OilWaterHeatTransfer[0]`, plus `OilWaterHeatTransfer[1]`·|ω_m| if T_oil > `OptimumOilTemp` − 10.
3. Q = k_ow·(T_oil − T_water), with the values of the start of the step.
4. T_oil ← T_oil + dt·[`CombustionHeat`·q + `EngineSpeedHeat`·|ω_m| + `OilMinimumCooling`·(T_a − T_oil) − Q].
5. v_e = forward speed of the body (−v·ẑ) if it moves forward; 0.2 × the backward speed if it reverses.
6. T_water ← T_water + dt·[Q + (`WaterMinimumCooling` + k_rad·v_e)·(T_a − T_water)].
   - k_rad = `RadiatorCooling[0]` + `RadiatorCooling[1]` × value of the radiator setting (`sub_56A200`).
   - k_rad is recomputed when the setting changes in the pits, and by the damage (`sub_5722A0`, `sub_572530`).
7. Oil pressure p_o, first order at 4 s⁻¹ towards 0.5358549·|ω_m|. If T_oil (new) > T_opt, the target is × max(0; sin(π·T_opt/(2·T_oil))).
8. Water pressure p_w, the same form towards 0.301625·|ω_m|. If T_water > 373.16 K, the target is × max(0; sin(π·373.16/(2·T_water))). For the display only.

**Initialisation**: T_oil = ½(T_a + T_opt), T_water = T_a, pressures at 0.

### 2.8 Fuel (§4.15.7)

Law described in `spec_reglages` D §7.1, confirmed:
- factor E = `PlayerFuelMult`·M_f·dt, set at the preparation (`flt_AAE294` × `dword_7564AC` × dt);
- if F > 0 at the start of the step: F ← F − E·q, with q of §2.7 and the **final γ** of §2.5;
- if F ≤ 0: F = 0, and the reason for stopping 9 (out of fuel) if the vehicle does not have one yet.

### 2.9 Engine life (§4.15.8, phase 4, summary)

- **Initial life**: `LifetimeAvg` + `LifetimeVar`·n, with n ≈ N(0, 1) (`sub_5BD340`); `LifetimeAvg` if the result is ≤ 0.
- **PLR option `Failure Rate`** (`dword_752F88`):
  - 0: infinite life and **no wear of the brakes** (wear rate set to 0);
  - 2 or 3: wear of the brakes × `flt_9D4B34`; in a race, life ÷ `flt_9D4B34`.
- **Wear of the life, at each step:** life −= dt × (1 + b·`BoostEffects[2]`) × (1 + v_r·`RamEffects[3]`) × [½(2^((|ω_m| − R₀)/R₁) + 2^((T_oil − H₀)/H₁)) + s].
  - (R₀; R₁) = `LifetimeEngineRPM`; (H₀; H₁) = `LifetimeOilTemp`;
  - s = severity of a partial failure that has already happened.
- **At 0:** random draws (outright failure or partial failure, `sub_572E80`, end).

### 2.10 Launch control (§4.15.6, phase 4)

See the inventory §4.15.6. Only FBMW07 and Form06 have `LaunchEfficiency` ≠ 0. The computation of the launch clutch uses Fmax_i and r_i (`spec_pneu_joueur`).

---

## 3. Brakes (§4.17)

### 3.1 Reading and defaults

**Wheel block** (`sub_5A9470`).
- `BrakeOptimumTemp` writes **T_min and T_max at once**.
- `BrakeResponseCurve=(cold, T_min, T_max, hot)` writes the four bounds, in °C.
- Each line overwrites what it touches, in the file's order. Example NSC "Short Track": `BrakeOptimumTemp=475` after the base replaces T_min and T_max.

**Defaults** (`sub_5A9350`, constructor of each wheel block):

| Key | Game default | Port default |
|---|---|---|
| `SpinInertia` | 1.0 | 1.2 |
| `FrictionTorque` | 1.0 N·m | 0 |
| `BrakeTorque` | 1,000 N·m | 1,500 |
| `BrakeTorqueAI` | 0 (AI) | — |
| T_min, T_max (`BrakeOptimumTemp`) | 500 °C | 250 |
| `BrakeFadeRange` | 1,250 °C | 0 (no fading) |
| cold, hot (`BrakeResponseCurve`) | sentinel −2·10¹⁸ | — |
| `BrakeGlow` | (750; 1,000) | — |
| `BrakeHeating` | 0.00122 | 0 |
| `BrakeCooling` | (0.011; 0.00016) | (0; 0) |
| `BrakeDuctCooling` | 0.00015 | 0 |
| `BrakeDiscInertia` | 0.7 kg·m² per m | 0 |
| `BrakeWearRate` | 2.6·10⁻⁵ | — |
| `BrakeFailure` | (0.0065; 0.0005) m | — |

**Settings.** A setting without `…Range` is 0: min 0, step 0, 1 notch, notch 0 (`sub_5B34C0`). This holds for `BrakeDisc`, `BrakeDuct` (`[BODYAERO]`), `RearBrake`, `BrakePressure` and `HandbrakePress`. The port's defaults (1; 0.4; 1, fuel 30 L) are not the game's. No installed file is concerned, except `BrakeDuct`: the base NSC has no range, hence ducts = 0.

### 3.2 Preparation (`sub_57F6F0`)

For each wheel:
1. **Bounds in K.**
   - T_min, T_max: values read + 273.16.
   - Cold: value of the curve if it is not the sentinel (test "≥ −10¹⁸"), otherwise T_min − `BrakeFadeRange`.
   - Hot: value of the curve, otherwise T_max + `BrakeFadeRange`.
   - c_f = π/(cold − T_min) if cold < T_min, otherwise 0; c_c = π/(hot − T_max) if hot > T_max, otherwise 0.
2. **Thicknesses.** e₀ = thickness of the **last notch** of `BrakeDiscRange` (min + step·(n − 1)). e = thickness of the setting (min + step·notch).
3. **Coefficients pre-multiplied by e₀:**
   - h = `BrakeHeating`·e₀;
   - a₀ = `BrakeCooling[0]`·e₀;
   - a₁ = (`BrakeCooling[1]` + `BrakeDuctCooling`·d)·e₀, with d the value of the setting `BrakeDuct`.
4. **Wear**: w = `BrakeWearRate` / T_mid³, with T_mid = ½(T_min + T_max) in K.
5. **Failure**: e_r = `BrakeFailure[0]` + `BrakeFailure[1]`·n (n ≈ N(0, 1)), clamped to [0.01·e; 0.99·e].
6. **Wheel inertia** around its axis: `SpinInertia` + `BrakeDiscInertia`·e.
7. **Initial temperature** T = T_a (air), current useful torque C_u = `BrakeTorque`.

**Values of the car:** p = `BrakePressure`, r = `RearBrake` (rear share), h_b = `HandbrakePress`, all through min + step·notch.

### 3.3 Command at each step (end of `sub_57BE30`)

1. **Brake held at loading.**
   - The mode is 1 at the preparation (car + 0x284).
   - As long as no gear is engaged (or the launch control is armed), B ← 1. As soon as a gear is engaged, the mode goes to 0 until the next loading.
   - `sub_5780E0` (placement in motion) sets it to 0.
   - Mode 3 (brake and clutch held during the start procedure) is that of `spec_aides` §9.4.
2. **Distribution.** u_F = (1 − r)·p·B for each front wheel, u_R = r·p·B for each rear wheel.
3. **Stability Control** (`spec_aides` §5): ∓k per wheel, each command clamped to [0; 1], and throttle floor.
4. **Handbrake.** u_R += hb·h_b on both rear wheels, without a bound (hb: handbrake command, from 0 to 1).
5. **ABS** (§4.3), according to the effective level.
6. **Detached wheel.** If a front wheel is detached, both front commands are 0. The same rule at the rear.
7. **Capacity of the brake lock** (wheel + 0xF4): C_i = u_i·C_u,i + `FrictionTorque`_i. It is **frozen for the whole step**.

Brake Help also caps T at 1,148.16 K on the 4 wheels, at each step, before this stage (`spec_aides` §4.1).

### 3.4 Applied torque (lock)

The brake lock is solved with the transmission (`spec_integrateur` §3.5):
- turning wheel: torque = C_i, opposed to the rotation;
- stopped wheel: held as long as the torque needed does not exceed C_i.

The game keeps **A_i = max(0; |solved brake torque| − `FrictionTorque`_i)** (wheel + 0x560), for the heating.

### 3.5 After the step (`sub_569330`)

Per wheel, with fixed dt:

1. **Power** P = |ω_wheel|·A_i.
2. **Cooling speed** v_f = speed of the carrier along its axis forwards, if it is positive; 0 in reverse. The carrier is the upright, or the rigid axle at the rear.
3. **Ambient** T_amb = ½(T_air + T_track) + 273.16 (`flt_B24564`, `flt_B24568`); the operations: ((T_track + 273.16) + (273.16 + T_air)) × 0.5 (`spec_multicorps` §27).
4. **Flux** Φ = h·P + (T_amb − T)·(a₀ + a₁·v_f).
5. **Disc already broken** (e ≤ e_r): T ← T + dt·Φ/e_r. Nothing else changes.
6. **Otherwise:**
   1. e ← e − P·T³·w·dt (wear in P·(T/T_mid)³; `BrakeWearRate` is therefore per watt; the operations (P·((T·T)·T·w))·dt, and T ← dt·(Φ/e) + T below: `spec_multicorps` §27).
   2. If e > e_r:
      - T ← T + dt·Φ/e;
      - **fading**, computed with the T from before the update: C_u = f(T)·`BrakeTorque`;
        - T_min ≤ T ≤ T_max: f = 1;
        - T_max < T ≤ hot: f = 0.75 + 0.25·cos(c_c·(T − T_max));
        - cold ≤ T < T_min: f = 0.75 + 0.25·cos(c_f·(T − T_min));
        - elsewhere: f = **0.5**.
   3. If e ≤ e_r: e = 0, C_u = 0, brake failure (reason 5 on the player's vehicle if none). T does not change at this step; at the following steps, it is case 5.
7. **Wheel inertia** ← `SpinInertia` + `BrakeDiscInertia`·e. It is set again on the wheel body at each step.

**Consequences.**
- With a new disc at the last notch, e = e₀: dT/dt = `BrakeHeating`·P + (T_amb − T)(`BrakeCooling[0]` + (`BrakeCooling[1]` + `BrakeDuctCooling`·d)·v_f).
- A thinner or worn disc heats and cools faster (÷ e/e₀).
- The fading at T_min = T_max (key `BrakeOptimumTemp`) has only one full point; f is 0.5 at ± `BrakeFadeRange`.

---

## 4. Aids on the physics side (§4.18)

### 4.1 Effective levels

Everything that follows reads the car's **effective levels** (`spec_aides` §1.2):
- ABS forced to 2 by Stability Control or Brake Help;
- levels forced by Autopit in the lane (`spec_aides` §7.2), without writing the bytes.

The port today reads the PLR keys directly at each step (`step`).

### 4.2 Traction control (`Throttle Control`, level n from 1 to 3)

- ḡ = mean of the g_i of the driven wheels (2 or 4 depending on `WheelDrive`).
- f = clamp(ḡ·`TractionControlGrip[0]` + `TractionControlGrip[1]`; 0; 1).
- γ ← γ·(1 + (f − 1)·Λ_n).
  - Λ₁ = `TractionControlLevel[0]`, Λ₃ = `TractionControlLevel[1]`.
  - Λ₂ = ½(Λ₁ + Λ₃), computed at the preparation, even if the key is missing.
  - The three are clamped to [0; 1].
- Inactive if the "TC override" is active (local variable of `sub_57BE30`, not followed).
- The lowering of the throttle is kept (car + 0x32C) for the sound or the display.

Defaults of the constructor: `TractionControlGrip` (1; 0.2), `TractionControlLevel` (0.3; 0.9).

### 4.3 ABS (`Antilock Brakes`, effective level n = 1 or 2)

Λ_n = `ABSLevel[n − 1]`, clamped to [0; 1] at the preparation. (A₀; A₁) = `ABSGrip`.

- **`ABS4Wheel` = 1**: for each wheel, f_i = clamp(g_i·A₀ + A₁; 0; 1) and u_i ← u_i·(1 + (f_i − 1)·Λ_n).
- **`ABS4Wheel` = 0**: m = min(1; g₀; g₁; g₂; g₃), then F = 1 + Λ_n·(m·A₀ + A₁ − 1).
  - F is **not clamped**.
  - F multiplies the 4 commands, handbrake included.
  - With A₁ > 0 and wheels that grip well, F can exceed 1. With the defaults (1; 0.2), F rises up to 1 + 0.2·Λ_n. With the AE86 (1; 0), F ≤ 1.
- The ABS acts at each step, under braking as under traction: u_i = 0 gives 0.

Defaults of the constructor: `ABS4Wheel` 1, `ABSGrip` (1; 0.2), `ABSLevel` (0.3; 0.9).

The disassembly (0x57E9C2 to 0x57EA4F) confirms the minimum over the 4 wheels and the absence of a bound.

### 4.4 Stability Control, Spin Recovery, Steering Help, Brake Help, Autopit, Pitcrew Push

The formulas are in `spec_aides` (§3 to §7 and §10). Complements on the physics side:

- **Stability Control.** The ±k are added to the commands u_i, which already contain `BrakePressure` and the distribution. The bound [0; 1] bears on these commands. Then come the handbrake and the ABS (§3.3). The throttle floor comes after the traction control (§2.5).
- **Spin Recovery.** The yaw torque is stored with the external forces. It is applied to the body at each evaluation (`spec_integrateur` §3.2, step 10).
- **Steering Help.** u₁ is set before the rack. **Brake Help** modifies B and γ, then caps the temperatures of the discs at 1,148.16 K.
- **Pitcrew Push.** Force on the body at each evaluation, when the tank is empty (`sub_57B810`).
- **Read in the exe afterwards** (appendix A): signs of Stability Control (those of `spec_aides` §5, wheel by wheel), off-road guard of Brake Help 2 (the edge of the road, in 2D), measuring point of the aids (the CG), walk of Steering Help, and profile read by Brake Help (the player's vehicle, tables in reference mode).

### 4.5 Speed limiter

- Law: §2.5, step 9.
- Availability: `SpeedLimiter` of the engine or of the `[ENGINE]` section of the HDV (§2.1). Without a limiter, it is switched off at each step, unless Autopit forces it (`spec_aides` §12). With Autopit, out of the lane, it is switched off on any car; the whole rule, the messages and the survey of the cars: `spec_commandes.md` §23.
- The command "Speed Limiter" toggles car + 0x278D (`sub_56C000`).

### 4.6 Weight penalties

Reading and conversion: `spec_aides` §2. Application: §5 below.

---

## 5. Mass of the tank and total mass (§4.11)

**The game's rule** (`sub_572E80`, at each step, after the loop, if F > 0 at the start of the step):
- m_tank = M_admin + Σ_a m[a][effective level of a] + 0.74·F + 0.5 kg.
- The mass (and its inverse) is set on the tank body.
- At the preparation: m_tank = 0.74·F + 0.5. The penalties arrive at the first step.
- Out of fuel: the last mass computed (F = 0, penalties + 0.5 kg) stays.

The body is `Mass` − (wheels + uprights + axle + **0.5 kg**). The total mass of the car is therefore **`Mass` + 0.74·F + penalties + M_admin**.

**Tank body** (P3):
- anchor in the middle of the rear wheels, at the reference plane, + `FuelTankPos`;
- 3D spring of stiffness `FuelTankMotion[0]`·m_tank and of reduced damping `FuelTankMotion[1]`;
- angular frequency √560 ≈ 23.7 rad/s, that is 3.8 Hz.

**Inertia due to the fuel.**
- The tank body has no own inertia that counts (point attachment). But it is far from the CG, and the spring drags it along when the body turns. At the driving frequencies, well below 3.8 Hz, it therefore adds to the car the inertia of a point mass placed at the anchor.
- This term is not negligible when the tank is behind the rear axle. Done when full, μ·d² in yaw:
  - AE86: tank 0.61 m behind the axle, d ≈ 2.00 m, μ = 40.1 kg → **+160 kg·m², that is +14 %** of `Inertia` in yaw and +15 % in pitch;
  - NSC: d ≈ 1.90 m, μ = 59.3 kg → +213 kg·m², that is +7 % in yaw and +8.5 % in pitch;
  - Hammer: tank 0.40 m in front of the axle, d ≈ 1.17 m, μ = 29.1 kg → +39 kg·m², that is +2 %.
- `Inertia` of the HDV is "all the inertia except the fuel": the game does not count it there, it is the tank body that brings it. The port has neither the body nor this term.

---

## 6. What the port does today

**`load_engine`**
- Reads only the engine file chosen by `load_files` (`Normal` or `RestrictorPlate`).
- The `[ENGINE]` sections of the merged HDV are ignored: `SpeedLimiter=0` of the AE86 and of the NSC, multipliers and operators of the upgrades (Hammer).
- Its own defaults (§2.1).
- Invented fallback curve if `RPMTorque` is missing.

**`torque_at`**
- Direct interpolation on the file's points, in rpm.
- Value **frozen** outside the extreme points.
- `power_k` serves the AI copies.

**`engine_output`**
- Idle with hysteresis (`idle_on`).
- Limiter as a **product** (γ × cut), or a total cut if `RevLimitLogic` ≤ 1.
- Consumption and `engine_heat` at each pass, before the torque.
- Closed-throttle torque only without fuel or with a dead engine.
- Neither misfires at the end of the tank, nor ignition.

**`engine_heat`**
- Complies with §2.7: the same terms, explicit Euler on the values of the start of the step, air of the session.
- Minor differences: oil pressure computed with the old temperature; no water pressure.

**`driveline`**
- Engine inertia + clutch engaged.
- Instant restart at the low idle if the revs fall below 0.3 × the low idle without clutch torque.
- No reaction of the engine on the body.

**`phys_starter`** (Starter key, `race.c`): puts the revs back at once to the low idle below half of it.

**`place_core`**
- Engine at the high idle.
- Oil and water like the game.
- Brakes at `AMBIENT` = 20 °C.

**`step`**
- Engine braking map complies (`spec_reglages` A.2).
- **Traction control**: g = `grip_used` (1 below the peak, 1/s beyond); levels 2 and 3 = `[1]`; no lower bound of f.
- **Brakes**: torque = `brake`·B + handbrake (`BrakeTorque` of REARLEFT × `HandbrakePress`), × a fading 1/(1 + d⁴), only if `BrakeFadeRange` > 1.
- **ABS**: wheel by wheel whatever `ABS4Wheel` (key not read), only if the longitudinal slip is negative; g = `grip_used`.
- No Stability Control, no Spin Recovery, no loss of the brake with a detached wheel, no brake held at loading, no cap of Brake Help.
- **Disc temperature**, in the pass: heat `brake_heat`·torque·|ω| and cooling (`brake_cool[0]` + `brake_cool[1]`·|v|)·(T − 20 °C). No division by the thickness, no wear, no failure.

**`phys_apply_settings`**
- `brake` = `BrakeTorque` × pressure × share of the axle: complies.
- `brake_cool[0]` = `BrakeCooling[0]` + `BrakeDuctCooling` × ducts. **Wrong**: the ducts go with the speed.
- Defaults of §3.1.
- Wheel inertia complies (`SpinInertia` + `BrakeDiscInertia` × thickness).
- ABS and traction control parameters read.
- Mass = `Mass` + 0.742·F; CG mixed with the tank at the fuel of the setting.

**`end_of_call`**: mass recomputed once per call of 1/60 s; the CG does not follow the fuel.

**`race.c`**
- Limiter: γ = 0 as soon as the **body** speed exceeds the limit − 1 km/h, for any car, even without `SpeedLimiter`.
- Starter key → `phys_starter`.

---

## 7. Changes to make in phase 1

### 7.1 Lasting: the game's law, as it is, in the current model

**Engine**

- **M1. Reading** (remainder of phase 0, prerequisite). Make the engine reader read the `[ENGINE]` sections of the merged HDV, in the order of the lines:
  - `Normal=` or `RestrictorPlate=` load the file at this place;
  - operators in the file's units;
  - `[ENGINE]` sections of the upgrades read again without reloading the table;
  - defaults of the constructor (§2.1);
  - `SpeedLimiter`, `OnboardStarter`, `StarterTiming`, general multipliers, `TorqueCurveShift`, boost and ram fields (at 0) read.
- **M2. Torque table** built in `phys_apply_settings` (§2.2–2.3). It replaces the interpolation of `torque_at` for the player. `torque_at` stays for the AI until `spec_ai_physics` is reread: the AI also calls `sub_5A9E80` (`sub_5A1630`).
- **M3. Torque at the step** (§2.4): cap 2·ω_d, rule near 0, revs of the start of the step.
- **M4. Reaction**: add T·ẑ to the body's torque in `step`. The shaft friction will follow with `spec_transmission_joueur`.
- **M5. Throttle chain** (§2.5) in the game's order:
  - rev limiter as a min;
  - idle without hysteresis (remove `idle_on`);
  - speed limiter in the physics (remove the cut of `race.c`), on v_m, with the availability `SpeedLimiter`;
  - final factor (ignition, misfires below 0.9 L).
- **M6. Starter** (§2.6):
  - ignition, timer, condition C, rise at 9·idle₀;
  - run the starter with a delay when the player takes the car, immediately at the replacement on the grid in phases 3 and 4;
  - automatic restart with its conditions;
  - messages;
  - remove the instant restart of `driveline` and the jump of `phys_starter`.
- **M7. Slow quantities after the step**: a function called after each pass of 1/360 s.
  - Order: fuel and mass, heat and pressures, then (after the thermals of the tyres) brakes.
  - The consumption takes the final γ.
  - Remove consumption and heat from `engine_output`.

**Brakes**

- **F1. Reading** (§3.1):
  - T_min and T_max, `BrakeResponseCurve`, sentinel, `BrakeFadeRange`, in the order of the lines;
  - the game's defaults;
  - `BrakeDisc` (e and e₀), `BrakeWearRate`, `BrakeFailure`;
  - missing setting = 0.
- **F2. Preparation** (§3.2): coefficients × e₀, e_r drawn at loading, initial T = air of the session.
- **F3. Command at each step** (§3.3), once per step before the loop of the wheels:
  - brake held at loading;
  - distribution;
  - Stability Control;
  - handbrake **per wheel**, with its own `BrakeTorque` and its fading;
  - ABS (§4.3);
  - detached wheels;
  - capacity C_i = u_i·C_u,i + `FrictionTorque`_i.

  In the port, `FrictionTorque` is already in the term `resist`: keep only one of the two.
- **F4. After the step** (§3.5):
  - P = |ω_wheel| × share of the brake without `FrictionTorque`;
  - ambient ½(air + track);
  - ducts with the forward speed only;
  - division by e;
  - fading in a half-cosine with a floor of 0.5;
  - inertia recomputed;
  - wear and failure: cheap, or put off to phase 4. With `Failure Rate` = 0, there is no wear.

**Aids**

- **A1.** Effective levels of `spec_aides` §1.2, applied to the physics.
- **A2.** Traction control (§4.2): Λ₂ mean, bound [0; 1], g_i of the tyre.
- **A3.** ABS (§4.3): read `ABS4Wheel`, two modes, at each step, without a sign condition.
- **A4.** Stability Control, Spin Recovery, Steering Help, Brake Help (with the cap of the discs), Pitcrew Push: after `spec_aides`. The AIW line and the speed profile exist in `ai.c` and `track.c`.
- **A5.** Weight penalties (`spec_aides` §2), in the mass (R1).

**Tank**

- **R1.** Total mass = `Mass` + 0.74·F + Σ penalties, recomputed **at each pass**, with the CG and the inertia term μ·d² following (§5, §7.2).

### 7.2 Approximated without midpoint or multibody

| The game's law | What is missing | Best approximation in Euler, a single body |
|---|---|---|
| Applied torque of the brake lock (A_i) | locks in a system (P2) | A turning wheel always slides on its pads: A_i = u_i·C_u,i as soon as ω_wheel ≠ 0 after the pass; 0 if the wheel was stopped by the implicit decrement (`step`). Keep this decrement with C_i + rolling. |
| Cooling speed of the upright or of the axle | carrier bodies (P3) | Speed of the body's wheel point (speed of the CG + ω × arm) projected on −ẑ, set to 0 if it is negative. The difference comes from the steering and the travel, negligible. |
| Tank body on a spring | multibody (P3) | Mass m_tank rigidly fixed at the anchor (middle of the rear axle at the reference plane + `FuelTankPos`). It enters the mass and the CG. It also adds to the inertia around the common CG the term of two point masses, μ·d², with μ = M·m_tank/(M + m_tank) and d the gap between the CG without fuel and the anchor, projected on each axis. Below 3.8 Hz, the tank follows its anchor: it is the low-frequency limit of the spring. The port does not add this term (§5). |
| Mass and CG at each step | — | Recompute the mass, the CG and the term m·d² at each pass. A few multiplications. |
| Engine torque over two stages at the same revs | midpoint (P2) | Identical in Euler: one evaluation per step at the revs of the start of the step. |
| Engine revs integrated in the 6×6 system | P2 | Keep the current integration of `driveline` with the inertia `EngineInertia` alone on the engine side (`spec_transmission_joueur`). |
| Forces of the aids (Spin Recovery, Pitcrew Push) at each evaluation | 2 evaluations per step (P2) | Once per pass, in `step`, with the other forces. |

### 7.3 Constants and defaults of the port that disappear

| Port | Replaced by |
|---|---|
| `AMBIENT` = 20 °C (brakes) | ½(T_air + T_track) of the session; initial T = T_air. The port today reads only `AmbientTemp` of the GDB: add `TrackTemp`, or the weather source of `spec_pneu_joueur`. |
| Fading 1/(1 + d⁴) and condition `BrakeFadeRange` > 1 | half-cosine law, floor 0.5, curve or ± `BrakeFadeRange` |
| `brake_cool[0]` with the ducts | ducts in the speed term |
| Brake defaults 1,500 / 250 / 0 / 1.2 / 0 | 1,000 / 500 / 1,250 / 1.0 / `FrictionTorque` 1.0, etc. (§3.1) |
| `handbrake_torque` taken on REARLEFT | handbrake added to the command of each rear wheel |
| `FUEL_DENSITY` 0.742 | 0.74 (and do not add 0.5 kg, already in `Mass`) |
| Hysteresis `idle_on`, rule "`IdleThrottle` > 1 → × 0.01" | idle without hysteresis, `IdleThrottle` clamped to [0; 1] |
| Engine defaults 0.2 / 900–1,100 rpm / 0.5 / 5·10⁻⁵ / 7,000 rpm | defaults of the constructor (§2.1) |
| Fallback curve (−20/100, −150/150) | zero torque without `RPMTorque` |
| Restart at 0.3 × the low idle, `phys_starter` at 0.5 × | starter of §2.6 (idle₀/128, `StarterTiming`, 9·idle₀) |
| Revs at the high idle in `place_core` | engine stopped at loading, starter run when getting into the car |
| Limiter of `race.c` (limit − 1 km/h, γ = 0) | γ ≤ (V_p − v_m)/0.5, in the physics |
| `grip_used` in the ABS and the traction control | g_i of `spec_pneu_joueur` (keep `grip_used` meanwhile) |

`DRIVELINE_EFFICIENCY` and `CLUTCH_RATE_SCALE` belong to `spec_transmission_joueur`.

### 7.4 What remains for later

- **P2**: exact brake lock, sticking and unsticking in the system; predicted Δ of the differential.
- **P3**: tank on a spring; speed of the carrier; reactions of the brake on the carriers, hence the anti-dive.
- **P4**: life and failure of the engine, partial failures, `Failure Rate`; wear and failure of the brakes (if they are not done in phase 1); boost, ram, launch control.

---

## 8. Check values (the player's files)

**Assumptions**
- Factory settings of the HDV, without an upgrade for the AE86 and the Hammer (base levels).
- NSC at level 0 "Speedway" (Brianza_JR, Orchard Lake). Level 2/3 (Joesville, road courses) is given separately: `BrakeTorque` × 1.37, `BrakeOptimumTemp` 475, ducts 2 (range (0, 1, 3), notch 3 → clamped to 2).
- Air = track = 20 °C.
- Computations: `p1_frmot/ctl.py` (engine, fading, heat) and `brk.py` (braking runs). They rewrite the laws of this document, not the exe's code.

### 8.1 Engine torque (N·m), game against port

**AE86 `AE86_N2_Engine304`** (25 points, table of 316 entries, cap 24,000 rpm)

| rpm | full throttle game | γ = 0.5 game | closed throttle game | full throttle port | closed throttle port |
|---|---|---|---|---|---|
| 1,000 | 30.55 | 9.71 | −11.13 | 30.10 | −11.10 |
| 3,000 | 105.47 | 44.23 | −17.01 | 104.80 | −17.00 |
| 7,000 | **178.12** | 68.63 | −40.86 | 178.50 | −40.90 |
| 9,000 | 169.91 | 56.07 | −57.76 | 170.10 | −57.80 |
| 11,000 | 106.01 | 12.90 | −80.20 | 106.00 | −80.20 |
| 12,500 | **66.60** | −8.10 | −82.80 | 80.40 | −82.80 |

**Near 0** (AE86): at 1 rad/s, full throttle −3.81 and closed throttle −4.99; at 0 rad/s, 0 and 0.

**NSC `NSC06_engine`** (49 points, 316 entries)

| rpm | full throttle game | γ = 0.5 | closed throttle | full throttle port | closed throttle port |
|---|---|---|---|---|---|
| 1,000 | 132.37 | 44.87 | −42.64 | 133.00 | −42.64 |
| 7,000 | 685.65 | 249.91 | −185.82 | 687.00 | −185.64 |
| 9,600 (limiter) | 588.80 | 142.86 | −303.07 | 588.80 | −303.07 |
| 10,000 | **208.93** | −65.48 | −339.89 | 200.00 | −340.16 |
| 12,500 | −290.00 | −628.48 | **−966.96** | −200.00 | −726.64 |

**Near 0** (NSC): at 0 rad/s, full throttle +16.28 (D(0) = −52.6 + 68.88).

**Hammer `Hammer_engine`** (21 points, 263 entries)

| rpm | full throttle game | γ = 0.5 | closed throttle | full throttle port |
|---|---|---|---|---|
| 1,000 | 219.62 | 94.57 | −30.49 | 220.00 |
| 3,500 | 329.65 | 125.48 | −78.70 | 330.00 |
| 5,500 | 274.98 | 64.69 | −145.60 | 275.00 |
| 6,200 (limiter) | 224.00 | 24.21 | −175.58 | 224.00 |
| 10,500 | −25.00 | −185.00 | −345.00 | −10.00 |

**Hammer with "GT Engine"**, check of the multipliers: M_T 1.5, M_P 1.4, engine braking 1.15, `TorqueCurveShift` 1.05.
- ω_T = 366.52 rad/s (3,500 rpm); ω_P = 575.96 rad/s (5,500 rpm); σ = 139.28 rad/s.
- Full throttle (original in brackets):
  - 1,000 rpm: 319.79 (219.62);
  - 3,500: 483.79 (329.65);
  - 5,500: 396.54 (274.98);
  - 7,000: 229.03 (140.00).
- Closed throttle at 5,500: −152.08 (−145.60).

### 8.2 Limiters, idle, starter

| | AE86 | NSC | Hammer |
|---|---|---|---|
| Limiter: γ = 1 up to, γ = 0 from | 10,987.5 / 11,012.5 rpm | 9,575 / 9,625 | 6,125 / 6,275 |
| Idle: idle₀ / idle₁ / `IdleThrottle` | 1,500 / 1,700 / 0.50 | 1,606.5 / 1,846.6 / 0.40 | 1,000 / 1,200 / 0.75 |
| Throttle floor at the middle of the idle range | 0.25 | 0.20 | 0.375 |
| Speed limiter | none (`SpeedLimiter=0` of the HDV) | none | yes, k = 0.5 m/s |
| Starting delay (`StarterTiming`) | 0.5 + 0.4·n + 2.0 ≈ 2.5 s | 1.5 s | 1.5 s |
| Rise to idle after the delay | ≤ 1/9 s | ≤ 1/9 s | ≤ 1/9 s |

The Hammer at Brianza_JR (`RacePitKPH` 100) has γ = 1 up to v_m = 27.28 m/s, then γ = 0 at 27.78 m/s.

### 8.3 Brakes

**Factor f(T)**, game (port in brackets):

| T (°C) | AE86 (40/160/400/750) | NSC 0, Hammer (250 ± 650) | NSC 2/3 (475 ± 650) |
|---|---|---|---|
| 20 | **0.500** (1) | 0.861 (0.985) | 0.603 (0.806) |
| 100 | 0.750 (1) | 0.937 (0.997) | 0.690 (0.900) |
| 160 | 1 (1) | 0.977 (1.000) | 0.762 (0.948) |
| 250 | 1 (1) | 1 (1) | 0.866 (0.986) |
| 400 | 1 (1) | 0.937 (0.997) | 0.984 (1.000) |
| 600 | 0.694 (1) | **0.720** (0.922) | 0.956 (0.999) |
| 750 | 0.500 (1) | 0.563 (0.741) | 0.810 (0.969) |
| 900 | 0.500 (1) | 0.500 (0.500) | 0.634 (0.846) |

**Braking torque per wheel with the pedal fully down** (N·m, without `FrictionTorque`), hot (optimum range) and cold (20 °C):

| | front hot | front cold (port) | rear hot | rear cold |
|---|---|---|---|---|
| AE86: p 0.80, r 0.45 | 939.6 | **469.8** (939.6) | 281.5 | 140.7 |
| NSC 0: p 1.0, r 0.27 | 2,190 | 1,885 (2,156) | 810 | 697 |
| NSC 2/3 | 3,000 | 1,809 (2,419) | 1,110 | 669 |
| Hammer: p 1.0, r 0.30 | 1,330 | 1,145 (1,310) | 570 | 491 |

Handbrake of the Hammer (`HandbrakePress` 0.5): 950 × f per rear wheel.

**Temperature rise of a braking.**
- Assumptions: pedal fully down, torque limited by the brakes (without locking or ABS), mass with a full tank, aero and rolling neglected, step of 1/360 s.
- The laws of f(T) and of the flux (§3.5) are applied at each step.

| Car | Braking | Start | Duration | Front after | Rear after | Initial front rate |
|---|---|---|---|---|---|---|
| AE86 (857.2 kg) | 120 → 50 km/h | 20 °C | 2.57 s | 190 °C | 58 °C | 64 K/s |
| AE86 | 120 → 50 | 160 °C | 1.79 s | 313 °C | 206 °C | 124 K/s |
| NSC 0 (1,635.5 kg) | 160 → 60 | 20 °C | 2.82 s | 306 °C | 124 °C | 141 K/s |
| NSC 0 | 160 → 60 | 250 °C | 2.86 s | 495 °C | 345 °C | 151 K/s |
| NSC 2/3 | 160 → 60 | 475 °C | 2.06 s | 705 °C | 560 °C | 196 K/s |
| Hammer (1,629.6 kg) | 140 → 50 | 20 °C | 3.83 s | 330 °C | 154 °C | 117 K/s |
| Hammer | 140 → 50 | 250 °C | 3.94 s | 508 °C | 371 °C | 123 K/s |

**Simpler check, without fading:** front wheel of the AE86 held at 100 km/h (ω = 106.0 rad/s), torque 939.6 N·m, disc at 160 °C. Instant heating = 0.0010744 × 939.6 × 106.0 = 107.0 K/s.

**Cooling** (time constant of the front wheel, new disc: 1/(`BrakeCooling[0]` + (`BrakeCooling[1]` + `BrakeDuctCooling`·d)·v)):
- AE86: 61.7 s at a standstill, 37.5 s at 100 km/h, 26.9 s at 200 km/h;
- NSC 0 and Hammer: 27.3 / 20.2 / 16.0 s;
- NSC 2/3 with ducts: 27.3 / 17.9 / 13.3 s.

**Wheel inertia** (`SpinInertia` + `BrakeDiscInertia`·e):
- AE86: 0.3809 at the front, 0.6201 at the rear;
- NSC: 1.6512 at the front, 1.7402 at the rear;
- Hammer: 1.4166 at the front, 1.5914 at the rear.

### 8.4 Fuel

**Flow at full throttle** (M_f = 1, `PlayerFuelMult` = 1):
- AE86 at 9,000 rpm: 4.493·10⁻⁵ × 942.5 = **0.0423 L/s**;
- NSC at 9,000: **0.0531 L/s**;
- Hammer at 5,500: **0.0282 L/s**.

**Per lap**, F_lap = `FuelConsumption` × Σ γ·|ω_m|·dt over the lap. Orders of magnitude, to be replaced by the sum measured with the harness:
- AE86 at Brianza_JR, 59 s (AI lap of PORTING), 70 % of the time at full throttle around 8,500 rpm: ≈ **1.65 L**.
- NSC on a lap of 60 s, same profile: ≈ 2.1 L.
- Hammer over 70 s, 70 % at 5,000 rpm: ≈ 1.26 L.

Closed throttle above idle: γ = 0, hence nothing is consumed. The port already complies on the law; only the final γ changes (misfires, ignition).

### 8.5 Engine heat (equilibrium, for non-regression)

Full throttle held, air 20 °C:
- AE86, 9,000 rpm, 40 m/s, radiator 1: oil **143.7 °C**, water **115.2 °C**;
- NSC, 9,000 rpm, 60 m/s, radiator 75: oil 117.4 °C, water 112.6 °C;
- Hammer, 5,500 rpm, 40 m/s, radiator 100: oil 76.7 °C, water 73.9 °C.

The port must already give these values: same law.

### 8.6 Masses

- **AE86**: 57 L (notch 57 clamped to 56).
  - Total 815 + 42.18 = **857.18 kg** (port: 857.29).
  - With Steering Help 3 and Stability Control 2 (ABS forced to 2): + 16.30 + 8.15 + 8.15 = 889.78 kg.
- **NSC 0**: 83.28 L (1.892706 × 44).
  - Total 1,573.86 + 61.63 = **1,635.49 kg**.
  - Traction control level 2: + 0.0035 × 1,573.86 = 5.51 kg (mean of 0.004 and 0.003); ABS level 2: + 6.30 kg.
- **Hammer**: 40 L, total **1,629.6 kg**.
  - No `[AIDPENALTIES]` section: only `Steering` level 3 weighs, + 0.02 × 1,600 = 32 kg.

**Inertia added by the fuel** (§5), when full, without penalties, in kg·m²:

| | μ (kg) | yaw | pitch | roll |
|---|---|---|---|---|
| AE86 (`Inertia` 1,068.9 / 1,159.2 / 208.5) | 40.1 | +160.4 | +161.2 | +0.8 |
| NSC 0 (2,507.7 / 3,000 / 474.6) | 59.3 | +213.0 | +214.0 | +0.9 |
| Hammer (1,975 / 2,196 / 375) | 29.1 | +39.4 | +40.3 | +0.9 |

Assumptions: CG without fuel at `CGRear` of the wheelbase, at the height `CGHeight`; anchor at `FuelTankPos` from the rear axle. Approximate values, to be recomputed in the port with its real positions.

---

## 9. Uncertainties and landmarks to reread

1. **Track temperature** `flt_B24568`.
   - It is identified by its use only: mean with the air for the brakes (`sub_569330`); `flt_B24564` alone for the engine and the initial temperature.
   - Landmark: writing of the weather globals (inventory §7.1, point 10).
2. **g_i and r_i**: defined by `spec_pneu_joueur` (wheel + 0x15C, wheel + 0x244). The limiter's radius is r_i without the term `RadiusRPM`, according to `sub_56DD80`.
3. **Reaction of the engine on the body.**
   - The sign is the code's (+T·ẑ, `sub_573720` around 0x573925). The added shaft friction term is to be confirmed with `spec_transmission_joueur`.
   - Do not count the axle reaction of the rigid axle twice: the port approaches it by ± shaft torque / track width.
4. **Command "Starter".**
   - `unk_AB4D70` is deduced to be the binding of the command "Starter": its "pressed" byte (`byte_AB4D8C`) triggers the starter in `sub_461870`.
   - The value tested (device 0, code 89 = unbound) is not checked in the table of the commands (`sub_4A6EF0`).
5. **`byte_AB8ADC`** blocks the automatic restart. Meaning unresolved (network or playback likely); assumed zero in single player.
6. **Random tables.**
   - `flt_B24054`: centred, probably normal; draw of the starting delay.
   - `flt_B23C54`: probably uniform in [0; 1]; misfires at the end of the tank and failures.
   - Natures deduced from the use.
7. **Boost notch b.**
   - It is the notch of the setting `EngineBoost`, hence 0 without a range according to `sub_5B34C0`. `spec_reglages` D §7.1 says −1.
   - Without effect as long as the boost keys are zero. Landmark: `sub_57F6F0` (car + 0x2878).
8. **Copy of `RadiatorCooling`** into the car (car + 0x2254 and + 0x225C, read by `sub_56A200`): the copy from the HDV is not followed. The formula is the port's.
9. **Setting without a range = 0** (`sub_5B34C0`): `sub_5B3960` and `sub_5B3600`, called at the construction of the setting, may set exceptions not read.
10. **`EngineInertia`** has no default in the constructor. Without the key, the value depends on the allocation. No installed file is concerned.
11. **Merging of the `[ENGINE]` sections**: the rereading of an upgrade section without `Normal=` is deduced from the reader and from the format of the upgrade files. The call of `sub_5AB930` on the merged file belongs to `spec_lecture_fichiers`.
12. **Brake held at loading**: the condition "launch control armed" (car + 0x293C = 1) concerns FBMW07 and Form06 only (P4).
13. **TC override** (local variable of `sub_57BE30`): its source is not followed (`spec_aides` §1 does not describe it).

---

## Appendix A. Aids: what the exe settles (12 November 2026, after the porting)

Read in `p1_frmot/rf.i64` (outputs `p1_frmot/sc1.txt` to `sc8.txt`): disassembly of `sub_57BE30`, `sub_568BE0`, `sub_571F60`, decompilation of `sub_598D90`, `sub_59D750`, `sub_428730`, `sub_461680`, `sub_480D90`, `sub_4BC3B0`, `sub_5A0750`. Frame of the body: x to the left, y up, z towards the rear; nose = −ẑ. Wheel 0 = front left (`fl_steering`), wheel 1 = front right (`fr_steering`).

### A.1 Stability Control: the signs

The structure of `spec_aides` §5 is confirmed, and its signs too, read as they are:

- **Measurements.** V_x = V·x̂ and V_z = V·ẑ (speed of the body in the body's axes), r = ω·ŷ (yaw around the body's up axis).
- **Slip.** β = atan2(−V_x; −V_z) (instruction `fpatan` on −V_x and −V_z). β > 0 when the body moves to the right of its nose.
- **Steering term.** The game subtracts (car field +0x248) × u₁. This field is written at the preparation of the steering (`sub_571F60`): −0.5 × L_max. L_max (car +0x64) is the top of the range `SteerLockRange` of the setting, (n − 1)·step + min, in radians. The term is therefore **+0.5·L_max·u₁**. u₁ is the command of the rack (car +0), after Steering Help. It is positive towards the right: Steering Help makes it positive when the aimed point is to the right of the nose.
- **Yaw term.** −0.1·r. r > 0 when the car turns to the right: Spin Recovery gives +19,000 N·m when the aimed heading is to the right of the nose, and its damping −1,100·r opposes this same r.
- **Error.** e = β + 0.5·L_max·u₁ − 0.1·r, only if V_z < 0 and V_x² + V_z² > 9.
- **Correction.** Outside the dead zone, k = clamp(gain × (e ∓ zone); ±cap). Level 1: 0.08; 0.45; 0.15. Level 2: 0.04; 0.9; 0.3. If e ∓ zone is exactly 0, nothing.
- **Brakes, wheel by wheel** (following of the floating-point stack up to the lock capacities, car +0x53C, +0xB3C, +0x113C, +0x173C):
  - wheel 0 (FL): front − k;
  - wheel 1 (FR): front + k;
  - wheel 2 (RL): rear − k, then handbrake;
  - wheel 3 (RR): rear + k, then handbrake.

  "Front" is (1 − r)·p·B and "rear" r·p·B. Each command is clamped to [0; 1] before the handbrake, then comes the ABS.
- **Throttle.** T ← max(T; min(1.75|k|; 0.175)).
- **Physical meaning.** k > 0 brakes the right side more: yaw moment to the right. k grows with β, hence the nose turns towards the speed and the slip decreases. It grows with u₁: the game tolerates a slip of half the maximum steering in the direction one steers. It decreases with r: the yaw is damped.

### A.2 Brake Help 2: the off-road guard

"Plane perpendicular to the waypoint's direction" (`spec_aides` §4.3) is too quick a reading. The game takes the **edge of the road**.

- **Start.** The body's position (the CG), its height set back to 0: P = (x; 0; z). n is the nose in 3D.
- **25 waypoints** from the next of the nearest (link +0x198). For each:
  - side: if n·perp ≥ 0, B = wp_pos + perp × right width (+0x5C); otherwise B = wp_pos − perp × left width (+0x58);
  - crossing (`sub_568BE0`): in the plane (x, z), the half-line P + t·n cuts the line that goes through B with the direction ŷ × perp. This direction is horizontal and perpendicular to perp: it is the edge of the road. Hence t = ((B − P)·perp)_xz / (n·perp)_xz. Parallel lines: 3.4·10³⁸, always rejected;
  - kept if t > 0 and |B − (P + t·n)|² < 400. The y of P is 0: the height of the edge enters this test. An edge more than 20 m up is never kept (t_min stays 500, the guard does not brake). It is the game's behaviour.
- **λ** = |(P − E)·perp| at the nearest waypoint, still with y = 0 for P.
- **c** = n·dir (3D).
- **Constants** (floats of the exe): 14; 3.1666667; 0.95; 269.99994; 0.8; 13; 1/13 (0.07692308); 500; 400.

On a straight, the nose parallel to the edge crosses nothing: t_min = 500 and V_r exceeds 400 m/s. The guard acts only when the nose points towards the edge.

### A.3 The measuring point

Brake Help (V_ref, guard), Steering Help (aimed point, distance to the garage in the lane) and Spin Recovery (distance to the garage, lateral gap, heading towards the next waypoint) all start from the **body's position**. It is its centre of mass (`spec_collisions_joueur` §4.2), not the model's origin. The two caches of the nearest waypoint (car +0x268, +0x2D0) keep this position and are recomputed beyond 0.1 m (squared distance > 0.01).

V_ref is taken **at the CG**, interpolated between the nearest waypoint and its neighbour (`spec_aides` §0). The game looks at no point ahead of the car: the profile already anticipates the corners, since it is its backward pass.

### A.4 Steering Help: the walk towards the aimed point

- The first length added to the stopping test is |dir| of the nearest waypoint, that is 1. The following ones are the length of the segment just left (`spec_aides` §3.1).
- If the walk stops on a waypoint without a next one, or after a segment of zero length, the aimed point is the E of this waypoint, without extension.

### A.5 The profile that Brake Help reads

- **Which profile.** The field +0xD0, after the backward (braking) pass of `sub_41F0F0` (`spec_speed` §3.2, steps 1 and 2), on the dry line. The waypoints have only one: the last construction wins.
- **Order of the constructions.**
  1. At the restart of a session (`sub_461680`), `sub_480D90` goes over each vehicle. It builds in reference mode if there is no lap estimate yet (`flt_74B658` ≤ 0).
  2. Then `sub_428730` builds in race mode, once per vehicle type. A static flag limits this pass to one per loading.
  3. When the player takes the track (`sub_4BC3B0`, which shows "Pit Speed Limit: " and "Begin Formation Lap"), `sub_59D750` rebuilds the profile **for the player's car**, tables in reference mode: `sub_598D90(1)`, `sub_41F0F0`, `sub_598D90(0)`.

  Under the player's aid, it is therefore this last profile.
- **Reference mode** (`sub_598D90`, argument 1):
  - A × 0.95/S, B and C × 0.93/S, D × 0.96/S;
  - deceleration table per speed × 0.94;
  - a field of maximum deceleration (+0x37EC) × 0.95, which the backward pass does not use (`spec_speed` §3.1).

  S (+0x3620) is the vehicle's strength. `sub_5A0750` has multiplied the grips of the tyres by S: the division gives back the base grips. In race mode, they are the fractions `AIPerfUsage` (or of the PLR) and D × 0.97.
- **Uncertainty.** `sub_470760` calls `sub_428730` again. If its static flag were reset to 0 between taking the track and this call, the profile would become that of the last vehicle type again, in race mode. This path is not followed.

## Appendix B. Complements of 16 November 2026, evening (work item 10) [H]

- **Water pressure** (§2.7 point 8): stored at car + 0x29B4, written by `sub_572E80` (and set to 0 by the preparation). A search of all the instructions of the exe that aim at + 0x29B4 with any base register finds only these two writes and the reading by `sub_572E80` itself (its first order); no absolute address (`dbl_B1AF30` + 0x29B4) is aimed at. Nothing reads it: neither HUD, nor dial, nor telemetry. The port does not compute it.
- **Misfires** (point 13 and uncertainty 6): the table is that of the effects, u = rand/32,767 (`spec_annexes_physique` §13.2), read by index at 4 × the car's clock, i = x − 0.5 rounded to the nearest (`sub_56BE70`).
- **Delay of the starter** (`sub_56BDD0`): `StarterTiming`[1] × ν + [2] + [0], ν uniform in [−1; 1]; the failure thickness of the discs takes the game's centred draw (`sub_5BD340`).
- **Limiter**: message and forcing by Autopit carried by the HUD (work item 5); see `spec_hud` §14.
