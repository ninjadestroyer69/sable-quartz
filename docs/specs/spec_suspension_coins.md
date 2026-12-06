# Suspension corner by corner: points settled in the exe (phase 1)

Completes `spec_physique_inventaire.md` §4.2 and §4.5 to §4.11. Clean-room reading of `rFactor.exe` (copy `p1_susp\rf.i64`).
The formulas are described in words, without a listing.

## 0. Notations

- Corner i: 0 = FL, 1 = FR, 2 = RL, 3 = RR.
- Strut: segment between the carrier point (wheel centre + `PushrodSpindle`) and the body point (wheel centre + `PushrodBody`).
  At the placement, the two offsets are added **without rotation**, in the axes of the car. The static direction is therefore
  exactly `PushrodBody − PushrodSpindle`.
- c_i = vertical component of the unit vector of the strut at the placement (sign of no importance, |c| is taken).
- s_i = 1/c_i² if `AdjustSuspRates` = 1, otherwise 1.
- L = current length of the strut; L₀ = free length.
- **x = L₀ − L**: compression of the strut. **v = −dL/dt**: compression speed, instantaneous (speeds of the two bodies at the two
  points, projected on the strut).
- F > 0 pushes the two points away from each other (compression force).
- W_i: sprung load of the corner (see §2). RH_i, P_i: values of the setting (min + step·notch) of `RideHeight` and `Packer`.

Common landmarks: `sub_569000` (preparation of a "spring-damper object"), `sub_569150` (force), `sub_569220` (corner),
`sub_576000` (loop of the struts), `sub_57F6F0` (preparation), `sub_578840` (placement). Order in `sub_581220`:
`sub_5697F0` → `sub_578840` → `sub_57F6F0` → `sub_5786A0`.

### 0.1 One same object for the corners and the third elements

`sub_569000` receives three factors (f_spring, f_damp, f_threshold), the block of 8 bump stop values
(`BumpTravel`, `ReboundTravel`, `BumpStopSpring`, `BumpStopRisingSpring`, `BumpStopDamper`, `BumpStopRisingDamper`,
`BumpStage2`, `ReboundStage2`), then the stiffness, the packer, the 4 dampers, a ride height and a static deflection.
It stores:
- stiffness k = stiffness given × f_spring;
- slow and fast dampers × f_damp;
- k_b, k_bm × f_spring; c_b, c_bm × f_damp;
- speed thresholds: `BumpStage2` × f_threshold and `ReboundStage2` × f_threshold (with their sign);
- position thresholds: x_b = (`BumpTravel` + RH + δ − Packer)/√f_threshold and x_r = (`ReboundTravel` + RH + δ)/√f_threshold.

It returns "active" if the stiffness, one of the 4 dampers or one of the 4 bump stop coefficients is non-zero (the thresholds do not
count).

For a corner, `sub_57F6F0` passes **s_i three times** (checked in the disassembly, 0x57F83A–0x57F842). For a third element,
it passes **a three times** (see §1).

`sub_569150` (x, v) gives the force:
1. spring: k·x;
2. damper, continuous:
   - v > 0: slow·v if v ≤ threshold_c, otherwise fast·v + (slow − fast)·threshold_c;
   - v ≤ 0: slow·v if v ≥ threshold_r, otherwise fast·v + (slow − fast)·threshold_r;
3. bump stops (§2).

---

## 1. Third elements (§4.9)

**Answers.**

1. **Factor.** Yes, but it is not the s of a corner. It is **a = ½(s_G + s_D) = ½(1/c²_G + 1/c²_D)** of the two struts of
   the axle, or 1 if `AdjustSuspRates` = 0. It is the same a as for the anti-roll bar. It multiplies:
   - the spring `…3rdSpring`;
   - the 4 dampers `…3rdSlowBump`, `…3rdFastBump`, `…3rdSlowRebound`, `…3rdFastRebound`;
   - the 4 bump stop coefficients `…3rdBumpStop…`;
   - the speed thresholds `…3rdBumpStage2` and `…3rdReboundStage2`.

   The position thresholds are divided by √a. No `SpringMult` and no `DamperMult`.
2. **Input.** Yes. x₃ = ½(x_G + x_D), mean of the **strut** compressions of the two corners, each measured from the free
   length L₀ of its corner. v₃ = ½(v_G + v_D), mean of the strut compression speeds. Same force function `sub_569150`.
3. **Distribution.** Yes. The force F₃ is multiplied by 0.5 (`dbl_682808`) and added to the force of **each** of the two struts
   (0x5762BE–0x5762DA at the front, 0x576376–0x57638C at the rear). It is therefore applied along each strut, with the
   spring of the corner. The computation is done after the anti-roll bar, and only if the two corners of the axle are attached.
4. **Free length.** The third element has **no free length of its own**. Its zero is the mean of the L₀ of the corners. The
   preload comes from the placement: each corner's L₀ is computed with k_c = `Spring` × `SpringMult` + ½ × `…3rdSpring` (raw
   value, without s), see §5. At the static pose, each strut is compressed by W_i/(k_c·s_i·c_i), and the third element is
   compressed by the mean. It therefore carries ½k₃/k_c of the load of each corner (exact if the axle is symmetric).
5. **Bump stop thresholds.**
   - compression: x_b3 = (`…3rdBumpTravel` + ½(RH_G + RH_D) + ½(δ_G + δ_D) − `…3rdPacker`)/√a;
   - rebound: x_r3 = (`…3rdReboundTravel` + ½(RH_G + RH_D) + ½(δ_G + δ_D))/√a.

   It is the **mean of the axle** for the ride height and for the static deflection (δ_i defined in §2), with √a.
   With a = s (symmetric axle), the bump stop engages after `…3rdBumpTravel` + RH_mean − `…3rdPacker` of **mean** travel
   of the wheels from the static pose.
6. **Laws of the bump stops.** Yes, exactly the same function and the same law as for the corners (§2), coefficients × a.

**Activation.** A single flag for both axles: it is true if the front **or** rear third element is active
(§0.1). When it is true, both axles are computed; an element all at zero gives a zero force. Default of all the
keys `Front3rd…` / `Rear3rd…`: 0 (`sub_5A9330`). A `…3rdPacker` / `…3rdSpring` / damper "notch" is worth min + step·notch.

**Landmarks.** `sub_57F6F0` (two calls of `sub_569000` after the bars), `sub_576000` (0x576225–0x576392), `sub_578840`
(end, computation of k_c). **Certainty: strong** (decompiled and disassembled).

---

## 2. Bump stops of the corners (§4.7)

**Law confirmed.** Let e = x − x_b and e_r = x_r − x.
- If x > x_r and e > 0: F_b = (k_b + k_bm·e)·e + v·(c_b + c_bm·e). F_b is added **only if F_b > 0**.
- If x ≤ x_r and e_r > 0: F_r = v·(c_b + c_bm·e_r) − (k_b + k_bm·e_r)·e_r. F_r is added **only if F_r < 0**.
- The two cases exclude each other. The rebound stop uses the **same** four coefficients as the bump stop.
- **The damping term counts in the sign test**: it is the sum spring + damping that is tested. Example:
  a wheel that leaves the bump stop quickly (v very negative) can make F_b ≤ 0; the bump stop then never pulls.
- The rising damping term is c_bm·e·v: **linear** in e. The ISI comment "multiplied by deflection squared"
  is wrong for the damper. It is right for the spring (force k_bm·e²).
- Coefficients on the strut: k_b·s, k_bm·s, c_b·s, c_bm·s (the same s for all, no s^1.5).

**Thresholds.**
- x_b = (`BumpTravel` + RH_i + δ_i − P_i)/√s_i;
- x_r = (`ReboundTravel` + RH_i + δ_i)/√s_i.

**δ_i** = W_i / k_c,i, with k_c,i = `Spring`_i × `SpringMult`_i + ½ × `…3rdSpring` of the axle (values of the setup). It is the
static deflection **at the wheel** of the corner spring, computed at the placement:
- under the **sprung** load of the corner W_i, without unsprung mass or fuel;
- without the tyre, without `SpringRubber`, without s.

W_i is the bilinear share of (M_caisse + 0.5 kg)·g. It is distributed according to the sprung CG (body + tank at 0.5 kg),
with the x and z of the wheels. Simple form, to within 0.1 % (the code estimates this CG a little differently, see §7.1 point 7 of
the inventory):
- rear share = (`Mass`·`CGRear` − m_ns,rear)/(`Mass` − m_ns);
- right share = (`Mass`·`CGRight` − m_ns,right)/(`Mass` − m_ns).

δ_i is stored in a computed field of the HDV's wheel block, which is worth 0.1 before the placement (`sub_5A9350`).

**Consequence with `AdjustSuspRates` = 1.** The static compression of the strut is c_i·δ_i. The bump stop therefore engages after
`BumpTravel` + RH − Packer of wheel travel from the static pose without fuel. The rebound stop engages after
−(`ReboundTravel` + RH) of rebound.

**With `AdjustSuspRates` = 0** (s = 1, 20 HDVs): the static compression of the strut is δ_i/c_i, but the threshold contains δ_i.
The margin on the strut is then `BumpTravel` + RH − P + δ_i·(1 − 1/c_i). It is the game's behaviour: reproduce it as it is.

**Landmarks.** `sub_569150`, `sub_569000`, `sub_578840` (final loop of the springs), `sub_57F6F0`. **Certainty: strong.**

---

## 3. Thresholds of the dampers (§4.6)

- **Compression threshold**: compression speed of the strut v > s_i·`BumpStage2` → fast. Otherwise slow.
- **Rebound threshold**: v < s_i·`ReboundStage2` → fast. Otherwise slow. The threshold is **signed**, not an absolute value:
  **`ReboundStage2` must be negative**. All the installed HDVs have it so (−0.06 to −0.10).
- The factor is indeed **s** (multiplication, checked in the disassembly of `sub_569000`), not c. At the wheel, the threshold is therefore
  `Stage2`·s^1.5. Example FBMW07 front: 0.060 m/s becomes 0.236 m/s on the strut, that is about 0.47 m/s at the wheel.
  It is the game: do not correct it.
- **Defaults**: `BumpStage2` = 0 and `ReboundStage2` = 0 (`sub_5A9330`). With 0, any non-zero speed is "fast".
- **Trap of the sign.**
  - With `ReboundStage2` > 0, the fast branch applies as soon as v ≤ 0. It adds the constant (slow − fast)·s·`ReboundStage2`,
    even at v = 0.
  - With `BumpStage2` < 0, the same offset appears for v > 0.
  - No installed file is in this case.
- Coefficients on the strut: `Slow…` / `Fast…` × `DamperMult` × s.

**Landmarks.** `sub_569000`, `sub_569150`, `sub_57F6F0` (0x57F7B0–0x57F810). **Certainty: strong.**

---

## 4. Anti-roll bars (§4.8)

- **Stiffness.** K = ½ × value × a, with a = ½(1/c²_G + 1/c²_D) if `AdjustSuspRates`, otherwise 1. **Confirmed.**
- **Value.**
  - front (`sub_5AA2F0`): 0 if `AllowNoAntiSway` and v = 0. Otherwise v + `Base` if `SpringBasedAntiSway`, otherwise
    `Rate`₀·v^`Rate`₁ + `Base`;
  - rear (`sub_5AA350`): the same, **without** the `AllowNoAntiSway` test.
- **`AllowNoAntiSway` test.** It is on the **value** v = min + step·notch, compared with 0.0. It is not on the notch.
  A range whose notch 0 is not worth 0 is therefore never "without a bar".
- **Force.** F_G += K·(L_D − L_G) and F_D −= K·(L_D − L_G), on the **current** lengths of the struts. The code computes
  (x − L₀) = −L. The bar is therefore neutral at equal lengths, not at the static pose. It acts only if the two corners of
  the axle are attached.
- **Defaults** (constructor `sub_5AA540`):
  - `AdjustSuspRates` = **1**;
  - `SpringBasedAntiSway` = 0;
  - `AllowNoAntiSway` = **1**;
  - `FrontAntiSwayBase` = `RearAntiSwayBase` = 0;
  - `FrontAntiSwayRate` = `RearAntiSwayRate` = (0, 0).

  With these defaults, a bar "by diameter" is worth 0·v⁰ + 0 = 0.
- The two booleans are read by the reader of booleans (`sub_60B240`).

**Landmarks.** `sub_57F6F0` (0x57FC5F, 0x57FCB7), `sub_5AA2F0`, `sub_5AA350`, `sub_576000` (0x576243–0x576285),
`sub_5AB930` (0x5AD9FA–0x5ADB90). **Certainty: strong.**

---

## 5. `Wedge` (§4.5, `sub_56A130`)

- **Previous value at loading: 0.** At the very end of `sub_578840`, the code:
  1. sets the previous value to 0;
  2. sets the factor f = −c_RL·`WedgePushrod`, with c_RL = √(c²) of the RL strut, whatever `AdjustSuspRates`;
  3. calls `sub_56A130` with the value of the setting (min + step·notch).

  So L₀,RL += value·f, and the previous value becomes the value of the setting.
- **The placement does not take the wedge into account.** The L₀ are computed just before, without wedge. The starting pose is that without
  wedge; the wedge acts as a preload on RL from the first step.
- **Change in a race.** Later, `sub_5722A0` (case 5), called by `sub_595FE0` and `sub_5A5250`, calls `sub_56A130` again
  with the new value. Only the difference with the previous value is added.
- Default of `WedgePushrod`: 0 (constructor). The wedge is then without effect.
- **Reminder of the computation of the L₀** (end of `sub_578840`, for each corner):
  - c_i² is stored for `sub_57F6F0` (s_i and a);
  - δ_i = W_i/k_c,i is stored;
  - L₀,i = L_i + W_i/(k_c,i·s_i·|c_i|).

**Landmarks.** `sub_578840` (end), `sub_56A130`, `sub_5722A0`. **Certainty: strong.**

---

## 6. `SpringRubber` (§7.1 point 7)

- **m = s_i × `SpringMult`_i.** Stiffness of the strut: k = s_i·`SpringMult`_i·(`Spring` + R).
  - R = 0 if the notch `SpringRubberSetting` is 0 ("first value is automatically detached");
  - otherwise R = min + step·notch of `SpringRubberRange`.
- Set up in `sub_57F6F0`: after `sub_569000`, the base stiffness k_base = s·`SpringMult`·`Spring` and the factor
  m = s·`SpringMult` are kept. Then `sub_569FE0` (case 5) sets k = k_base + m·R. In the pits, `sub_596010` calls
  `sub_569FE0` again (not read in detail).
- **No recomputation of L₀**, and the placement ignores R. A rubber present at loading therefore makes the car rest
  a little higher than RH.
- The third element has no rubber.

**Landmarks.** `sub_57F6F0` (0x57F84A–0x57F890), `sub_569FE0`. **Certainty: strong.**

---

## 7. `CGHeight` and masses (§4.2)

- **Body at reference plane + `CGHeight`: confirmed.** The placement aims at the combined CG T (everything but the fuel), with the
  wheels, uprights, axle and tank at 0.5 kg at their positions. It then chooses the CG of the body so as to fall back on T
  in x and z. In y, the computation simplifies exactly: body = plane + `CGHeight`.
- **`Mass`: confirmed.** M_caisse = `Mass` − Σ PM masses of all the bodies except `body` and `driver_head`. The mass of the
  `fuel_tank` is first forced to 0.5 kg, so this 0.5 kg is included. The PM mass of `body` and that of the tank in the PM
  are ignored. The head does not count.
- **Fuel: 0.74 kg/L.**
  - Constant `dbl_6EFC78` = 0.74, and 0.5 = `dbl_682808`.
  - At loading (`sub_57F6F0`, 0x580576): mass of the tank = 0.74·L + 0.5.
  - At each step (`sub_572E80`, 0x572F42): penalties + 0.74·L + 0.5.
- **Reference plane.** It is a horizontal plane of the model's frame, at y = Y₀ − `GraphicalOffset.y`. Y₀ is a field of the model
  set to 0 by its constructor (`spec_placement` §3.2, not read again here). It is therefore at y = −GO.y. It is tied neither to the
  wheel centres of the model, of which only x and z serve, nor to the ground of the model.
  - At the placement, the static ground under corner i is at RH_i **under** this plane.
  - The wheel centre is at R_i − δp_i above this ground. R_i is the radius of the compound (0.325 m by default). δp_i is
    the deflection of the tyre, (g·m_ns,i + W_i)/k_p,i.
  - Relative to the CG of the body: y_wheel = R − δp − RH − `CGHeight`.
  - The tank is placed at: middle of the rear wheels + `FuelTankPos`, with y = plane + `FuelTankPos.y` − g/`FuelTankMotion`₀
    (static sag of its spring).
- **Default of `CGHeight`: 0.2** (constructor `sub_5AA540`). Other defaults: `WedgePushrod` 0, `GraphicalOffset` 0,
  `FuelTankMotion` (560; 0.7).

**Landmarks.** `sub_578840` (start: CG and loads), `sub_5697F0` (names: `fuel_tank`, `driver_head`, `rear_axle`),
`sub_57F6F0`, `sub_572E80`. **Certainty:** strong for CG, mass and 0.74; medium-strong for Y₀ = 0.

---

## 8. Check values — FBMW07, front left (front right in mirror)

Base HDV (`BMW_F1.07.hdv`). The level 0 "Pre-Season" of the upgrades has no active `HDV=` line. The level
"Round 1" sets `PackerSetting` to 15 at the front. Static pose **without fuel**.

| Quantity | Value |
|---|---|
| Δ = `PushrodBody` − `PushrodSpindle` | (−0.530; 0.315; 0.100) m, L = 0.62460 m |
| c; c²; s = 1/c²; √s | 0.504323; 0.254342; 3.93172; 1.98286 |
| `Spring` (notch 13), `SpringMult` 1 | 94,000 N/m at the wheel → 369,582 N/m on the strut |
| `Front3rdSpring` (notch 35) | 70,000 N/m; a = 3.93172 → 275,220 N/m on x₃, half to each strut; at the wheel: 35,000 N/m per wheel in heave (70,000 per axle), 0 in roll |
| k_c = Spring + ½·k₃ | 129,000 N/m |
| Unsprung masses (PM) | 2 × (17.10 + 6.00) + 2 × (19.80 + 6.50) = 98.8 kg |
| M_caisse; sprung weight | 603 − 98.8 − 0.5 = 503.7 kg; (503.7 + 0.5)·9.81 = 4,946.2 N |
| Sprung shares (`CGRear` 0.56, `CGRight` 0.50) | rear 0.56541; right 0.5 |
| W_FL | 1,074.8 N (±0.1 %) |
| δ = W/k_c; static compression of the strut x_s = c·δ | 8.332 mm; 4.202 mm |
| RH; Packer; `BumpTravel`; `ReboundTravel` | 0.038; 0.013; −0.006; −0.057 m |
| x_b corner; margin from the pose | 13.784 mm; +9.582 mm of strut = 19.0 mm at the wheel |
| x_r corner; margin | −5.380 mm; −9.582 mm of strut = 19.0 mm of rebound at the wheel |
| 3rd: Packer (notch 5); `BumpTravel`; `ReboundTravel` | 0.005; −0.005; −0.065 m |
| x_b3; margin on x₃ | 18.323 mm; +14.121 mm = 28.0 mm of mean heave at the wheel |
| x_r3; margin | −9.415 mm; −13.617 mm = 27.0 mm of mean rebound at the wheel |
| Stage2 thresholds (corner and 3rd) | ±0.060 × s = ±0.2359 m/s on the strut (≈ 0.468 m/s at the wheel) |
| Corner dampers: slow/fast bump, slow/fast rebound | 4,500 / 2,500 / 9,000 / 4,500 → strut 17,693 / 9,829 / 35,385 / 17,693 N·s/m |
| 3rd dampers (notches 6/2/4/2) | 750 / 250 / 1,000 / 500 → × a = 2,949 / 983 / 3,932 / 1,966 N·s/m |
| Bump stop of the corner and 3rd, on the strut | k_b 589,758 N/m; k_bm 2.752·10⁷ N/m²; c_b 9,436 N·s/m; c_bm 2.752·10⁶ N·s/m² |
| Front bar (notch 60, by spring, Base 0) | value 140,000 → K = ½ × 140,000 × 3.93172 = 275,220 N/m on (L_D − L_G) |
| Check of the balance | (369,582 + ½·275,220) × 4.202 mm × c = 1,074.8 N = W ✓ |
