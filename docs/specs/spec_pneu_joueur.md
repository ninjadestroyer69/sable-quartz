# Clean-room specification — Tyre of the player's car (rFactor 1.255)

12 November 2026. Detailed spec planned in §7.2 of `spec_physique_inventaire.md` (component §4.13). It serves to port the laws of the tyre in **phase 1** (the port's current integrator: a single body, Euler, 360 Hz). It also describes the static grip anchor (phase 2) and the contact by lens (phase 3).

**Sources.**
- `rFactor.exe` 1.255, private copy `p1_pneu/rf.i64`. Queries `p1_pneu/q.py`, raw outputs `p1_pneu/o1.txt` to `o9.txt`.
- Decompilations already extracted for the inventory: `physinv/dec/tire_force.txt` (`sub_56DD80`, `sub_56C940`), `tire_slow.txt` (`sub_571920`, `sub_569300`, `sub_569260`, `sub_56C8B0`), `tbc_read.txt` (`sub_584160`, `sub_5831E0`, `sub_583AE0`, `sub_583A60`), `prep.txt` (`sub_57AC20`).
- The doubtful points were settled on the **disassembly** (floating-point stack followed): choice of the curves, constant K, camber thrust, damping of the anchor.
- Files read without modification: TBC and HDV of the AE86_N2, of the NSC06 (Titan) and of the Hammer; GDB of Brianza_JR and of Orchard Lake.
- Port: `game/physics.c`, read without modification. The functions are cited by their name.
- Control values: scripts `p1_pneu/controle/*.py` (they read the player's files again, nothing is copied).

Everything that follows is described in my own words. The `sub_XXXXXX`, addresses and offsets ("wheel+0x15C") are **landmarks**.

**Conventions.**
- The game's frame: x to the left, y upwards, z backwards. Wheels 0 FL, 1 FR, 2 RL, 3 RR.
- "Wheel" = wheel block of the player's physics object (car + 0x448 + 0x600·i). "Wheel body" = the rigid body of the wheel in the multibody model (pointer wheel+0x184).
- "Record" = the 87 doubles of a wheel block of the TBC (indices 0 to 86, `sub_583AE0`).
- "Evaluation" = a call of `sub_57B8C0` (2 per step in the game, 1 per pass in the port). "After the step" = once per step of 1/360 s, after the integration.

**Related notes.** `spec_physique_inventaire.md` §4.13 and §6–7; `spec_integrateur.md` §3.5–3.6; `spec_reglages.md` part D and annex A (wear, thermals); `spec_ia_pneus.md` (tyre of the AI, which shares the wear curves and the material); `spec_aides.md` (readers of g).

---

## 0. What to remember

1. **All the local laws of the tyre are read and checked.** No constant remains to be fitted. The port can drop `CAMBER_THRUST`, `TYRE_ROLL_HEAT`, `TYRE_SLIDE_HEAT`, `TYRE_COOL`, `FLAT_GRIP`, `FLAT_RATE`, `FLAT_ROLLING`, the floor 0.3 of `tyre_condition` and the offset of 101.3 kPa.
2. **Constant K** (normalisation of g, of u and of the heating by sliding): K = 1 / ((C + C + C + C) × 2500), with C = value of the **lateral** curve for a slip of 10⁻⁴ and a peak of 1. The code calls the lateral curve three times and counts the first result twice. AE86: K = 0.3235 at the front, 0.3457 at the rear.
3. **Curves.** Hermite cubic between whole points, centred tangents. Extrapolated tangent at the first point, zero at the last, constant beyond. Normalisation by the **real maximum** of the cubic, at the fractional abscissa X_p. Beyond the peak, the abscissa advances linearly in `DropoffFunction`.
4. **Choice of the longitudinal curve.** Braking if the hub's velocity and the longitudinal slip have the same sign, traction otherwise. Below 1 m/s, continuous blend of the two. All the curves are read at the **same** |s| and at the **same** blended peak.
5. **Force**: F = −(s/|s|)·F̂·Fmax, opposed to the raw slip vector. F̂ = F_T + λ(F_L − F_T), λ = |s_L|/(|s_L| + |s_T|).
6. **Camber.** The game has **no grip gain**. It adds a lateral thrust `CamberLatLong[1]`·Fmax·g·shape(γ), towards the side where the top of the wheel leans. AE86: 25 N at the static camber, against the equivalent of 1,130 N in the port. NSC and Hammer: 10 % of Fmax at the peak camber.
7. **Thermals**: three tread zones and a carcass, after the step. Temperatures of the air and of the track taken from the track's weather (defaults 20 °C and 21.5 °C). **Relative** pressure P = P₀·T_c/T_dép. Φ = (1 − ½g²)·WG.
8. **Static anchor** (§3.12, phase 2): damping **lateral 0.4** and **longitudinal 0.1** of 2√(k·Fz). The disassembly settles it. `spec_integrateur.md` §3.6 had the reverse.
9. **Differences of the port that change the driving the most** (figures in §8):
   - camber thrust unrelated to the game: 45 times too strong on the AE86, 5 to 10 times on the NSC, of the same order on the Hammer. To it is added an invented lateral grip gain: +10 % for the Hammer and the NSC (−30 % for the front left of the NSC at +6°);
   - combined slip: with equal slips in traction and in slip angle, the port gives 24 % less laterally and 19 % more longitudinally;
   - load sensitivity and linear peak: +6 to +12 % of grip between 5 and 7 kN on the NSC (+4 to +8 % on the Hammer), and a slip peak up to 30 % too wide at low load. The AE86 is hardly touched;
   - below `MinSpeed` (13 m/s for 48 TBC out of 49), the game holds the car by the anchor. The port has none: below 47 km/h, its tyre is much too soft;
   - absolute pressure and Φ as a product: about twice too much grip loss for the same temperature gap.

---

## 1. Landmarks, state and rate

### 1.1 Functions

| Landmark | Role | Rate |
|---|---|---|
| `sub_584160` | reading of a `[COMPOUND]` of the TBC | loading |
| `sub_5831E0` | reading and construction of a `[SLIPCURVE]` | loading |
| `sub_583AE0` | defaults of a wheel record | loading |
| `sub_57AC20` | fitting of a compound on a wheel (wheel constants) | loading, change of tyres |
| `sub_583FB0` | cubic of the load sensitivity | fitting |
| `sub_5830F0` | constants of the slip peak | fitting |
| `sub_583ED0` | search of a curve by name (case ignored) | fitting |
| `sub_583A60` | evaluation of a curve | evaluation |
| `sub_575890` | wetness of the wheels, then call of the 4 tyres | evaluation |
| `sub_56DD80` | tyre: contact, normal force, slips, forces, anchor | evaluation |
| `sub_56C940` | penetration of the lens into a ground triangle | evaluation |
| `sub_571920` | thermals, pressure, wear, Φ | after the step, per wheel, dt = 1/360 s |
| `sub_569300` | pressure and vertical stiffness from the carcass | after the step, and at fitting |
| `sub_569260` | puncture | when it happens |
| `sub_56C8B0` | wear grip WG(W) | after the step, and at fitting |
| `sub_569FE0` | garage setting: cold pressure P₀ (wheel+0x434) | garage |
| `sub_5C26A0` | reading of the `Weather` block of the GDB (temperatures) | loading of the session |

### 1.2 Fields of the wheel block useful to the tyre

| Offset | Content |
|---|---|
| +0x0D4 | Ω, spin speed (rad/s, signed) |
| +0x0FC, +0x104, +0x10C | point of the anchor (x, y, z) |
| +0x114 | date of the anchor; −DBL_MAX = no anchor |
| +0x13C, +0x144 | `MinSpeed`, 1/`MinSpeed` |
| +0x14C | norm of v_c, slip velocity of the contact |
| +0x154 | Fmax |
| +0x15C | g, grip fraction (read by the ABS, the traction control, the automatic gearbox) |
| +0x164 | u, demand for the heating and the wear |
| +0x16C | final lateral force (after camber, before the anchor) |
| +0x174, +0x17C | velocity of the hub on T and on L |
| +0x184 | wheel body |
| +0x1EC | "wheel torn off" byte |
| +0x244, +0x24C | `Radius`; `RadiusRPM` in m per rad/s |
| +0x254, +0x25C | 0.45·`Width` (half-lens); 0.15·`Width` (no physical use found) |
| +0x264, +0x26C | vertical stiffness k; `Damper` |
| +0x274, +0x27C | `SpeedEffects` S₀, S₁ |
| +0x284 to +0x29C, +0x2A4 | lateral cubic (x³, x², x, 1); saturation load c_lat |
| +0x2AC to +0x2C4, +0x2CC | longitudinal cubic; c_long |
| +0x2D4 | ground triangle under the wheel (material at its +84) |
| +0x2D8 | μ_s, grip of the ground |
| +0x2E0 | w, wetness seen by the wheel |
| +0x2E8, +0x2F0 | lateral Dry; lateral Dry − Wet |
| +0x2F8, +0x300 | longitudinal Dry; longitudinal Dry − Wet |
| +0x308 to +0x320 | lateral peak: (a+b)/2, (a−b)/2, c, 1/c |
| +0x328 to +0x340 | longitudinal peak, same form |
| +0x348, +0x34C, +0x350 | lateral, braking, traction curves |
| +0x354 | K |
| +0x35C | `PneumaticTrail` |
| +0x364, +0x36C | h₀·h₁; 1 − h₁ (`HeatBasePeak`) |
| +0x374 to +0x394 | camber: C₁, γ_peak, C₂·2/π, (π/2)/γ_peak, π/(π/2 − γ_peak) |
| +0x39C | γ, camber relative to the ground (rad, signed) |
| +0x3A4, +0x3AC | Fz; d (deflection) |
| +0x3B4 | `RollingResistance` |
| +0x3BC, +0x3C4 | T_dép, T_opt (K) |
| +0x3CC to +0x3E4 | 1/T_opt; −g_cold/T_opt; g_hot/T_opt; overheating threshold |
| +0x3EC, +0x3F4, +0x3FC | `OptimumPressure` (base, per N); `GripTempPress[2]` |
| +0x404, +0x40C, +0x414 | tread zones T₁, T₂ (middle), T₃ (K) |
| +0x41C | carcass T_c (K) |
| +0x424, +0x42C, +0x434 | P₀/T_dép; P; P₀ (setting, kPa) |
| +0x43C, +0x444 | `SpringBase`; `SpringkPa` |
| +0x44C | Φ |
| +0x454, +0x45C, +0x464 | W; WG; wear rate R |
| +0x46C to +0x4F4 | wear curve C₀ to C₁₇ |
| +0x4FC, +0x504 | 1/D_c; 1/D_p (`HeatDistrib`) |
| +0x50C, +0x514 | H₀·m; H₁·m·K (m = heating multiplier of the GDB) |
| +0x51C, +0x524, +0x52C, +0x534 | `Transfer[0..2]`; `AirTreadRate` |
| +0x53C | "punctured" byte |
| +0x540 to +0x558 | rim: radius, stiffness, damper, (speed of the sparks)² |

### 1.3 Place in the step

- **Once per step, before the integration**: nothing for the tyre. The brake torque is fixed by the reading of the commands.
- **At each evaluation** (`sub_57B8C0` → `sub_575890` → `sub_56DD80`, four wheels):
  - contact, Fz, slips, Fmax, F̂, g, u, forces, anchor;
  - with the slow quantities of the **previous step**: Φ, k, P, temperatures.
  - The four tyres pass **before** the suspension (`sub_576000`), the aero and the gravity.
- **After the step** (`sub_581500`, after the integration loop, after `sub_572E80`): `sub_571920` for each wheel, fixed dt = 1/360 s. It takes Fz, d, u, γ, μ_s, w from the **last evaluation** (that of the middle of the step) and Ω, the velocity of the wheel body **at the end of the step**.
- **Port**: one evaluation per pass of 1/360 s. The laws "at each evaluation" are done in `step()`; the laws "after the step" must be done after the update of the body and of Ω, once per pass.

---

## 2. Fitting of a compound (`sub_57AC20`)

**When.** At the preparation of the physics (`sub_57F6F0`, four wheels) and at each change of compound (`sub_5811E0`). Wheel i takes record i of the front compound (i ≤ 1) or of the rear one. The compounds come from `Front/RearTireCompoundSetting`, the brand from `TireBrand` (or `TireBrandOverride` of the GDB).

**Record of a wheel block** (reader `sub_584160`, defaults `sub_583AE0`).

| Indices | TBC key | Default | Treatment at the reading |
|---|---|---|---|
| 0, 1 | `DryLatLong` | 1.3; 1.3 | — |
| 2, 3 | `WetLatLong` | 1.0; 1.0 | — |
| 4 | `Radius` | 0.325 m | — |
| 5 | `RadiusRPM` | 4·10⁻⁶ m per rad/s | value read × 9.549296585513721 (m per rpm → m per rad/s) |
| 6 | `Width` | 0.365 m | — |
| 7, 8 | `SpringBase`, `SpringkPa` | 50,000; 1,000 | — |
| 9 | `Damper` | 500 | — |
| 10–12 | `LoadSensLat` (a, b, c) | (−2·10⁻⁵; 0.1; 45,000) | `LoadSens` writes 10–12 **and** 13–15 |
| 13–15 | `LoadSensLong` | same | — |
| 16, 17 | `SpeedEffects` (S₀, S₁) | 0; 0 | — |
| 18–20 | `LatPeak` (a, b, c) | (0.1; 0.2; 30,000) | — |
| 21–23 | `LongPeak` | same | — |
| 24 | `PneumaticTrail` | 0 | — |
| 26, 25 | `HeatBasePeak` (h₀, h₁) | (0.15; 0) | the 1st value goes to 26, the 2nd to 25 |
| 27 | `MinSpeed` | **13.0 m/s** | bounded to [0.1 ; 3.4·10³⁸] |
| 28–30 | `CamberLatLong` (γ_peak, C₁, C₂) | (2.5° = 0.0436 rad; 0.1; 0) | γ_peak × 0.0174532925 (the double 0.017453292519943295, `spec_multicorps` §27) |
| 31 | `RollingResistance` | 1,000 | — |
| 32, 33 | `Heating` (H₀, H₁) | 0.487; 0.01 | — |
| 34–36 | `Transfer` | 0.006; 0.004; 10⁻⁴ | — |
| 37, 38 | `HeatDistrib` (D_c, D_p) | 0.18 rad; 36 kPa | D_c × 0.0174532925 (the same double) |
| 39 | `AirTreadRate` | 0.005 | — |
| 40 | `WearRate` | 1.1904·10⁻⁷ | × 3.2 (`spec_reglages` D §1) |
| 41–56 | `WearGrip`, `WearGrip1`, `WearGrip2` | straight line 1 → 0.6875 | `spec_reglages` D §1 |
| 64, 65 | `Temperatures` (T_opt, T_dép) or `OptimumTemp` | 90; 86.7 °C | — |
| 66, 67 | `OptimumPressure` (base, per N), or `OptimumPressureBase` / `OptimumPressureMult` | 139; 0 | — |
| 68–70 | `GripTempPress` (cold, hot, pressure) | 0.9; 0.9; 0.6 | `TempAndPressGrip=(g_T, g_P)` gives (g_T, g_T, g_P) |
| 71–74 | `Rim` (radius, stiffness, damper, speed of the sparks) | (0; 750,000; 7,500; 3) | — |
| 75, 79, 83 | `LatCurve`, `BrakingCurve`, `TractiveCurve` | — | names of 31 characters at most |

The AI keys (`AIGripMult`…, cell 62 = 6.6·10⁻⁶) are described in `spec_ia_pneus.md`.

**Constants set on the wheel**, in the order of the code.

| Quantity | Formula | Constant |
|---|---|---|
| r₀, r₁ | `Radius`, `RadiusRPM` (m per rad/s) | — |
| half-width of the lens | 0.45·`Width` | 0.45 `dbl_6EFD80` |
| (no physical use found) | 0.15·`Width` | 0.15 `dbl_6E1018` |
| provisional k | (T_opt + 273.16)·P₀/(T_dép + 273.16)·`SpringkPa` + `SpringBase` (`sub_583D50`) | overwritten at the end of the fitting |
| c | `Damper` | — |
| S₀, S₁ | `SpeedEffects` | — |
| lateral and longitudinal cubics | §3.8 (`sub_583FB0`) | — |
| Dry_lat, (Dry − Wet)_lat, same long. | 0, 0 − 2, 1, 1 − 3 | — |
| lateral and longitudinal peaks | §3.4 (`sub_5830F0`) | — |
| curves | search case ignored in the brand; absent → message "Could not find one of tire slip curves" | — |
| K | 1/((C + C + C + C)·2500), C = lateral curve at (s_p = 1; s = 10⁻⁴) | 10⁻⁴ `dbl_6C0258`, 2500 `dbl_6EFEA0` |
| trail | `PneumaticTrail` | — |
| terms of u | h₀·h₁ and 1 − h₁ | — |
| camber | C₁; γ_peak; C₂·2/π; (π/2)/γ_peak (0 if γ_peak ≤ 0); π/(π/2 − γ_peak) | 2/π `dbl_6EFE58`, π/2 `dbl_6EFB58`, π `dbl_673F38`; message if γ_peak ≥ 90° |
| temperatures | T₁ = T₂ = T₃ = T_c = T_dép + 273.16 | 273.16 `dbl_6B5528` |
| MinSpeed | `MinSpeed` and its inverse | — |
| pressure | P = P₀; ratio P₀/T_dép fixed **here** | — |
| `SpringBase`, `SpringkPa` | copied (the puncture modifies `SpringBase`) | — |
| heating multiplier m | GDB: `FrontTireHeatMult` (wheels 0–1) or `RearTireHeatMult` (wheels 2–3) if it exists, otherwise `TireHeatMult`, otherwise 1 | — |
| T_opt | `Temperatures[0]` + 273.16; 1/T_opt = 0 if T_opt ≤ 0 °C | — |
| coefficients of Φ | −g_cold/T_opt; g_hot/T_opt; overheating threshold T_opt + T_opt/g_hot (+∞ if g_hot ≤ 0) | — |
| optimal pressure | `OptimumPressure[0]`, `[1]`; `GripTempPress[2]` | — |
| punctured | cleared | — |
| rolling resistance | `RollingResistance` | — |
| heating | H₀·m; H₁·m·**K** | — |
| exchanges | `Transfer[0..2]`; 1/D_c and 1/D_p (0 if ≤ 0); `AirTreadRate` | — |
| wear | R = M_t·`WearRate`·`PlayerTireWear`·K; W = 1; C₀ = 1, C₁₇ = C₁₆; WG = WG(1) | `spec_reglages` D §2 |
| pressure and stiffness | `sub_569300`: P = (P₀/T_dép)·T_c; k = `SpringBase` + `SpringkPa`·P | — |
| rim | (speed of the sparks)²; radius = `Rim[0]` if it is > 0, otherwise `Radius`/2; stiffness; damper | — |

**Points to note.**
- P₀ is read **at fitting**. Changing the pressure in the garage (`sub_569FE0`) acts only at the next fitting (loading, change of tyres).
- Φ is not reset to 1 at fitting (the constructor sets it to 1). It is recomputed after the first step.
- The anchor is not touched by the fitting.
- The fitting also sets a "wet / dry ratio" of the car (car+608) read by an aid (`spec_aides.md`). Without effect in dry weather.

---

## 3. Laws at each evaluation (`sub_56DD80`)

Notations: C = centre of the wheel body, v_C its velocity, ω_b its angular velocity (carrier + spin), a = axis of the wheel (column x of the orientation of the wheel body).

### 3.1 Reset, torn-off wheel

At the start of each evaluation: Fz = 0, |v_c| = 0, g = 0, u = 0, Fmax = 0, lateral force = 0, d = 0, μ_s = 1.
- Torn-off wheel: no more triangle, anchor forgotten, end.
- No contact (§6), no material found, or Fz < 0 after the rim: anchor forgotten, end.
- In these cases, **g = 0 and u = 0**. The port today sets `grip_used` to 1 for a wheel in the air: for the traction control, it is the reverse of the game.

### 3.2 Frame of the contact and camber

**Rule.**
- P = most penetrated ground point (§6), d = its depth in the lens.
- n = (C − P)/|C − P|, from the ground towards the centre. On flat ground, n is the normal of the ground.
- If |a·n| ≤ 0.99609375:
  - L = (a × n)/|a × n|;
  - T = n × L;
  - **γ = arcsin(a·n)**, stored in wheel+0x39C.
- Otherwise (wheel almost lying flat), a fallback frame is drawn from the z axis of the wheel body. A case without interest for the port.

**Direction.** The forces do not depend on the direction of a: changing a into −a changes the sign of γ, L, T and Ω, and the forces stay the same. Only the side of the trail point (§3.11) and the zone that heats with γ (§4.3) depend on it. With a towards the left of the car (inference, §9), L points backwards and T to the left. Then γ > 0 when **the top of the wheel leans to the right**. At negative camber (top towards the car), γ > 0 for a left wheel and γ < 0 for a right wheel.

### 3.3 Normal force, pressure, rim

**Rule.**
- Fz = k·d − c·(v_C·n).
  - k = `SpringBase` + `SpringkPa`·P (wheel+0x264), set after the previous step (§4.5).
  - c = `Damper`.
  - v_C is the velocity of the **centre** of the wheel body.
- **Rim.** If e_j = R_rim − (r − d) > 0, that is if the loaded radius r − d goes below the rim radius:
  - Fz += k_j·e_j − c_j·(v_C·n), with k_j = `Rim[1]`, c_j = `Rim[2]`;
  - sparks (visual effect) if the material has `SPARKS` and if the tangential velocity of the point P − n·d exceeds `Rim[3]`.
- If Fz < 0: Fz = 0, anchor forgotten, end. d stays stored (> 0).
- The force n·Fz is added at the **centre** of the wheel body (without a moment).

**Pressure** (reminder of §4.5). P = (P₀/T_dép)·T_c, in relative kPa (pressure read in the garage). The gas law bears on the ratio of the absolute temperatures alone, without atmospheric pressure.

### 3.4 Velocities, slips and `MinSpeed`

**Rule.**
- Radius of the sphere: **r = r₀ + r₁·|Ω|** (`Radius` + `RadiusRPM` in m per rad/s).
- Slip point: P_s = P − n·d/2, that is C − n·(r − d/2).
- Velocity of this point on the wheel body: v_c = v_C + ω_b × (P_s − C). The spin enters it for −Ω·(r − d/2)·cos γ along L (|a × n| = cos γ). It does not act along T.
- v_cT = v_c·T and v_cL = v_c·L. |v_c| = √(v_cL² + v_cT²) is stored in wheel+0x14C.
- Velocity of the hub: u_L = v_C·L and u_T = v_C·T. **V = √(u_L² + u_T²)**, planar velocity of the wheel centre.
- Divisor:
  - V ≥ `MinSpeed`: 1/V, and **the anchor is forgotten**;
  - otherwise: 1/`MinSpeed` (wheel+0x144).
- s_T = v_cT/max(V ; `MinSpeed`), s_L = v_cL/max(V ; `MinSpeed`).
  - s_T is the **sine** of the slip angle (not its tangent).
  - u_L·s_L > 0 (u_L defined above) when the contact slides in the direction in which the hub advances: wheel slower than free rolling, braking. The sign of s_L alone depends on the direction of L.
- |s| = √(s_L² + s_T²); λ = |s_L|/(|s_L| + |s_T|). If |s| = 0: λ = 0 and 1/|s| is taken as 0.

**For the port (forward frame f, lateral l).** s_x = (u − Ω_f·(r − d/2)·cos γ)/max(V ; `MinSpeed`), with u the forward velocity of the hub and Ω_f the spin counted positive in forward motion; s_y = v_c·l/max(V ; `MinSpeed`). The forces are −s_x/|s|·F̂·Fmax on f and −s_y/|s|·F̂·Fmax on l.

### 3.5 Slip peak and `SpeedEffects`

**Rule** (`sub_5830F0` at fitting, computation here).
- F_peak = Fz + S₁·V (S₁ = `SpeedEffects[1]`, in N per m/s).
- For each axis, with (a, b, c) = `LatPeak` or `LongPeak`:
  - F_peak ≤ c: s_peak = (a + b)/2 + (a − b)/2·cos(π·F_peak/c);
  - beyond: b.
  - We have s_peak(0) = a and s_peak(c) = b, with a zero tangent at both ends.
- Blended peak: **s_p = s_pT + λ·(s_pL − s_pT)**.
- The test "F_peak ≤ c" is inclusive. π = `dbl_673F38`. The operations: the fitting keeps 1/c, the cosine's argument is ((1/c)·F_peak)·π (`spec_multicorps` §27).
- S₀ (`SpeedEffects[0]`) acts on Fmax (§3.8) if S₀ > 0.

### 3.6 Slip curves

**Construction** (`sub_5831E0`, at loading).
1. Reading: `Name`, `Step` (default 0.01), `DropoffFunction` (default 1.0), then, after `DATA:`, numbers separated by spaces or commas, on as many lines as needed.
   - The keys are no longer read after `DATA:`.
   - Comments removed. An empty line closes the section.
   - Rejected with a message if `Step` ≤ 0, if there are fewer than 3 points, or if the first point is not 0.
2. Points y₀ … y_{N−1}, at the **whole** abscissas 0 … N−1. Tangents:
   - m₀ = y₁ − y₀ if N ≤ 3, otherwise m₀ = (y₂ − y₀) − (y₃ − y₁)/2 (linear extrapolation of the centred tangents at 1 and 2);
   - m_i = (y_{i+1} − y_{i−1})/2 for 1 ≤ i ≤ N − 2;
   - **m_{N−1} = 0**.
3. On each interval [i ; i+1], the cubic that passes through y_i and y_{i+1} with the slopes m_i and m_{i+1} (cubic Hermite).
   - The game solves a 4×4 system in **global** coordinates (x³, x², x, 1). It is the same cubic.
   - If the system is singular: straight segment. This does not happen with whole abscissas.
4. A last segment N−1 is constant, equal to y_{N−1}.
5. **Maximum.** For each segment k (0 … N−1), compare the value at k, the value at the roots of the derivative **strictly** inside ]k ; k+1[, and the value at k+1. The largest, in the strict sense (the first wins in case of a tie), gives y_max and its **fractional abscissa X_p**. Start: 0.
6. All the coefficients are divided by y_max: the peak is exactly 1.
7. Store c₈ = (1 − D)/(`Step`·X_p) and D = `DropoffFunction`.

**Evaluation** C(s ; s_p) (`sub_583A60`), s ≥ 0.
- s ≤ s_p: X = X_p·s/s_p.
- s > s_p: X = X_p·[1 + (s − s_p)·(D/s_p + c₈)], that is X = X_p·[1 + (s/s_p − 1)·(D + (1 − D)·s_p/(`Step`·X_p))].
- i = ⌊X⌋, brought back to N − 1 at most; value of segment i at X. Beyond N − 1: the value of the last point.

**Reading.**
- Before the peak, the curve is stretched so that its real maximum falls on s_p.
- After the peak:
  - D = 1: the drop is stretched like the rest;
  - D = 0: the drop advances in absolute slip (`Step` per point);
  - in between, **linear** blend of the two advance speeds. D < 0 is allowed (AE86: −0.09 on the braking curves).
- `Step` serves only the drop.

**For the port.** On the Vita, in single precision, each segment must be stored in the local coordinate t = X − i, with p(t) = y_i + m_i·t + (3Δ − 2m_i − m_{i+1})·t² + (m_i + m_{i+1} − 2Δ)·t³ and Δ = y_{i+1} − y_i. The game's global form in x³ quickly loses its precision in single precision: error of the order of 10⁻³ around 30 points, of the order of unity around 300 (the curves of the AE86 have 341).

### 3.7 Choice and blend of the curves

**Rule** (disassembly 0x57117F–0x571283).
1. F_T = C_lat(|s| ; s_p), lateral curve (wheel+0x348).
2. Longitudinal curve, at the **same** |s| and at the **same** s_p:
   - **|u_L| ≥ 1 m/s**: braking (wheel+0x34C) if u_L·s_L > 0; traction (wheel+0x350) if u_L·s_L ≤ 0.
   - **|u_L| < 1 m/s**: F_L = C_brake + (C_traction − C_brake)·w, with:
     - w = (1 + |u_L|)/2 if u_L·s_L ≤ 0;
     - w = (1 − |u_L|)/2 if u_L·s_L > 0.

     At a standstill, w = ½. The transition is continuous at |u_L| = 1. The game then evaluates both curves.
3. **F̂ = F_T + λ·(F_L − F_T)**.

u_L is the velocity of the **hub** along L, not that of the contact. The threshold of 1 m/s comes from `fld1` (no constant in memory). The 0.5 is `dbl_682808`.

### 3.8 Peak grip Fmax

**Load sensitivity** (`sub_583FB0`, at fitting). For each axis, with (a, b, c) of `LoadSensLat` or `LoadSensLong`:
- a ← −|a|; b bounded to [0 ; 1];
- p(F) = cubic with p(0) = 1, p′(0) = a, p(c) = b, p′(c) = 0:
  - p(F) = 1 + a·F + c₂F² + c₃F³;
  - c₂ = (3(b − 1) − 2ac)/c²;
  - c₃ = (ac − 2(b − 1))/c³;
- evaluated at **min(Fz, c)**: constant beyond c;
- singular system (c = 0): p = 1.

**Grip.**
- μ_T = p_lat(Fz)·(Dry_lat − w·(Dry − Wet)_lat), μ_L = p_long(Fz)·(Dry_long − w·(Dry − Wet)_long);
- **μ = μ_T + λ·(μ_L − μ_T)**;
- μ_s = `DRY` − w·(`DRY` − `WET`) of the material under P (stored in wheel+0x2D8);
- **Fmax = μ·μ_s·Φ·Fz**, then × S₀/(S₀ + V) **if S₀ > 0** (stored in wheel+0x154).

The load of the peak (F_peak) contains the speed term, that of μ does not.

### 3.9 g, u and force

**Rule** (disassembly 0x571283–0x5713F4).
- **g = min(1 ; K·F̂·s_p/|s|)** (wheel+0x15C). It is the secant slope of the curve referred to its initial slope: ≈ 1 as long as the tyre grips, then decreases.
- **u = K·F̂·(s_p·(1 − h₁) + h₀·h₁)/|s|** (wheel+0x164), without a bound. With h₁ = 0 (default, AE86, NSC, Hammer), u = K·F̂·s_p/|s|, not bounded to 1.
- |s| = 0 exactly: g = 0 and u = 0. After the step, σ = 1 − √u is then 1: heating and wear by sliding **maximal** (§4.2). It is a limit case. The port must reproduce it, but if the port forces zero velocities at a standstill, the tyre would heat and wear at a standstill: to be watched.
- **Slip force**: F = −(s_L·L + s_T·T)/|s|·F̂·Fmax, **opposed to the raw slip vector**. There is no normalisation per axis.

### 3.10 Camber: thrust and longitudinal loss

**Rule** (disassembly 0x5713E2–0x57147B).
- P_γ = C₁·Fmax·g (C₁ = `CamberLatLong[1]`).
- Shape, according to |γ|:
  - |γ| < γ_peak: F_T ← F_T − P_γ·sin((π/2)·γ/γ_peak);
  - γ_peak ≤ |γ| < π/2: F_T ← F_T ∓ P_γ·½·[1 + cos((|γ| − γ_peak)·π/(π/2 − γ_peak))], with − if γ > 0 and + if γ ≤ 0;
  - |γ| ≥ π/2: no thrust.
  - The shape is 1 at γ_peak and 0 at 90°. It is continuous and odd.
- Direction: the thrust goes towards the side where **the top of the wheel leans** (−T if γ > 0). At negative camber, the two wheels of an axle push towards the axis of the car. On a straight line, the effect resembles toe, without modifying the grip.
- **Longitudinal loss**: F_L ← F_L·(1 − |γ|·C₂·2/π), C₂ = `CamberLatLong[2]`. At 90°, the loss is C₂. No bound: C₂ > 1 would invert the force beyond 90°/C₂ (no installed TBC).
- **No grip gain**, neither on μ nor on Fmax.
- The final lateral force is stored in wheel+0x16C, before the anchor.

### 3.11 Point of application and pneumatic trail

**Rule.**
- The slip forces (L·F_L + T·F_T, anchor included) are applied to the wheel body at the point **P + L·t**, t = √g·`PneumaticTrail`·Fz (`sub_624920`).
- With L backwards, the point is behind the centre of the contact. The self-aligning moment **emerges** from this arm, through the upright and the steering link.
- The normal force is at the centre C (§3.3).
- Examples: AE86 front, `PneumaticTrail` 6.03·10⁻⁶ m/N, at 2,500 N and g = 1: t = 15 mm. Hammer, 10⁻⁶: 5 mm at 5,000 N. NSC06: key absent, t = 0.

### 3.12 Static grip anchor (phase 2)

It acts only if an anchor exists (date ≠ −DBL_MAX), therefore only if V < `MinSpeed` at this evaluation **and** at the previous one (§3.4).

**Rule** (disassembly 0x571481–0x571718).
1. **Advance.** If Ω ≠ 0:
   - advance = (r − d/2)·(t − t_anchor)·Ω, t = clock of the stage;
   - anchor.x += L_x·advance, anchor.z += L_z·advance (only x and z), anchor.y = P.y.

   Then t_anchor = t.
2. **Gap**: Δ = anchor − (C.x; P.y; C.z), measured from the projected **wheel centre**, not from P. dist = |Δ|.
3. **Forgotten** if dist ≥ 0.03 m (`dbl_6A7A40`) or |v_c| ≥ 5 m/s (`dbl_682828`).
4. Otherwise:
   - f = (1 − 0.2·|v_c|)·(1 − V/`MinSpeed`) (0.2 `dbl_6827E0`);
   - cap F_cap = (1 + 0.1·f)·Fmax (0.1 `dbl_682800`);
   - stiffness k_a = 75·f·Fmax (75 `dbl_6EFB50`), × (2 − dist/0.015) if dist > 0.015 m (0.015 `dbl_6E1268`, 66.67 `dbl_6EFB48`, 2 `dbl_673928`): it falls linearly to 0 at 3 cm;
   - c_a = 2·√(k_a·Fz);
   - Δ_T = Δ·T, Δ_L = Δ·L;
   - **F_T += k_a·Δ_T − 0.4·c_a·v_cT** (0.4 `dbl_6EF9E0`);
   - **F_L += k_a·Δ_L − 0.1·c_a·v_cL** (0.1 `dbl_682800`);
   - if |F| > F_cap: F_T and F_L are multiplied by F_cap/|F|, and the anchor is brought back to (C.x; P.y; C.z) + (T·Δ_T + L·Δ_L)·F_cap/|F| (in x and z). The anchor slides.
5. **Anchor absent or forgotten**: anchor = (C.x; P.y; C.z), t_anchor = t. It is therefore set again at each evaluation above `MinSpeed`.

**Attribution 0.4 / 0.1 (uncertainty §7.1-1 of the inventory, resolved).** The stack tracking (0x57165C–0x571684) shows:
- the constant 0.4 multiplies the slip velocity of the contact on **T** (lateral) and subtracts the product from the accumulator that receives k_a·Δ_T;
- the constant 0.1 multiplies that on **L** (longitudinal) and goes into the accumulator of k_a·Δ_L, then into the force applied on L.

Physical reading: along L, the equivalent mass is that of the wheel's rotation (I/r², about 6 kg for the AE86). A strong damping there would be unstable at 1/360 s. The weak longitudinal factor allows it.

**State and integration (phase 2).** Point and date are saved by stage 1 and restored by stage 2 and by the reduction (`spec_integrateur` §3.1). The anchor advances at the clock of each stage.

**Approximation with one body (if the anchor is wanted from phase 1).**
- One evaluation per pass, at the clock of the start of the pass. No saving.
- Orders of magnitude, AE86 front at a standstill (Fz 2,500 N, Fmax ≈ 3,170 N, f = 1): k_a ≈ 238 kN/m, c_a ≈ 48.7 kN·s/m, hence 19.5 kN·s/m laterally and 4.9 kN·s/m longitudinally.
- Referred to the wheel's rotation, the longitudinal damping is c·r²/I ≈ 850 s⁻¹. At h = 1/360 s, h·850 ≈ 2.4: beyond the limit of an explicit scheme. In the port of phase 1, where the rotation is implicit (term `dfx`), the derivatives of the anchor must be added to it (k_a and 0.1·c_a, brought back to the wheel by r²). Otherwise, the longitudinal anchor diverges.
- Without the anchor, below `MinSpeed`, the slips are divided by `MinSpeed` instead of V. The tyre becomes much softer. NSC example at 6.5 m/s: lateral slip half of the sine of the slip angle, without the anchor's stiffness that holds the contact. It is the case of all the cars except the AE86 (`MinSpeed` 3) since phase 0.

### 3.13 Rolling resistance

**Rule** (0x5717C0–0x571838).
- Torque on the wheel body: τ = −(`RollingResistance` + `RESISTANCE` of the material)·d·ω_b/max(|ω_b| ; 1).
- ω_b is the **complete** angular velocity of the wheel body. Its component on the axis goes to the spin (`sub_5695E0`); the rest goes to the carrier.
- The torque is linear below 1 rad/s and constant beyond.
- The puncture does not change this law.

### 3.14 Material and relief

> **Correction of 16 November 2026** (`spec_sol_hat.md` §3.4, §4.3, §4.4): `SINK` has a use: the game subtracts it from the surface of each triangle of the ground when it builds it, therefore every ground height contains it. The relief of a point of the grid is computed in two ways: for the material of the first corner of the cell, sin(k·z)·A and sin(k·x)·A computed separately then added to the height; for another material, (sin(z·k) + sin(x·k))·A + height. The material of the contact is that of the triangle found under P by a probe that first tries the triangle of the point (1, 1) of the grid.

- Material = that of the triangle under P (+84 of the triangle).
- μ_s (§3.8); `RESISTANCE` (§3.13); `WEAR` (wear, §4.6); `SPARKS` (rim).
- Relief: height + (`BUMPAMP`·0.25)·(sin k·x + sin k·z), k = 2π/max(`BUMPWAVELEN` ; 0.4 m).
  - Reader `sub_49A1E0`: 0.25 `flt_673E28`, 0.4 `flt_674054`, 2π `dbl_673F30`.
  - Default k = 2π/0.1 if `BUMPAMP` comes without `BUMPWAVELEN`.
  - The relief is added to the points of the ground grid (§6), not under the hub.
- Defaults (`sub_499F90`): `DRY` 0 and gap `DRY` − `WET` 0, `RESISTANCE` 0, `WEAR` 1, `BUMPAMP` 0. `SPRING`, `DAMPER`, `SINK`, `TOPSPEED` are read but no use was found (inventory §4.13.19).

---

## 4. After the step: thermals, pressure, wear, Φ (`sub_571920`)

Per wheel, dt = 1/360 s. Inputs: Fz, d, u, γ, μ_s, w of the last evaluation; Ω and |v_C| (3D velocity of the wheel body) at the end of the step.

### 4.1 Outside temperatures

- T_track = `flt_B24568` + 273.16; T_air = `flt_B24564` + 273.16.
- These are the fields +64 and +60 of the weather object `unk_B24528`, filled by `sub_5C26A0` from the `Weather` block of the GDB, for the current session:
  - `AmbientTemp` (default **20 °C**);
  - `TrackTemp` (default **AmbientTemp + 1.5**, that is 21.5 °C without anything).
- Brianza_JR has no `Weather` block: 20 and 21.5 °C. Orchard Lake, in a race: 28 and 32 °C.
- `Minute` entries make the air vary over the session (phase 4).
- h = `flt_B24558` (field +48, rain); track wetness on and off the line = `flt_B2455C`, `flt_B24560` (+52, +56).

### 4.2 Heats

- **Rolling**: Q_r = |Ω|·H₀·m·d if d > 0, otherwise 0.
- **Sliding**: if Fz > 0, Q_g = (1 − √min(u ; 1))·Fz·μ_s²·H₁·m·K; otherwise 0.
  - The factor σ = 1 − √min(u ; 1) is 0 in grip and grows in sliding.
  - The same product (1 − √min(u ; 1))·Fz·μ_s² serves the wear (§4.6).
- m = heating multiplier of the GDB (§2).

### 4.3 Weights of the zones

- c = bound(γ/D_c ; −1 ; 1); 0 if D_c ≤ 0.
- P_opt = `OptimumPressure[1]`·Fz + `OptimumPressure[0]`; p = bound((P_opt − P)/D_p ; −1 ; 1); 0 if D_p ≤ 0.
- w₁ = (1.5 + p/2 − c)/3, w₂ = (1.5 − p)/3, w₃ = (1.5 + p/2 + c)/3 (1.5 `dbl_682888`, 1/3 `dbl_6B5530`, bounds ±1 `dbl_673920`).
  - The sum is 1.5 (it is the code).
  - Under-inflated (p > 0): hotter shoulders.
  - γ > 0: zone 3 is hotter.

### 4.4 Exchanges, in order

- φ = 1 + h + w (rain and wetness; φ = 1 in the dry).
- κ = (|v_C|·`Transfer[2]` + `Transfer[1]`)·φ·dt (convection, |v_C| in 3D).
- a = `AirTreadRate`·dt.
- T_c⁰ = carcass at the **start** of the function.

For k = 1, 2, 3, in this order, with T_k⁰ the value of the zone before its update:
1. T_k += w_k·dt·(Q_g + Q_r);
2. if d > 0: T_k += w_k·dt·(T_track − T_k⁰)·φ·`Transfer[0]` (conduction, weighted by the zone);
3. q = (T_c⁰ − T_k⁰)·a;
4. T_k += (T_air − T_k⁰)·κ + q (convection, **not** weighted);
5. T_c −= q.

Then T_c is bounded to [273.16 ; 546.32] K (`dbl_6EFB80`). The zones are not bounded.

### 4.5 Pressure and stiffness (`sub_569300`)

- P = (P₀/T_dép)·T_c, ratio fixed at fitting (or at the puncture).
- **k = `SpringBase` + `SpringkPa`·P**.
- Both serve from the next evaluation on.

### 4.6 Wear, puncture, overheating

See `spec_reglages.md` D §3 to §4, confirmed. Reminder, with T̄ = (T₁ + T₂ + T₃)/3 after the update:
- ΔW = T̄·(1/T_opt)·[(|p| + |c| + 4)/6·R·T̄·(1/T_opt)]·σ·Fz·μ_s²·dt, × `WEAR` of the material if it is known (1/6 `dbl_6A7CB8`, 4 `dbl_682838`).
- If W > 0: W −= ΔW; at W ≤ 0, W = 0 and puncture.
- WG = WG(W) (`sub_56C8B0`).
- **Overheating**: if T̄ > T_opt·(1 + 1/g_hot), puncture.
- **Puncture** (`sub_569260`, a single time as long as the "punctured" byte is set):
  - `SpringBase` × 0.18 (`dbl_6EF828`);
  - `Damper` × 4 (`dbl_682838`);
  - lateral and longitudinal Dry × 0.7 (`dbl_682860`), gaps Dry − Wet unchanged;
  - ratio P/T = min(0.25·P₀ ; 10 kPa)/T_dép (0.25 `dbl_6741F0`, 10 `dbl_682880`).
  - The dry grip changes from the next evaluation. The stiffness, for its part, is recomputed at the end of the next step (`sub_569300` passes before the wear in `sub_571920`). Then the rim takes over (§3.3). The rolling resistance does not change.

### 4.7 Φ, total grip of the wheel

- Pressure term: e_P = `GripTempPress[2]`·|P − P_opt|/P_opt; 0 if P_opt = 0.
- Temperature term: e_T = (T̄ − T_opt)·g_hot/T_opt if T̄ ≥ T_opt, otherwise (T̄ − T_opt)·(−g_cold/T_opt).
- g_Φ = min(1 ; e_T + e_P), always ≥ 0.
- **Φ = (1 − ½·g_Φ²)·WG** (wheel+0x44C), used in Fmax from the next evaluation on.

### 4.8 Multipliers of the GDB

- `FrontTireHeatMult`, `RearTireHeatMult`, `TireHeatMult`: multiply H₀ and H₁, read **at fitting**. The most precise wins: front/rear, otherwise general, otherwise 1. No installed track gives them.
- `PlayerTireWear`: in R (`spec_reglages` D §5.3).

---

## 5. Defaults and values the port must take

- Constructor of a wheel block: table of §2. The port already has them (`default_tyre`), except `PneumaticTrail` (0), `Rim` (0 → `Radius`/2; 750,000; 7,500; 3), `Width` (0.365), `WetLatLong` (1; 1), `OptimumPressureBase/Mult`, `TempAndPressGrip`, which are not read.
- Kelvin: **273.16** everywhere (the port sometimes uses 273.15).
- Pressure: relative, without 101.3 kPa.
- Default of the pressure in the garage: that of the HDV reader, outside this spec (the port takes 150 kPa).

---

## 6. Wheel–ground contact (phase 3)

This paragraph describes what can be ported only with a wheel body. It completes the inventory §4.13.20.

**Lens.**
- A sphere of centre C and of radius r(ω).
- a is first oriented upwards (a_y ≥ 0). Compute e_up, the projection of the vertical perpendicular to a (normalised, positive y component).
- Low point of the wheel: C − e_up·r.
- If r > h_w (h_w = 0.45·`Width`), the sphere is cut by a **second sphere**:
  - centre C + a·(h_w + 1);
  - radius √(r² − h_w² + (2h_w + 1)²);
  - it passes through the circle where the first sphere cuts the plane a·(x − C) = −h_w.
  - The cut therefore exists **only on the side where the axis goes down**, the one that would touch the ground in camber. It is not a symmetrical cut at ±0.45·W (correction of the inventory).
- If r ≤ h_w (very wide tyre), the centre is raised by h_w − r along e_up and the radius is h_w.
- The penetration of a triangle into the lens is the smaller of the two penetrations (radius − distance to the nearest point of the triangle), with a quick rejection by the main sphere (`sub_56C940`).

**Ground grid.**
- Step p = max(√2·h_w ; 0.22 m) (`dbl_6E1270`, `dbl_6EFB78`).
- A cell of 3p (`dbl_6EFB70`) aligned on the world contains the low point. Around it a 4×4 grid of points spaced by p is built, **fixed in the world**.
- Height of each point: vertical ray from C.y + 0.1 m (`sub_554130`, `sub_5576D0`), plus the relief of the material (§3.14). Without ground: C.y − 99.9 m.
- The 9 cells give 18 triangles. Some are tested only if the lens can reach them.
- The most penetrated gives d and P. n = (C − P)/|C − P|: normal of an edge or of a vertex at the edge of a kerb.
- The material is that of the triangle found under P (`sub_5541F0`). If there is none, one of the triangles of the grid is taken; if none, no contact.

**Forces.** All on the wheel body: normal force at the centre, slip forces at P + L·t, rolling torque. The upright, the joints and the steering link transmit them to the body.

---

## 7. The port today and what must change

### 7.1 What `physics.c` does (read on 12 November 2026)

- **Reading** (`default_tyre`, `tyre_key`, `load_tyres`): conforming since phase 0 (per-corner blocks, constructor defaults, `MinSpeed` 13). Not read: `Width`, `PneumaticTrail`, `Rim`, `WetLatLong`, `OptimumPressureBase/Mult`, `TempAndPressGrip`.
- **Curves** (`finish_curve`, `curve_at`, `curve_peak_slip`):
  - natural spline, therefore an initial slope 7 % lower on `LatFront` (0.394 against 0.424 per point);
  - normalisation at the largest data point;
  - peak at a whole index;
  - drop f^(1−D), right only for D = 0 or 1.
- **Peak** (`peak_slip`): linear ramp. **Sensitivity** (`load_sensitivity`): quadratic, without a bound on b nor on a.
- **Slips and force** (block of the tyres in `step()`):
  - κ = (Ω·r − v_forward)/max(|v_forward| ; `MinSpeed`); sin α = v_lat/max(speed of the contact ; `MinSpeed`);
  - each axis normalised by its peak, one curve per axis, μ applied per axis;
  - force not opposed to the raw slip;
  - velocities taken at the contact point on the body; no hub velocity V.
- **Camber**:
  - `camber_effect`: parabolic grip gain, floor 0.5;
  - `CAMBER_THRUST` 0.84 × camber added to the steering angle of the wheel;
  - γ computed by the port's geometry (camber gain, body roll, caster, kingpin inclination).
- **Grip**: product S₀ (threshold S₀ > 1) × `tyre_condition` × `wear_grip` × `DRY` of the terrain × `FLAT_GRIP`.
  - `tyre_condition`: product (1 − g_T·ΔT²)·(1 − g_P·ΔP²) in relative gaps, floor 0.3, T_opt in +273.15.
- **Outputs**: `grip_used` = 1/s beyond the peak, 1 otherwise (1 also in the air); `tyre_use` = s.
- **Thermals** (`tyre_heat`):
  - one tread temperature and one of the inside air;
  - `TYRE_ROLL_HEAT`, `TYRE_SLIDE_HEAT`, `TYRE_COOL` fitted;
  - cooling towards `AMBIENT` = fixed 20 °C;
  - computation **in** each pass.
- **Pressure**: absolute, (P₀ + 101.3)·T/T_dép − 101.3. Stiffness `tyre_rate` updated in `tyre_heat`.
- **Wear** (`wear_mount`, `wear_step`): the game's formula, but with the K of the port's curve, the single temperature and the port's slip fraction.
- **Puncture** (`dmg.flat`): `FLAT_RATE` 0.18 on the **whole** stiffness, `FLAT_GRIP` 0.7 on the whole grip, `FLAT_ROLLING` 4 on the rolling resistance. The pressure is not touched.
- **Rolling resistance**: (`rolling` + `resistance`)·load/stiffness, added to the wheel's brake.
- **Vertical**: tyre in series with the spring, without a wheel mass; `Damper` unused.
- **Radius**: contact at the radius of the 3D model; rolling radius and arm = `Radius` + `RadiusRPM`·|Ω|, without deflection.
- **Point of application**: lateral force at the height of the roll centre, longitudinal one at the contact.
- **Rotation of the wheel**: implicit through the longitudinal stiffness (`dfx`).

### 7.2 Durable changes of phase 1

Each stays true after the midpoint and the multibody.

1. **Curves**: replace `finish_curve`, `curve_at` and `curve_peak_slip` with §3.6.
   - Hermite with centred tangents, extrapolated m₀, m_{N−1} = 0, constant final segment.
   - Search of the real maximum and of the fractional X_p; normalisation.
   - c₈ = (1 − D)/(`Step`·X_p); evaluation C(s ; s_p) with a linear drop in D.
   - Local form of the segments.
2. **K** at fitting (`wear_mount`): K = 1/((C + C + C + C)·2500), C = C_lat(10⁻⁴ ; 1) of the new curve.
3. **Peak**: half-cosine of §3.5, F_peak = Fz + S₁·V.
4. **Sensitivity**: cubic of §3.8, **per axis** (lateral and longitudinal separate), at min(Fz, c), a ← −|a|, b bounded. Do not reuse `ai_load_curve`, which averages the two axes (the AI's law).
5. **Slips** (§3.4):
   - divisor max(V ; `MinSpeed`), V = planar velocity of the **hub**;
   - slip point at r − d/2 from the centre;
   - rotation speed at the radius (r − d/2)·cos γ;
   - s_T = sine of the slip angle; |s| and λ.
6. **Blend** (§3.7): blended s_p; longitudinal curve according to the sign of u_L·s_L; blend below 1 m/s; F̂ = F_T + λ(F_L − F_T).
7. **Fmax** (§3.8): μ blended by λ, μ_s of the material, Φ, S₀/(S₀ + V) if S₀ > 0 (and not S₀ > 1), V of the hub.
8. **Force** opposed to the raw slip (§3.9).
9. **Outputs** g and u (§3.9):
   - g replaces `grip_used` for the player (ABS, traction control, automatic gearbox);
   - g = 0 and u = 0 without contact;
   - u replaces the slip fraction of `wear_step`.
10. **Camber** (§3.10): additive thrust and longitudinal loss. Remove `CAMBER_THRUST` and `camber_effect`. γ = arcsin(a·n) signed; in the port, a = wheel axis of the model (steering, toe, geometric camber).
11. **Radius**: r(ω) = `Radius` + `RadiusRPM`·|Ω|; slip radius r − d/2; torque arm r − d; d = deflection of the tyre.
12. **Rolling resistance** (§3.13): (`RollingResistance` + `RESISTANCE`)·d, linear below 1 rad/s. Remove `FLAT_ROLLING`.
13. **Vertical stiffness**: k = `SpringBase` + `SpringkPa`·P, updated **after** the pass (§4.5).
14. **Thermals** (§4):
    - three zones + carcass;
    - move `tyre_heat` and `wear_step` after the update of the body, once per pass, dt = 1/360 s;
    - T_air and T_track from the GDB (`AmbientTemp`, `TrackTemp`, defaults 20 and 21.5 °C); the port already reads `AmbientTemp` for the engine (`phys_set_ambient`);
    - multipliers `*TireHeatMult`;
    - at fitting, zones and carcass at T_dép.
    - Remove `TYRE_ROLL_HEAT`, `TYRE_SLIDE_HEAT`, `TYRE_COOL` and the use of `AMBIENT` for the tyres. The field `air_temp` becomes the carcass.
15. **Relative pressure** P = (P₀/T_dép)·T_c, ratio fixed at fitting.
16. **Φ** (§4.7) replaces `tyre_condition`. It serves at the next evaluation.
17. **Puncture** (§4.6): `SpringBase` × 0.18, `Damper` × 4, Dry × 0.7, ratio P/T; then the rim. Remove `FLAT_GRIP`, `FLAT_RATE`, `FLAT_ROLLING`.
18. **Wear**: the same formula, with u, T̄, P and γ of the new model; overheating on T̄.
19. **Reading**: add `PneumaticTrail`, `Rim`, `Width`, `WetLatLong`, `OptimumPressureBase`, `OptimumPressureMult`, `TempAndPressGrip`.
20. **Kelvin** 273.16.

### 7.3 What can only be approximated without a midpoint or a multibody

| The game's law | Why it waits | Most faithful approximation with a single body |
|---|---|---|
| Fz = k·d − c·(v_C·n) + rim, on a wheel body (P3) | no wheel mass: the tyre is in series with the suspension | keep the series. Take k from §4.5 and d = Fz/k. `Damper` stays unused: a massless wheel node would require its own state, which would be an invention. Rim: if d exceeds r − R_rim, add k_j in parallel with the tyre on the excess, in the series stiffness. |
| Contact by lens and ground grid (P3) | no wheel body | keep the vertical ray under the hub and the normal of the triangle. Add to the contact the growth r₁·abs(Ω) (without touching the static height, which comes from the model's radius as long as the placement is not ported). |
| Real γ (P3) | dynamic camber of the PM | γ = arcsin(a·n) with the wheel axis of the port's current geometry. |
| Forces on the wheel body, at the point P + L·t (P3) | no joints | longitudinal force at the contact. Lateral force at the contact shifted by t backwards along L: the yaw moment of the trail is durable. Keep the height at the roll centre until phase 3. The self-aligning moment −F_T·t can feed the force feedback. |
| Explicit wheel spin (P2) | the port's Euler | keep the implicit term `dfx`, recomputed with the new law: ∂F_L/∂Ω ≈ Fmax·(dF̂/ds)·(r − d/2)/max(V ; `MinSpeed`), evaluated at the current slip. Provisional. |
| Static anchor (P2) | state saved per stage | §3.12: one evaluation per pass, with the derivatives of the anchor in `dfx`. Recommended early, since `MinSpeed` 13 without the anchor makes the tyre too soft below 47 km/h. |
| Two evaluations per step (P2) | midpoint | the slow quantities take the single evaluation of the pass. |

### 7.4 Constants of the port that disappear

| Constant or law of the port | Replaced by |
|---|---|
| `CAMBER_THRUST` 0.84 | thrust `CamberLatLong[1]`·Fmax·g·shape(γ) (§3.10) |
| `camber_effect` (parabolic gain, floor 0.5) | nothing on the grip; longitudinal loss (1 − abs(γ)·C₂·2/π) |
| `TYRE_ROLL_HEAT`, `TYRE_SLIDE_HEAT`, `TYRE_COOL` | Q_r, Q_g, exchanges of §4 with `Heating`, `Transfer`, `AirTreadRate`, K |
| `AMBIENT` 20 °C (tyres) | `AmbientTemp`, `TrackTemp` of the GDB |
| offset 101.3 kPa, 273.15 | relative pressure, 273.16 |
| `tyre_condition` (product of squares, floor 0.3) | Φ = (1 − ½g²)·WG |
| `FLAT_GRIP`, `FLAT_RATE`, `FLAT_ROLLING` | puncture of §4.6 and rim |
| natural spline, whole peak, drop f^(1−D) | Hermite, X_p, linear drop |
| linear `peak_slip`, quadratic `load_sensitivity` | half-cosine, cubic |
| threshold `speed_half` > 1 | S₀ > 0 |

`SLIP_MIN_SPEED` (13) stays: it is the constructor's default. `GROUND_REACH` stays until phase 3.

### 7.5 Advised order and check

1. Curves, K, peak, sensitivity: check the values of §8.1–8.2 before any driving.
2. Slips, blend, force, g and u: §8.3–8.4.
3. Camber, trail, radius, rolling: §8.5.
4. After the step: thermals, pressure, Φ, puncture, wear: §8.6.
5. Anchor, if it is done in phase 1.

The harness `sim.exe wall` will change values. The new references are to be fixed with the user's agreement, as in phase 0. These laws do not touch the AI (`ai_tyre`), which keeps its model.

---

## 8. Control values

Computed by `p1_pneu/controle/*.py` from the player's files. The script reproduces §3–4. Common conditions, unless stated: dry ground, μ_s = 1, w = 0, Φ = 1, γ = 0, V = velocity of the hub along L.

### 8.1 Curves

| Curve | N | `Step` | D | raw y_max | X_p | X_p·`Step` | m₀/y_max |
|---|---|---|---|---|---|---|---|
| AE86 `LatFront` | 341 | 0.005 | 0 | 1.000332 | 7.2989 | 0.0365 | 0.42354 |
| AE86 `LongFrontAccel` | 341 | 0.01 | 0 | 1.000264 | 7.2511 | 0.0725 | 0.42357 |
| AE86 `LongFrontDecel` | 341 | 0.01 | −0.09 | 1.000264 | 7.2511 | 0.0725 | 0.42357 |
| AE86 `LatRear` | 341 | 0.005 | 0 | 1.000356 | 7.3008 | 0.0365 | 0.39623 |
| AE86 `LongRearAccel` | 341 | 0.01 | 0 | 1.000287 | 7.2552 | 0.0726 | 0.39626 |
| AE86 `LongRearDecel` | 341 | 0.01 | −0.09 | 1.000287 | 7.2552 | 0.0726 | 0.39626 |
| NSC06 and Hammer `Default` | 237 | 0.009 | 0 | 1.000069 | 11.1989 | 0.1008 | 0.17786 |

The traction and braking curves of the AE86 have the same points; only D changes.

**Normalised `LatFront`** (value at abscissa X):

| X | 0.5 | 3.5 | 7 | 7.2989 | 8 | 100 | ≥ 340 |
|---|---|---|---|---|---|---|---|
| value | 0.199248 | 0.877025 | 0.999669 | 1.000000 | 0.999477 | 0.973178 | 0.929692 |

First segment, at t = X: p(t) = 0.4235416·t − 0.0500314·t² − 0.0001170·t³.

**C_LatFront(s ; s_p = 0.16715)** (AE86 front, Fz = 2,500 N):

| s | 0.01 | 0.05 | 0.10 | 0.16715 | 0.30 | 0.60 | 1.00 |
|---|---|---|---|---|---|---|---|
| X | 0.4367 | 2.1833 | 4.3667 | 7.2989 | 33.869 | 93.869 | 173.869 |
| C | 0.175397 | 0.685002 | 0.944709 | 1 | 0.992222 | 0.974557 | 0.959937 |

**Drop according to D** (AE86 front, s_p = 0.10553):

| s | 0.05 | 0.10553 | 0.20 | 0.50 | 1.00 |
|---|---|---|---|---|---|
| traction (D = 0): X; C | 3.436; 0.870600 | 7.251; 1 | 16.698; 0.982645 | 46.698; 0.901666 | 96.698; 0.820277 |
| braking (D = −0.09): X; C | 3.436; 0.870600 | 7.251; 1 | 16.964; 0.981882 | 47.809; 0.899160 | 99.217; 0.817622 |

**K**:

| Wheel | C_lat(10⁻⁴ ; 1) | K | 1/K |
|---|---|---|---|
| AE86 front | 3.091124·10⁻⁴ | 0.323507 | 3.0911 |
| AE86 rear | — | 0.345734 | 2.8924 |
| NSC06, Hammer | — | 0.50207 | 1.9917 |

The port today computes for `LatFront` a slope 7 % lower, therefore a K about 7 % higher.

### 8.2 Load sensitivity and peak

**AE86** (S₁ = 0):

| Wheel | Fz (N) | μ_lat/Dry | μ_long/Dry | s_p lat | s_p long |
|---|---|---|---|---|---|
| front | 1,500 | 0.9489 | 0.9726 | 0.16549 | 0.10464 |
| front | 2,500 | 0.9170 | 0.9557 | 0.16715 | 0.10553 |
| front | 3,500 | 0.8867 | 0.9399 | 0.16953 | 0.10680 |
| rear | 1,500 | 0.9557 | 0.9761 | 0.14069 | 0.10516 |
| rear | 2,500 | 0.9280 | 0.9612 | 0.14189 | 0.10590 |
| rear | 3,500 | 0.9017 | 0.9472 | 0.14360 | 0.10699 |

**Game against port, V = 40 m/s** (F_peak = Fz + 400 N for the NSC and the Hammer):

| Car | Fz (N) | μ/Dry game | μ/Dry port | s_p game | s_p port |
|---|---|---|---|---|---|
| NSC06 | 2,000 | 0.9773 | 0.9881 (+1.1 %) | 0.0709 | 0.0918 (+29.5 %) |
| NSC06 | 5,000 | 0.8925 | 0.9490 (+6.3 %) | 0.1115 | 0.1315 (+17.9 %) |
| NSC06 | 7,000 | 0.8123 | 0.9088 (+11.9 %) | 0.1498 | 0.1579 (+5.4 %) |
| NSC06 | 10,000 | 0.6739 | 0.8271 (+22.7 %) | 0.2112 | 0.1976 (−6.4 %) |
| Hammer | 3,000 | 0.9645 | 0.9803 (+1.6 %) | 0.1361 | 0.1514 (+11.3 %) |
| Hammer | 5,000 | 0.9182 | 0.9580 (+4.3 %) | 0.2032 | 0.1952 (−3.9 %) |
| Hammer | 7,000 | 0.8580 | 0.9283 (+8.2 %) | 0.2609 | 0.2390 (−8.4 %) |
| AE86 front lat. | 5,000 | 0.8442 | 0.8419 (−0.3 %) | 0.1741 | 0.1760 (+1.1 %) |

### 8.3 Forces

**AE86 front**, Fz = 2,500 N, V = 20 m/s (factor S₀: 1650/1670), Dry (1.382; 1.322). s_x > 0 = braking; F_x and F_y are opposed to the slip.

| s_x | s_y | λ | s_p | F̂ | g | μ | Fmax (N) | F_x (N) | F_y (N) |
|---|---|---|---|---|---|---|---|---|---|
| 0 | 0.02 | 0 | 0.16715 | 0.3316 | 0.8967 | 1.2674 | 3,130.6 | 0 | −1,038.3 |
| 0 | 0.10 | 0 | 0.16715 | 0.9447 | 0.5109 | 1.2674 | 3,130.6 | 0 | −2,957.5 |
| 0 | 0.30 | 0 | 0.16715 | 0.9922 | 0.1788 | 1.2674 | 3,130.6 | 0 | −3,106.2 |
| +0.05 | 0 | 1 | 0.10553 | 0.8706 | 0.5944 | 1.2633 | 3,120.3 | −2,716.6 | 0 |
| −0.05 | 0 | 1 | 0.10553 | 0.8706 | 0.5944 | 1.2633 | 3,120.3 | +2,716.6 | 0 |
| +0.20 | 0 | 1 | 0.10553 | 0.9819 | 0.1676 | 1.2633 | 3,120.3 | −3,063.8 | 0 |
| −0.20 | 0 | 1 | 0.10553 | 0.9826 | 0.1677 | 1.2633 | 3,120.3 | +3,066.2 | 0 |
| ±0.10 | 0.10 | 0.5 | 0.13634 | 0.9994 | 0.3117 | 1.2653 | 3,125.5 | ∓2,208.8 | −2,208.8 |
| +0.02 | 0.15 | 0.118 | 0.15990 | 0.9995 | 0.3417 | 1.2669 | 3,129.4 | −413.4 | −3,100.3 |

Cornering stiffness at the origin (game): Fmax/(K·s_p) ≈ 57,900 N per unit of s_y, that is about 1,010 N/°.

**AE86 rear**, same conditions: s_y = 0.10 → F_y = −3,180.4 N (g = 0.4795, Fmax = 3,253.9); s_x = −0.05 → F_x = +2,755.2 N.

**Game against port** (AE86 front, same case; port emulated from `curve_at`, `peak_slip`, `load_sensitivity`):

| s_x | s_y | game F_x; F_y | port F_x; F_y |
|---|---|---|---|
| 0 | 0.02 | 0; −1,038 | 0; −978 |
| 0 | 0.10 | 0; −2,958 | 0; −2,905 |
| −0.05 | 0 | +2,717; 0 | +2,653; 0 |
| −0.10 | 0.10 | +2,209; −2,209 | +2,635; −1,669 |

The last case shows the difference of the combined slip: at the same slip, the port gives 24 % less laterally and 19 % more longitudinally under traction or braking.

### 8.4 Longitudinal curve below 1 m/s

AE86 front, Fz = 2,500 N, s_x = −0.30 (traction slip), s_p = 0.10553: C_brake = 0.9514; C_traction = 0.9529.

| u (forward velocity of the hub) | 0 | +0.5 | −0.5 | ≥ +1 | ≤ −1 |
|---|---|---|---|---|---|
| w | ½ | 0.75 | 0.25 | — | — |
| F_L | 0.9521 | 0.9525 | 0.9518 | 0.9529 (traction) | 0.9514 (braking) |

Curves alone in pure slip, |s| = 0.3 / 0.6 / 1.0: braking 0.9514 / 0.8776 / 0.8176; traction 0.9529 / 0.8804 / 0.8203.

### 8.5 Camber thrust at the static camber

Slip almost zero (g ≈ 1). Port: equivalent steering 0.84 × camber and lateral grip gain `camber_effect`.

| Wheel | Setting | γ_peak, C₁ | Fz; V | Fmax | Thrust of the game | Port: steering → force; gain |
|---|---|---|---|---|---|---|
| AE86 front | −1.5° | 2.53°; 0.01 | 2,500; 20 | 3,131 | 25 N (0.8 %) | 1.26° → 1,128 N; ×1.008 |
| NSC06 FR | −2.0° | 2.0°; 0.10 | 5,000; 40 | 6,608 | 661 N (10 %) | 1.68° → 3,364 N; ×1.10 |
| NSC06 FL | +6.0° | 2.0°; 0.10 | 5,000; 40 | 6,608 | 657 N (9.9 %) | 5.04° → 6,524 N; ×0.70 |
| Hammer front | −1.0° | 1.0°; 0.10 | 5,000; 40 | 5,101 | 510 N (10 %) | 0.84° → 721 N; ×1.10 |
| Hammer rear | −0.5° | 0.5°; 0.10 | 5,000; 40 | 5,101 | 510 N (10 %) | 0.42° → 363 N; ×1.10 |

Longitudinal loss at −1.5° (AE86 front, C₂ = 0.433): × 0.9928.

### 8.6 Thermals, pressure, Φ

**Pressure** AE86 front (P₀ = 164.80 kPa, setting 54; T_dép = 20 °C):

| T_c | 20 °C | 60 °C | 80 °C | 95 °C |
|---|---|---|---|---|
| game | 164.8 | 187.3 | 198.5 | 207.0 |
| port | 164.8 | 201.1 | 219.3 | 232.9 |

AE86 rear (P₀ = 154.71 kPa): 175.8 / 186.4 / 194.3 kPa at 60 / 80 / 95 °C.

**Φ** AE86 front, zones = carcass = T, Fz = 2,500 N (P_opt = 174.66 kPa), W = 1:

| T | 20 °C | 60 °C | 95 °C (optimum) | 120 °C |
|---|---|---|---|---|
| Φ game (g_Φ) | 0.9821 (0.1890) | 0.9957 (0.0928) | 0.9998 (0.0185) | 0.9962 (0.0877) |
| port `tyre_condition` | 0.9623 | 0.9896 | 0.9889 | 0.9745 |

**Equilibria** (simulation at 1/360 s for 1,500 s, AE86, air 20 °C, track 21.5 °C, without rain). "Pure rolling" = u = 1, therefore σ = 0.

| Case | Zones T₁ / T₂ / T₃ | Carcass | P (P_opt) | k (N/m) | Φ | Q_r; Q_g (K/s) |
|---|---|---|---|---|---|---|
| front, 30 m/s, 2,500 N, γ = 0, pure rolling | 48.9 / 49.4 / 48.9 | 49.0 | 181.1 (174.7) | 165,203 | 0.9933 | 0.818; 0 |
| front, same, γ = +1.5° | 48.1 / 49.4 / 49.7 | 49.0 | 181.1 | 165,202 | 0.9933 | 0.818; 0 |
| front, 20 m/s, 3,000 N, γ = +1.5°, u = 0.9 | 61.1 / 62.7 / 63.3 | 62.4 | 188.6 (183.3) | 171,028 | 0.9966 | 0.635; 0.353 |
| front, 20 m/s, 3,500 N, γ = +1.5°, u = 0.5 (sustained slide) | 139.2 / 155.3 / 145.7 | 146.7 | 236.0 (192.0) | 207,828 | 0.9888 | 0.609; 2.354 |
| rear, 30 m/s, 2,500 N, γ = 0, pure rolling | 48.7 / 48.3 / 48.7 | 48.6 | 169.8 (174.3) | 179,294 | 0.9933 | 0.848; 0 |
| front, 30 m/s, air 30 °C, track 36 °C | 58.4 / 59.2 / 58.4 | 58.7 | 186.5 | 169,401 | 0.9954 | 0.797; 0 |

Check by hand of the first case: Ω ≈ 30/(0.262 − d/2), d = 2,500/k ≈ 15 mm, Q_r = |Ω|·0.4582·d ≈ 0.82 K/s.

---

## 9. Remaining uncertainties

1. **Direction of the axis a of the PM's wheels** (and therefore sign of γ, side of L and of T). The forces do not depend on it (§3.2). What depends on it: which zone (1 or 3) is the inner one for the HUD, and the side of the trail (behind the contact if a points to the left for the four wheels, which I infer). To be checked in `sub_56BA40` / `sub_569640` (pose of the wheel body) and in the HUD's reader `sub_4B8570`.
2. **Weather object `unk_B24528`.** The attribution +60 = air, +64 = track, +48 = rain, +52/+56 = wetness is drawn from the reader `sub_5C26A0` and from the uses (conduction in contact → track). The update during the session (`sub_5C23A0`, `Minute` entries) was not followed.
3. **Material without `DRY`**: the material's constructor (`sub_499F90`) sets `DRY` to 0, therefore μ_s = 0. Do the installed TDF always give it? Not checked here (TDF reader, another spec).
4. **Ground grid**: reach and details of `sub_554130`, `sub_5576D0`, `sub_553B20`, `sub_5533A0`; exact choice of the triangles tested according to the position in the cell. Phase 3.
5. **Case |s| = 0**: g = u = 0, therefore σ = 1 (§3.9). Read in the code; I did not check whether it happens in the game elsewhere than at the first step.
6. **Fz < 0 with d > 0**: the rolling heat and the conduction still count (d > 0), not the sliding. Case of a rebound, without practical importance.
7. **Empty line in `DATA:`**: it closes the section according to the reader's rules (inventory §3.1). No installed TBC has one.
8. **Stability of the anchor** in the port's scheme (§3.12): estimated figures, not tried.
9. **0.15·`Width`** (wheel+0x25C): no reader in the physics (0x568000–0x5B0000). Perhaps the rendering.

---

## 10. Corrections to the existing notes

The corrections of `spec_integrateur.md` §3.6 and of `spec_reglages.md` D (§3.3, uncertainty 1, annex A) were carried into these files on 12 November 2026. Those of the inventory are only listed here.

- **`spec_integrateur.md` §3.6**
  - The damping of the anchor is **0.4 laterally (T) and 0.1 longitudinally (L)**, and not the reverse (disassembly 0x57165C–0x571684).
  - The stiffness is 75·f·Fmax, and not "proportional to the load".
  - The gap is measured from the projected wheel centre (C.x; P.y; C.z).
  - The advance touches only x and z.
- **`spec_physique_inventaire.md`**
  - §7.1 point 1: resolved, as above.
  - §4.13.20: the lens is cut only on one side, the one where the axis goes down, by a large sphere (§6). It is not a cut at ±0.45·W.
  - §4.13.4–4.13.5 and §6.1 No. 45: the "weak" effect holds for the AE86. On the NSC and the Hammer, the difference of μ (+6 to +12 % between 5 and 7 kN) and of peak (up to +30 % at low load) is **medium to strong**.
  - §4.13.15 and §6.1 No. 19: without the anchor, `MinSpeed` 13 (phase 0) makes the tyre too soft below 47 km/h. The anchor should follow closely.
  - §4.13.19: relief = (`BUMPAMP`·0.25)·(sin kx + sin kz), k = 2π/max(`BUMPWAVELEN` ; 0.4).
- **`spec_reglages.md` D**
  - Uncertainty 1 resolved: K = 1/((C + C + C + C)·2500), three calls of the lateral curve, the first counted twice.
  - Annex A confirmed and completed:
    - T_air = `AmbientTemp`, T_track = `TrackTemp` (defaults 20 and 21.5 °C);
    - the three exchanges with the carcass take its value from the start of the function;
    - the conduction is weighted by the zone, not the convection;
    - |v| is the 3D velocity of the wheel body;
    - the carcass alone is bounded.
  - §3.3: the lateral slip is the sine of the slip angle (already noted by the inventory).
- **`spec_ia_pneus.md`**: nothing to correct. The AI's tyre is another model; it only shares the wear curve and the material.

## 11. Additions of 16 November 2026, evening (work item 10) [H]

- **Uncertainty 3**: the installed `[FEEDBACK]` blocks without `Dry` are walls (`twal`, `cem`, `wall`, `grdr`, `safer`: 64 blocks out of 141); the port's reader starts from the constructor's zeros, like the game: μ_s = 0 on them.
- **Malformed curves**: `spec_physique_inventaire` §9.2.

## 12. Additions of 16 November 2026, night (end of work item 10, copy `p1_frmot`) [H]

- **Direction of the wheels' axis (uncertainty 1, resolved)**: at the setting back (`sub_56BA40` then `sub_569640`), the axis a of each
  wheel is the **first axis of its carrier** (upright, or rigid axle), for the four wheels; it therefore has the direction
  of the body's x axis, to the left, on the left as on the right. The only extra rotation is the buckle of a damaged
  wheel (flag +0x1ED and angles from +0x1F0, written by `sub_5728A0`). The side of the inner zone (1 or 3)
  and that of the trail are those that the port assumes.
- **Tilted body that rolls (artefact of the port of phases 1 and 2)**: gone with the multibody (load of the tyre on the
  wheel body, normal at the contact). Harness `burst` (Hammer, burst tyre, body tilted by 0.085 rad): the car
  set down is at 0.000 km/h after 2.5 s and no longer moves.
