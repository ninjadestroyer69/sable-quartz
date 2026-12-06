# Clean-room specification — Collisions of the player's car with the track, the scenery and the objects (rFactor 1.255)

12 November 2026. Note prepared for the next work item of the port: the player's car "sent into the sky" at the first corner of Brianza_JR, then fallen under the map.

**Sources.**
- `rFactor.exe` 1.255, private copy `p1_susp/rf.i64`. Queries `p1_susp/q.py`, raw outputs `p1_susp/c1.txt` to `c35.txt`. Read for the behaviour only.
- Player's files, read without modification: `Brianza_JR.SCN`, `NSC06_Centennial.hdv`, `NSC06_Damage.ini`, `Hammer.hdv`, `Vehicles/damage.ini`, `xfg.PLR`.
- Port: `game/physics.c`, `track.c`, `ai.c`, `build/simtest/sim.c`, read only. The port's line numbers are those of 12 November in the evening; `physics.c` is moving at the moment, the function names are authoritative.

**Notes cited, not redone here.**
- `spec_contact.md`: contact between cars, feelers, record, impulse, damage. This note complements it for the track and corrects it on one point (§22).
- `spec_integrateur.md` §3.2 and §5: place of the efforts in the step, buffer of the hits at 40 Hz.
- `spec_physique_inventaire.md` §4.19 and §4.20; `spec_aero_joueur.md` §2 (body points); `spec_tick.md` §4.8 (`CrashRecovery`); `spec_aides.md` §6 (`Spin Recovery`).

**Conventions.** Car frame: x to the left, y up, z towards the rear (nose towards −z). SI units. "Pass" = general pass at 40 Hz (every 9 steps of 1/360 s). The `sub_XXXXXX`, addresses and offsets are landmarks.

---

## 0. What to remember

1. **`byte_752F5C` = PLR option `Alternate Collision`**, starting value 0, bounds [0; 0]. The PLR's comment says "NOT AVAILABLE IN THIS VERSION". The value read is bounded to 0: the body–scenery contact with 13 spring points **never** exists. The walls always go through the pass at 40 Hz.
   **`byte_752D7C` = PLR option `Pitcrew Push`**, starting value 1, bounds [0; 1]: it is the push of the mechanics when the car has no more fuel in the pit lane. It is active by default.
2. **Track and scenery, a single mechanism, at 40 Hz.**
   - At each pass, 13 segments go from the CG of the car **at the previous pass** to the current end of each feeler. It is a swept test.
   - They are tested against **all** the triangles of the `CollTarget=True` meshes of the scene: walls, rails, but also the road, the kerbs, the grass and the traps, which are `CollTarget=True HATTarget=True` at Brianza.
   - The test is **one-way**: the start must be in front of the face, the end behind. The normal is that of the face, without flipping.
   - Response: **plastic** impulse (restitution 0) with the effective mass at the point, friction μ = 0.25 fixed, then **translation** of the car by the depth δ along the normal.
   - For the player, the impulse becomes a force 40·J applied during the 9 following steps.
   - There is **no wall spring**, no damper, no budget.
3. **What prevents the game from launching a car**: the response only cancels the approach velocity at the contact point, with the true effective mass; the rebound is bounded to μ·min(|v_n|; 8)·m_eff/m ≤ 2 m/s; several contacts share the strongest instead of adding up; the correction is a translation without velocity; a vertical wall has a horizontal normal and the corner and side feelers are at the height of the CG, so a wall hit gives neither vertical force nor roll torque.
4. **Damage**: one call per record and per pass, with the J of this record. Engine broken if (`Damage Multiplier`/100)·J > `Engine` and `Failure Rate` ≠ 0. With 50 % and `Engine` = 16,000: J > 32,000 N·s **on a single feeler**.
5. **Putting back on track**: `CrashRecovery` (PLR, 3 by default) applies **also to the player**. All the wheels without ground at two checks in a row (0.25 s), or two wheels or more without ground for more than 3 s: return to the last sound pose. Turned over and slow for 4 s: put back upright on the spot. No automatic return of the player to the garage was found.
6. **The port** does none of this for the track. It has a spring of 1.5·10⁷ N/m at each step, two-sided walls, a "feeler under the ground" rule that does not exist in the game, and a budget computed with the whole mass instead of the effective mass at the point. These are the most probable causes of the car launched into the air (§18.1).

---

## 1. The two flags (question 1)

### 1.1 Where they live
- The two bytes are in the global "player file" object (PLR), built at start-up at `unk_7525D8` (`sub_45C820`).
- Each option of the PLR is a small object: name, comment, value at +0x14, default at +0x15, lower bound at +0x16, upper bound at +0x17 (`sub_447020`).
- `byte_752F5C` = value of the option at `unk_7525D8` + 0x970. `byte_752D7C` = value of the option at `unk_7525D8` + 0x790.
- The registration of the two options is in a code area not analysed by IDA, around 0x454890 and 0x454AD0, found by looking for the address of the strings.
- These bytes are in the uninitialised part of `.data`. They are 0 at the loading of the exe, then the registration sets the default.
- The reading of a line of the PLR (`sub_448390`) stores the value then **bounds** it between the bytes +0x16 and +0x17.

### 1.2 Values
| Byte | PLR key | Comment of the PLR | Default | Bounds | Effective value |
|---|---|---|---|---|---|
| `byte_752F5C` | `Alternate Collision` | "Temporary variable as we develop new collision system. NOT AVAILABLE IN THIS VERSION" | 0 | [0; 0] | **always 0** |
| `byte_752D7C` | `Pitcrew Push` | "When out of fuel in pitlane, allows pitcrew to push car (use throttle and gear selection to direct)" | 1 | [0; 1] | 1 unless the PLR sets 0 |

### 1.3 Consequences
- `Alternate Collision` is read in four places; all follow the "0" branch:
  - `sub_57B8C0` (evaluation of the player's efforts): no body–scenery contact with 13 points;
  - `sub_5A7BD0` (pass at 40 Hz), twice: the query against the track **does happen**;
  - `sub_49EEB0` (loading): the collision structure proper to the 13-point contact is not built.
- For the record, the inactive branch: the 13 segments CG → feeler of the body against a global structure of the scenery, spring 150,000 N/m, damper 25,000 N·s/m, friction 0.5 on the tangential velocity brought back to 1 m/s at most. **Do not port it.**
- `Pitcrew Push` (`sub_57B810`): called only when the tank is empty. It acts if the car is in the pit lane (flag of the vehicle object, probable reading) and if the option is 1. Force (8 − |v|)·93.75 N, multiplied by a command (throttle, probably), of opposite sign in reverse, along the longitudinal axis of the body. At most 750 N at a standstill. Outside collisions; noted to correct `spec_integrateur` §3.2 point 6.

---

## 2. Triggering and rate (question 2, rate)

### 2.1 Where
- 360 Hz loop `sub_4625A0`. Every 9 steps, after the integration of the step that is a multiple of 9:
  1. advance of the free objects (`sub_4441B0`);
  2. collision pass of each car (`sub_5A7BD0`): safety car, then the cars of the field in the order of the slots, player included;
  3. pass of the free objects (`sub_441ED0`).
- For the player (controller type 0), the state at 40 Hz is a copy of the body of the full model, remade at each step (`sub_593310`): position and orientation, velocity, angular velocity, and for each wheel the ground triangle under the wheel (wheel+0x2D4).

### 2.2 Order in the pass of a local car (`sub_5A7BD0`, controller 0 or 1)
1. Reset of the outputs of the pass: jolt, "surface without grip touched" flag (+0x3429).
2. **Query of cars and objects** (`sub_446940`): radius max(|S − p| + 3.2; R_max) around the CG p. Segments shifted by 0.025·v of the target (§4.2).
3. **Track query** (`sub_446AE0`), if `sub_594070` allows it and if `Alternate Collision` is 0:
   - **player: always**;
   - AI: only if it has moved by more than 3 cm since its last test, and if it is near an edge of the track or has at least 3 wheels on a grip surface < 0.985. Off topic here.
4. Storing of the new starting point S ← p (`sub_5947F0`), **before** the responses.
5. Building of the records, one per feeler touched (`sub_59DD00`, §6).
6. Normalisation of the multiple contacts (§8).
7. For each record: impulse, damage, sounds and effects (§9, §11).
8. For each record: position correction (§10).
9. "Wall seen from behind" flag (§11.5).

### 2.3 Consequences for the player
- A contact with the track is **never** evaluated between two passes: 40 Hz, not 360.
- It is evaluated on the pose and the velocities of the body at the end of the step that is a multiple of 9.
- Between two passes, nothing prevents a feeler from passing behind a wall: the next pass will see it thanks to the swept segment, then put it back in front by translation.

---

## 3. Triangles tested (question 2, "which triangles")

### 3.1 Static list of the track (`sub_444640`)
- All the instances of the scene that are not moving (without the instance bit 0x100000) and whose **first mesh carries `COLLTARGET`** (`sub_5DD410`).
- The keyword `CollTarget=True` of the SCN sets the bit 0x100000 of the mesh (reader `sub_5DFD30`). `HATTarget=True` sets the bit 0x400000. The two are independent.
- Five particular instances (`dword_9D5930` to `dword_9D5940`) are removed from this list and handled as objects of type 7 (§12.4). From the order of the names in `sub_440C50` (`XPITIN`, `XPITOUT`, `XFINISH`, `XSECTOR1`, `XSECTOR2`), they are probably the timing triggers.
- The moving instances named `CONE`, `POST`, `SIGN`, `WHEEL`, `WING`, `PART` become free objects (§12).

### 3.2 In an instance (`sub_5DD440`, `sub_5DCE50`)
- Only the meshes that carry `COLLTARGET` are tested.
- **All their triangles**, whatever the slope: the top of the road, the sides of the kerbs, the banks, the walls, the rails.
- There is **no** "ground" / "wall" **sorting**. A road (`HATTarget=True CollTarget=True`) is also a collision surface for the feelers.
- At Brianza_JR, 102 meshes are `CollTarget=True`:
  - walls, rails and tyres: `Armcos_02`, `Collision_0x`, `ovalFence0x`, `TreewallTemp01`;
  - road and edges: `trackMAIN_xx`, `trackEDGE_xx`, `trackBORDER_xx`, `BumpSet_03`, `OvalSandtrap`, etc. (CollTarget and HATTarget).

### 3.3 Grid
- 8 × 8 grid over the XZ footprint of the scene (`sub_446060`). The query walks the cells covered by the circle of radius r around the CG. The objects outside the grid are in the edge cells.
- An instance is tested only once per query (query buffer).
- Prefilters: sphere of the instance against r; in the instance, sphere of the set of segments against the sphere of each triangle.
- Radius of the track query: r = max(|S − p|; R_max), with R_max = max_k ‖f_k‖.

---

## 4. Segments (question 2, "which feelers")

### 4.1 Feelers
- The 13 feelers of the HDV, in the order of `spec_contact` §2.2. The reading of the HDV (`sub_5AB930`) stores them as they are,
  without adding anything to them (likewise for `GraphicalOffset`, three numbers). The preparation of the vehicle (`sub_5A1630`)
  converts them into coordinates relative to the CG:
  **f_k = HDV value + d**, with **d = (GO.x − CG.x; −CG.y; GO.z − CG.z)**, the origin of the 3D model seen from the CG
  (`spec_placement` §3.2):
  - GO is `GraphicalOffset`;
  - CG.x and CG.z come from the wheels of the model and from the distribution of the setup (`CGRight`, `CGRear`), without the fuel;
  - CG.y is the height of the CG in the frame of the model, where the reference plane is at −GO.y; it counts the fuel.
  The value of the HDV is therefore a point of the frame of the 3D model. The points of the model from which the game generates the
  absent feelers get the same d (`spec_contact` §13.4).
- **When**: at each preparation of the vehicle (`sub_480D90` → `sub_5A71A0` → `sub_5A1630`, the only path), that is
  at the loading and at each setup applied, with the setup and the fuel of the moment.
- **For whom**: the same preparation and the same storage of the 13 feelers (+0x336C) for all the cars, player and
  AI, without distinction. The pass (`sub_594660`, `sub_59DD00`) and the filter of the AI pass (`sub_594070`) read this
  storage. Only exception: a vehicle type designated by a global variable takes d from kept values,
  minus a global offset (`spec_placement` §6, not followed).
- **Correction (14 November 2026)**: this paragraph said "HDV value + (origin of the reference frame − CG)", and
  the port had read it as the middle of the wheels on the reference plane. It was wrong. The difference was (x̄ of the wheels −
  GO.x; −GO.y; z̄ of the wheels − GO.z), x̄ and z̄ the middle of the wheels in the model: 7.2 cm in z and 1 cm in height
  for the Hammer, 0.42 m in z for the FBMW07. The port applies d since 14 November 2026.
- `FeelersAtCGHeight` (default **1**): the feelers 0 to 7 (corners and sides) have their height brought to that of the CG (y = 0 relative to the CG).
- A value (0, 0, 0) or absent is generated (`spec_contact` §3.1). NSC and Hammer give the 13 feelers, with `FeelersAtCGHeight=1` and `FeelerFlags=0`.
  Complete rule and porting (14 November 2026): `spec_contact` §13.4.
- `FeelerOffset` is not read.

### 4.2 Start and end (`sub_594660`)
- **Start S** = position of the CG stored at the previous pass (§2.2 step 4), plus 0.025·v_target for a car or a sign, plus nothing for the track.
  - Towards the track: S = CG of the previous pass.
  - The local starting point (+0x3408) is (0, 0, 0): it is indeed the CG.
- **End** F_k = p + R·f_k, with the current pose.
- After a placing (`sub_59C540`: grid, garage, reset of `CrashRecovery`), S is reset to the current CG. A placing therefore leaves no ghost segment.
- Effect: the segment covers the path travelled by the car during the last pass. At 50 m/s, S is 1.25 m behind. A feeler that crossed a wall between two passes is seen, as long as S stayed in front of the face.

---

## 5. Segment–triangle test (question 2, normal and depth)

For each triangle (face normal n_t, that of the GMT file; d = n_t · vertex) and each active segment k:
- there is a cut if **n_t·S > d** (start in front) **and n_t·F_k < d** (end behind);
- t = (d − n_t·S)/(n_t·F_k − n_t·S), taken equal to 0 if the denominator is < 10⁻⁹ in absolute value;
- H = S + t·(F_k − S) must be in the triangle;
- H, n_t, the instance, the mesh, the triangle and the distance |F_k − H| are kept.

Rules:
- **One way.** A segment that starts from behind a face does not touch it. A feeler that crossed a wall "from the back" is not pushed back. The normal is **never flipped**.
- **One impact per feeler and per pass.** If several triangles are cut, the **last cut tested** overwrites the others. The order depends on the walk of the grid and of the meshes; there is no sort by distance.
- The car query comes before the track query and writes into the same 13 cells: if a feeler touches a car and the track in the same pass, it is the **track** that stays.
- The impacts are read then cleared feeler by feeler (`sub_5DD3A0`) during the building of the records.

---

## 6. Contact record with the track (`sub_59DD00`, type 9)

For each feeler k that has an impact, except 10 and 11 when they are placed on the fallen rear wing:
- F = world end of the feeler; H = impact point; n = n_t (face normal);
- **δ = (H − F)·n**, depth of the end behind the face, ≥ 0;
- **C = (H + F)/2**, point of application;
- **material** = TDF terrain of the object touched (`sub_5D8130`), noted M. It serves the effects (§11), **not** the friction;
- **type**:
  - 6 if the instance touched is a car;
  - 2 if it is a `SIGN` sign;
  - otherwise **9** (track and scenery).

For type 9: no blend with the direction between the centres, no mass on the other side, μ = 0.25.

---

## 7. Impulse (question 2, impulse)

With r = C − p, in car axes, and the quantities of the state at 40 Hz:
1. **Velocity of the point** u = v + ω × r.
   If C is closer than one wheel radius to the centre of a present wheel i, the surface velocity of this wheel, Ω_i x̂ × (r − c_i), is added, without its component along n. A tyre that turns against a wall therefore pushes the car along the wall.
2. **Inverse effective mass** K = m⁻¹ + n·((I⁻¹ (r × n)) × r), with I diagonal in car axes. For a wall, K is that of the car alone.
3. **Normal**: v_n = u·n.
   - If v_n < 0: j_n = −v_n / K.
   - Otherwise j_n = 0 and nothing is pushed. The position correction applies all the same.
4. **Friction**:
   - w = u, **whole** velocity of the point, normal component included; s = |w|;
   - c = min(1; min(s; 8)/|v_n|) if v_n < 0, else 0;
   - if c < s, w is brought back to the norm c;
   - **P = j_n·n − μ·j_n·w**, with **μ = 0.25** fixed for the track. `COLLFRICT` does not intervene here.
5. J = |P| (stored in the record) and e = P/J (0 if J = 0).

Consequences:
- |w| ≤ 1 after the bound: the friction never exceeds 0.25·j_n.
- As w contains the normal component, the friction adds 0.25·c·|v_n|·(j_n/|v_n|) along n. Head-on hit: rebound of μ·min(|v_n|; 8)·m_eff/m, at most 2 m/s. It is the only "rebound" of the model.
- In the plane of the wall, the friction takes 0.25·j_n·(c/s)·v_t.

---

## 8. Several contacts in the pass

As soon as there are at least two records, all types mixed (cars, track, objects):
- J_i ← J_i · (max_j J_j / Σ_j J_j);
- δ_i ← δ_i · (max_j δ_j / Σ_j δ_j).

Each normalisation happens only if its sum is > 0. The impulses are **all** computed on the state before the pass, normalised, then applied in the order of the feelers (0 to 12). The sum of the impulses applied is the strongest impulse, and the sum of the translations the largest depth.

---

## 9. Application and damage (`sub_5A7780`)

For each record, in order:
1. **State at 40 Hz**: Δv = m⁻¹·J·e; Δω = I⁻¹ (r × J·e) in car axes. For the player, this state is rewritten at the next step by the copy of the full model: the useful effect is point 2.
2. **Player**: force **F = 40·J·e** at the point C, and torque (C − CG of the body) × F, added to the buffer of the external efforts of the body (`sub_572390`).
   - The buffer is added at each evaluation of the efforts.
   - It is emptied at the next pass.
   - The impulse is therefore spread over 9 steps, that is 25 ms (`spec_integrateur` §5).
   - The same call passes the force on to the force feedback (`sub_568B40`, not followed).
3. **"Last impact"** (telemetry): replaced if J exceeds the kept value or if more than 0.25 s has passed.
4. **Damage** (`sub_5A5250`) with P_local = r in car axes and J of the record. Detail in §13.

---

## 10. Position correction (question 2)

After all the impulses of the car, for each record (`sub_594850`):
- **Track (type 9)**: the car is **translated by δ·n** whole, δ possibly normalised. No mass sharing.
  - The mass sharing concerns only the cars and the free objects (`spec_contact` §9).
  - A type 10 (origin not found) is handled like the track.
- **Player**: it is the full model that is translated (`sub_56B050` → `sub_636250`). All the bodies move together, the orientation and the velocities stay the same.
- The correction creates **no velocity**.
- Between two passes, the player can sink again by about |v_n|·Δt/2 while the force 40·J acts. The next pass then finds j_n ≈ 0 and only translates.

---

## 11. Side effects of the track contact (for the record, not physical unless stated)

### 11.1 Fields of the TDF material used (`sub_49A1E0`, defaults `sub_499F90`)
- `DRY` (+8);
- `COLLFRICT` (+44): only for the body–ground contact (§15);
- `SPARKS` (+48), `SCRAPING` (+49), `WALLSKIDS` (+50): bytes, 0 by default;
- impact sound (+60): 40 by default, 40 for `SOLIDWALL` and `GUARDRAIL`, 45 for `TIREWALL`, `DIRT`, `GRASS` and `GRAVEL`, 51 with `INSIDECOLL` or `OUTSIDECOLL`.

### 11.2 Sound
- Volume a = (J − 1000)/4000, bounded to 1, played if a > 0.01.
- For the indices 40 and 45: + bound[0, 3](rounding(3a)), + 1 one time out of two.

### 11.3 Sparks and jolt
- **Sparks** if `SPARKS` and |w|² > 12.25, as for the cars.
- **Jolt** (force feedback, camera) if `SCRAPING`: x = s/128 + j_n/2048 − 0.1, bounded to 1 (`spec_contact` §10.2).

### 11.4 Marks on the wall
- Only if the feeler is a corner (0 to 3), if J > `WallSkidThresh` of the damage file (raw J, without a multiplier; NSC and `damage.ini`: 3,000 N·s) and if the material has `WALLSKIDS`.
- Intensity min(1; (J − T)/max(1; 2T)).

### 11.5 Flags
- **Surface without grip** (+0x3429): raised if the material touched has `DRY` = 0. Reset to 0 at each pass. Readers not followed.
- **Wall seen from behind** (+0x3C74): raised if the normal of a track contact makes more than 135° with the direction from the CG to the nearest AIW path point (n·u < −0.707). Reset to 0 at the loading. **No reader found.**

---

## 12. Objects: cones, posts, wheels, wings, pieces, signs (question 3)

All are found by the "cars and objects" query of the car (§2.2 step 2), which chooses the test according to the type of the object (`sub_441A70`).

### 12.1 Detached cones, posts, wheels, wings and pieces (types 0, 1, 3, 4, 5): `sub_59AC10`
- The test does **not** use the segments. The vertices of the object's mesh, put in the frame of the car, are compared with the **box of the car** (bounding box of the feelers, widened by the radius of the object).
- The vertex **closest to the CG** is kept, among those that are in the box.
- Push: a radial vector from the CG, of length R_grid − distance (R_grid = R_max + 0.1 m), plus the exit through the nearest x or z face.
- **Depth δ = 10 %** of the norm of this push. The normal is the normalised push (fallback (0, 1, 0)).
- Point = vertex pushed back; record of "object" type, feeler −1.
- Impulse: same formula as in §7, with the effective mass on both sides (`sub_624750` for the object), **μ = 0.2**. The relative velocity is normalised to 1 if its norm exceeds 1. The surface velocity of the wheels is not counted.
- The correction is shared according to the masses. The object moves by `sub_557810`.
- These records enter the same normalisation and the same damage.
- **"Sharp" puncture** (`TireCutSharp`) for the types 4 and 5 (wings and pieces).

### 12.2 `SIGN` signs (type 2)
- Segments shifted by 0.025·v of the sign, against its mesh, like a car.
- Record of type 2: n = n_t, effective mass of the sign counted, μ = 0.25.

### 12.3 Cars (type 6)
- `spec_contact`.

### 12.4 Particular instances (type 7)
- Segments without a shift against their mesh. An impact there would give a contact of type 9.
- If they are the `X…` triggers (§3.1), this path must not produce a hit. The port keeps them apart (`g_trig`): to keep as it is. (Answered on 23 November 2026, §26: a cut sends the instance's response; the port tests the triggers with the collision pass's segments.)

---

## 13. Damage and engine failure on a wall hit (question 4)

Same function as for the cars (`sub_5A5250`, `spec_contact` §11), called **once per record and per pass**. Nothing proper to the walls, except two points:
- the puncture on a wall is always "dull" (`TireCutDull`);
- the marks of §11.4.

### 13.1 Formulas
- J_d = (M/100)·J. M = `Damage Multiplier` of the current session (PLR `QUICK` = 50 by default; "100 should approximate real life").
- **Exemptions**: player with `Invulnerability`; player with the state flag and the binary aid of `spec_contact` §11.1; AI during the phases 1 and 3.
- **Radius** R = min(`RadiusMax`; `RadiusAdd` + `RadiusMult`·J_d).
- **Engine**: if J_d > `Engine`, `sub_59F9D0` breaks the engine. It is effective only if `Failure Rate` ≠ 0 (`spec_contact` §11.2).
  - With M = 50 and `Engine` = 16,000 (NSC and `damage.ini`): **J > 32,000 N·s on a single record**.
  - There is **no accumulation**: two hits of 20,000 N·s break nothing.
- **Aero and bodywork**: if J > `AeroMin` (raw J; 1,750), a = min(1; `AeroDiv`·J_d). Zone according to the z of P: < −1 front, ≥ 1 rear, else middle.
- **Wings, pieces, wheels**: as `spec_contact` §11.2.
  - Wheel: x = (1 − d²/R²)·J_d.
  - Buckled if x > `WheelBend`, without tearing off (player only, ≤ 5°).
  - Torn off if x > `WheelDetach` and draw < `WheelRandom`. A driven wheel torn off breaks the transmission through `sub_59F9D0`, under the same `Failure Rate` condition.
  - Punctured if x > `TireCutDull`[0] and draw < `TireCutDull`[1] (player, once per wheel).

### 13.2 Beyond the thresholds
- Engine broken: engine life at 0. The engine stops and does not restart. The car coasts and stays in the race.
- The return to the garage is made only by the player (Esc). No automatic rule found (§14).

---

## 14. Putting back on track, car turned over, stuck or under the map (question 5)

### 14.1 `CrashRecovery` (`sub_5A6E50`)
- Complete rule in `spec_tick` §4.8. Evaluated every 0.125 s for each car whose controller is 0 (**player**) or 1 (AI).
- PLR key `QUICK CrashRecovery` / `MULTI CrashRecovery`, copy of the current session (`byte_7563B0`, value of the option at `unk_7525D8` + 0x3DC4). Default and PLR of the player: **3**.
- **Bit 2, turned over**: if the vertical component of the up axis u_y < 0.5 and |v| < 5 m/s for more than 4 s:
  - velocities and rotation of the wheels set to 0 (`sub_596240`; for the player, stop of the full model and of the transmission);
  - heading kept, pitch and roll at 0;
  - car set back at its position (`sub_59C540`, without an explicit snap to the ground: last argument 0).
- **Bit 1, off the track**:
  - S = number of present wheels **without a ground triangle** under them. For the player, it is the copy of wheel+0x2D4 made by `sub_593310`; it is null when the search for the ground finds nothing.
  - Sound pose recorded every metre if S = 0, at least 3 wheels, u_y > 0.7071, |v| > 1 m/s and counter at zero.
  - Return to this pose, car stopped, if (S = R and counter > 0) or counter > 24.
  - Counter: 0 if S ≤ 1, else +1.
- **Under the map**: no wheel finds a ground (the search starts from a little above the wheel and does not look higher). At the second check, that is 0.125 to 0.25 s later, the car comes back to its last sound pose.
- **Launched into the air above the track**: the search for the ground has no limit downwards. The wheels still see a triangle and the rule does not trigger.
- **Complement of 15 November 2026** (`spec_replacements.md` §2): the field + 0x2D4 is the triangle of the **first probe** of the tyre (corner of the 3p cell that contains the low point of the lens), set **before** the penetration test; a tyre that does not touch keeps this triangle. The reset takes back the position **and the three angles** of the kept pose, **without a snap to the ground** (`sub_59C540`, last argument 0); the car is stopped (full model, wheels, shafts) and the gearbox is put in neutral (`sub_56C330(0, 4)`). The putting back on the wheels (bit 2) turns the car about the reference point R.

### 14.2 Others
- `Spin Recovery` (`spec_aides` §6) is not a replacement: yaw torque at a standstill off the track.
- **No automatic return to the garage** of the player was found in the physics nor in the pass at 40 Hz. Engine broken, wheel torn off or car still: the player stays on the track until he leaves.
- **Correction of 15 November 2026** (`spec_replacements.md` §3): `sub_5A0DA0`, called at the end of `sub_5A6E50`, applies `Vehicle Removal` (PLR, 30 s) to the player too, when `No AI Control` is 0 and his engine is stopped or a wheel is missing: still for 30 s near the track, he is put out of use and, in a race, placed in his garage. With the PLR supplied (`No AI Control="1"`), never.

---

## 15. Body–ground contact already ported (question 6)

- The game: `spec_aero_joueur` §2.6 and inventory §4.19.
  - 12 body points; height by the search for the ground; relief of the material.
  - F_n = |k|·(−h) − |c|·(v·n), kept if it is > 0.
  - Friction |μ|·`COLLFRICT`·v_t, with v_t brought back to 1 m/s at most.
  - `UndertrayParams` default (385,000; 17,500; 2.0).
  - Evaluated at **each evaluation of the efforts** (720 per second).
- **Consistency with the pass at 40 Hz**:
  - the two mechanisms coexist without getting in each other's way;
  - the body points carry the car on the road;
  - the bottom feeler (NSC: 0.12 m above the reference plane, that is about 0.15 m under the CG) stays above the ground in normal driving. It cuts the road only in case of turning over or falling;
  - the corner and side feelers are at the height of the CG;
  - in normal driving, no feeler cuts the road: the pass at 40 Hz sees only the walls and the sides.
- **Port**: `body_ground` (line 6210) follows the game (12 points, defaults, relief, `COLLFRICT`), the search for the ground aside.
  - The game takes the surface vertically closest to an origin at P_y + 0.15, refusing more than 0.35 m above.
  - The port takes the highest under P_y + 0.5.
  - Both stop 0.5 m above the point. The choice differs only when two surfaces overlap.
  - No difference that could launch the car.
- `undertray_contact` (line 5944) is now used only by the AI.

---

## 16. What prevents the game from launching a car (question 2, "limits")

1. **No wall spring.** The response is a plastic impulse: it cancels the approach velocity **of the point**, computed with the **effective mass at the point** (K includes the rotation). It cannot reverse this velocity, except the small friction term (≤ 2 m/s).
2. **No stiffness term**: a deep penetration produces no force. It is cleared by translation, without velocity.
3. **Sharing of the multiple contacts**: several feelers in the same wall give together the impulse of the strongest.
4. **One way, without flipping the normal**: a feeler behind a face, or a face seen from behind, pushes nothing.
5. **Normal = face**: a vertical wall pushes horizontally.
6. **Corner and side feelers at the height of the CG** (`FeelersAtCGHeight` = 1): r_y = 0, so no roll or pitch torque from a vertical wall. ISI's comment on `FeelerFlags` also speaks of "reduce wall-jumping" (bit 2); this bit touches only the generated feelers (−0.015 m).
7. **Rate of 40 Hz and force spread over 25 ms** for the player: no numerical stiffness.
8. **The only "spring" forces** are the body points (385,000 N/m, damped) and the tyres.
9. Safety net: `CrashRecovery` (§14).

---

## 17. The port today

### 17.1 Track data (`track.c`)
- `tri_append` (line 570) stores each triangle:
  - HAT mesh and |n_y| ≥ 0.5 (`GROUND_MIN_NY`) → **ground** grid;
  - otherwise, if the mesh is `CollTarget` → **wall** grid (rails, walls, but also the steep faces of the HAT meshes: sides of kerbs, banks);
  - triggers apart.
- The top of the road is not in the walls.
- `seg_tri` (line 1983) **flips the normal** against the direction of the segment: two-sided walls.
- `grid_segment` (line 2022) keeps the cut **closest** to the start.

### 17.2 Feelers (`load_feelers`, line 2784)
- 13 keys, an absent feeler is skipped (no generation). `FeelerOffset` is **added**. `FeelersAtCGHeight` is **0 by default** (game: 1).
- **14 November 2026**: absent or null feelers generated from the race model, `FeelerOffset` removed, default of
  `FeelersAtCGHeight` at 1, for the pass and for the box of the car (`spec_contact` §13.4).
- The HDV values are taken **as they are in the port's car frame**. This frame does not have its origin at the reference plane: the plane y is at `ground + ride` (`physics.c` lines 1999-2005 and 2536-2560).
- The game's offset "origin of the reference frame − CG" (§4.1) is therefore not applied. The feelers not brought back to the CG (roof and bottom) are shifted in height, and perhaps in z. **To check first**: print f_12 (bottom) and f_8 (roof) in the port's frame and compare them with p_ref + HDV value.

### 17.3 `body_contacts` (line 5988)
- Called at **each step of 1/360 s**: player in `step` (line 7259, `sep_cap` = 0), AI in `step_ai` (line 8662, `sep_cap` = 1).
- For each feeler, segment from the **current** CG to the end:
  1. `track_collide` against the wall grid: pen = −(1 − t)·(F − CG)·n;
  2. otherwise, **feeler under the ground**: `track_surface(F.x, F.z, CG.y)` looks for the highest surface under the CG, and if F.y < y_ground, pen = (y_ground − F.y)·n_y. **This rule does not exist in the game.**
  3. car contacts: `rival_hit` (`spec_contact`).
- Wall and ground: spring force F_n = 1.5·10⁷·pen − c·v_n, with c = 2·√(1.5·10⁷·m) (`BODY_COLL_SPRING`, `BODY_COLL_DAMPING`, lines 58-59). m is the **whole** mass.
- **Player budget**: if v_n < 0, F_n ≤ −v_n·m/h − F_already·n, with m the whole mass. If v_n ≥ 0, no cap.
- AI budget: effective mass at the point, and exit velocity capped by `sep_cap`.
- Friction μ = `COLLFRICT` of the terrain, or 0.4, with a ramp v_t/(|v_t| + 0.5).
- Damage: `d->j += F_n·h`, point and direction averaged.
- `end_of_call` (lines 8047-8053) triggers **a single** `apply_impact` (line 7321) when the contact has ceased for 0.05 s, or every 0.3 s.
- No position correction, no surface velocity of the wheels, no sounds nor effects per material, no `WallSkidThresh`.

### 17.4 Elsewhere
- `crash_recovery` (`ai.c` line 5282) ports `CrashRecovery` for the **AIs only**; nothing for the player.
- `GROUND_REACH` = 0.3 m (`physics.c` line 45): each tyre looks for the ground up to 0.3 m above the hub. The game starts from 0.1 m above the centre (`spec_pneu_joueur` §6, "Height of each point"; Corrected on 22 November 2026: this cited a line number as "§547"). Outside collisions, but it is another path through which a top of a kerb or of an edge can give a big vertical force.

---

## 18. Differences

### 18.1 Differences that can launch the car into the air (by decreasing probability)

| # | Port | Game | Effect |
|---|---|---|---|
| 1 | "Feeler under the ground" rule: the highest surface under the CG, depth (y_ground − F.y)·n_y, spring 1.5·10⁷ N/m | Does not exist. The road is touched only by the one-way swept segment, with a plastic response | A feeler under the top of a kerb, an edge or a bank (above all the bottom feeler, badly placed in height, §17.2) takes 10⁵ to 10⁶ N upwards. When v_n ≥ 0, nothing caps the force |
| 2 | Player budget −v_n·**m**/h with the whole mass | Impulse −v_n/K with the **effective mass** at the point | At the front-left corner of an NSC (1,635 kg), m_eff ≈ 550 kg against a wall and ≈ 270 kg for a vertical push. The budget lets the point leave at 2 to 5 times its arrival velocity. Jump, then roll-over |
| 3 | Damping 2√(k·m) with the whole mass, explicit, at a point of small effective mass | None | Vertical push at the corner: c·h/m_eff ≈ 3.2 > 2, so the explicit damper is unstable and injects energy. Against a wall at the corner: ≈ 1.6 |
| 4 | Two-sided walls: normal flipped towards the CG | One way, face normal | A steep side (\|n_y\| < 0.5, so up to 30° from the vertical) under or beside the car can push with an **upward** component of up to 0.5. A feeler that went behind a wall is pushed through |
| 5 | Steep faces of the HAT meshes stored as walls, top of the road never touched by the feelers | All the `CollTarget` triangles, without a slope sort | The sides of kerbs become two-sided walls (point 4) |
| 6 | Start of the segments at the current CG, test at each step | CG of the previous pass, test at 40 Hz | Less serious, but the contact is not the same |
| 7 | `FeelersAtCGHeight` 0 by default | 1 | Without the key: roll torque from the walls. No effect for the NSC and the Hammer, which have the key. Corrected (14 November 2026) |
| 8 | Tyre: ground looked for up to 0.3 m above the hub | 0.1 m above the centre | Outside collisions; to check also on the kerb of corner 1 |

**Hypothesis for Brianza_JR, corner 1**: the first corner has edges (`BumpSet_03`, `trackEDGE`, `trackBORDER`, all `CollTarget=True HATTarget=True`). Their steep sides are two-sided walls in the port, and their tops enter the "feeler under the ground" rule. The bottom feeler of the NSC (0.12 m from the reference plane, taken as it is in the port's frame) can pass under a top of a kerb. The points 1 to 4 then combine.
The harness `sim.exe wall` (flat wall, flat ground, without an edge) sees **none** of these cases: it gives 0.102 m.
**Advised diagnosis** before the porting: log, at the first step where the vertical velocity exceeds 3 m/s, the feeler, the branch (wall, ground), pen, n and F_n.

### 18.2 Other differences

| Port | Game |
|---|---|
| Wall spring at 360 Hz | Plastic impulse at 40 Hz; player: force 40·J during 9 steps |
| Friction `COLLFRICT` or 0.4, ramp under 0.5 m/s | μ = 0.25 fixed, whole velocity bounded (§7) |
| No surface velocity of the wheels | Added if C is within the radius of a wheel |
| No position correction | Translation by δ·n whole, normalised |
| Several feelers: forces that add up (under a common budget) | Max/sum normalisation of J and δ |
| Damage: accumulation of F_n·h until 0.05 s without contact or 0.3 s, then one impact | One call per record and per pass, J of the record |
| Engine failure by the accumulation (harness: 43.8 kN·s "side-on") | Threshold on a single record |
| Nothing is done for the player turned over, stuck or under the map | `CrashRecovery` for the player too |
| Wall sounds distinguished only wall / tyre wall (`race.c`) | Sound of the material, sparks `SPARKS`, jolt `SCRAPING`, marks `WALLSKIDS` beyond `WallSkidThresh` |
| `FeelerOffset` added; absent feeler skipped | Key that does not exist; feeler generated (ported on 14 November 2026, `spec_contact` §13.4) |

---

## 19. Changes to make, in order

1. **Diagnosis** (§18.1) on corner 1 of Brianza_JR, to confirm the faulty branch before changing everything.
2. **Feelers** (`load_feelers`):
   - frame: f_port = HDV value + d (origin of the 3D model seen from the CG, §4.1, corrected on 14 November 2026), then height of the CG for 0 to 7 if `FeelersAtCGHeight`;
   - default of `FeelersAtCGHeight` at 1;
   - remove `FeelerOffset`;
   - generate the null or absent feelers (`spec_contact` §3.1);
   - keep R_max.
3. **Collision triangles** (`track.c`):
   - a grid that holds **all** the triangles of the `CollTarget=True` meshes (road included, whatever the slope), with the **face normal of the file**, without flipping, and the TDF terrain of each triangle;
   - triggers excluded (already apart);
   - new one-way segment query: cut if n·S > d and n·F < d;
   - keep one cut per segment. The game keeps the last tested; the closest to S is an acceptable deterministic substitute, to be noted as an approximation.
   - The HAT ground grid of the tyres and of the body points does not change.
4. **Scheduler**: a contact pass for the player every 9 steps of 1/360 s, after the step. The port makes 6 steps per call of 1/60 s: count the steps over the whole session, not per call.
   - Store S ← CG at each pass, **after** the queries.
   - Reset S to the current CG at each `phys_place*`.
5. **Records** (§6, §7): δ, C, n = face, u with the surface velocity of the wheels, K with m (fuel included) and the diagonal of the inertia, plastic j_n, friction μ = 0.25 on the whole velocity bounded.
6. **Normalisation** (§8) over the set of the contacts of the pass: track, cars (when the car pass is ported) and objects.
7. **Player application** (§9):
   - F = 40·J·e at the point C and its torque, added at each step during the 9 following steps;
   - the buffer is reset to zero at the next pass, before the new hits;
   - then the translation by δ·n (§10), on the pose of the body, without touching the velocities.
8. **Damage**: call `apply_impact` **per record**, with the normalised J and the local point of C. Remove the accumulation `d->j` / `end_of_call` for the contacts. Keep `TireCutDull` for the track.
9. **Remove** for the player: the spring branch of `body_contacts` (`BODY_COLL_SPRING`, `BODY_COLL_DAMPING`, budgets), the "feeler under the ground" rule, the two-sided walls.
10. **`CrashRecovery` for the player**: connect the rule of `ai.c` (`crash_recovery`) to the player's car.
    - S = wheels without a ground triangle (the port: `track_surface` failed under the hub).
    - Sound pose, 25 checks, 4 s turned over.
    - Stop of the car then `phys_place`.
11. **Effects**: sound of the material (indices 40, 45, 51 and volume), sparks, jolt, wall marks beyond `WallSkidThresh` (read the key), "last impact" with a window of 0.25 s.
12. **AI** (later): same pass at 40 Hz, with the filter of `sub_594070` (AI near an edge); today `step_ai` keeps its spring with a budget at the effective mass, which does not launch the AIs.

---

## 20. The test `sim.exe wall` with the game's rules

The test: Hammer, about 1,630 kg with 40 L. Full throttle in 1st, flat vertical wall of 1.2 m placed 15 m ahead at t = 20 s. The harness reports a wall reached at 149.1 km/h, a heading that goes from 0.50 to about 0.14 (in x) during the approach, then two impacts (22,375 and 43,817 N·s), the engine failure, and 0.102 m.

### 20.1 What must change in the harness
- The wall of the `track_collide` stub must become **one-way**: fixed normal turned towards the side of arrival, cut only if the start is in front.
- It must be tested by the pass at 40 Hz.
- The start of the segment is the CG of the previous pass.

### 20.2 Expected behaviour
Estimate by a simplified simulation of the rules of §2 to §10: impulses applied at once, without tyres nor gravity, CG of the files, feelers at the height of the CG (local script, outside the repository). Each line covers three phases: the first feeler seen at 10 %, 50 % and 90 % of the travel of a pass.

| Incidence at the contact | 1st record (front corner on the wall's side) | Following | Max J of a record | Max J_d (M = 50) | Speed after |
|---|---|---|---|---|---|
| 8 to 10° | 2.6 to 3.8 kN·s | rear corner 2.1 to 2.7 and side 4.3 to 5.4 three passes later, then < 0.5 | 3.8 to 5.4 kN·s | ≤ 2.7 kN·s | ≈ 141 km/h |
| 20° | 8.0 to 9.4 | rear corner 5.0 to 7.9, side 6.7 to 9.3 | ≤ 9.4 | ≤ 4.7 | ≈ 132 km/h |
| 30° | 14.9 to 17.7 | rear corner 11.3 to 13.2, then 3 to 5 | ≤ 17.7 | ≤ 8.9 | ≈ 121 to 124 km/h |

- **`engine dead` must be 0** in all the variants: it would need J > 32 kN·s on a single feeler. The threshold of 32 kN·s stays the right one, but it applies to each record, not to the accumulation. The "engine failure at 32 kN·s" of the current reference comes from the port's accumulation.
- **"Impacts"**: one per record with J > 0. Count 2 to 9 records, of which 2 to 4 above `AeroMin` (1,750 N·s), according to the incidence and the phase.
- **"highest origin after the hit"**: the normal of the wall is horizontal and the feelers are at the height of the CG. The hit gives neither vertical force nor roll: the height must stay that of before the hit, suspension movements aside (~0.06 to 0.10 m). Any clear rise is a defect.
- The car hardly rebounds: v_n after the hit ≈ 0, at most +2 m/s. It slides along the wall losing 4 to 19 % of its speed according to the incidence.
- `final x` and the final heading change: new reference to take with the user.

---

## 21. Check values (NSC and Hammer, 150 km/h)

### 21.1 Hypotheses
- **Mass**:
  - NSC06 Centennial: `Mass` = 1,573.86 kg + 0.74 × 83.3 L (`FuelSetting` 43) = **1,635.5 kg**;
  - Hammer: 1,600 + 0.74 × 40 L = **1,629.6 kg**.
  - Inertia of the HDV (pitch, yaw, roll): NSC (2,507.7; 3,000; 474.6), Hammer (1,975; 2,196; 375).
- **CG** in the reference frame:
  - x = (track/2)·(1 − 2·`CGRight`): NSC +0.077 m, Hammer 0;
  - z = wheelbase·(`CGRear` − 0.5): NSC −0.028 m (2.794 m, 0.49), Hammer −0.116 m (2.898 m, 0.46).
- **Feelers** of corner and side at the height of the CG. Infinite vertical wall, ground ignored, ω = 0 before the hit.
- **Damage**: M = 50 (PLR of the player), `Failure Rate` 2. `Engine` 16,000, `AeroMin` 1,750, `AeroDiv` 1.25·10⁻⁵, `RadiusAdd` 0.6, `RadiusMult` 0.00014, `RadiusMax` 1.6, `WheelBend` 7,500, `WheelDetach` 18,000 (NSC) or 23,000 (Hammer), `TireCutDull` (6,000; 0.25).
- The values depend on the depth of the feeler at the pass where it is seen. The table gives the bounds over this phase.

### 21.2 Head-on hit (perpendicular to the wall)
A pass covers 1.04 m.

**NSC**
- The front feeler is 0.22 m ahead of the corners.
  - Seen at less than 0.22 m of depth (about 21 % of the cases): **a single record**.
  - Otherwise three records.
- *Front only*:
  - m_eff = 1,630 kg; j_n = 67,930 N·s; friction + 4.8 % → **J = 71,190 N·s**;
  - J_d = 35,600 > 16,000 → **engine broken**;
  - a = 0.445 at the front; R = 1.6 m;
  - front wheels: x ≈ 15,200 → buckled by about 3.7°, puncture possible (25 %).
- *Three feelers* (front, front-left, front-right):
  - raw 71,190 / 54,550 / 49,310 N·s (m_eff 1,630 / 1,249 / 1,129 kg);
  - normalised **28,000 to 29,000 / 22,200 to 22,500 / 20,100 to 20,700 N·s**;
  - max J_d ≈ 14,500 < 16,000 → **engine intact**;
  - aero 0.18 + 0.14 + 0.13 at the front;
  - front wheels x ≈ 8,000 to 9,300 → buckle of 0.2 to 0.9°.
- In both cases: Δv = 43.5 m/s, rebound ≈ 1.9 m/s, yaw rotation 1.2 to 1.8 rad/s.

**Hammer**
- The front feeler is only 0.05 m ahead of the corners: almost always **three records**.
- Normalised **29,400 to 31,000 / 19,900 to 20,800 / 19,900 to 20,800 N·s** (raw 70,940 / 45,570 / 45,570; m_eff 1,625 / 1,043 / 1,043 kg).
- Max J_d ≈ 15,500 < 16,000 → **engine intact**, 3 % from the threshold.
- Aero 0.19 + 0.13 + 0.13; front wheels x ≈ 7,900 to 10,800 → buckle of 0.1 to 1.1°.
- Rebound 1.9 m/s.

At M = 100 ("real life"), both cars break the engine in all cases.

### 21.3 Hit at 15° (wall on the left)
v_n = −10.8 m/s, v_t = 40.2 m/s, 0.27 m per pass.

**NSC**
- Pass 1: front-left corner alone, m_eff = 554 kg, j_n = 5,970, **J = 6,350 to 7,450 N·s**, e = (−0.91; 0; +0.42) in car axes, J_d ≈ 3,200 to 3,700, a ≈ 0.04 to 0.05 at the front, R ≈ 1.0 to 1.1 m.
- Pass 2: same corner, j_n ≈ 0 (translation only).
- Passes 4 and 5: left side **9,300 to 10,600 N·s**, then rear-left corner 3,700 to 4,000 N·s.
- Total ≈ 20,800 N·s; max J_d ≈ 5,300 → **engine intact**; no wheel buckled (x < 7,500).
- Speed after ≈ 135.6 km/h; the car moves away from the wall at about 1.7 m/s.

**Hammer**
- Pass 1: front-left **5,500 to 6,400 N·s** (m_eff 474 kg).
- Pass 4: left side **6,900 to 7,900** and rear-left corner ≈ 3,900.
- Then a few contacts < 1,000 N·s.
- Total ≈ 18,300 N·s; max J_d ≈ 4,000 → **engine intact**.
- Speed after ≈ 137.4 km/h.

The first record does not depend on the depth. The following ones depend on the rotation acquired: ±10 %, more with the tyres, which the computation ignores.

---

## 22. Corrections to the existing notes

- **`spec_contact.md` §3.2**: S is not "p_A + 0.025·v_B". It is the **CG of A stored at the previous pass** + 0.025·v_B (`sub_5947F0` is called after the queries). Towards the track, S = this stored CG, without a shift. The test is therefore swept, also between cars (relative movement).
- **`spec_contact.md` §5.4**: specify μ = 0.25 for the track (type 9), without the terrain; `COLLFRICT` serves only the body–ground contact.
- **`spec_contact.md` §4**: a feeler that touches a car and the track in the same pass keeps the track impact (track query after the car query).
- **`spec_integrateur.md` §3.2 point 2 and §8 point 5**: the option is `Alternate Collision`, bounded to [0; 0], so **never active**.
- **`spec_integrateur.md` §3.2 point 6**: the empty-tank push is `Pitcrew Push` (default 1). It acts only in the pit lane and with an empty tank.
- **`spec_physique_inventaire.md` §2.2, §4.19 and §7.1 point 4**: `byte_752F5C` is not a compile-time constant but a PLR option bounded to 0. The walls always go through the pass at 40 Hz. `byte_752D7C` is `Pitcrew Push`.
- **`spec_tick.md` §4.8**:
  - the "contact field" is, for the player, the copy of the ground triangle under the wheel (wheel+0x2D4);
  - the putting back upright does not explicitly snap the car to the ground (last argument of `sub_59C540` at 0);
  - the rule applies to the player (controller 0).

---

## 23. Uncertainties

1. ~~**Identity of the five particular instances** (`dword_9D5930` to `9D5940`). They are probably the triggers `XPITIN` … `XSECTOR2`. Their type-7 path would produce a contact of type 9; the way the game avoids it was not seen. The port keeps the triggers out of the collision: to keep.~~ Resolved on 1 December 2026 (§27): they are the five triggers found by name, every `CollTarget` mesh of them tested, never a wall.
2. **Mass and inertia of the player's state at 40 Hz**: assumed to be the whole car, fuel included, inertia of the HDV (`spec_contact` §2.2). The copy `sub_593310` was not followed field by field for m⁻¹ and I⁻¹.
3. **Null ground triangle** (wheel+0x2D4) when the search fails: probable, not checked in `sub_554130`.
4. **Order of the multiple cuts**: last triangle tested. The exact walk of the grid and of the meshes cannot be reproduced in the port.
5. **Flags +0x3429 and +0x3C74**: set, readers not found. No known physical effect.
6. **Frame of the feelers in the port** (§17.2): the exact height difference depends on the origin of the 3D model of each car. To measure.
7. **Check values**: computation without tyres, without gravity and with instantaneous impulses (the player gets a force over 25 ms). Right order of magnitude for the first record, ±10 to 20 % for the following ones.
8. **`Pitcrew Push`**: the "pit lane" flag and the command factor (throttle, probably) are deduced, not followed.

## 24. Resolved (16 November 2026)

- §23.2 (mass and inertia of the player's state at 40 Hz): `spec_contact` §16.6 (Mass + 0.5 + penalty + 0.74 × litres redone at each step; inertia of the HDV fixed at the preparation, without the tank).
- §23.8 (`Pitcrew Push`): `spec_contact` §16.12 (pit lane, pit state ≠ 3; force only positive, so nothing beyond 8 m/s).
- §7 point 4 and §16 point 1: the friction bears on the **tangential** relative velocity (`sub_594AF0`), not on the whole velocity: no rebound through the friction (`spec_contact` §16.5).

## 25. Search grid and order of the passes (new reading of 16 November 2026, copy `p1_susp`)

Read in `sub_446060`, `sub_446270`, `sub_446470`, `sub_446630`, `sub_4465E0`, `sub_446940`, `sub_445E90`, `sub_446AE0`,
`sub_445F70`, `sub_4467A0`, `sub_445DA0`, `sub_442220`, `sub_442240`, `sub_443E00`, `sub_443E30`, `sub_4441B0`,
`sub_441ED0`, `sub_441A70`, `sub_4438F0`, `sub_442DE0`, `sub_441730`, `sub_480B90`, `sub_481980`, `sub_5DD5D0`,
`sub_5DD440`, `sub_5DC880`. **H** unless stated. Replaces §5 ("the last cut tested") and §23 No. 4 for the order of the cuts (Corrected on 22 November 2026: this said "Replaces §22", the corrections to the other notes).

### 25.1 The grid (`searchgrid.cpp`)
- 8 × 8 cells over XZ: origin at the minimum, scale 8 / extent, over the boxes of the instances of the scene with the
  instance bit 2 (CollTarget) and not moving (`sub_446060`, at the loading). Index of a coordinate: truncation of
  (x − x₀)·s bounded to [0; 7]; a bound reached marks "outside".
- Each cell has three lists: **A** the awake ones (cars and woken objects), **B** the sleeping objects, **C** the
  fixed ones; an "outside" list after the 64 cells. An entry goes into all the cells of its square [c − r; c + r], x
  first then z, and into the outside list if the square overflows.
- Entry of 44 bytes: rank in the list of the awake ones (−1 otherwise), query number, number, state (1 at rest, 2
  detached), centre, radius, slices, type (0 to 5 objects, 6 car, 7 trigger, 8 fixed), owner.
- **List of the awake ones**: added at the end, removed by putting the last one in its place. A car enters it at the loading of
  its vehicle (`sub_480B90`) and leaves it when it goes (`sub_481980`); an object enters it at its waking (`sub_443E00`: removed
  from B by exchange, put into A) and leaves it at its falling asleep (`sub_443E30`: removed from A everywhere, put at the end of B).
- **Advance** (`sub_4441B0`): all the A lists emptied, then each awake one in the order of the list: an object advances
  (`sub_559C50`) and is put back into A (if it falls asleep: event, A then removed); a car is put back into A at its CG,
  radius = its farthest feeler + 0.1 m.

### 25.2 Fixed instances (`sub_4438F0`, `sub_442DE0`)
- Number = rank in the static list (order of the scene): instances whose first mesh is CollTarget, not
  moving, triggers excluded.
- Centre and radius: on the **first** mesh, start at the centre of the sphere of the GMT file, step 0.02 × its radius;
  lattice 3 × 3 × 3; value = the largest distance to the vertices (in double); the first point strictly better
  becomes the centre; end when the centre is the best, 25 iterations at most.
- Six slices if more than 75 vertices: min and max of the projections on (0, 0, 1), (0.894; 0; 0.447), (0.276; 0.851;
  0.447), (−0.724; 0.526; 0.447), (−0.724; −0.526; 0.447), (0.276; −0.851; 0.447).

### 25.3 Queries
- **Car** (`sub_446940` → `sub_445E90`): the cells of the square [p − r; p + r], x outer, z inner; in each
  cell the list A (sphere: |c − p| ≤ r_obj + r, not itself, not already seen) then B; then the outside list if the square
  overflows. Each candidate goes to `sub_441A70` according to its type: car (hull, `spec_contact` §16.2), sign (segments
  against its triangles), other object (vertices).
- **Track** (`sub_446AE0` → `sub_445F70`): the list C of each cell, sphere then slices, mark, then the segments
  against the instance (`sub_5DD5D0`): **all** its CollTarget meshes (those of a distant LOD too), triangles in
  the order of the file's list. **The last cut met stays** for a segment: first common cell, rank of
  the instance, mesh, triangle.
- **Object** (`sub_4467A0` → `sub_445DA0`): A (types ≤ 5, not itself) then B (types ≤ 5); against each, `sub_557E50`.

### 25.4 The passes at 40 Hz (`sub_4625A0`)
Controllers, advance of the cars, **advance of the objects** (§25.1), **pass of each car** (safety car, then
the field; cars and objects in the order of the query, then the track which overwrites), **pass of the objects** (each awake one
against the others, `spec_circuits` §10). The records of the objects (vertices) come before those of the feelers in the pass
of a car; a record of a wing or of a piece cuts a tyre by `TireCutSharp`.
- Sign: the whole velocity of the sign's point in the relative velocity, μ 0.25, its effective mass.
- Cone, post, wheel, wing, piece (vertices of the first mesh against the box of the feelers, not widened): tangential
  velocity of the car minus the whole velocity of the object.
- A piece launched during a pass at once enters the list of the awake ones and the A cells of its grid sphere
  (`spec_contact` §17.5): the following passes of the same general pass meet it where this sphere is placed.
## 26. The trigger instances: the car meets them with its collision segments (copy `p2_pit`, 23 November 2026) [H]

Read: `sub_4848E0`, `sub_5E1840`, `sub_5E1660`, `sub_5E1830`, `sub_5E15B0`, `sub_5E1280`, `sub_482790`, `sub_482890`, `sub_441A70`, `sub_594660`, `sub_5DD5D0`, `sub_5DD440`, `sub_5DC880` (its start).

- **The responses.** `sub_4848E0` (the steward's setup) declares to the scene the actor `VEHICLE` (`sub_5E15B0`: "Actor") and two responses, `TIMING` (`sub_482790`) and `PITSTOP` (`sub_482890`) (`sub_5E1660`: "Response"). In the SCN the five triggers carry `CollTarget=True` and `Response=VEHICLE,TIMING` (`XFINISH`, `XSECTOR1`, `XSECTOR2`) or `Response=VEHICLE,PITSTOP` (`XPITIN`, `XPITOUT`). Both response functions read from the message the vehicle (its slot) and the trigger's code (0, 1, 2; −11 for `XPITIN`, −25 for `XPITOUT`): `TIMING` gives the slot to the scoring (`sub_46C6F0`, which keeps a timing point in order only, `spec_classement` §3), then sends the event code + 1 to the controller (`sub_4292C0`); `PITSTOP` sends the event 4 or 5 and the stop state (`sub_560290`, `sub_560490`).
- **The test.** The triggers are the entries of type 7 of the search grid (§3.1, §25.1). In a car's collision pass (§2.2, every 1/40 s, the player as the AI, whatever the AI's track filter), the query of the cars and objects hands each candidate to `sub_441A70`; for type 7: `sub_594660(0)` sets the car's 13 segments with no shift (from S, the CG of the pass before, to each feeler's end, in the model's frame: less the offset +0xAF8), then `sub_5DD5D0(instance, 1)` tests them against the instance's meshes. The cut (`sub_5DC880`) is one-sided: the segment's start in front of the face (on its normal's side), its end behind it. A cut of an instance with a response for the actor `VEHICLE` sends the response, not a record of type 9 (deduced: the response functions receive the vehicle's slot and the code of the instance cut; the sending itself was not followed instruction by instruction; the question of §12.4 and §23 point 1). The port's split times by this rule are the game's within 0.03 s (manual).
- **So** a car meets a line with the end of its foremost feeler, its nose: the pass where the segment from S to the front feeler crosses the line. The following passes cut it again while S is before it; each sends the response again (the scoring ignores it, out of order; the controller gets the event again). Measure: in the recording 039 the BMW brakes for the lane's limit when its nose reaches `XPITIN` (its CG at x 517.9, the nose 2.1 m on, at 515.8).
- **The port before** (until 23 November 2026) crossed each line with the segment between the car's origins of two passes (the AI) or with a point 0.5 m above the origin (the player): about 2 m later.
- **Left**: the port tests both sides of the face (its cut `seg_tri`); for a car driving forward the first crossing is the same (the nose), only the repeated cuts of the rear segments differ (they move only the last event to the controller, by 0.1 s at most).
- **The crossing's time** (27 November 2026, copy `p2_cross`; `spec_multicorps` §30): each cut sends its response at once, the instance's triangles in their order, each against the 13 segments in theirs (`sub_5DC880`, `sub_5E1410`); the record carries the segment, the triangle's normal and the cut point. The scoring times the line at the vehicle's step instant less the part of the tick before it (`sub_595580`): the larger of the times since the segment's end and since the point R crossed the plane, each its distance beyond it over its speed towards it at this pass, held to [0, 0.025 s]. The port: `track_trigger_cuts`, `trig_part_of`.

Port (rfvita, 23 November 2026): `physics.c` `coll_pass` (the segments against the triggers, `Car.trig`, `trig_edge`, `trig_seen`), `phys_trigger_bits`, `phys_trigger_take`; `ai.c` (the tick: `Bot.trig`, `trig_met`; `cross`, `bot_line`, the lane, `player_line`, `ai_player_trig_take`); `race.c` `timing`.

## 27. The triggers by name, and the session's VisGroups (1 December 2026, copy `tr_1`) [H]

Read: `sub_48BD00` (its window 0x48BEC0 to 0x48C0A0), `sub_444640`, `sub_440C50`, `sub_445F70`, `sub_5DD5D0`,
`sub_5DD440`, `sub_5D28C0`, `sub_5CDD70`.

- **§23 No. 1 resolved.** The five particular instances `dword_9D5930` to `dword_9D5940` are the steward's +0xEC0 to
  +0xED0, which `sub_48BD00` fills by looking up the instances named `XPITIN`, `XPITOUT`, `XFINISH`, `XSECTOR1`,
  `XSECTOR2` (codes −11, −25, 0, 1, 2). `sub_444640` keeps them out of the fixed list by their address, whatever their
  lines, and gives them to the search grid as triggers (type 7). Their test (`sub_5DD5D0` on the instance) takes every
  `CollTarget` mesh of it, of any LOD, without the fixed list's first-mesh rule; a cut sends the instance's response
  for the vehicle (§26), and nothing without one: the path of type 7 never makes a contact of type 9. (`sub_440C50`,
  which makes another table from the scene's `CollTarget` instances, leaves out the same five names and the `PDOOR`
  instances, by `_stricmp`.)
- **The session's VisGroups do not touch the collision** (`spec_circuits` §14.1): the track's query (`sub_445F70`)
  walks the fixed list made at the load with no mask; `sub_5DD440` skips only an instance with the flag 0x20000; the run
  mask `dword_B24D20` is read by the drawing's test `sub_5D28C0` alone. An instance hidden in practice by
  `VisGroups=(100)`, or by day by `VisGroups=(1024)`, is a wall all the same.
- Port (1 December 2026): `track.c` `trigger_close`: every mesh of an instance of a trigger's name, `CollTarget` ones
  answering, none a wall; until then the port made only the instance's last mesh a trigger, and the first plane of
  RallyWorld's two-plane triggers was an invisible wall across the road (`spec_circuits` §14.2).
