# Clean-room specification — Aerodynamics of the player's car (rFactor 1.255)

12 November 2026. Detailed spec planned in §7.2 of `spec_physique_inventaire.md` (phase 1, with the elements of phase 4 on the slipstream).

**Sources.**
- `rFactor.exe` 1.255: private copy `p1_aero/rf.i64`, queries `p1_aero/q.py`, raw outputs `p1_aero/r1.txt` to `r9.txt`.
- Decompilations already made for the inventory: `physinv/dec/aero.txt`, `prep.txt`, `eval.txt`, `hdv_read.txt`, `damage.txt`, `susp_setup.txt`.
- The disassembly was read again where the sign mattered (`sub_5765D0`, `sub_576420`). Everything was read for the behaviour only. The `sub_XXXXXX`, the addresses and the offsets ("car+0x2660") are **landmarks**.
- Player's files, read without modification: `NSC06_Centennial.hdv`, `NSC06_Upgrades.ini`, `TrackConfigsBase.ini` of the NSC and of the FBMW07, `BMW_F1.07.hdv`, `BMWP86-7_engine.ini`, `AE86_N2.hdv`.
- Port: `game/physics.c` and `garage.c`, read without modification. The functions are cited by their name: the file is changing at the moment.

**Conventions.**
- Body frame: x to the left, y up, z to the rear (the nose towards −z).
- R is the orientation of the body. "Local" means "in the body's axes".
- Speeds in m/s. Aero coefficients in N/(m/s)²: a force is C·u².
- "Car" = physics object of the player (global `dbl_B1AF30`). "Vehicle" = the game object of the car (rendering, damage, wake), reached through the pointer car+0x2BAC.
- A setting k is **v = min + step·notch**, the notch bounded to [0; n−1] (`sub_5B5140`). The setting numbers are those of the exe: 10 and 11 fenders, 28 front wing, 29 rear wing, 30 radiator, 31 brake ducts.
- A setting polynomial is written P(v) = p₀ + p₁v + p₂v², with (p₀, p₁, p₂) the key `…Params`.

**Neighbouring notes.**
- `spec_physique_inventaire.md` §4.14, §4.19, §4.20, §6, §7.1 (points 8 and 9).
- `spec_integrateur.md`: two evaluations per step, midpoint.
- `spec_contact.md` §11: damage at 40 Hz.
- `spec_ai_physics.md`: the AI has its own aero model, outside this note.

---

## 0. What to remember

1. **All the aero acts on the body alone**, as a force at a point plus a rotation torque. It depends only on the pose and the speed of the body, on heights measured under points fixed to the body, on the settings and on the wake. **Nothing needs the multibody**: almost all the laws are lasting from phase 1 on (§12.2).
2. **Elements**: body (with radiator and ducts), front wing, rear wing, diffuser, left fender, right fender, and an intake term read by the engine. Everything is computed at **every evaluation** of the forces (`sub_5765D0`, twice per step in the game), after the suspension.
3. **Body and wings are "table" elements**: six triplets (`Left`, `Right`, `Up`, `Down`, `Aft`, `Fore`) and a triplet `Rot`. The game rewrites the triplet `Fore`:
   - wing: `Fore.y` = f(ψ)·(C_L(v) [+ `FWLiftHeight`·h_FW]) at every evaluation, `Fore.z` = C_D(v);
   - body: `Fore.y` prepared (`BodyFore.y` + ducts + radiator), `Fore.z` rewritten at every evaluation by the drag that depends on the heights.
4. **Height of the front wing**: it is the height of its **centre** (`FWCenter`, above the reference plane) above the track. For the NSC, h_FW ≈ 0.37 m, so C_L ≈ −0.25 and not −0.625. The port's front wing presses 2.5 times too much: at 50 m/s, the port's NSC has 83 % of its downforce on the front axle, against 57 % in the game (§13.1).
5. **h_F and h_R** are the means of the heights of the body points 0–1 and 2–3, **whatever these points are**. For the NSC, h_R is the mean of the nose and of the rear left corner.
6. **Diffuser**: complete law in h_F, h_R, rake, stall and yaw. It acts only if it presses down. For the FBMW07, it is the largest element (≈ 40 % of the downforce). The port has none.
7. **Fenders** `[LEFTFENDER]` / `[RIGHTFENDER]`: two simple elements (lift weighted by the yaw, drag), fixed to the body like the wings. No multibody is needed.
8. **Torn-off wing**: no force, no height, no `Rot` torque.
9. **Slipstream** (phase 4, §10):
   - the wake is an air speed, directed forwards behind a leader;
   - it is sampled at ±1 m from the overall CG of the car, **at 8 Hz**;
   - the wings, the fenders and the intake lose "lift speed" in the wake;
   - **the body and the diffuser gain some** (sign checked in the disassembly);
   - reference z₀ = car+0x1E40.
10. **Correction of the inventory (§7.1 point 8)**:
    - `sub_56A1B0` is the rear wing;
    - the radiator's coefficient is set by `sub_56A200`: κ_R = `RadiatorCooling[0]` + `RadiatorCooling[1]`·v_R. The port already does the same.

---

## 1. Common frame

### 1.1 Where and when

| Moment | Function | What is done |
|---|---|---|
| Reading of the HDV | `sub_5AB930`, `sub_5A9960` (fenders), `sub_5A9B50` (triplets), `sub_5A9D50` (`Rot`); engine `sub_5AAD90` (`RamCenter`, `RamDraftMult`, `RadiatorCooling`) | keys, activation flags |
| HDV constructor | `sub_5AA540`, `sub_5A9920` (fenders), `sub_5A9AF0` (tables) | defaults (§3 to §8) |
| Preparation | `sub_56A250`, called by `sub_57F6F0` after the placement | copies, polynomials of the settings, yaw parameters, stall coefficients |
| Preparation | `sub_57F6F0` | centres of the elements, body points |
| Setting changed during a session | `sub_5722A0`, called by `sub_595FE0` (probably the settings of the pit stop: [PITMENU] offers `FenderFlare` and `Radiator`) and by `sub_5A5250` (radiator cover lost) | no. 10 and 11 → `sub_568FC0`; 28 → `sub_56A160`; 29 → `sub_56A1B0`; 30 → `sub_56A200`. The ducts (31) are read only at the preparation |
| Every evaluation | `sub_57B8C0` → `sub_575890` | height of the front wing (before the tyres), then heights of the 12 body points and body–ground contact (after the tyres) |
| Every evaluation | `sub_57B8C0` → `sub_5765D0` | aero, after the struts (`sub_576000`), before the gravity |
| Every 45 steps (8 Hz) | `sub_4625A0` → `sub_45FA80` | samples of the wake (§10) |
| Hits (40 Hz) | `sub_5A5250` | aero damage, torn-off wings (§9) |

In `sub_5765D0`, the order is: heights h_F, h_R; wake in local axes; body; diffuser; left fender; right fender; front wing; rear wing; sum of the `Rot` torques; intake term. The order changes nothing: each element adds its force.

### 1.2 Reference plane and centres (`sub_57F6F0`)

- All positions are in the body frame, **origin at the CG of the body** (without wheels, uprights or tank).
- **Middle of the front axle** M_F: mean of the x and z positions of the two front wheel bodies, at the end of the placement. Its height is **y = −`CGHeight`**: this is the reference plane. Same thing for M_R at the rear.
- **Middle of the wheelbase** M_M = ½(M_F + M_R), also at y = −`CGHeight`.
- **Centres** (key added to the base point):

| Element | Base | Key | Stored at |
|---|---|---|---|
| Front wing | M_F | `FWCenter` | car+0x23DC |
| Left / right fender | M_F | `FenderCenter` | car+0x22D8 / +0x235C |
| Rear wing | M_R | `RWCenter` | car+0x24D0 |
| Body | M_R | `BodyCenter` | car+0x25C0 |
| Diffuser | M_R | `DiffuserCenter` | car+0x271C |
| Intake | M_R | `RamCenter` | car+0x28E0 |

### 1.3 Value of the settings and polynomials

| Setting | No. | Value | What depends on it | Function |
|---|---|---|---|---|
| `FWRange` / `FWSetting` | 28 | v_FW | C_L,FW = `FWLiftParams`(v_FW), C_D,FW = `FWDragParams`(v_FW) | `sub_56A160` |
| `RWRange` / `RWSetting` | 29 | v_RW | C_L,RW = `RWLiftParams`(v_RW), C_D,RW = `RWDragParams`(v_RW) | `sub_56A1B0` |
| `RadiatorRange` / `RadiatorSetting` | 30 | v_R | body `Fore.y`, base drag, κ_R | `sub_56A200` |
| `BrakeDuctRange` / `BrakeDuctSetting` | 31 | v_BD | body `Fore.y`, base drag (and the cooling of the brakes, outside the aero) | `sub_56A250` |
| `FenderFlareRange` / `FenderFlareSetting` ([LEFTFENDER] / [RIGHTFENDER]), or `LeftFenderFlareRange` / `RightFenderFlareRange` of [SUSPENSION] | 10 / 11 | φ (m) | C_L(φ) = `FenderLiftParams`(φ), C_D(φ) = `FenderDragParams`(φ) | `sub_568FC0` |

- Body:
  - body `Fore.y` = `BodyFore.y` + `BrakeDuctLift`·v_BD + `RadiatorLift`·v_R;
  - base drag T₀ = `BodyDragBase` + `BrakeDuctDrag`·v_BD + `RadiatorDrag`·v_R;
  - κ_R = `RadiatorCooling[0]` + `RadiatorCooling[1]`·v_R (car+0x29AC). Defaults (0.00047; 0.00019). The water's thermal model (`sub_572E80`, after the step) multiplies it by the local forward speed of the CG (0.2 × the speed in reverse). The port (`engine_heat`) does the same.
- The two writings of setting no. 10 (or 11) aim at the same slot (setting + 0xCB0 + 64·no., seen in the disassembly of `sub_5A9960`; `sub_5A8B30` receives the same number): the last one read in the HDV wins.
- In the `.SVM`, these settings are written `FenderFlareSetting` under [LEFTFENDER] and [RIGHTFENDER].

### 1.4 The table element (`sub_568D30`)

**Inputs**:
- u = (u_x, u_y, u_z), local relative speed (speed minus wake);
- s, the **lift speed** (§1.6);
- ω, local angular velocity of the body;
- the element's table: `Left`, `Right`, `Up`, `Down`, `Aft`, `Fore`, then `Rot`.

**Choice of the triplets**, by the sign of each component:
- X = `Left` if u_x > 0, otherwise `Right`;
- Y = `Up` if u_y > 0, otherwise `Down`;
- Z = `Aft` if u_z > 0, otherwise `Fore`.

A zero component takes `Right`, `Down` or `Fore`, but it is multiplied by 0.

**Local force**:
- F_x = X.x·u_x² + Y.x·u_y² + Z.x·u_z²
- F_y = X.y·u_x² + Y.y·u_y² + **Z.y·s²**
- F_z = X.z·u_x² + Y.z·u_y² + Z.z·u_z²

Only the lift of the fore/aft triplet takes s² instead of u_z².

**Local torque**: τ_i = −`Rot`_i·ω_i·|ω_i|, for each axis.

**Reading**:
- triplets by `sub_5A9B50` (`sub_60B7F0`: **no operator** `*=`…); a message is written if a component pushes in the direction of the motion, the value is kept;
- `Rot` by `sub_5A9D50`, which takes the **absolute value** of each component;
- default: the 21 numbers at 0 (`sub_5A9AF0`).

### 1.5 Yaw factor (`sub_568EB0`, parameters `sub_568E60`)

**Inputs**: u_x and u_z of the element (relative speed at the element's point).
- ψ = |atan2(u_x, −u_z)|: 0 when the air comes straight at the nose;
- c = u_z²/(u_x² + u_z²) = cos²ψ.

**Formula**: f(ψ) = [1 − S·(1 − c⁴)]·P(ψ), where c⁴ = cos⁸ψ.

**Peak**: P(ψ) = 1 + ½(M − 1)·(1 − cos(π·ψ/ψ_p)) if M ≠ 1 and ψ < 2ψ_p; otherwise P = 1.
- P is M at ψ = ψ_p and comes back to 1 at 2ψ_p.
- ψ_p ≤ 0 gives P = 1.
- If u_x = u_z = 0: f = 1.

**Preparation** (`sub_568E60`): S, 2ψ_p, π/ψ_p (0 if ψ_p ≤ 0) and ½(M − 1) are stored. Constants: π (`dbl_673F38`), 1 (`dbl_673918`), ½ (`dbl_682808`).

**Keys**: `…Sideways` = S (default 0); `…PeakYaw` = (ψ_p in degrees, M), default (0; 1).
- They are read without an operator, and the angle is converted to radians only if the key is read.
- `FWPeakYaw` (`HDV=` lines of the NSC) and `RWPeakYaw` (Rayzor) **are not keys of the exe**.

**Use**: the lift of the front wing, of the rear wing, of the fenders and of the diffuser. **Not the body.**

### 1.6 Relative speed and lift speed

Notation: v_G is the speed of the body's CG. For an element of centre c, the point is P = R·c (world offset) and its speed is v_P = v_G + ω × P. W(z) is the wake in local axes at the local coordinate z (§10.5); W = 0 without a leader.

| Element | Speed u (local) | Lift speed s | Coefficient m |
|---|---|---|---|
| Body | Rᵀv_G − W(z_body) | (Rᵀv_G)_z **+** m·min(W_z(z_body); 0) | `BodyDraftLiftMult` |
| Diffuser | that of the body | (Rᵀv_G)_z **+** m·min(W_z(z_body); 0) | `DiffuserDraftLiftMult` |
| Front wing, rear wing | Rᵀv_P − W(z_c) | (Rᵀv_P)_z **−** m·min(W_z(z_c); 0) | `FW/RWDraftLiftMult` |
| Fenders | Rᵀv_P − W(z_c) | (Rᵀv_P)_z **−** m·min(W_z(z_c); 0) | `FenderDraftLiftMult` |

- Without a wake, s = u_z: the local z speed of the CG (body, diffuser) or of the point (wings, fenders).
- The diffuser takes the speed and the wake **at the body's centre**, not at its own centre.
- The signs "+" and "−" were read again in the disassembly (0x5768BC–0x576904 for the body and the diffuser, 0x576CCC–0x576D01 and 0x576ECD–0x576F0C for the wings, 0x576508–0x576522 for the fenders). Their effect is in §10.6.

### 1.7 Application

- The local force is turned into the world (R·F) and applied at the point R·c of the body (`sub_6249C0`: force and torque r × F).
- The `Rot` torques of the body, of the front wing and of the rear wing are summed in local axes, turned, then added to the body's torque. The fenders and the diffuser have no `Rot`.

---

## 2. Body points and heights (§4.14.7, §4.19)

### 2.1 Keys (`sub_5AB930`, [GENERAL], only the lines that contain "Undertray")

| Key | n | Meaning | Default (constructor) |
|---|---|---|---|
| `FLUndertray`, `FRUndertray`, `RLUndertray`, `RRUndertray` | 3 | points 0, 1, 2, 3 | (0; 0.1; 0) |
| `Undertray00` … `Undertray11` | 3 | points 0 to 11; **a single one of these keys switches the frame** | (0; 0.1; 0) |
| `UndertrayParams` | 3 | k (N/m), c (N·s/m), μ | (385,000; 17,500; 2.0) |

`FLUndertray` and `Undertray00` write the same slot: the last one read wins. The frame flag is 1 at the start (HDV+0x241C); any `Undertray%02d` line read sets it to 0.

### 2.2 Position of the points (`sub_57F6F0`, stored at car+0x1EC8, stride of 24 bytes)

- **Flag at 1** (no `UndertrayNN` key): points 0 and 1 = M_F + key; points 2 and 3 = M_R + key; points 4 to 11 = M_M + key.
- **Flag at 0**: the 12 points = M_M + key.
- The base height is always the reference plane (y = −`CGHeight`).

The points are fixed to the body: their world position follows the pose of the body.

### 2.3 Height of a point (`sub_575890`, at every evaluation)

1. World position: P = (position of the body's CG) + R·p.
2. Search for the ground under (P_x, P_z), from the origin P_y + 0.15 (`dbl_6E1018`):
   - among the track triangles under this point, the game keeps the one whose surface is **the nearest vertically to the origin** (best initial gap 10³⁷, `dbl_673908`);
   - it refuses any surface more than 0.35 m (`dbl_6989A8`) above the origin, that is more than 0.50 m above the point;
   - **no limit downwards**;
   - the triangle found at the previous evaluation is tried first and kept if it fits (cache per point at car+0x2060);
   - the surface is the quadratic patch of the triangle (`sub_5533A0`).
3. If a ground is found: h = P_y − [y_ground + relief]. The material's relief is the same as for the tyres: (`BUMPAMP`/4)·(sin k·P_x + sin k·P_z), with k taken from `BUMPWAVELEN` (inventory §4.13.19).
4. Otherwise, **the previous value is kept**.
5. h is not bounded: negative = penetration. Stored at car+0x2090 + 8·j.

Value before the first contact: the preparation fills these slots with a value of the setting (uncertainty 1).

### 2.4 Aero heights (`sub_5765D0`)

- **h_F** = ½(h₀ + h₁), bounded to [0; `BodyMaxHeight`].
- **h_R** = ½(h₂ + h₃), bounded the same way.
- **h̄₄** = ¼(h₀ + h₁ + h₂ + h₃), **not bounded**: it is used only for the stall of the diffuser.
- Constants: ½ (`dbl_682808`), ¼ (`dbl_6741F0`).
- `BodyMaxHeight` is 0 by default. Without this key, h_F = h_R = 0.
- The game takes the points 0 to 3 as they are:
  - NSC: 0 and 1 = front corners, 2 = nose at the centre, 3 = rear left corner;
  - FBMW07: 0–1 at 0.55 m behind the front axle, 2–3 at 0.25 m in front of the rear axle;
  - AE86: the four corners.

### 2.5 Height of the front wing (`sub_575890`, before the tyres)

- Computed if the front wing is not torn off (the activation flag is not tested here).
- P_FW = position of the CG + R·c_FW. Same search for the ground (0.15; 0.35), but **without relief**. Cache at car+0x2380.
- Ground found: h_FW = P_FW,y − y_ground. Otherwise: h_FW = `FWMaxHeight`.
- In `sub_5765D0`, h_FW is bounded to [0; `FWMaxHeight`], and the bounded value is written back (car+0x2384).

### 2.6 Body–ground contact (same points, §4.19)

This contact is outside the aero, but it must use the same points and the same heights. For each point where h < 0:
1. n: normal of the ground patch at (P_x, P_z);
2. v_p: speed of the point;
3. normal force F_n = |k|·(−h) − |c|·(v_p·n);
4. if F_n > 0: v_t = v_p − (v_p·n)·n, divided by |v_t| only if |v_t| > 1 m/s;
5. force F = F_n·(n − |μ|·μ_mat·v_t), applied at the point.

μ_mat is the material's body friction (field +44, probably `COLLFRICT`). The rest (sparks, scraping noise) is not physics.

---

## 3. Front wing `[FRONTWING]`

| Key | n | Meaning | Default | Stored (HDV → car) |
|---|---|---|---|---|
| `FWDragParams` | 3 | C_D(v); **reading it activates the wing** | 0 | +0x41C → +0x21EC |
| `FWLiftParams` | 3 | C_L(v) | 0 | +0x434 → +0x21D4 |
| `FWDraftLiftMult` | 1 | m (§1.6) | 1.0 | +0x44C → +0x237C |
| `FWMaxHeight` | 1 | bound of h_FW (m); **default 0** | 0 | +0x414 → +0x238C |
| `FWLiftHeight` | 1 | ∂C_L/∂h | 0 | +0x454 → +0x23B4 |
| `FWLiftSideways`, `FWLiftPeakYaw` | 1, 2 | S; (ψ_p°, M) | 0; (0; 1) | → +0x23BC |
| `FWLeft` … `FWFore`, `FWRot` | 3 each | table | 0 | +0x474 → +0x23F4 |
| `FWCenter` | 3 | from M_F | 0 | +0x51C → +0x23DC |
| `FWRange` / `FWSetting` | 3 / 1 | setting no. 28 | — | — |

**Rule, at every evaluation**, if the wing is active (car+0x2374) and not torn off (§9.1):
1. h_FW (§2.5), bounded to [0; `FWMaxHeight`];
2. u and s at the centre of the wing (§1.6);
3. f = f(ψ) with the parameters of the front wing;
4. `Fore.y` ← f·(C_L,FW + `FWLiftHeight`·h_FW) (car+0x2474);
5. table (§1.4) with `Fore.z` = C_D,FW (set at the preparation and at each change of setting no. 28);
6. force at the centre; torque `FWRot`.

**Special cases**:
- `FWFore.y` and `FWFore.z` of the file are not used; `FWFore.x` is used.
- Without a ground under the centre, h_FW = `FWMaxHeight`: with `FWLiftHeight` > 0, this is the weakest downforce.
- The other triplets (`FWLeft`…`FWAft`) and `FWRot` act even if C_L = C_D = 0, as soon as `FWDragParams` has been read.
- Damage: §9.2.

---

## 4. Rear wing `[REARWING]`

Like the front wing, **without the height term**.

| Key | Default | Stored (car) |
|---|---|---|
| `RWDragParams` (activates the wing), `RWLiftParams` | 0 | +0x221C, +0x2204; flag +0x249C |
| `RWDraftLiftMult` | 1.0 | +0x24A8 |
| `RWLiftSideways`, `RWLiftPeakYaw` | 0; (0; 1) | +0x24B0 |
| `RWLeft` … `RWFore`, `RWRot` | 0 | +0x24E8 |
| `RWCenter` | 0, from M_R | +0x24D0 |
| `RWRange` / `RWSetting` | setting no. 29 | — |

**At every evaluation**, if the wing is active and not torn off:
- `Fore.y` ← f(ψ)·C_L,RW (car+0x2568);
- `Fore.z` = C_D,RW;
- table, force at the centre, torque `RWRot`.

---

## 5. Body `[BODYAERO]`, radiator, ducts

| Key | n | Default | Stored (car) |
|---|---|---|---|
| `BodyDragBase` | 1 | 0 | in T₀ (+0x2590) |
| `BodyDragHeightAvg`, `BodyDragHeightDiff` | 1, 1 | 0 | +0x2598, +0x25A0 |
| `BodyMaxHeight` | 1 | **0** (also bounds the heights of the diffuser) | +0x25A8 |
| `DraftBalanceMult` | 1 | 1.0 | +0x25B0 (§10.5) |
| `BodyDraftLiftMult` | 1 | 1.0 | +0x25B8 |
| `BodyLeft` … `BodyFore`, `BodyRot` | 3 | 0 | +0x25D8 |
| `BodyCenter` | 3 | 0, from M_R | +0x25C0 |
| `RadiatorDrag`, `RadiatorLift`, `RadiatorRange` / `Setting` | 1, 1, 3/1 | 0 | setting no. 30 |
| `BrakeDuctDrag`, `BrakeDuctLift`, `BrakeDuctRange` / `Setting` | 1, 1, 3/1 | 0 | setting no. 31 |
| `BaseDropoff` … `SideFollowingExponent` | 1 | sentinel −5·10⁵⁰ (`dbl_6985A8`) | slipstream (§10.3) |

**At every evaluation** (always active):
1. h_F, h_R (§2.4);
2. `Fore.z` ← T₀ + `BodyDragHeightAvg`·½(h_F + h_R) + `BodyDragHeightDiff`·|h_F − h_R| (car+0x2660);
3. u and s **at the CG** of the body (§1.6); **no yaw factor**;
4. table with `Fore.y` = `BodyFore.y` + `BrakeDuctLift`·v_BD + `RadiatorLift`·v_R (car+0x2658, prepared);
5. force at the body's centre; torque `BodyRot`.

**Special cases**:
- `BodyFore.z` of the file is never used: the HDV says so ("drag overwritten"). `BodyFore.x` is used.
- In reverse (u_z > 0), `BodyAft` is used. The drag that depends on the heights then does not act.
- Damage: it is added to `Fore.y` and to T₀ (§9.2).

---

## 6. Diffuser `[DIFFUSER]`

| Key | n | Meaning | Default | Stored (car) |
|---|---|---|---|---|
| `DiffuserBase` | 3 | B₀, B₁, B₂ in h_R; **reading it activates the diffuser** | 0 | +0x2684, +0x268C, +0x2694; flag +0x2680 |
| `DiffuserFrontHeight` | 1 | F_H, in h_F | 0 | +0x26A4 |
| `DiffuserRake` | 3 | R₀ optimal rake (h_R − h_F), R₁, R₂ | 0 | +0x26AC, +0x26B4, +0x26BC |
| `DiffuserLimits` | 3 | **in this order**: L₀ stall height (0 = none), L₁ maximum h_R, L₂ maximum rake gap | 0; +∞; +∞ (DBL_MAX) | +0x26CC, +0x269C, +0x26C4 |
| `DiffuserStall` | 2 | S₀ (0 = minimum, 1 = mean), S₁ loss when bottoming | 0; 0 | +0x26E4; coefficients +0x26D4, +0x26DC, +0x26EC |
| `DiffuserDraftLiftMult` | 1 | m (§1.6) | 1.0 | +0x26F4 |
| `DiffuserSideways`, `DiffuserPeakYaw` | 1, 2 | yaw | 0; (0; 1) | +0x26FC |
| `DiffuserCenter` | 3 | from M_R | 0 | +0x271C |

**Preparation** (`sub_56A250`):
- if L₀ ≤ 0: L₀ ← 0, and there is no stall;
- otherwise: a₂ = −S₁/L₀², a₁ = 2·S₁/L₀, a₀ = 1 − S₁ (constants −1 `dbl_673920`, −2 `dbl_6EF970`).

**At every evaluation**, if the diffuser is active and if s_d < 0 (the car moves forwards, §1.6):
1. h′ = min(h_R; L₁);
2. r = h_R − h_F − R₀, bounded to [−L₂; L₂];
3. C = B₀ + B₁·h′ + B₂·h′² + F_H·h_F + R₁·r + R₂·r²;
4. **stall**, if L₀ ≠ 0:
   - h_min = min(h_F; h_R) (bounded heights);
   - h_s = h_min + S₀·(h̄₄ − h_min) (h̄₄ not bounded);
   - if h_s < L₀: C ← g·C, with g = 1 − S₁·(1 − h_s/L₀)² if h_s > 0, and g = 1 − S₁ if h_s ≤ 0;
5. f = f(ψ), computed on the body's u with the parameters of the diffuser;
6. **if f·C < 0**: force F_y = f·C·s_d² along the y axis of the body, at the diffuser's centre.

There is no drag, no table and no `Rot`. A positive C (lift) is never applied.

**Bounds**: h_F and h_R are already bounded by `BodyMaxHeight`; without this key, the diffuser sees h = 0.

---

## 7. Fenders `[LEFTFENDER]` / `[RIGHTFENDER]`

**Reading** (`sub_5A9960`, one section per fender):

| Key | n | Default (`sub_5A9920`) |
|---|---|---|
| `FenderCenter` | 3 | 0, from M_F; **reading it activates the fender** |
| `FenderDragParams` | 3 | 0 (polynomial in φ) |
| `FenderLiftParams` | 3 | 0 (polynomial in φ) |
| `FenderSideways` | 1 | 0 |
| `FenderDraftLiftMult` | 1 | 1.0 |
| `FenderPeakYaw` | 2 | (0; 1), read without an operator, degrees → radians |
| `FenderFlareRange` / `FenderFlareSetting` | 3 / 1 | setting no. 10 (left) or 11 (right) |

**Preparation** (`sub_568F50` then `sub_568FC0`): blocks car+0x226C (left) and +0x22F0 (right); C_L(φ) at +0x34 and C_D(φ) at +0x3C in the block.

**At every evaluation** (`sub_576420`), if the fender is active:
1. u and s at the fender's centre, speed of the point included (§1.6);
2. only if u_z < 0: f = f(ψ) with the parameters of the fender;
3. local force (0; f·C_L(φ)·s²; C_D(φ)·u_z²), at the fender's centre.

The fender has no table, no `Rot` and cannot be torn off. Its drag takes the whole relative speed (wake deducted), not the lift speed.

**How to connect them in the port**: in the game too, the fenders push **on the body**, at a fixed point of the body frame. In the single-body port, they are two more points on the car, like the wings. Nothing is approximated.

---

## 8. Intake term (car+0x2900)

- Value: a = −(Rᵀv_A)_z + `RamDraftMult`·min(W_z(z_A); 0), with v_A the speed at the point `RamCenter`.
- It is the forward speed of the air intake, minus `RamDraftMult`·|W_z| when the wake pushes forwards.
- Keys (engine reader `sub_5AAD90`, stored in the HDV structure): `RamCenter`, default **(0; 0.25; 1.5)** from M_R; `RamDraftMult`, default 1.0.
- Computed at every evaluation, read by `RamEffects` of the engine (inventory §4.15.4; default 0, so without effect without this key).

---

## 9. Damage

### 9.1 Torn-off wing

- Each wing is skipped entirely (force, `Rot`, and for the front one the height) when:
  - the damage file gives it a part (non-null pointer in the vehicle);
  - **and** this part is no longer attached.
- Tests at 0x576C86 (front) and 0x576E60 (rear).
- The tearing off happens in `sub_5A5250` → `sub_59B670` (case 4 = front, 5 = rear) → `sub_58FFB0`, which clears the "attached" flag.
- A wing without a damage part is never torn off.

### 9.2 Damaged aero (`sub_5A5250`, per zone of the hit, x = share of the hit)

| Zone | Function | Split |
|---|---|---|
| front | `sub_572730` | front wing 0.25x, body 0.75x |
| middle | `sub_572760` | body u·x, diffuser (1 − u)·x, u drawn at random |
| rear | `sub_5727B0` | rear wing 0.25x, diffuser 0.75x |

Effects:
- **Wing or body** (`sub_572460`, `sub_572530`, `sub_572660`):
  - base lift (p₀ of `…LiftParams`, or the body's base `Fore.y`) += 0.23·x (`dbl_6EFBC8`), at most the original value + 0.25 (`dbl_6741F0`);
  - base drag (p₀ of `…DragParams`, or T₀) += 0.18·x (`dbl_6EF828`), at most the original + 0.20 (`dbl_6827E0`);
  - then the polynomial is computed again. For a wing, the damage therefore enters **into C_L, before f(ψ) and before the height term**.
- **Diffuser** (`sub_572600`): B₀ += 0.37·x (`dbl_6EFBD0`), at most the original B₀ + 0.4 (`dbl_6EF9E0`).
- **Radiator cover lost** (part `RadiatorCoverInstance`, `sub_5A5250`): `sub_5722A0`(30, value of the last notch of `RadiatorRange`).
  - Lift, body drag and κ_R are computed again with this value.
  - NSC (`RadiatorRange=(100, −5, 21)`): v_R goes from 75 to 0.
- **Repair** (`sub_57B5F0`, called by `sub_59B3C0`):
  - wings: bases set back to the original;
  - body: lift brought back into [original; original + 0.15], drag into [original; original + 0.12] (`dbl_6EFED8`);
  - diffuser: B₀ brought back into [original; original + 0.25] (uncertainty 3).

---

## 10. Slipstream (phase 4)

### 10.1 Rate

- `sub_45FA80` is called in the catch-up loop (`sub_4625A0`, 0x46299D) when the step number is a multiple of 45, so **at 8 Hz**.
- This step is also a multiple of 9: the player goes through the general pass there (0x462735), **before** the wake. The wake therefore starts from the state that `sub_593310` copied at the end of this step (position, speed, acceleration of the vehicle), and is used from the next step on.
- The samples stay **fixed in world axes** between two updates. The aero turns them into local axes at every evaluation, with the orientation of the moment.

### 10.2 Wake of a leader (`sub_45FA80`, first loop, over all the vehicles)

Notation: X the position of the vehicle, V = |(V_x, V_z)| its horizontal speed, d = (V_x, V_z)/V.
- Length L = 1.39·V (`flt_698630`) for 137 rows (`flt_69862C`); width ℓ = 0.888·√V (`flt_698634`) for 16 columns (`flt_68940C`); reach² = L² + ℓ².
- Curvature: a_lat = A_x·d_z − A_z·d_x (A = acceleration); κ = 0.55·a_lat (`flt_692F78`). R = V²/|κ|, at most 10⁶ m (`flt_698628`); R = 10⁶ m if κ = 0.
- Centre of the turn: C = X + R·(d_z, −d_x) if κ ≥ 0. Otherwise C = X − R·(d_z, −d_x), and the speed is counted negative (σ = −V; otherwise σ = V).
- θ = atan2(X_x − C_x, X_z − C_z).
- A vehicle one of whose flags (vehicle+0x5F08) is zero is put at 10¹⁸ m (`flt_68E384`): it makes no wake (uncertainty 2).
- "Vehicle" here is the pointer stored at car+0x2BAC, which is also the entry of the list of the cars (`dword_756A78`). `sub_593310` and `sub_5A5250` work on this pointer + 4: their offsets are smaller by 4.

### 10.3 Table of the wake (`sub_462E50`, one per set of parameters, built on entering the session)

**Parameters**: `BaseDropoff` b, `LeadingExponent` e_L, `FollowingExponent` e_F, `VehicleWidth` w, `SideEffect` σ_s, `SideLeadingExponent` e_SL, `SideFollowingExponent` e_SF.
- They come from [BODYAERO] of the HDV.
- An absent key (sentinel −5·10⁵⁰) is looked up in `Drafting{}` of the RFM, otherwise takes the coded default: 0.195 (`dbl_698A00`); 2 (`dbl_673928`); 2; 1.9 (`dbl_6989C0`); 0.35 (`dbl_6989A8`); 2; 5 (`dbl_682828`).

**Row i** (0 to 136; row 25.0025 is the leader, front = smaller i):
- half-width W_i = max(0.1; (w − 0.8) + i/14) (`flt_673E68`, `flt_673CD0`, `flt_698974`);
- in front (i < 25.0025, `flt_698624`): g = 1 − (25.0025 − i)/25.0025 (`flt_698970`), A_i = b·g^e_L, s_i = g^e_SL;
- behind: g = 1 − (i − 25.0025)/112 (`flt_69896C`), A_i = b·g^e_F, s_i = g^e_SF.

**Column j** (0 to 15):
- if i = 136 or j = 15: T = 0;
- if j < W_i: T = A_i·(1 − j/W_i) (core of the wake, positive);
- if W_i ≤ j < W_i + 5.5 (`flt_674288`): T = −(1/2.75)·min(σ_s·A_i/W_i; A_i)·s_i·t(j) (`flt_698968`), where t rises from 0 to 2.75 (`flt_6742C4`) between W_i and W_i + 2.75, then comes down to 0 at W_i + 5.5. This is a **negative** side band, which gives more relative air;
- beyond: T = 0.

### 10.4 Samples of a follower

**Points**: A = X − ẑ (1 m in front) and B = X + ẑ (1 m behind), with ẑ the z axis of the car in world axes.

**Position X of the vehicle** (`sub_593310`): X = CG of the body + R·o. The vector o (car+0x1E30) comes from the placement (`sub_578840`): it is the CG of the whole, built with `CGRight`, `CGRear` and `CGHeight`, minus the CG of the body. **z₀ = o_z = car+0x1E40.**

**Sum over each other vehicle i**, for a sample S:
1. i is skipped if |S − X_i|² ≥ reach²;
2. φ = atan2(S_x − C_x, S_z − C_z); Δ = φ − θ if σ ≤ 0, otherwise θ − φ, brought back into ]−π; π] (`flt_678B98`, `flt_678E78`);
3. row u = Δ·R·137/L + 25.0025, kept if 0 < u < 135.99998 (`flt_698620`);
4. column w = |R − |S − C|_xz|·16/ℓ, kept if w < 14.999998 (`flt_69861C`);
5. q = T(u, w) interpolated bilinearly, multiplied by σ;
6. q·(cos φ; 0; −sin φ) is added to the sum, and Σ|q| and Σq² are accumulated.

**Result**: if Σ|q| > 0, the wake is the sum × √(Σq²)/Σ|q|. Otherwise it is 0. Its y component is always zero.

**Direction**: behind a leader in a straight line, the wake points **in the leader's direction of travel**. It is an air speed that follows the leader: in the follower's local axes, W_z < 0.

**Storage** (`sub_595F60`): A, B, then their mean, in the vehicle. The aero reads A and B (car+0x2BAC, then +0x32F4 and +0x3300).

### 10.5 Use in the aero

- A′ = RᵀA and B′ = RᵀB, computed again at every evaluation.
- Wake at the local coordinate z: **W(z) = A′ + (B′ − A′)·½·[1 + k·(z − z₀)]**, with k = `DraftBalanceMult` (car+0x25B0).
- With k = 1, A′ is seen at z₀ − 1 and B′ at z₀ + 1; k = 0 gives the mean everywhere.
- The z coordinates used: centre of the body (body and diffuser), centre of each wing, of each fender, `RamCenter`.

### 10.6 Effect of the signs (§1.6)

- Wings, fenders, intake: s = v_z − m·W_z. In the wake, |s| goes down: less downforce, and the more so as m is large. This is what the comments of the HDVs say: "larger numbers will tend to decrease downforce".
- **Body and diffuser**: s = v_z + m·W_z, so |s| goes up. The body (if its `Fore.y` is negative) and the diffuser **gain** downforce in the wake, while their relative speed u_z (drag, choice of the triplet, yaw) goes down.
- The code is certain. The intention is not: it must be ported as it is.

### 10.7 For the port

- Set the wake to 0 in phase 1, but keep W(z) in the formulas (§1.6). The diffuser and the body must keep their own sign.
- Phase 4: sample at 8 Hz, at the port's CG ± 1 m along the car's z axis.
- Take z₀ = 0: the port's CG is the overall CG, apart from the fuel. The exact value (o_z) exists only with the separate body of phase 3.

---

## 11. What the port does today (`physics.c`)

**`phys_apply_settings`** (reading and preparation):
- body: `body_dir` (6 triplets), `body_rot`, `drag_height_avg`, `drag_height_diff`, `body_max_height` (default 0, like the game);
- `aero[0]`: drag = T₀, lift = body `Fore.y` (radiator and ducts taken at their value, since phase 0);
- `aero[1]` and `aero[2]`: C_D(v) and C_L(v) of the wings, at 0 if `…DragParams` is missing;
- centres:
  - x = key alone (instead of the mean x of the axle + key);
  - y = `ground + ride` + key;
  - z = z of the **front left** hub (or rear left) + key, instead of the mean of the two hubs.
- No `FWLiftHeight`, no `FWMaxHeight`, no `…DraftLiftMult`, no yaw, no wing tables or `Rot`. No [DIFFUSER], no fenders, no `RamCenter`.
- Body points: only `FL/FR/RL/RRUndertray` (default 0, instead of (0; 0.1; 0)) and `UndertrayParams` (default 0, instead of (385,000; 17,500; 2)).

**`step`** (aero block, after `undertray_contact`):
- **heights**: `ride_height − x` at the front and rear hubs, bounded by `BodyMaxHeight`, instead of the points 0 to 3;
- **body**: triplets chosen by the sign of the local speed of the CG, `Fore` replaced by (`Fore.x`; lift + damage; drag + heights + damage), `BodyRot`. It is faithful, apart from the heights, the centre and the wake;
- **wings**: drag −C_D·|v|·**v** (along the speed of the CG, in world axes), lift C_L·(v·forward)² along the up axis. Missing:
  - the speed at the point;
  - the table and the `Rot`;
  - the yaw;
  - the height of the front wing;
  - the test of the torn-off wing.
  The wing is skipped if C_D = C_L = 0, whereas the game would keep its table.

**`undertray_contact`**: 4 points, local height per corner (`ground_y + ride_height` + key), only if `UndertrayParams[0]` > 0. Zero friction below 0.1 m/s instead of a ramp up to 1 m/s, without the material's μ, without relief.

**Damage**:
- `aero_damage` and `apply_impact`: bases of lift and drag and `diffuser_add` faithful (0.23 / 0.18, caps 0.25 / 0.20; diffuser 0.37, cap 0.40);
- `wing_off` is set, but the aero does not read it;
- the radiator cover has no effect.

**Engine**: the radiator's coefficient is `radiator_cooling[0] + radiator_cooling[1]·radiator`, like `sub_56A200`.

**Elsewhere**:
- `garage.c` links `LEFTFENDERFLARE` / `RIGHTFENDERFLARE` to `BODYAERO.LeftFenderFlare` / `RightFenderFlare`, keys that no HDV contains;
- the AI (`step_ai` and the tables `phys_ai_*`) reads the sum of `aero[e].drag` and `aero[e].lift`: to be kept as it is.

---

## 12. Changes of phase 1

### 12.1 List, by probable effect on the driving

1. **Height of the front wing and term `FWLiftHeight`** (§2.5, §3):
   - point = M_F + `FWCenter` on the reference plane;
   - search for the ground from P_y + 0.15, without relief; without a ground: `FWMaxHeight`; bounded to [0; `FWMaxHeight`];
   - read `FWMaxHeight` (default 0) and `FWLiftHeight` (default 0).

   Effect: NSC C_L ≈ −0.25 instead of −0.625; FBMW07 ≈ −0.41 instead of −0.54.
2. **Diffuser** (§6): complete reading with its defaults, the preparation of the stall, the law at every evaluation. Add `diffuser_add` of the damage to B₀. Effect FBMW07: ≈ −0.76·v², that is 1.9 kN at 50 m/s.
3. **Body points and aero heights** (§2.1 to §2.4):
   - 12 points, `Undertray%02d`, `FL…RRUndertray`, switch of frame, defaults (0; 0.1; 0);
   - height of each point from the pose of the body, with the same relief as the tyres; value kept without a ground;
   - h_F, h_R bounded and h̄₄ raw.

   In the port: `track_height(P_x, P_z, P_y + 0,5)` (the highest surface less than 0.5 m above the point). It is the nearest equivalent of the game's search (§14, point 4).
4. **Wings as table elements** (§1.4 to §1.6, §3, §4):
   - speed at the point (v + ω × r);
   - whole table with `Fore.x` of the file, `Fore.y` = f·(C_L + damage + `FWLiftHeight`·h_FW), `Fore.z` = C_D + damage;
   - lift speed s; torque `Rot`;
   - activation by the mere reading of `…DragParams`.
5. **Yaw factor** (§1.5), shared by the wings, the fenders and the diffuser. NSC: rear wing × 1.5 at 3° of yaw.
6. **Torn-off wing without force** (§9.1): test `wing_off` (and skip the height of the front wing).
7. **Fenders** (§7):
   - reading [LEFTFENDER] / [RIGHTFENDER], activation by `FenderCenter`;
   - settings no. 10 and 11: last writing between `FenderFlareRange` of the section and `Left/RightFenderFlareRange` of [SUSPENSION];
   - correct the garage's link (`FenderFlareSetting` under [LEFTFENDER] and [RIGHTFENDER] in the `.SVM`);
   - law at every evaluation.
8. **Centres** (§1.2): x and z = mean of the two hubs of the axle, plus the key (today: key alone in x, left hub in z).
9. **Body**: height drag with the new h_F, h_R; relative speed with W (0 in phase 1); the rest is already faithful.
10. **Radiator cover lost** (§9.2): v_R ← last notch of the range; recomputation of `Fore.y`, T₀ and κ_R.
11. **Intake term** (§8): to be computed for the engine spec (`RamEffects`), default `RamCenter` (0; 0.25; 1.5).
12. **Body–ground contact** (§2.6, inventory §4.19): it must use the same points and the defaults of `UndertrayParams`. Without that, the NSC never bottoms out.
13. **AI**: do not change what `step_ai` reads. `aero[e].drag` and `aero[e].lift` must stay C_D(v) and C_L(v) at the settings. Store the player's new terms apart.

**Place in the port's step**: everything is computed in `step`, once per pass of 1/360 s, with the pose of the start of the pass (that of the tyres). The order is: heights (front wing, 12 points), body–ground contact, then aero. The changes of setting at the pits go through `phys_apply_settings`, with the same polynomials.

### 12.2 What is lasting, what stays approximated

| Point | Phase 1 | Stays approximated until | Most faithful approximation with a single body |
|---|---|---|---|
| Laws of the elements (§1.4–§1.6, §3–§8) | lasting | — | — |
| Heights under the points | lasting: points fixed to the body, as in the game | — | failing a search for the ground per point, a plane through the 4 contacts of the wheels; it loses the relief and the kerbs between the wheels, so to be avoided |
| Reference plane and centres | lasting if the port's placement restores the game's static pose: at rest, without fuel, the reference plane must be at the ride height of the setting in line with each axle (check §13.1) | phase 3 (placement `sub_578840`) | the port's `ground + ride`, corrected to respect this check |
| Two evaluations per step | a single one, at the start of the pass | phase 2 | none: the same laws will be called twice |
| Force on the body alone | force on the whole car (same point of application, same moment) | phase 3 | none: only the dynamic response changes (unsprung masses), not the aero law |
| Speed "of the CG of the body" (body, diffuser) | speed of the port's CG | phase 3 | the port's CG |
| Reference of the wake z₀ | 0 | phase 3 and 4 | the port's CG ± 1 m |

---

## 13. Check values

**Conditions**:
- flat ground, zero roll, zero yaw unless stated, no wake, no rotation;
- "RH_F" and "RH_R": height of the reference plane in line with the front and rear axles. The height under a point of coordinate z (from the middle of the wheelbase) is RH(z) + key.y, with RH(z) = RH_F + (RH_R − RH_F)·(z + E/2)/E and E the wheelbase;
- negative lift = downforce; forces in N;
- computations made with the formulas above, from the player's files (local script, outside the repository).

### 13.1 NSC06 Centennial, level 0 "Speedway" (Brianza Junior and Orchard Lake Speedway)

Brianza Junior is absent from `TrackConfigsBase.ini` (level 0); `"Orchard Lake Speedway"` is 0 there. The aero is therefore **the same on both tracks**. `"Orchard Lake Road Course"` is level 3: it is not the same setting.

**Coefficients**:

| Element | Value |
|---|---|
| Front wing (upgrade level 0) | `FWRange=(0, 1, 1)`, `FWSetting=1` → notch 0 → v = 0; C_L = −0.625; C_D = 0.025; `FWLiftHeight` 1.0; `FWMaxHeight` 0.5; S = 0; yaw without a peak (`FWPeakYaw` not read) |
| Rear wing | v = 70 → C_L = 0.44 − 0.008·70 = −0.120; C_D = 0.00107·70 − 1.2·10⁻⁶·70² = 0.06902; peak (3°; 1.5) |
| Body | v_R = 100 − 5·5 = 75; `Fore.y` = −0.30 + 0.00134·75 = −0.1995; T₀ = 0.2318 + 0.00075·75 = 0.28805; + 0.001·mean + 0.31·|h_F − h_R|; `BodyMaxHeight` 0.20 |
| Diffuser | C = −1.5·min(h_R; 0.13) + 1.0·h_F (R = 0, no stall, no yaw) |
| Fenders (each) | φ = 3·0.00635 = 0.01905 m → C_L = −1.0306·φ + 3.782·φ² = −0.018260; C_D = 0.2965·φ = 0.005648; S = 0.1 |
| Points 0 to 3 (frame M_M) | (±0.86; −0.0254; −2.020), (0; −0.0254; −2.310), (0.86; 0; 1.025) |
| Heights (E = 2.794) | h_F = RH_F − 0.2230·Δ − 0.0254; h_R = RH_F + 0.2700·Δ − 0.0127; h_FW = RH_F − 0.1360·Δ + 0.28 (Δ = RH_R − RH_F) |

**Check of the reference plane**: at rest without fuel, a point of key (x; 0; z) placed in line with the front axle must be at RH_F.

**Forces, attitude (RH_F; RH_R) = (0.10; 0.15)**:
- h_F = 0.06345, h_R = 0.10080, h̄₄ = 0.08213;
- h_FW = 0.3732 → C_L,FW = −0.2518;
- body drag 0.29971; diffuser C = −0.08775.

| v | Front downforce / drag | Rear downforce / drag | Body downforce / drag | Diffuser downforce | Fender (each) downforce / drag |
|---|---|---|---|---|---|
| 30 | −226.6 / 22.5 | −108.0 / 62.1 | −179.5 / 269.7 | −79.0 | −16.4 / 5.1 |
| 50 | −629.5 / 62.5 | −300.0 / 172.5 | −498.7 / 749.3 | −219.4 | −45.7 / 14.1 |
| 70 | −1,233.8 / 122.5 | −588.0 / 338.2 | −977.5 / 1,468.6 | −430.0 | −89.5 / 27.7 |

**Attitude (0.06; 0.12)**:
- h_F = 0.02122, h_R = 0.06350;
- h_FW = 0.3318 → C_L,FW = −0.2932;
- body drag 0.30120; diffuser C = −0.07403.
- At 50 m/s: front wing −732.9; body 753.0 of drag; diffuser −185.1. The rest is unchanged.

**Diffuser alone** (C; downforce at 50 m/s):

| (h_F; h_R) | C | Downforce at 50 m/s |
|---|---|---|
| (0.10; 0.10) | −0.050 | −125 N |
| (0.05; 0.16) (h′ bounded to 0.13) | −0.145 | −362.5 N |
| (0.20; 0.10) | +0.050 | no force |

**Yaw** (factor f, then f·cos²ψ which gives the ratio of the downforce to that without yaw, for the same speed):

| ψ | Rear wing | Front wing, diffuser | Fenders |
|---|---|---|---|
| 1.5° | 1.2500 / 1.2491 | 1 / 0.9993 | 0.9997 / 0.9990 |
| 3° | 1.5000 / 1.4959 | 1 / 0.9973 | 0.9989 / 0.9962 |
| 5° | 1.1250 / 1.1165 | 1 / 0.9924 | 0.9970 / 0.9894 |
| 10° | 1 / 0.9698 | 1 / 0.9698 | 0.9885 / 0.9587 |

Example: at 50 m/s and 3° of drift, the rear wing gives −0.12·1.5·(50 cos 3°)² = −449.4 N.

**Balance at 50 m/s, attitude (0.10; 0.15)**, vertical forces only, without the moment of the drag:
- game: −1,739 N, of which 57 % on the front axle;
- current port: −2,361 N, of which **83 %** at the front (front wing at −0.625, neither diffuser nor fenders).

### 13.2 FBMW07 (`BMW_F1.07.hdv`, level 0 "Pre-Season", without an active `HDV=` line; no entry of `TrackConfigsBase.ini` is active)

**Coefficients**:

| Element | Value |
|---|---|
| Front wing | v = 29 → C_L = −0.2319 − 0.011498·29 + 0.000026·29² = −0.54348; C_D = 0.12633; `FWLiftHeight` 0.93; `FWMaxHeight` 0.30; S = 0.435; peak (3°; 1.07); centre M_F + (0; 0.11; −0.5075) |
| Rear wing | v = 29 → C_L = −0.59196; C_D = 0.22526; S = 0.425; peak (2.5°; 1.05) |
| Body | v_R = 3, v_BD = 3 → `Fore.y` = −0.171 + 0.0048·3 + 0.00686·3 = −0.13602; T₀ = 0.363 + 0.0022·3 + 0.00315·3 = 0.37905; + 0.356·mean + 0.886·|h_F − h_R|; `BodyMaxHeight` 0.22 |
| Diffuser | B = (−1.0246; 2.12; 83.74), F_H = 1.45, R = (−0.002; −20; 440), L = (0.013; 0.105; 0.044), S = (0.1; 0.56) → a₂ = −3,313.6, a₁ = 86.154, a₀ = 0.44; yaw S = 0.432, peak (1.5°; 1.03); centre M_R + (0; 0.01; −1.284) |
| Points 0 to 3 (frame M_M, E = 3.1053) | (±0.20; 0; −1.00), (±0.20; 0; 1.30) → h_F = RH_F + 0.1780·Δ; h_R = RH_F + 0.9186·Δ |
| Front wing | h_FW = RH(−2.0602) + 0.11 |
| Intake | `RamCenter` (0; 0.80; −1.50) from M_R, `RamDraftMult` 1 |

**Forces**:

| (RH_F; RH_R) | h_F / h_R / h̄₄ | h_FW → C_L,FW | Body drag | Diffuser C (h_s) |
|---|---|---|---|---|
| (0.038; 0.062), setting | 0.04227 / 0.06005 / 0.05116 | 0.1441 → −0.4095 | 0.41301 | −0.75751 (0.04316, without stall) |
| (0.020; 0.045) | 0.02445 / 0.04297 / 0.03371 | 0.1259 → −0.4264 | 0.40746 | −0.96859 |
| (0.010; 0.030) | 0.01356 / 0.02837 / 0.02097 | 0.1167 → −0.4349 | 0.39964 | −1.08926 (0.01430, just above L₀) |

| v, attitude of the setting | Front downforce / drag | Rear downforce / drag | Body downforce / drag | Diffuser downforce |
|---|---|---|---|---|
| 30 | −368.5 / 113.7 | −532.8 / 202.7 | −122.4 / 371.7 | −681.8 |
| 50 | −1,023.7 / 315.8 | −1,479.9 / 563.2 | −340.1 / 1,032.5 | −1,893.8 |
| 70 | −2,006.5 / 619.0 | −2,900.6 / 1,103.8 | −666.5 / 2,023.8 | −3,711.8 |

**Diffuser, direct inputs** (h_F; h_R; h̄₄):

| Inputs | C | h_s | g | Result |
|---|---|---|---|---|
| (0.030; 0.030; 0.030) | −0.88037 | — | 1 | −0.88037 |
| (0.020; 0.070; 0.045), r bounded to 0.044 | −0.46503 | — | 1 | −0.46503 |
| (0.050; 0.040; 0.045) | −0.54516 | — | 1 | −0.54516 |
| (0.00678; 0.01419; 0.01048) | −1.11706 | 0.00715 | 0.8866 | **−0.99039** |
| (0; 0.010; −0.004) | −1.17167 | −0.0004 | 0.44 | **−0.51553** |
| (0.015; 0.120; 0.0675) | +0.11482 | — | — | no force |

**Yaw** (f / f·cos²ψ):

| ψ | Front wing | Rear wing | Diffuser |
|---|---|---|---|
| 1.5° | 1.0338 / 1.0331 | 1.0315 / 1.0308 | 1.0288 / 1.0281 |
| 3° | 1.0649 / 1.0620 | 1.0404 / 1.0375 | 0.9953 / 0.9926 |
| 5° | 1.0042 / 0.9966 | 0.9872 / 0.9797 | 0.9870 / 0.9795 |
| 10° | 0.9499 / 0.9212 | 0.9510 / 0.9223 | 0.9502 / 0.9216 |
| 20° | 0.8295 / 0.7324 | 0.8334 / 0.7359 | 0.8306 / 0.7335 |

**Balance at 50 m/s, attitude of the setting**:
- game: −4,737 N, of which 41 % at the front;
- current port: −3,179 N, of which 49 % at the front (front wing without height, no diffuser).

### 13.3 AE86 (`AE86_N2.hdv`; no `HDV=` line at level 0)

**Coefficients**:
- Front wing: `FWRange=(1, 1, 1)` → v = 1; C_L = −0.23; C_D = 0.002; `FWLiftHeight` 0.3; `FWMaxHeight` 1; S = 0.31; M = 1 (without a peak); centre M_F + (0; −0.076; −0.567).
- Rear wing: v = 5; C_L = −0.0466; C_D = 0.0019; S = 0.33; M = 1.
- Body: v_R = 1; `BrakeDuctRange=(0, 1, 1)` with notch 1, bounded to 0 → v_BD = 0. `Fore.y` = 0.1586 + 0.0001 = **+0.1587** (lift); T₀ = 0.367 + 0.002 = 0.369; + 0.1625·mean + 0.300·|h_F − h_R|.
- Neither diffuser nor fenders.
- Points (E = 2.4): (±0.8125; 0; −1.8319), (±0.70535; 0; 1.9358) → h_F = RH_F − 0.2633·Δ; h_R = RH_F + 1.3066·Δ; h_FW = RH(−1.767) − 0.076.

**Forces**:

| (RH_F; RH_R) | h_F / h_R | h_FW → C_L,FW | Body drag |
|---|---|---|---|
| (0.162; 0.1665), setting | 0.16082 / 0.16788 | 0.08494 → −0.20452 | 0.39783 |
| (0.14; 0.15) | 0.13737 / 0.15307 | 0.06164 → −0.21151 | 0.39731 |

| v, attitude of the setting | Front downforce / drag | Rear downforce / drag | Body lift / drag |
|---|---|---|---|
| 30 | −184.1 / 1.8 | −41.9 / 1.7 | +142.8 / 358.0 |
| 50 | −511.3 / 5.0 | −116.5 / 4.8 | +396.7 / 994.6 |
| 70 | −1,002.1 / 9.8 | −228.3 / 9.3 | +777.6 / 1,949.3 |

**Yaw** (f / f·cos²ψ):
- front wing: 3° 0.9966 / 0.9939; 10° 0.9643 / 0.9352; 20° 0.8785 / 0.7757;
- rear wing: 3° 0.9964 / 0.9937; 10° 0.9620 / 0.9330; 20° 0.8706 / 0.7688.

Current port: front wing −0.23 instead of −0.2045 (+12 %). Body drag 0.3970 instead of 0.3978 (heights at the hubs).

### 13.4 Small terms, to check the signs

- **Lateral table of the body**, NSC (`BodyLeft` −0.7): sliding to the left at 3 m/s → F_x = −0.7·9 = −6.3 N.
- **`BodyRot`** FBMW07 (4.0; 2.7; 1.9): yaw at 1 rad/s → yaw torque −2.7 N·m.
- **`FWDown`** FBMW07 (0; 0.168; −0.012): body going down at 0.2 m/s → +0.0067 N.

These terms are small, but their sign must oppose the motion.

---

## 14. Uncertainties

1. **Value of the heights before the first ground contact.** The preparation fills the slot of point j with a value of the setting read at a stride of 0x300 bytes (setting + 0x130 + 0x300·j): probably the ride height of wheel j for the points 0 to 3, and neighbouring slots for the points 4 to 11. The first ground found overwrites it. To read again: `sub_57F6F0`, loop that sets the 12 points.
2. **Flag vehicle+0x5F08**, which excludes a leader from the wake (position set to 10¹⁸). Its meaning is not identified (car on the track? outside the pits?). To read again: `sub_45FA80`, its writers.
3. **Partial repair** (`sub_57B5F0`): bounds [original; original + 0.15 / 0.12 / 0.25] for the body and the diffuser, whereas the wings go back to the original. The calling context (`sub_59B3C0`) is not read.
4. **Search for the ground**: the game takes the surface nearest to P_y + 0.15, ignoring those more than 0.35 m above. The port takes the highest one under a ceiling, and its triangles are flat (the game has quadratic patches). These gaps appear only under a bridge or on a very high kerb. To read again: `sub_554130`, `sub_553B20`, `sub_5533A0` (inventory §7.1 point 6).
5. **μ_mat of the body–ground contact**: field +44 of the material, attributed to `COLLFRICT` without reading the TDF reader (`sub_49A1E0`).
6. **Intention of the sign of the wake** for the body and the diffuser (§10.6). The code was read again in the disassembly, the intention was not. Port it as it is.
7. **o and z₀** (`sub_578840`): o is the difference between the overall CG (wanted by `CGRight`, `CGRear` and `CGHeight`, tank counted at 0.5 kg) and the CG of the body. The detail of the mixing of the masses in height was not checked. It only matters for o_y, so only for the reach test of the wake, made in 3D.
8. **Ride height = height of the reference plane in line with the axle**, at rest without fuel: it is the assumption of the check values (§13). The NSC's garage rules (`Rules=1`, derived FR) are not applied in these examples. To be confirmed with `sub_578840`.
9. **Rate of the wake**: the step counter (`dword_756C20`) advances by one per step of 1/360 s in `sub_4625A0`, hence 8 Hz. A step that is a multiple of 45 is also a multiple of 9: the player is integrated there by the general pass (`sub_4441B0`, 0x462735), **before** the call of the wake (0x46299D). The wake of this round therefore starts from the end state of this step and is used from the next step on. The reading of the order is certain; that all the rest of the general pass has no effect on the wake is not checked.


## 15. Uncertainties resolved (16 November 2026, evening, work item 10) [H]

- **14.1 Heights before the first ground** (`sub_57F6F0`, loop of the 12 points): point j takes the value of the setting's entry at setting + 0x130 + 0x300·j: for j = 0 to 3, the ride height of wheel j; for j = 4 to 11, general settings (no. 2, 14, 26, 38, 50, none negative) then three readings beyond the 57 settings. The same value becomes the own offset of jack j (`spec_annexes_physique` §13.1). These heights matter only for a point that finds no ground at the first evaluation, and only below 0 (body–ground contact). Certainty: strong.
- **14.5 μ_mat**: the TDF reader `sub_49A1E0` stores `COLLFRICT` at material + 44 (`SPRING` + 36, `DAMPER` + 40). Resolved.
- **14.7 o and z₀** and **10.7**: X = CG of the body + R·o (`sub_593310`), o = aimed overall CG − CG of the body (car + 0x1E30, `sub_578840`); z₀ = o_z. With the separate body (multibody), the depth z − z₀ of an element is therefore measured from the aimed overall CG, not from the CG of the body.
- **Acceleration of the wake** (§10.2): `sub_593310` stores (force of the body × 1/m), joint forces included (body + 308 × body + 180), at every general pass: it is the acceleration of the last evaluation, not a mean. For the AI, `sub_598880` stores that of its last pass (forces × 1/m, before integrating the speed).
- **9.2 Radiator cover**: `spec_annexes_physique` §13.3 (the cover must be a `DEBRIS`).
- **Uncertainty 3 (partial repair)**: resolved, `spec_annexes_physique` §13.4.
