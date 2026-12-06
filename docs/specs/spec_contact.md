# Specification: contact between cars and the resulting damage (rFactor 1, PC)

Clean-room note. Behaviour observed in `rFactor.i64` (working copy), described in prose and in
formulas. The addresses `sub_xxxxxx` serve only as landmarks. SI units: m, s, kg, N·s.

Main landmarks:
- 360 Hz loop and collision pass: `sub_4625A0`;
- collision manager and grid: `sub_444640` (build), `sub_4441B0` (advance of the objects),
  `sub_446940` / `sub_445E90` / `sub_441A70` (query and sorting by type);
- collision pass of a car: `sub_5A7BD0`;
- segments of the feelers: `sub_594660`; contact records: `sub_59DD00`;
- speed at the point and effective mass: `sub_594AF0`, `sub_594A60`, `sub_592810`;
- application of an impulse: `sub_5A7780`; position correction: `sub_594850`;
- damage: `sub_5A5250`; reading of the damage file: `sub_5A8C90`; feelers of the HDV: `sub_5AB930`,
  setting up of the feelers: `sub_5A1630`.

---

## 1. Triggering

### 1.1 Clock
- The simulation advances by ticks of 1/360 s (global counter). After a long pause, at most 181 ticks
  are caught up.
- At each tick that is not a multiple of 9, only the player integrates his full physics.
- **Every 9 ticks (40 Hz, Δ = 0.025 s), a general pass takes place:**
  1. All the objects of the collision set advance to the current instant: AI cars,
     player, safety car, free objects (cones, posts, signs, wheels, wings and detached
     parts).
  2. Each car then makes its detection, then its response (§3 to §10). Order: first the safety
     car if it exists, then the cars of the field in the order of the slots, player
     included.
- The car-to-car contact is **never** evaluated between two passes. Even the player sees it only at
  40 Hz.

### 1.2 AI against AI rate (PLR `AI to AI Collision Rate`)
- A pair is filtered only if **both** cars are driven by the AI (controller type 1).
  A player-AI pair is tested at each pass, in both directions.
- When the track is loaded (`DynMan::Init`), the period in ticks of 1/360 s is computed:
  N = 9 · rounding(40 / R), bounded to [9, 360]. R is the PLR value (default 20, bounds 1 to 40).
  The rounding is the FPU's: to nearest, an exact .5 going to the even.
- An AI-AI test takes place only at the passes whose tick number is a multiple of N.

| R (PLR) | 40/R | N (ticks) | AI-AI frequency |
|---|---|---|---|
| 1 | 40 | 360 | 1 Hz |
| 2 | 20 | 180 | 2 Hz |
| 5 | 8 | 72 | 5 Hz |
| 10 | 4 | 36 | 10 Hz |
| 12 to 15 | ≈ 2.7 to 3.3 | 27 | 13.3 Hz |
| 16 to 26 (including 20 by default) | 1.54 to 2.5 | 18 | 20 Hz |
| 27 to 40 | ≤ 1.48 | 9 | 40 Hz |

The value is fixed when the track is loaded.

### 1.3 Who can come into contact
- **Collision set.** A car enters it when it enters the simulation (`sub_480B90`) and
  leaves it when it leaves it (`sub_481980`). An absent car is neither tested nor touched. A car
  whose controller type is negative, so destroyed or reset, makes no pass.
- **"Collidable" flag of the target** (byte of the vehicle at +0x342E). Only the targets that carry it
  can be touched. It is recomputed at each physics step of the car:
  - by default it is true;
  - it becomes false when the private qualifying is on (`byte_9D4B59`, the steward's byte +0xE9 set by
    `PrivateQualifying`; Corrected on 22 November 2026: this said "a global mode, not identified", see `spec_safetycar.md` §3.4
    and §3.7). Only the cars
    marked "special" (+0x5F0C = 1, that is the safety car) then stay collidable;
  - for a remote car (multiplayer), it is also false when the clock gap exceeds
    `Collision Fade Thresh`.
- **Safety car** (slot 104, just after the 104 slots of the field):
  - its contacts with another car are thrown away, unless `<SESSION> Safety Car Collidable` is 1;
  - when they are kept, it counts as an infinite mass. It receives neither impulse nor position
    correction, and the impulse is computed with the effective mass of the other car alone.
- **Target without a hull.** A car whose GEN has no `CollTarget=True` mesh cannot be
  touched. Its own feelers can still touch the others.

### 1.4 Preselection (grid)
- Grid of 8 × 8 cells over the XZ extent of the scene's instances (`sub_446060`, searchgrid.cpp).
  The objects that overflow the grid go into the cells of the edge.
- Radius of a car in the grid: r_B = R_max + 0.1 m, where R_max is the largest distance between
  the CG and a feeler.
- Radius of the query of car A: r_q = max(3.2 m, R_max(A)).
- Car B is a candidate when ‖p_A − p_B‖ ≤ r_q + r_B (3D distance between the CGs). An object is
  tested only once per query.
- For a candidate car B, the filters of §1.2 and §1.3 are then applied, then the fine test (§2 to
  §4). Corrected on 22 November 2026: this said "With at most 13 cars, a brute double loop is enough on the Vita"; the field goes up
  to 104 cars (`GAME_FIELD_MAX`; the Vita's limit is the port choice `~Max Opponents`), and the port walks the
  session's search grid like the game (`physics.c` `coll_pass`, `spec_collisions_joueur.md` §25).

---

## 2. Inputs

### 2.1 Player and session settings

| Key | File / section | Default (bounds) | Role |
|---|---|---|---|
| `AI to AI Collision Rate` | PLR, [ Game Options ] | 20 (1 to 40) | AI-AI period, §1.2 |
| `<SESSION> Damage Multiplier` (QUICK, MULTI visible; CURNT, PRACT, GPRIX, CHAMP, RPLAY internal) | PLR, [ Game Options ] | 50 (0 to 200), "100 should approximate real life" | factor M of the damage. The physics reads the "CURNT" copy, that of the active session |
| `<SESSION> Safety Car Collidable` | PLR, [ Race Conditions ] | 1 (0 to 1) | §1.3 |
| `<SESSION> Failure Rate` | PLR, [ Mechanical Failures ] | 2 (0 to 2 in the registry) | the engine or transmission breakage on impact acts only if the value is not 0 |
| `Invulnerability` | PLR, [ DRIVING AIDS ] | 0 | the player suffers no damage, §11.1 |
| `Collision Fade Thresh` | Multiplayer.ini | 0.7 s | multiplayer only |
| `Remote Vehicle Collision` | Multiplayer.ini | 200 m | multiplayer only: range of the collision of the remote cars with the track |

### 2.2 Vehicle

| Data | Source | Role |
|---|---|---|
| `FeelerFrontLeft, FeelerFrontRight, FeelerRearLeft, FeelerRearRight, FeelerFront, FeelerRear, FeelerRight, FeelerLeft, FeelerTopFrontLeft, FeelerTopFrontRight, FeelerTopRearLeft, FeelerTopRearRight, FeelerBottom` (indices 0 to 12, in this order) | HDV [GENERAL] | ends of the 13 segments, §3 |
| `FeelersAtCGHeight` | HDV [GENERAL], default 1 (constructor of the HDV, §13.4) | if 1, the feelers 0 to 7 read from the HDV are brought back to the height of the CG |
| `FeelerFlags` | HDV [GENERAL], default 0 | bits 1, 2, 4 and 8: touch-ups of the **generated** feelers (§3.1) |
| `FeelerOffset` | HDV | **not read**: the string does not exist in the executable |
| `CollisionBodyChecksum` | HDV | check only, no physics |
| `Mass`, `Inertia` (and the fuel) | HDV [GENERAL] | m, I = diag(Ix, Iy, Iz); inverses m⁻¹, I⁻¹ |
| Mesh `MeshFile=… Render=False CollTarget=True` of the root instance `SLOT<ID>` | GEN of the car (e.g. `AE86_shadow.gmt` in `*_Upgrades.gen`, `BMW_coll.gmt`, `Form_col.gmt`) | **collision hull** that the feelers of the others touch, §4 |
| Position, radius and rotation speed of each wheel; "wheel present" flag | suspension and tyres | wheel against wheel contact, §5.3 and §6.1 |
| `DamageFile` → `[PHYSICAL]`: RadiusAdd 0.6; RadiusMult 0.00014; RadiusMax 1.6; Engine 16000; AeroDiv 1.25e-5; AeroMin 1750; VertMult 1; FrontWingDetach 8700, FrontWingRandom 0.4, FrontWingPos; RearWingDetach 1900, RearWingRandom 1.0, RearWingPos; Part0..11Detach, Random, Pos; WheelBend 7500; WheelDetach 23000; WheelRandom 0.35; TireCutDull (6000; 0.25); TireCutSharp (500; 0.65) | damage .ini (values of `AE86_N2_Damage.ini`, identical to `Vehicles\damage.ini`) | §11 |
| `RadiatorCoverInstance` | damage .ini | "radiator cover" part, engine effect if it falls (player) |

### 2.3 Internal constants (executable)

| Constant | Value |
|---|---|
| Step of the collision pass | 1/40 s (9 ticks of 1/360 s) |
| Offset of the start of the segments | 0.025 s × world speed of the other car |
| Weight of the direction between the centres in the normal | 6 (against 1 for the face's normal) |
| Contact friction | μ = 0.25; 0.35 wheel against wheel |
| Restitution | 0 (plastic hit) |
| Cap of the sliding speed taken for the friction | 8 m/s |
| Minimal radius of the query | 3.2 m |
| Margin of the grid radius | 0.1 m |
| Contact records per car and per pass | 32 at most (the following ones overwrite a bin slot) |
| Force/impulse factor towards the player's full body | 40 (= 1/Δ) |
| Share received by a remote car (speed and position) | 0.75 |
| "Last impact" window (telemetry) | 0.25 s |

---

## 3. Behaviour: feelers and segments

### 3.1 Local feelers (preparation, `sub_5A1630`)
- Each feeler is stored in car coordinates **relative to the current CG** (fuel included):
  the HDV value, expressed in the reference frame, plus the vector that goes from the CG to the origin of that
  frame.
- An HDV value exactly zero (0, 0, 0) or absent is not taken as it is. The feeler is
  then **generated**, which happens for example for `FeelerBottom=(0,0,0)` of the AE86:
  - from the bounding box of the model, the wheels and the position of the wings;
  - the bottom feeler is (0, at mid-height under the body, 0);
  - the bits of `FeelerFlags` then move a few coordinates:
    - bit 1: the corners are pulled 62 % towards the side feelers;
    - bit 2: −0.015 m in height;
    - bit 4: ±0.06 m (corners) or ±0.07 m (sides) in width; front roof +0.2 m in height and −0.25 m in z,
      rear roof +0.4 m in height (corrected on 14 November 2026, §13.4);
    - bit 8: another placement of the roof feelers.
  - The original HDVs provide the 12 other feelers; the complete rule of the generated ones is in §13.4.
- If `FeelersAtCGHeight` is 1, the height of the feelers 0 to 7 (corners and sides) is set to 0: they are
  at the height of the CG. The roof and bottom feelers keep theirs.
- If the rear roof feelers (10 and 11) were placed on the rear wing (fallback of the generated ones) and
  the wing has fallen off, their contacts are ignored.
- R_max = max_k ‖f_k‖.

### 3.2 Segments of car A towards car B (`sub_594660`)
- For each feeler k (0 to 12), the segment goes from S to F_k, with:
  - S = c_A + 0.025 · v_B, c_A the **CG of A stored at the previous pass** (the CG shifted by 25 ms of the world
    speed of **B**; the test is swept). Towards the track, S = c_A, without a shift (Corrected on 22 November 2026: this said
    S = p_A + 0.025 · v_B; `spec_collisions_joueur.md` §22);
  - F_k = p_A + R_A f_k.
- The 13 segments are tested against the hull of B (§4).

---

## 4. Behaviour: hull of the target and segment-triangle test

- The hull of B is the `CollTarget=True` mesh of its GEN, in the instance's frame, placed by the
  current pose of B. A collision mesh is scaled (track width, wheelbase)
  only in a multiplayer case, see §13.
- Prefilter: bounding sphere of the mesh against the sphere of the segments.
- Test of each triangle, **one-way**, against each active segment:
  - let n_t be the face's normal and d = n_t · vertex;
  - there is a cut if the start is in front of the face (n_t·S > d) and the end behind (n_t·F < d);
  - the point H = S + t (F − S), with t = (d − n_t·S) / (n_t·F − n_t·S), must be inside the triangle;
  - H, n_t, the material and the object touched are kept. For a closed hull and a start outside,
    it is the segment's entry point.
- A segment keeps only one impact per pass. The impacts are reset before each query.

---

## 5. Behaviour: contact record (`sub_59DD00`)

For each feeler k that has an impact:

### 5.1 Geometry
- F = world end of the feeler, H = impact point, n_f = normal of the face touched.
- Provisional depth: δ = (H − F) · n_f.
- Contact point: C = (H + F) / 2.

### 5.2 Normal and depth (target = car)
- c = (p_A − p_B) / ‖p_A − p_B‖ (3D direction between the CGs).
- n = normalise(n_f + 6 c). If the sum is zero, n = p_A − p_B (not normalised, limit case).
- δ = (H − F) · n, recomputed with the new normal.
- The normal therefore goes from B towards A and mostly follows the line of the centres.
- The contact is kept only if `Safety Car Collidable` is 1, or if neither of the two cars is the
  safety car.

### 5.3 Wheel against wheel (corner feelers 0 to 3 only)
- Wheel k of A (0 FL, 1 FR, 2 RL, 3 RR) is compared with the four wheels w of B.
- If ‖centre_k(A) − centre_w(B)‖ < ρ_k(A) + ρ_w(B) (sum of the radii):
  - C becomes the midpoint of the two wheel centres;
  - the friction goes from μ = 0.25 to μ = 0.35.
- This test is made only against the cars of the field, not against the safety car.

### 5.4 Other targets, for the record
- The same record serves for the track (type 9, n = n_f, no mass sharing) and for the
  signs (type 2).
- The cones, posts and debris go through a neighbouring path (`sub_59AC10`):
  - the deepest vertex of the object in the box of A;
  - a correction of 10 % of the penetration;
  - μ = 0.2.

---

## 6. Behaviour: impulse

### 6.1 Speed at the point and effective mass (`sub_594AF0`, `sub_594A60`)
- In the local frame of A: r_A = C − p_A, and n in local.
- Speed of the point: u_A = v_A + ω_A × r_A.
  - If C is within the radius of a present wheel i of A (‖r_A − c_i‖ < ρ_i), the surface speed of the
    wheel is added, Ω_i x̂ × (r_A − c_i), deprived of its component along n (x̂ is the wheel's axis,
    Ω_i its rotation speed). A turning tyre therefore drags the other car.
- Inverse effective mass: K_A = m_A⁻¹ + n · ((I_A⁻¹ (r_A × n)) × r_A).
- The same computation for B at the same point C, which gives u_B and K_B.

### 6.2 Normal component (plastic hit)
- v_n = (u_A − u_B) · n, in world.
- K = K_A + K_B in general. If B is the safety car, K = K_A; if A is, K = K_B.
- If v_n < 0 (closing): j_n = −v_n / K. Otherwise j_n = 0: no impulse, but the position
  correction of §9 applies all the same.
- Multiplayer only: if B is remote and `Collision Fade Thresh` > 0, j_n is multiplied by
  max(0, 1 − |t_A − t_B| / Thresh).

### 6.3 Friction
- w = u_A − u_B: **complete relative** speed, normal component included; s = ‖w‖.
- Factor c:
  - c = min(1, min(s, 8) / |v_n|) if v_n < 0;
  - c = 0 otherwise.
- If c < s, w is brought back to the norm c, keeping its direction.
- Impulse vector: P = j_n n − μ j_n w, with μ = 0.25 (0.35 wheel against wheel).
- Magnitude J = ‖P‖ and direction e = P / J. If J = 0, e = 0.

---

## 7. Behaviour: several contacts in the same pass
- If A has at least two records in the pass, all types together (cars, walls, objects):
  - J_i ← J_i · (max_j J_j / Σ_j J_j);
  - δ_i ← δ_i · (max_j δ_j / Σ_j δ_j), each time if the sum is positive.
- Several feelers that touch together therefore share the effect of the strongest, instead of
  adding up.

---

## 8. Behaviour: application of the impulse (`sub_5A7780`)

For each record of A, in order (feeler 0 to 12):

1. **A receives +J e at C**, unless A is the safety car. In local:
   - Δv_A = m_A⁻¹ J e;
   - Δω_A = I_A⁻¹ (r_A × J e), component by component on the diagonal;
   - the world speed is recomputed.
2. **B receives −J e at the same point C**, unless B is the safety car. The same formulas, with r_B.
3. **Damage for A and for B**, each in its own frame, with the same magnitude J (§11).
4. **According to the controller type of the car that receives the impulse:**
   - **player**: in addition, a force F = 40 · J e (that is J spread over 1/40 s) and the moment
     (C − CG of the body) × F are added to the external force accumulators of the full body at 360 Hz.
     This is how the hit passes into the player's fine physics (exact duration: §13);
   - **AI**, when the contact comes from a car: AI reaction, see §10.3;
   - **remote car**: 75 % of Δv is added to its state predicted by the network.
5. **"Last impact" of the car** (telemetry), which keeps the instant, the magnitude J and the local
   point. It is replaced if J exceeds the kept magnitude, or if more than 0.25 s has gone by since.

Car B having already received its impulse, its own turn in the same pass in general finds
no closing speed any more: j_n ≈ 0. Only the possible position correction then remains.

---

## 9. Behaviour: position correction (after all the impulses of A)

For each record of A, with δ possibly normalised:
- **Against a car or a free object:**
  - A is moved by δ · m_B / (m_A + m_B) along +n;
  - B is moved by δ · m_A / (m_A + m_B) along −n;
  - the mass of a car includes the fuel;
  - the safety car is never moved.
- **Against the track:** A is moved by the whole δ along n.
- **Player:** it is the position of the full body that is translated.
- **Remote car:** the translation is 75 % of the predicted state.
- The separation is therefore made **in a single pass**: whole depth, shared according to the masses. It
  concerns only the penetration of the feeler's end beyond the hull, not a whole
  box.

---

## 10. Behaviour: side effects

### 10.1 Sound and sparks
- Volume of the car-to-car hit: a = (J − 1000) / 4000, capped at 1; played if a > 0.01.
- Sound: index 45 + bound[0, 3](rounding(3a)) + 1 once in two (random), that is 45 to 49; played at the
  local contact point.
- Sparks: if both cars allow sparks and ‖w‖² > 12.25 (‖w‖ > 3.5 m/s), a
  spray leaves from the feeler. Its speed is half the sum of the tangential speeds, plus half
  of n, plus 2 m/s upwards.

### 10.2 Shake (force feedback, camera)
- For the car contacts, and for some walls: x = s/128 + j_n/2048 − 0.1, bounded to 1. It is
  computed before the multiplayer attenuation.
- The pass keeps the largest x, the corresponding local point and a second parameter, 0.875 + s/256.
- These values are reset at the start of each pass.

### 10.3 AI reaction (when an AI is touched by a car)
- The AI remembers an instant ≈ "now + 5 s" (window of recent contact).
- Rarely, with a probability 1/((c + 5) · N_cars), where c is an internal counter, it raises a
  flag: "touched from behind" if z_local(C) > 0.1, or "from the front" if z_local(C) < −0.1.
- The use downstream is not analysed.

---

## 11. Behaviour: damage (`sub_5A5250`), called for each record and each car

### 11.1 Who is spared
- **Player at the wheel:**
  - no damage, deformation included, if `Invulnerability` is active;
  - none either if a state flag of the vehicle (+0x27A8, sent over the network; probably
    "pit lane") and a binary driving aid not identified are active together.
- **AI:** no damage during the game phases 1 (reconnaissance laps) and 3 (formation lap).
- **All the other cars and situations:** damage applied. The AI therefore takes some too: aero,
  wings, parts, torn-off wheels. The bent wheels and the punctures are reserved for the player.

### 11.2 Formulas (P = local point, J = ‖P‖ of the record, M = multiplier in %)
- J_d = (M / 100) · J.
- Radius: R = min(RadiusMax, RadiusAdd + RadiusMult · J_d).
- **Engine:** if J_d > Engine and `Failure Rate` ≠ 0, the engine breaks (life set to zero, player
  as AI).
- **Aero and bodywork:**
  - only if J > AeroMin, with the **raw** J, before the multiplier;
  - a = min(1, AeroDiv · J_d);
  - zone according to z_local(P): z < −1 m front, z ≥ 1 m rear, otherwise middle (`sub_59B5B0`, `59B630`,
    `59B5F0`, already ported);
  - deformation: the direction of the impulse, reduced to √min(1, VertMult · a).
- **Front and rear wings:**
  - distance in the **profile only**, without x: d² = (y − y_w)² + (z − z_w)²;
  - the wing goes if d² < R², if (1 − d²/R²) · J_d > WingDetach and if u < WingRandom (u uniform on
    [0, 1));
  - it then becomes debris (free object).
- **Parts 0 to 11:** the same conditions in 3D distance, with PartNDetach and PartNRandom. If the part is
  the radiator cover and the car is the player, the engine cooling changes.
- **Wheels 0 to 3**: 3D distance to the wheel centre, x = (1 − d²/R²) · J_d if d² < R².
  - **Tearing off**: if x > WheelBend, x > WheelDetach and u < WheelRandom:
    - the wheel becomes debris;
    - if it is driven and `Failure Rate` ≠ 0, the transmission breaks: rear in rear-wheel drive,
      front in front-wheel drive, all in 4-wheel drive;
    - the DEBRIS parts attached by name to this wheel fall off too.
  - **Bent wheel** (player only): if x > WheelBend without tearing off, and if
    WheelDetach − WheelBend > 0:
    - f = min(1, (x − WheelBend) / (WheelDetach − WheelBend)), θ = f · 5°;
    - φ is drawn uniformly on [0, π);
    - toe += σ_i sin φ · θ, with σ = +1 for the wheels 0 and 3, −1 for the wheels 1 and 2;
    - camber += cos φ · θ;
    - both are bounded to ±10°;
    - an accumulated total θ beyond 0.015 rad triggers a damage message.
  - **Puncture** (player only, once per wheel):
    - threshold TireCutSharp if the record comes from a wing or a detached part (types 4 and 5),
      otherwise TireCutDull; a car-to-car contact is therefore always "dull";
    - the wheel bursts if x > threshold[0] and u < threshold[1].
- The draws u come from a table of 256 values with a rotating index.
- **Granularity:** one call per record and per pass of 25 ms, with the J of that record
  **after** the normalisation of §7. There is **no** accumulation over the duration of the contact.

---

## 12. Outputs
- v, ω, position and orientation of both cars (and of the free objects); for the player,
  force and moment accumulators in the full body.
- Damage state:
  - aero terms and deformation of the bodywork;
  - torn-off wings, parts and wheels, which become dynamic debris of types 3, 4 and 5,
    themselves collidable;
  - bent wheels and punctures (player);
  - broken engine and transmission.
- "Last impact" telemetry (instant, magnitude, local point).
- Sound (indices 45 to 49 for car-to-car), sparks, shake and force feedback.
- Contact memory of the AI (§10.3).
- Replay records (not detailed).

---

## 13. Comparison with the port

### 13.1 Already done
- Order and names of the 13 feelers, and the rule "at the height of the CG" for the indices 0 to 7
  (`physics.c:1355-1378`).
- Reading of the `[PHYSICAL]` and of its default values (`physics.c:1411-1459`). Damage formulas
  close to the PC (`physics.c:2541-2646`):
  - radius, AeroMin on the raw J, profile only for the wings, 3D for parts and wheels;
  - wheel bend of 5° bounded to 10° (`2630-2638`), "dull" puncture (`2639`).
- A car in the garage is not an obstacle (`ai.c:1612`, see also `ai.c:1915`). It is the equivalent
  of the removal from the collision set on the PC.
- The contact uses the speed of the other car (`physics.c:2430`).

### 13.2 Missing

| Element | Where in the port |
|---|---|
| Hull `CollTarget=True` of the GEN as the target. The port takes the bounding box of the feelers of the current car (all the cars share the HDV). | `physics.c:1556-1568`, `1587-1679` |
| Collision pass at 40 Hz, separate from the sub-steps, and AI-AI rate of the PLR. The port tests at each AI step and at each sub-step. | `ai.c:1833-1834` (`set_traffic` then `phys_step_ai`), `race.c:1279-1286` |
| Plastic impulse with effective mass, rotation (Δω), friction μ 0.25 / 0.35, applied **to both cars**. The port only cancels the closing speed of the current car, without rotation or friction, and the other does not react. | `physics.c:2434-2451`, `2485-2488` |
| Position correction shared according to the masses. The port removed it on purpose, but with the depth of a whole box. On the PC it is the penetration of the feeler's end beyond the hull, small. | comment `physics.c:2395-2401` |
| Max/sum normalisation of the multiple contacts (J and δ). | absent |
| Wheel against wheel (μ 0.35, point between the hubs) and dragging by the tyre's rotation. | absent |
| Damage of the car contacts. The `from_car` path leaves the loop before the accumulation `d->j`. | `physics.c:2444-2451` against `2474-2481` |
| Damage of the AI (aero, parts, wings, torn-off wheels), except during the phases 1 and 3. | `physics.c:2546-2548`: a single `Damage` per car copied |
| Rules of the safety car and `Safety Car Collidable`. | absent |
| "Last impact" with a window of 0.25 s, car-to-car sounds 45 to 49, sparks, shake, AI reaction. | `race.c:1301-1308` distinguishes only wall and tyre wall |
| Passing of the impulse to the player as a force 40·J. | absent: the port changes `c->vel` directly |

### 13.3 Different

| Port | PC | Where |
|---|---|---|
| Adds `FeelerOffset` | Key that does not exist in the executable: to remove, or to keep only if it is always 0 | `physics.c:1367`, `1374`; removed on 14 November 2026 |
| Keeps a feeler (0, 0, 0) and ignores an absent feeler | Both are **generated** from the geometry and `FeelerFlags` | `physics.c:1372-1374`; ported on 14 November 2026 (§13.4) |
| Normal brought back into the plane of the ground, faces too horizontal ignored | 3D normal = face + 6 × direction between the centres | `physics.c:2438-2442` |
| No damage in the pit lane | Only if the state flag **and** a driving aid are active (to check) | `physics.c:2554`, `physics.h:128` |
| Accumulation of the contact up to 0.05 s without contact or 0.3 s, then a single impact | One damage call per record and per pass | `physics.c:2890-2897` |
| The loss of a driven wheel always kills the engine | Only if `Failure Rate` ≠ 0 | `physics.c:2627` |
| Multiplier `Damage Multiplier`, otherwise `QUICK`, otherwise 50 | CURNT copy of the active session | `physics.c:2548` |
| Walls: spring 1.5e7, critical damping, impulse budget | The PC also handles the walls at 40 Hz: plastic impulse, μ 0.25, whole δ in position correction. Off topic here, to note only. | `physics.c:51-52`, `2453-2462` |


### 13.4 Generated feelers: the complete rule (14 November 2026)

Addition to §3.1, read in `sub_5A1630` (preparation, also that of an AI's physics object), `sub_589620`
(support point), `sub_5893A0` (box), `sub_589310` (choice of the meshes), `sub_590CB0` (instances of the car) and
`sub_59DD00` (record). The port applies it since 14 November (PORTING, "Generated feelers").

**When.** A feeler is generated when its key is missing in the HDV or when its three values are exactly 0. The
constructor of the HDV sets the 13 feelers to (0, 0, 0), `FeelerFlags` to 0 and `FeelersAtCGHeight` to 1.

**Frame.** The vector d, origin of the model seen from the CG, is (GO.x − CG.x, −CG.y, GO.z − CG.z) in the model's frame,
where the reference plane is at −GO.y (`spec_placement` §3.2, `spec_multicorps` §7 point 6). A value of the HDV and a point
of the model receive the same d: the game therefore reads the HDV's feelers in the frame of the 3D model. The port adds to the
values of the HDV "middle of the wheels on the plane − CG"; the gap was (x̄ of the wheels, −GO.y, z̄ of the wheels). It is
corrected on 14 November 2026 (see the end of this section and `spec_collisions_joueur` §4.1). The components left at
0 below do not receive d: they are relative to the CG.

**What the generation reads.**
- The root instance, the one that carries the expanded name `SLOT<ID>`, then `LFTIRE`, `RFTIRE`, `LRTIRE`, `RRTIRE`, `FWING` and
  `RWING`, looked up by their name under the root. An absent instance is replaced by the root (tyre, FWING) or
  ignored (RWING).
- The box of the root's meshes only. It is not the box of the placement (`spec_placement` §3.3), which adds the
  tyres, the spindles and the wings.
- The support point of an instance along a direction: the vertex of largest dot product with the direction,
  among the meshes kept, in the order of the instance's meshes, then of their primitives, then of their vertices.
  The search starts from the instance's origin with a zero product: a vertex is taken only if it goes strictly
  further, and on a tie the first one stays. For a tyre, centred on the box of its meshes, and for a wing, the
  instance's position is added to the point found.
- The meshes kept in an instance. Each mesh receives a mark: 0 if its LODIn is not exactly 0;
  otherwise 4, or 2 for a shadow object whose shadow is created (flag 0x200), minus 1 for a `CollTarget` (0x100000).
  Only the meshes that have the best mark of the instance count; an instance without a mesh of LODIn 0 therefore
  counts them all. A `Render=False` mesh stays in the list and counts. A `ShadowObject` without a shadow stays in it only
  if it is `CollTarget` (`spec_circuits` §1.4).

**Feeler by feeler** (+x to the left, −z towards the front).
- **Corners 0 to 3** (FL, FR, RL, RR), direction (±1, 0, ∓1): B the support point of the root, W that of the corner's tyre,
  F that of `FWING` for a front corner (B if there is none, and always B for a rear corner).
  - x is the outermost of the three: the largest on the left, the smallest on the right.
  - Rear: z is the furthest back of B and W.
  - Front: z is the furthest forward of W and F; with an `FWING`, the root's z is overwritten by that of F and no longer
    counts.
  - Height 0, that of the CG.
- **Front, rear, right, left (4 to 7)**: (0, 0, zmin), (0, 0, zmax), (xmin, 0, 0), (xmax, 0, 0) of the box of the
  root. They are on the axis of the CG, at its height.
- **Front roof (8, 9)**: support point of the root along (−0.1; 1; 0) and (0.1; 1; 0); with bit 8,
  (−0.5; 1; −0.1) and (0.5; 1; −0.1). `FeelerTopFrontLeft` therefore leans towards −x, the right, like the values of the
  original HDVs (Hammer: x = −0.55).
- **Rear roof (10, 11)**: along (−0.1; 1; 0.8) and (0.1; 1; 0.8); with bit 8, (−0.5; 1; 0.8) and
  (0.5; 1; 0.8).
  - If `RWING` exists and its support point, along the same direction, goes strictly further than that of the
    root, it is the one taken.
  - The car then keeps a single flag, for both feelers (+0x3428).
- **Bottom (12)**: (0, (ymin + d.y)/2, 0), halfway between the CG and the bottom of the box of the root.

**Bits of `FeelerFlags`** (they touch only the generated feelers).
- **1**: for each corner, x and z become 0.38 × the value + 0.62 × the corner of the box of the root on the same side
  ((xmax or xmin) + d.x; (zmin or zmax) + d.z).
- **2**: the corners are set at y = −0.015; the sides lose 0.015 in height.
- **4**:
  - corners: 0.06 m more towards the outside;
  - sides: right −0.07 in x, left +0.07 in x;
  - front roofs: +0.2 m in **height** and −0.25 m in z, so towards the front;
  - rear roofs: +0.4 m in height.
  - Correction of §3.1: the offsets 0.2 and 0.4 are in height, and the −0.25 is in z.
- **8**: the other directions of the roofs, above.

**`FeelersAtCGHeight`** touches only the feelers 0 to 7 read from the HDV. A generated feeler does not take it into account: its corners
and its sides are already at the height of the CG, or 1.5 cm below with bit 2.

**R_max** = max ‖f_k‖ over the 13. The grid's query takes R_max + 0.1.

**Wing fallen off** (`sub_59DD00`). For the segments 10 and 11, when the flag +0x3428 is set and the `RWING` instance
is missing or its "in place" byte is zero, the impact found is cleared and no record is made, whatever
the target.

**Other outputs of the loop**, not used by the collision: four extents of the feelers (height below the CG and
above with a roll of 5°, largest x on the left and on the right), corrected by d and by margins of 0.05 m and × 0.75, in
the object at +0x3610. Their reader is not followed.

**Installed fleet** (655 HDVs, 14 November 2026):
- 581 HDVs have no feeler key, nearly all of RallyWorld 4.0: their 13 feelers are generated;
- the AE86 has 12 values and `FeelerBottom=(0,0,0)`: its bottom is generated;
- the 73 others give their 13 feelers;
- `FeelerFlags` is 3 (F2_09, AUDIR18, GTONE, SPEED8) or 1 (F3000) only on cars that have their 13
  feelers; no generated feeler of the fleet therefore has a bit;
- all the cars that have feelers write `FeelersAtCGHeight=1`, and `FeelerOffset` is 0 wherever it
  is written.

**Frame of the HDV's feelers: settled and corrected (14 November 2026).** Reviewed in the exe: the reading of the HDV stores the
values as they are, and `sub_5A1630` adds d to them, as to the points of the model, for all the cars, at each
preparation (`spec_collisions_joueur` §4.1). The port added the middle of the wheels on the plane, minus the CG. Gap measured
on the fleet with `feeltest`:
- NSC: (0; 0; −0.001); rF3: (0; 0; −0.009);
- Hammer: (0; −0.010; −0.072); AE86: (0; +0.072; −0.062); Panoz: from −0.137 to +0.105 in z;
- rTrainer: (0; 0; −0.321); FBMW07: (0; 0; +0.416); Formula IS: (0; 0; +0.425);
- RallyWorld (the few cars that have their feelers): up to 0.34 m in z and 0.15 m in height.
The port applies d to the values of the HDV since that day (PORTING, "Generated feelers", part 2).

---

## 14. Advised order of implementation
1. **Data.** Load for each model the `Render=False CollTarget=True` mesh of the root
   instance, as triangles with normals, in the vehicle's frame. Keep the box of the feelers as an
   explicit fallback when it does not exist: the PC, for its part, does not collide in that case. Remove
   `FeelerOffset`.
2. **Scheduler.** A contact pass every 25 ms of simulated time, after the advance of all the
   cars, on the saved state of each (pose, v, ω, m, I).
3. **Detection.** 13 segments from S = c_A + 0.025 v_B (c_A the CG of A stored at the previous pass, §3.2) towards the feelers, against the triangles of B (one-way
   test), then the records of §5: blended normal, δ, C.
4. **Response.** Effective mass, plastic j_n, bounded friction, ±J on both cars, with v and ω.
   Then the multi-contact normalisation, then the position correction according to the masses.
5. **AI-AI rate** from the PLR (table of §1.2).
6. **Damage.** Call `apply_impact` per record and for both cars, with the exclusions of
   §11.1. Carry the damage state per AI car.
7. **Player.** Pass the hit on as a force 40·J during the next pass. In a first version, a direct Δv
   is an acceptable approximation.
8. **Safety car and `Safety Car Collidable`**, if the port has one.
9. **Side effects.** Sounds 45 to 49, sparks, "last impact", shake, AI reaction.

---

## 15. Uncertainties
- **Offset of the start of the segments.** It is +0.025 × the speed of **the other** car. The sign and
  the variable are checked in the disassembly (register of the caller = car that searches; argument =
  world speed of the target). The reason is not clear: compensation of a pose delay, perhaps.
- **Global mode `byte_9D4B59`.** It makes all the cars non-collidable except the safety car.
  It is tied to the playback of the recordings (replay?). Its semantics is not confirmed. (Resolved: it is the
  private qualifying, `PrivateQualifying`, without effect in a race, `spec_safetycar.md` §3.4 and §3.7; note of
  22 November 2026.)
- **Damage of the player in the pits.** It is cancelled only if the state flag +0x27A8 (bit 17
  of the network state) and the aid `byte_B1AFD0` (binary, not identified) are active together.
  "Invulnerability" = `byte_B1AFCB` is very likely: bit 0x8000 of the aids and two levels.
- **Force 40·J of the player.** The accumulators are added at each sub-step. I found their reset
  only in the immobilisation of the car (`sub_596240`). The real duration of application, one
  pass or more, remains to be checked.
- **Scaling of the hull.** It is scaled by (track/model_track, 1,
  wheelbase/model_wheelbase) when a flag of the vehicle (+24389) is set. This flag is set when
  entering the simulation under a multiplayer condition.
- **Several triangles cut.** If a segment cuts several "front-facing" triangles of the hull, the
  last cut tested overwrites the previous one; no order by distance.
- **Generated feelers.** The exact correspondence of each bit of `FeelerFlags` is summarised, not
  exhaustive.
- **Controller type of the safety car.** Assumed AI (AI-AI rate), not checked.
- **AI reaction of §10.3.** The meaning of the flags and the use of the window of 5 s are not analysed.

---

## 16. Second reading of 16 November 2026 (copy `p1_susp`): what corrects the earlier sections

Read in `sub_4625A0`, `sub_5A7BD0`, `sub_446940`, `sub_445E90`, `sub_441A70`, `sub_441BC0`, `sub_594660`, `sub_5DD5D0`,
`sub_5DD440`, `sub_5DC880`, `sub_5DCE50`, `sub_5DC310`, `sub_59DD00`, `sub_594AF0`, `sub_594A60`, `sub_5A7780`,
`sub_594850`, `sub_588BB0`, `sub_5A5250`, `sub_4243C0`, `sub_4314E0`, `sub_4316E0`, `sub_423610`, `sub_423430`,
`sub_593310`, `sub_5A1630` (writes of the mass and of the inertia), `sub_57B810`, `sub_59D340`. Degree of certainty:
**H** read in the disassembly, **M** deduced from a use, **B** not found. These points replace what contradicts them above.

### 16.1 The general pass (H)
At the 9th tick of 1/360 s, after the player's step, in this order:
1. the controller of each car (`sub_425CC0`), first the table of the special cars (the safety car,
   `off_734768`, stride of 0x5F48 bytes, count `dword_756A74`), then the list of the field (`dword_756A78`, count `Value`,
   player included);
2. the advance of each car to the current instant (`sub_4318C0`), same order;
3. the advance of the free objects (`sub_4441B0`);
4. the collision pass of each car (`sub_5A7BD0`), same order: safety car, then the field in the order
   of its list;
5. the pass of the free objects (`sub_441ED0`).

All the cars have therefore advanced to the same instant before the first pass; the player is there at his step multiple
of 9. A pass that touches another car at once changes the 40 Hz state of that car (impulse and translation,
§16.7, §16.8): the following passes of the same general pass see the other car already pushed.

### 16.2 The hull of a car (H, unless stated)
- The query of A finds car B through the grid (§16.3) and tests the segments of A against **the root instance of B**
  (the car's graphical instance, +0xAB4 of its physics object), through `sub_5DD5D0` then `sub_5DD440`.
- `sub_5DD440` walks only **the meshes of this instance** (its own list), without going down into the child
  instances (wheels, wings, debris). Only those that carry the COLLTARGET flag (0x100000, `CollTarget=True` of the GEN)
  are tested. **No LOD filter**: all the `CollTarget` meshes of the root count, `Render=False` included.
  An instance that carries the flag 0x20000 is not tested (flag not identified, **B**; nothing sets it on the root
  of a car in what was read).
- A car without a `CollTarget` mesh at its root cannot be touched (no triangle).
- Pose: the instance's origin is the CG plus R·d (`sub_588BB0`, field +0xAF8 of the physics object, written by the
  preparation `sub_5A1630`): the same d as that of the feelers (**M**: both come from the preparation). A vertex v
  of the mesh is therefore at the point CG + R·(v + d), like a feeler generated from that vertex.
- A moving instance (the case of a car) goes through `sub_5DC880`: for each triangle, its three vertices and the
  normal of its plane are carried into the world by the instance's matrix; d = n·v₀; the segment cuts if n·S > d and
  n·F < d; t = (d − n·S)/(n·F − n·S), taken as 0 if |n·F − n·S| < 10⁻⁹; H = S + t (F − S) must be inside the triangle
  (§16.2.1). Nothing keeps a cut already found: **the last cut tested overwrites**, in the order of the meshes of
  the instance then of the triangles of the mesh.
- Prefilters (without effect on the result): the sphere of each mesh, then that of each triangle, against the sphere
  of the set of segments.

#### 16.2.1 Point in the triangle (H)
Dominant axis of the normal: z if |n_z| is the largest (z wins on a tie), otherwise y if |n_y| ≥ |n_x|, otherwise x. For
each edge (v₀→v₁, v₁→v₂, v₂→v₀), q = H − origin of the edge: the component of (edge × q) on the dominant axis,
multiplied by the sign of n on that axis, must be ≤ 0; the equalities count as inside. It is the test "H on the inner
side of each edge" for a face of normal (v₂ − v₀) × (v₁ − v₀), the direction the port already gives to the faces of
the track (`track_feelers`).

### 16.3 Several cars (H)
- Query: the 8 × 8 grid is walked x column by x column, and in each column z cell by z cell, over the cells
  covered by the square of side 2 r around the CG (r: §2.2 of `spec_collisions_joueur`); then, if this square overflows the
  grid, the outside list. In each cell, the objects in the order of its lists; each is tested only once per
  query (buffer). The car that searches is skipped.
- Filters of a target car (`sub_441A70`, case 6): "collidable" flag (+0x342E); if both are AIs (type 1),
  the tick counter a multiple of N (§1.2). The start of the segments is shifted by 0.025 s of the speed **of the target**.
- A segment that cuts two cars keeps the last one tested in this order; the query of the track comes next and
  overwrites (`spec_collisions_joueur` §22).

### 16.4 The record against a car (H)
- μ = 0.25. For the feelers 0 to 3 only, and if the target is in the list of the field (not the safety car):
  wheel k of A (local centre carried by the pose, radius) against the 4 wheels of B (likewise); if
  (ρ_A + ρ_B)² > |c_A − c_B|² (strict), C becomes the midpoint of the two centres and μ = 0.35. The four wheels of B are
  walked: the last one that touches gives C. This test does not look at whether a wheel is torn off.
- The contact is kept only if `Safety Car Collidable` is 1 (`byte_75350C`), or if neither A nor B is at slot
  104 or beyond; otherwise the record is given back and the impact cleared.
- Normal: face + 6 × direction of the CGs (from B towards A), δ recomputed (§5.2, unchanged).

### 16.5 Speeds and effective mass (H) — corrects §6 and `spec_collisions_joueur` §7
`sub_594AF0` (car X, point C, normal n) gives:
- u = v + ω × r in the axes of X (r = C − CG); then, if r is within the radius of a **present** wheel i (|r − c_i| < ρ_i,
  first wheel found), u += s − (s·n) n with s = Ω_i x̂ × (r − c_i), where **x̂ is the car's x axis**, without the
  steering lock;
- v_n = u·n; K = m⁻¹ + n·((I⁻¹ (r × n)) × r) (I diagonal, axes of X);
- the **tangential speed** t = u − v_n n (in the world);
- the speed of the body's point, without the wheel, in the world.

The record takes v_n = v_n,A − v_n,B, **t = t_A − t_B** and K according to the rule of §6.2. **The friction acts on t, the
tangential relative speed, not on the complete speed**: c = min(1; min(|t|; 8)/|v_n|) if v_n < 0, otherwise 0; t is
brought back to the norm c if c < |t|; P = j_n n − μ j_n t. The friction has no share along n: **no rebound** by the
friction (the "rebound of at most 2 m/s" of `spec_collisions_joueur` §7 and §16 does not exist). The same computation serves the
track (type 9, t = t_A). The shake takes |t|: x = |t|/128 + j_n/2048 − 0.1. The record keeps t before the reduction
(sparks) and the sum of the speeds of the points of both bodies.

### 16.6 Mass and inertia of the 40 Hz state (H) — resolves `spec_collisions_joueur` §23.2
- m = `Mass` of the HDV + 0.5 + a field of the vehicle object (+0x3DC4, the weight penalty of the aids, **M**) + 0.74 × litres.
  The player recomputes it at each step (`sub_593310`), the AI every second (`sub_59E800`).
- I = `Inertia` of the HDV, diagonal; I⁻¹ is computed at the preparation and never recomputed: **without the tank's term**.

### 16.7 Application (H) — completes §8
For each record, in order: A receives +J e (`sub_5A7780`), unless the record is a car and
A is the safety car; |J| is kept for the sound; **J changes sign in the record**, then B receives
the record's impulse (so −J e), unless B is the safety car. In `sub_5A7780`:
- "last impact": replaced if the kept magnitude is **below the signed J** or if more than 0.25 s has gone by;
  for B, J is negative: only the delay replaces it, with a negative magnitude;
- Δv = m⁻¹ J e and Δω = I⁻¹ (r × J e), at once, on the 40 Hz state;
- player: the force 40·J e at the point C (`sub_572390`);
- AI and car record: the reaction of §16.9;
- damage (`sub_5A5250`) with |J|.

### 16.8 Position correction (H) — corrects §9
After all the impulses of A, for each record of a car (or of an object): s = δ · m_A/(m_A + m_B), with the
40 Hz mass of each, **safety car included with its true mass**; A is translated by (δ − s) along +n, unless
A is the safety car; B is translated by s along −n (`sub_441BC0` → `sub_594850`), unless B is the safety
car; its place in the grid follows. Against the safety car, A therefore moves back only by its share. Track: the whole
δ. Player: all the bodies of the full model together.

### 16.9 Reaction of the AI (H, unless stated) — replaces §10.3
`sub_4243C0`, called for an AI that receives the impulse of a car record (A or B):
- if the mechanical state of its car is not zero (+0x3834 of the AI object, **M**: 1 must come in, 2 out of use),
  the deadline of its stop decision (+0x3EF4, usually set at the line + 2 s, `sub_4292C0`) becomes now + 5 s;
  at the deadline, `sub_4316E0` runs the stop decision (`sub_4314E0`, the rule of `spec_degats_ia` §2). A damaged AI that
  is touched therefore decides 5 s later, without waiting for the line;
- then rand() % (c + 5) == 0 and rand() % N == 0 (N cars of the list) raise a message flag ("touched from
  behind" if z_local(C) > 0.1, "from the front" if < −0.1) that `sub_423610` turns into a chat message (`Dialog.ini`,
  "ANGRY" and "SORRY"); these messages go only to the chat (multiplayer, decision §17 of the inventory). c rises (by
  20) only when an AI answers the chat (`sub_423430`): offline, c = 0. Both draws consume the game's rand()
  sequence.

### 16.10 Sound, sparks, replay (H, unless stated) — corrects §10.1
- Sound of a car record: a = (|J| − 1000)/4000; index 45 + bound[0; 3](rounding(3a)) + 1 if the draw ν
  of the common table is positive; played if a > 0.01 (capped at 1) **and** above the volume this sound already has on
  this car; at the point C in the axes of A; a replay event carries the number of the other car.
- Sparks: if both cars have their byte +0x17C4 (writer not found, **B**: no direct write of
  +0x17C4, +0x17C5 nor +0x17C8 on this object in the whole exe) and |t|² > 12.25: 8 sparks at the feeler, speed
  ½(v_A(C) + v_B(C)) + ½ n + 2 m/s upwards, with the speeds of the points of both bodies (without the wheel). For the
  track: ½ v_A(C) + ½ n + 2 m/s upwards.

### 16.11 Player spared (H, M for the aid) — clarifies §11.1
The player takes no damage if `Invulnerability` (`byte_B1AFCB`) is active, or if his car is in the pit
lane (+0x27A4 of the physics object, +0x27A8 of the vehicle object) **and** `Autopit` (`byte_B1AFD0`) is active. The
bytes of the aids follow the order of the PLR keys (`Invulnerability` is the 6th there, `Autopit` the 11th; `sub_59D340` stores
them as bits in this order), hence `Autopit` (**M**). An AI is never spared by the lane.

### 16.12 `Pitcrew Push` (H) — resolves `spec_collisions_joueur` §23.8
`sub_57B810`: pit lane (same flag as in §16.11), pit state ≠ 3, option at 1; F = (8 − |v|)·93.75 N
**only if it is positive** (beyond 8 m/s, nothing) × the command, forwards, backwards in
reverse (`spec_aides` §10 has the rest).

### 16.13 What remains
- Order between two cars cut by the same segment (grid of §16.3): it would need the game's collision grid
  (cells, lists and their order of insertion), which the port does not have.
- Byte +0x17C4 of the sparks: writer not found.
- Instance flag 0x20000: not identified.

### 16.14 In the port (16 November 2026, branch of work item 1)
Ported: §16.1 to §16.12 (`physics.c`, `ai.c`, `spin.c`; manual "Contact between cars (the game's rule)"). The hull is
searched through a grid of the port (same triangle as the test in the game's order, checked). Without effect in the game, therefore
not ported: the flags +0x3429 and +0x3C74 (written, never read: all the references of these offsets found in
the exe) and the shake +0xAC to +0xBC (its only reader found, `sub_548110` called by `sub_548410`, throws the values away).
Still approximated: the order of the grid between two cars cut by the same segment (§16.3, the port's list in its
place), the height of the hubs for wheel against wheel (static), the byte of the sparks (§16.10, taken as true).
For the track, the order of the game's grid ("last cut tested", `spec_collisions_joueur` §5) is not reproduced:
the static list is read (`sub_444640`: non-moving instances whose first mesh is `COLLTARGET`, apart from the five
triggers, in the scene's order, objects created by `sub_4438F0`) but their storing into the cells (and the order of the
lists of a cell) is not read yet; the port keeps the cut nearest to the start.

## 17. Second reading of 16 November 2026, second pass (copy `p1_susp`): sparks, wheel at 40 Hz, tick of the AI, torn-off parts

Read in `sub_5A5250`, `sub_445A50`, `sub_444220`, `sub_443510`, `sub_4418D0`, `sub_5577C0`, `sub_5577F0`, `sub_59B670`,
`sub_590180`, `sub_58FFB0`, `sub_590CB0`, `sub_5D3370`, `sub_5A8C90`, `sub_5A8B60`, `sub_441620`, `sub_5A1630`,
`sub_593310`, `sub_43CB20`, `sub_433190`, `sub_5D2F00`, `sub_5C7EC0`, `sub_633D80`, `sub_6246E0`, `sub_624710`,
`sub_445660`, `sub_442350`, `sub_5908E0`, `sub_441C90`, `sub_443D40`, `sub_558980`. Degrees: **H** read, **M** deduced,
**B** not found. These points complete §11 and replace the "approximated" of §16.

### 17.1 Sparks between cars (H)
The byte +0x17C4 of the physics object is the key `BodySparks` of the vehicle's cockpit info (graphical object stored at +0xAB0,
its +0xD14; default 0). Two cars make sparks against each other only if **both** have it.

### 17.2 Wheel point of the 40 Hz state (H)
`sub_593310` copies at each step, for each wheel, its point (x and z fixed, y = the height of its suspension) into the
wheel block of the physics object (+0x2950 + 488 i) and its effective radius (+0x29E4 + 488 i). The wheel against wheel, the
surface speed of a wheel and **the damage of a wheel** (`v146` of `sub_5A5250`) take this point and this radius.

### 17.3 Tick of the AI driven by the player's steps (H)
At the 9th step of the player, the AI receives the player's pose and speed of that step and the clock of that step; the state of the race
(green, pit lane) is the one the frame's logic left.

### 17.4 Torn-off parts in the damage (`sub_5A5250`) (H)
For a record of impulse J at the point P (frame of the car), J_d = J × `Damage Multiplier` / 100,
R = min(`RadiusMax`, `RadiusAdd` + `RadiusMult` J_d), in this order:
1. **Front wing**, then **rear**: only if the car has the instance (`FWING`, `RWING`) and it is still
   mounted (byte +64 of the part block). d² = (P_y − W_y)² + (P_z − W_z)² (side profile); if d² < R² and
   (1 − d²/R²) J_d > `xxxWingDetach`, a draw u from the game's table; if u < `xxxWingRandom`: the wing goes.
2. **The 12 `DEBRIS`**: the same rule, d in 3-D, `PartNDetach`, `PartNRandom`; a message to the player.
3. **The 4 wheels**: only if the tyre's instance (`LFTIRE`…) exists and is mounted; d in 3-D from the wheel point
   of §17.2. Within the radius: L = (1 − d²/R²) J_d; if L > `WheelBend`: if L > `WheelDetach`, draw u, and if
   u < `WheelRandom` the wheel goes (then the engine breaks according to the transmission, `sub_59F9D0`), and the `DEBRIS` whose
   instance name is the `SuspIns` of this wheel (`FLSuspIns`, `FRSuspIns`, `RLSuspIns`, `RRSuspIns`, without the breakage) go
   with it, without a test; otherwise, for the player only and if `WheelDetach` > `WheelBend`, the buckle. Then, for any wheel
   within the radius (the one that just went included), if L exceeds the cut threshold (`TireCutSharp` for a record
   of a wing or a part, `TireCutDull` otherwise), a draw u, the puncture only for the player.
- **Position of a part**: that of the damage file; if it is (0, 0, 0) and the instance exists, the pose of
  the instance (`sub_5A1630`: `sub_5D2DB0`, ~~the pivot of its last `MeshFile`~~ **the instance's position after its
  centring at the load, §18.2**: reading corrected on 23 November 2026); in both cases plus the offset of the graphical
  frame (the port stays in the model's frame: nothing to add).
- **Instances** (`sub_590CB0`, `sub_5D3370`): looked up by their whole name (`FWING`, `RWING`, `DEBRIS%d`, `LFTIRE`,
  `LFSPINDLE`…), depth first, children first. A wheel that goes hides the tyre and the spindle (`sub_590180`); only the tyre
  becomes an object.

### 17.5 Launch (`sub_445A50`, `sub_444220`) (H)
State given to the object: instant; origin = R·p + X + 0.2 (ν₁, ν₂, ν₃) (R, X: the pose of the car at its last
`sub_593310`; p: the point of the part); angles = those of the car (`sub_593310` draws them from R; `sub_633D80` remakes R:
the axes of the car to the rounding); speed: wing and wheel (2ν₄, 5 + 2ν₅, 2ν₆), `DEBRIS` 0.3 × the speed of the
car + the same, `DEBRIS` of a wheel half the launch speed of the wheel + (ν₄, ν₅, ν₆); rotation:
R·ω_local + 2 (ν₇, ν₈, ν₉), for a wheel R·(ω_local + (ω_wheel, 0, 0)) + 2ν. The ν are read from the game's shared table
(byte counter), in this order.
- The part's object (one per car and per part: wheel = slot × 4 + wheel, wing × 2, `DEBRIS` × 12): end of
  life = instant + `Parts Duration` (PLR, 1,000 s); last stop = instant; end of hold = instant + hold; then
  `sub_443510` on the instance (values of the type, GDB keys of the type then of the instance's name, the reset of the object that
  makes its contact points with these values, its grid sphere), then `sub_4418D0`: **mass, inertia, stiffness,
  damper and friction of the damage file** replace everything (`xxxMassInertia`, `xxxCollParams`; defaults
  `sub_441620`: 10, 1, 1, 1, 2,500, 60, 0.7), then the state (`sub_444220`), the waking (`sub_443E00`: in the list of the
  awake objects and in the awake cells of its grid sphere, that of the instance before the launch); state 2.
- `sub_443D40` does nothing (the last stop is already the instant): **no replay event at the launch**.
- `sub_558980(1)` reads one more ν for a value of the material of the first mesh (+320, 0.04 × (1 + 0.1 ν)): not
  identified (**B**).

### 17.6 Replay of the parts (H)
- On playback, an event of a car part (number below 420 / 210 / 1,260) takes the car's instance
  (`sub_443510`, without the values of the damage file) if the object is not awake, removes it from the model (`sub_59B670`), then
  the state (`sub_444220`).
- The word of the present parts of each car (bits 0 to 3 wheels, 4 and 5 wings, 6 + n `DEBRIS`) sets what is
  drawn on the car (`sub_5908E0`).

### 17.7 Damage: defaults of the file (H)
`sub_5A8B60` sets nearly everything to 0 (`RadiusAdd`, `RadiusMult`, `RadiusMax`, `Engine`, `AeroDiv`, `AeroMin`, `VertMult`, the
thresholds and draws of the wings, wheels and parts), `TireCutDull` (8,000; 0.3), `TireCutSharp` (1,000; 0.6),
`WallSkidThresh` 3.4·10³⁸, the values of the parts as in §17.5. (The port keeps its defaults of the `damage.ini` outside this
work: `spec_physique_inventaire` §4.20.)

## 18. What makes a detachable piece, and the pieces' centring at the load (reading of 23 November 2026)

Read in `sub_590CB0`, `sub_5D3370`, `sub_587D00`, `sub_442B20`, `sub_5893A0`, `sub_589310`, `sub_442A20`, `sub_5D2D20`,
`sub_5D2DB0`, `sub_5C80A0`, `sub_58B2B0`, `sub_58F0A0`, `sub_5641F0`, `sub_5A1630`, `sub_443510`. Degrees: **H** read,
**M** deduced. Corrects §17.4 (position of a part) and `spec_circuits` §10.6 ("no recentring").

### 18.1 What can come off (H)
- The loading of a vehicle's graphics (`sub_590CB0`) looks up under the root instance `SLOT<n>`, by their exact name
  (`sub_5D3370`: `strcmp` on the instance's name, which the GEN's reader puts in capitals; depth first, children first):
  the tyres `LFTIRE`, `RFTIRE`, `LRTIRE`, `RRTIRE` (and their spindles `LFSPINDLE`…), `FWING`, `RWING`, `DEBRIS0` to
  `DEBRIS11`. These are **the only pieces that can come off**, for every car: no other name, no key of the VEH, the HDV or
  the damage file, no flag of a mesh adds one. A piece goes with its child instances (no installed car has any).
- The damage file only sets each one: `FrontWing…`, `RearWing…`, `PartN…` for `DEBRISn`, `Wheel…`, and the `xxSuspIns`
  that name the `DEBRIS` that goes with a wheel. A piece whose draw (`PartNRandom`) is 0 never goes alone (F1 2000: the
  four suspensions `DEBRIS5` to `DEBRIS8` go with their wheel).
- What decides whether a piece goes under a hit (§17.4): the distance of the hit to **its point**, against the damage's
  radius (at most `RadiusMax`, 1.6 m in nearly every file). That point is the instance's origin **after its centring at
  the load** (§18.2), not the GMT's pivot.

### 18.2 The centring of the wings and the `DEBRIS` (H)
- Just after finding each wing and each `DEBRIS`, `sub_590CB0` calls `sub_587D00` on the piece's block with the flag
  "centre" and a type (4 wing, 5 `DEBRIS`). `sub_442B20` computes:
  - m, the mean of the vertices of the **first mesh** of the instance's list (the GMT's own vertices, in the frame of its
    pivot; the sum is stored as a float at each step);
  - b, the centre of the box of the instance's meshes that have the **best mark** (`sub_5893A0`; marks of `sub_589310`: 0
    if the LODIn is not exactly 0, else 4, or 2 for a shadow object whose shadow is made, less 1 for a `CollTarget`; the
    same mark as the feelers' generation, §13.4);
  - c = 0.3 m + 0.7 b (0.65 m + 0.35 b for a track sign, type 2).
- The instance's position becomes its position + c (`sub_5D2D20`; c is not turned by the instance's orientation) and
  every vertex of every one of its meshes loses c (`sub_442A20`, then normals and spheres made again). When the GMT has no
  turn, the car is drawn as before; with a turn R, the drawn piece would move by c − R c (**M**; no installed piece has a
  turn).
- Then `sub_587D00` takes the instance's position and angles (the piece's block +4 to +0x18), "mounted" (+64 = 1) and
  "visible" (+65: without the instance's flag 0x40000). The tyres and the spindles go through `sub_587D00` without the
  flag "centre" (types 3 and 5): `sub_58B2B0` centres them (§18.3).
- Consequences:
  - the point of a piece in the damage: a position (0, 0, 0) of the damage file is the instance's position
    (`sub_5A1630` → `sub_5D2DB0`: for a moving instance, its own position, `sub_5C80A0`), so this centre;
  - the free object of the piece (`sub_443510` on the instance) has its origin at this centre: its contact points (the
    vertices of its largest mesh, `spec_circuits` §10.2), its grid radius and the point of the launch are taken around
    it. `sub_443510` recentres only the track's objects (types 0 to 2) because the cars' pieces were centred at the load.
- A piece whose GMT has its pivot at the model's origin (F1 2000, AE86, most of RallyWorld, the NSC's rear wing…) is
  therefore measured and launched from its own centre, not from the car's centre.

### 18.3 The tyres (H)
- For each wheel, `sub_58B2B0` centres the tyre **and its spindle** on b, the centre of the tyre's best-mark box, x moved
  by the wheel's value of the cockpit info's `WheelOffsets` (`sub_5641F0` reads the four values of one line, wheels 0 to
  3; only at the load of a race car, 0 otherwise): the position of both instances + (b_x + o, b_y, b_z), their vertices −
  the same.
- The point of a tyre in the damage stays the wheel point of the 40 Hz state (§17.2). The centring makes the origin of
  the wheel's object: the cylinder of its nine points (`spec_circuits` §10.2) is around that origin.

### 18.4 The other deformable instances (H)
`sub_58F0A0` (the damage file read again by the graphics) centres likewise (type 9, c = 0.3 m + 0.7 b) each
`DeformableInstance` that is neither `SLOT` nor a mounted and visible wing or `DEBRIS` (`EXHAUST`, `FENDERFL`, `WWELL`…).
Without a turn of the GMT, no visible effect.

### 18.5 Census of the installed cars (port, test word `parttest`, 23 November 2026)
- 2,589 VEH of the nine series, 686 models: every race car has detachable pieces, except six models without a wing or a
  `DEBRIS` (the F1 2000's safety car, five of RallyWorld), which have only their wheels.
- No installed piece has a turned GMT. Of the 2,176 wings and `DEBRIS` that can go alone (draw > 0), 2,069 had their
  pivot at the model's origin: the port measured them from the car's centre.
- Detail by series and piece by piece: `docs/PORTING.md`, "Detached parts: what can come off, and the pieces' centring
  (the game's rule)".
