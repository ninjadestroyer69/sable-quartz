# Clean-room specification — Placement of a car on an AIW location (rFactor 1)

Block analysed: pose of a car (player or AI) on a location of the AIW: garage (`GarPos`/`GarOri`), grid
(`[GRID]`), stall (`PitPos`/`PitOri`), `[TELEPORT]`, `[AUX]`, and return to the garage. Point of the car that coincides with
the location, height, orientation, link between the physical pose and the drawn GEN model.
Source: `rFactor.exe` (decompilation read for the behaviour only). The `sub_XXXXXX` are **landmarks**.
Game files checked: `GameData\Vehicles\AE86_N2` (HDV, PM, GEN Levin, GMT), `GameData\Locations\Brianza\Brianza_Full\Brianza_Full.AIW`.

---

## 0. Summary in five lines

1. The physical state of a car is the position of its **CG** (centre of gravity) and an orientation matrix. The GEN
   model is drawn with its **origin at CG + M·d**, where `d` is the vector "CG → origin of the model" (§3.2).
2. The AIW location receives **neither the origin of the model nor the CG**, but a **reference point R**: on the lateral axis of the
   CG, at ground level under the front wheels, and at the longitudinal coordinate `zmin` of the car's **bounding box**,
   therefore **at the nose** (§3.3).
3. Expressed in the model's frame, the location falls at `Q = (CGx − GOx, front ground, zmin + CGz − GOz)`. For the AE86
   Levin: **Q ≈ (0; −0.09; −2.34 m)**. The origin of the model is therefore placed **2.34 m behind** the location (§3.7).
4. (Corrected on 22 November 2026: points 4 and 5 and §4, §5 describe the port before phase 3; today `physics.c` `phys_place_aiw` puts the point of the body's front (`front_z`, measured from the model, `spin.c` `measure`) on the AIW location, on the CG axis, the origin behind it, and sits the car on the ground under its wheels, for the player and for the AIs (`ai.c` with `b->front_z`; manual "Phase 3: multibody (13 November 2026, `spec_multicorps.md` §2–§10, §14, §15; `spec_placement.md` §3.4, §3.5)", §7 of this spec).) The port placed the origin of the model **on** the location: all the cars are too far forward by `−Q.z` (≈ 2.3 m for
   the AE86), in the garage, on the grid and at the stall, for the player as for the AI.
5. At the start of a session, at the return to the garage and at the placing on the grid, the car is then **set back on the ground** by probing
   under the **four wheels** (§3.5). The recovery teleports do not set it back (§3.6).

---

## 1. Triggering

| Event | Location chosen | Setting back on the ground | Landmarks |
|---|---|---|---|
| Reset of a car: start of a session, loading, return to the garage (Esc), reloading | garage of the team, or grid according to the session and the phase; `[AUX]` spots for a special vehicle | **yes** | `sub_480D90` → `sub_47FA60` → choice `sub_486A50` → pose `sub_59C540` |
| Change of race phase (formation, placing on the grid) | grid (`GridIndex` = starting position − 1), for **all** the cars | **yes** | call of `sub_47FA60` for each car in `sub_464AE0` |
| End of a tow to the pits | garage or grid, same choice | **yes** | `sub_59D8E0` |
| Car immobilised too long (recovery) | garage | no | `sub_5A0DA0` |
| Direct placement at the stall (after a stop, session case) | `PitPos`/`PitOri` of the team | no | `sub_427AC0` |
| Rolling start | `[TELEPORT]` No. (starting position − 1), then initial speed | no | `sub_4863B0` |
| Mass reloading of the garages | garage | no | `sub_4C0F30`, `sub_486050` |

All these poses go through **the same** placement **function** (`sub_59C540`) and therefore through the same reference point.

---

## 2. Inputs

### 2.1 AIW (read by `sub_41CFE0`)

| Section / key | Content | Remarks |
|---|---|---|
| `[GRID]` `GridIndex=i`, `Pos=(x,y,z)`, `Ori=(a,b,c)` | grid location No. i (0 to 103) | stored **by `GridIndex`**, not by order of appearance |
| `[ALTGRID]` | alternative grid, same format | used if a track option activates it |
| `[TELEPORT]` `GridIndex`, `Pos`, `Ori` | rolling start locations | |
| `[AUX]` `LocationIndex`, `Pos`, `Ori` | 2 auxiliary locations (at least 8 allocated) | special vehicle (safety car) |
| `[PITS]` `TeamIndex=t` (bare integer) | current team | |
| `PitPos=(x,y,z)`, `PitOri=(a,b,c)` | stall of team t | |
| `GarPos=(s,x,y,z)`, `GarOri=(s,a,b,c)` | garage No. s of team t | the first number is the spot's index |

- Angles in **radians**. `b` is the yaw, `a` the pitch, `c` the roll.
- A location is "valid" if one of `x`, `z`, `a`, `b`, `c` is non-zero.
- Grid: an entirely zero location is **extrapolated**. Go back two by two (same file) to the last
  defined location `j`. If `j ≥ 2` and `j−2` is defined, the position is `pos_j + (pos_j − pos_{j−2}) × (i − j)/2` with
  the orientation of `j`. Otherwise location 0 is taken (`sub_41B4E0`).
- The indices of stall and garage are bounded to `[0, number−1]` at the reading (`sub_41B840`, `sub_41B8C0`).

### 2.2 Vehicle

| Data | Source | Role here |
|---|---|---|
| `GraphicalOffset=(GOx, GOy, GOz)` | HDV `[GENERAL]` | shifts the drawn model relative to the physics. Stock: `GOx = GOz = 0`. `GOy` is −0.072 for the AE86, −0.05 for the Howston, −0.03 for the Rayzor, +0.01 for the Hammer, 0 elsewhere |
| `CGRearRange` / `CGRearSetting` | HDV | `fR` = share of the weight on the rear (without fuel) |
| `CGRightRange` / `CGRightSetting` | HDV | `fD` = share of the weight on the **right** wheels. The ISI comment says "left", but the code indeed gives the front left wheel the share `(1−fD)(1−fR)` |
| `CGHeight`, `Mass`, `FuelTankPos`, fuel | HDV | height of the CG only (not useful for x, z) |
| `AlignWheels`, `CenterWheelsOnBodyX`, `FrontWheelTrack`, `RearWheelTrack`, `LeftWheelBase`, `RightWheelBase` | HDV `[SUSPENSION]` | correct the positions of the wheels (§3.1) |
| `RideHeightSetting` of each corner | HDV | height of the reference plane above the ground |
| Radius of the tyre | TBC | vertical position of the wheels |
| GEN instances: root `SLOT<ID>`, `LFTIRE`, `RFTIRE`, `LRTIRE`, `RRTIRE`, `LFSPINDLE`…`RRSPINDLE`, `FWING`, `RWING` | GEN + GMT | position of the wheels and bounding box (§3.1, §3.3) |

### 2.3 Track
The height layer (HAT) of the circuit, queried per point (`sub_554130`) for the setting back.

---

## 3. Behaviour

### 3.0 Axes
- Car frame = frame of the GEN model: **+x to the left, +y upwards, +z backwards**. The front is **−z**.
- World frame: y upwards.
- Orientation matrix `M` (passage local → world) built from `Ori = (a, b, c)` (`sub_60BE80`):
  `M = Ry(b) · Rx(a) · Rz(c)`, with
  `Ry(b) = [[cos b, 0, sin b], [0, 1, 0], [−sin b, 0, cos b]]`,
  `Rx(a) = [[1, 0, 0], [0, cos a, −sin a], [0, sin a, cos a]]`,
  `Rz(c) = [[cos c, −sin c, 0], [sin c, cos c, 0], [0, 0, 1]]`.
  A local point `p` goes to `P_world = position + M·p`.
- Yaw alone (`a = c = 0`): the local axis +x (left) becomes `(cos b, 0, −sin b)`, the local axis +z (rear) becomes
  `(sin b, 0, cos b)`. The front (local −z) points towards `(−sin b, 0, −cos b)`. For `b = 0`, the nose looks towards world −z.
- Brianza example: grid `Ori.b ≈ 1,55` therefore nose towards −x (location 0, x = 227.9, is in front of location 2,
  x = 242.4). Garages `GarOri.b ≈ 0,02` therefore nose towards −z, on the pit lane's side (`PitPos.z` ≈ −248.5 < `GarPos.z` ≈ −244.7).

### 3.1 Positions of the wheels in the model's frame (at loading)
- After the loading of the GEN, each tyre instance is recentred: its origin becomes the **centre of the bounding
  box** of its meshes. The wheel centre `W_i = (x_i, y_i, z_i)` is the position of this instance in the frame
  of the model (`sub_58B2B0`, `sub_590CB0`). Order: 0 = FL, 1 = FR, 2 = RL, 3 = RR.
- HDV corrections (`sub_5A1630`), in this order:
  - `AlignWheels = 1`: the two front z take their mean, the two rear z too.
  - If `AlignWheels` or `CenterWheelsOnBodyX` is 1, the x are recentred. The centre is the middle of the bodywork's
    box with `CenterWheelsOnBodyX = 1`, otherwise the mean of the four x. The front and rear half-tracks are kept.
  - Then, **in all cases**, any non-zero value of `FrontWheelTrack`, `RearWheelTrack`, `LeftWheelBase` or
    `RightWheelBase` imposes the track or the wheelbase, symmetrically around the current middle.
- Useful means: `zAv = (z_0 + z_1)/2`, `zAr = (z_2 + z_3)/2`, `xG = (x_0 + x_2)/2`, `xD = (x_1 + x_3)/2`.
- The tyre instance's place before its centring is its pose: the last `MeshFile` of its block, the meshes in that pose,
  whatever their own pivot (`spec_modeles_voiture.md` §3.9); the box is that of its meshes of the best mark in their
  own frame, x moved by the cockpit info's `WheelOffsets`.
- Port: followed (29 November 2026, `spin.c` `piece_finish`, `wheel_centres`, `wheel_transform`): `W_i` is the race
  model's tyre instance's origin after that centring (`wheel_centre`), the one value the physics reads
  (`spin_wheel_geom`, the wheel's `visual`) and the drawn tyre and its spindle are placed at and turned about, as the
  game places the instance at the wheel (`sub_588E20`, `sub_588D50`). At rest the drawn tyre stays where its meshes
  put it (its vertices move by −c as its origin by c): `WheelOffsets` moves the physics' wheel and the point the drawn
  wheel turns about, not the picture at rest (the stock cockpit infos say it: it "makes the physical center of each
  wheel different than the graphical center"). Until then the port took the box of the tyre
  instance's largest mesh where its own file's pivot put it, without `WheelOffsets`, for both. Measured with
  `matsurvey matrace` (each car's race model loaded, the log's line "the wheels' centres"): of the 308 installed stock
  VEHs, 114 move by 1 mm to 4.9 cm (Panoz 56, the ALMS's rear wheels 4.5 to 4.9 cm; NationalStockCar 34, 2 cm at the
  front and 0.9 cm at the rear, its `WheelOffsets`; Hammer 23, 2 cm at most; the pace car `Hammer_PC`, 3.3 to 4 cm),
  the rTrainer's 24 by 0.2 to 0.5 mm, the others by less than 0.05 mm; SSTR's Dodge Viper GTS ACR's rear wheels by
  1 m (their file pivoted 1 m behind): they stood 1 m behind the car in a session, they are under their arches, as the
  user saw them in the real game (28 November 2026). The simulation changes with it (the smoke at Brianza_JR: the
  player's rTrainer's wheels by less than a millimetre, its drive into the walls after its first contact).

### 3.2 CG and vector `d` "CG → origin of the model" (`sub_5A1630`)
- Longitudinal and lateral position of the CG in the model's frame, **without the fuel**:
  `CGz = (1 − fR)·zAv + fR·zAr` and `CGx = xG + fD·(xD − xG)`.
- Height: the reference plane is at `y = −GOy` in the model's frame. The model's constructor forces an intermediate
  term to 0. The CG is the mean weighted by the masses of the body (plane + `CGHeight`), of the fuel (plane +
  `FuelTankPos.y`) and of the unsprung masses. Write `CGy` its coordinate in the model's frame.
- `d = (GOx − CGx, −CGy, GOz − CGz)`. It is the position of the origin of the model, expressed relative to the CG.
- All the physical geometry (wheels, feelers, etc.) is then stored **relative to the CG**. A point `p_model`
  becomes `p_model + d`.

### 3.3 Reference point R (relative to the CG, `sub_595200`)
- **R.x = 0**: the lateral axis of the CG.
- **R.y = mean, over the two front wheels, of (height of the wheel centre − current loaded radius)**. It is the height of the
  front supports, therefore the ground level under the front when the car is set down.
- **R.z = zmin**, the smallest z coordinate of the **car's bounding box**, taken **as it is in the frame of the
  model**. The code does not convert it into a coordinate relative to the CG.
- Bounding box (`sub_590CB0`, `sub_5893A0`, `sub_589540`): union of the boxes of the vertices
  - of the meshes of the root instance, at the finest level of detail (`LODIn = 0`; exact filter in §6);
  - of the 4 tyre instances and of the 4 spindle instances (local box + position of the instance);
  - of the instances `FWING` and `RWING` if they exist.

  `zmin` is therefore the front tip: bumper, front wing or nose.
- This box also serves the rectangle of the pit drawn for the player (`sub_4BA220`). It starts from the AIW point, raised by
  0.025 m, and extends **backwards** over `(zmax − zmin) + 0,25` m, with a half-width of `(xmax − xmin)/2 + 0,25`.
  It is an independent confirmation: the AIW location marks the **front** of the car.

### 3.4 Pose (always, `sub_59C540`)
Data: the AIW position `P` and the orientation `Ori`.
1. `M` is computed from `Ori` (§3.0). The orientation is stored as it is, **pitch and roll of the AIW included**.
   It is **not** realigned on the slope of the ground.
2. The CG is translated so that the point R falls exactly on P: **`CG = P − M·R`**.
3. The model is drawn at `CG + M·d = P + M·(d − R)`.
4. The rotation speeds of the wheels and the internal state are reset to zero.

### 3.5 Setting back on the ground ("yes" variant of §1)
It comes right after 3.4, with the same orientation.
- For each wheel i, the probed point is the **static support**. In the frame relative to the CG, it is `(x_i, g_i, z_i)`.
  `x_i` and `z_i` are the position of the wheel. `g_i` is the level of the static ground under this corner, that is `reference plane −
  RideHeight_i`. In the model's frame, this makes `y = −GOy − RideHeight_i`.
- Each point goes into the world and the HAT is queried. The surface **closest vertically** is kept (|Δy|
  minimal), provided that it is **at most 1.2 m above** the probed point (no limit below). If a wheel
  finds nothing, it is ignored.
- `δ_i = y_point − y_ground`; `δmin = min δ_i`. The CG is lowered by `δmin` (raised if `δmin < 0`). The lowest support
  then touches the ground, and the others are above or level.
- Each wheel that found a ground receives a centre height equal to `support + loaded radius − 0,01 − (δ_i − δmin)`. The
  tyre therefore sinks by **1 cm** into its ground, without going below the rebound limit. The suspension settles during the
  first simulation steps.
- On flat ground, the origin of the model ends at **`ground + GOy + max_i RideHeight_i`** (AE86: −0.072 + 0.1665 = **0.0945 m**).

### 3.6 Without setting back (recovery teleports, stall, rolling start)
Only 3.4 and the reset apply. The **front supports are exactly at the y coordinate of the AIW**, and the car
keeps the full orientation of the AIW. The rolling start then adds a forward speed.

### 3.7 Expression in the model's frame (form useful to the port)
We look for the point `Q` of the model's frame that coincides with P: `Q = R − d`.
- **`Q.x = CGx − GOx`** (0 for a symmetrical car with `fD = 0,5`).
- **`Q.y ≈ −GOy − (RideHeight_FL + RideHeight_FR)/2`**: the ground under the front. The setting back of §3.5 replaces it
  anyway.
- **`Q.z = zmin + CGz − GOz`**.
- Origin of the model in the world: **`O = P − M·Q`**. With the yaw `b` alone, in world components (x, z):
  `O = P − Q.x·(cos b, −sin b) − Q.z·(sin b, cos b)`.

Example **AE86 Levin** (`AE86_Levin_N2_Upgrades.gen`, `AE86_N2.hdv`):
- Tyre centres (GMT boxes): FL (0.705; 0.160; −1.262), RL (0.709; 0.160; 1.137). Radius ≈ 0.2625.
- `AlignWheels=1`, wheelbase 2.4, middle −0.0625: `zAv = −1,2625`, `zAr = 1,1375`. Tracks 1.395 / 1.405: `CGx = 0`.
- `fR = 0,4209`: `CGz = −1,2625 + 0,4209 × 2,4 = −0,252`.
- `zmin = −2,087`, given by `Levin_BumperF.gmt` in `FWING`. For comparison, the body goes down to −2.021, the shadow/collision
  mesh to −2.078 and the tyres to −1.525.
- `Q.z = −2,087 − 0,252 = −2,339`; `Q.y ≈ 0,072 − 0,162 = −0,090`.
- The origin is therefore **2.34 m behind** the location. The real nose (−2.087) stops **0.25 m behind** the AIW coordinate,
  because R.z is not corrected by `d.z`. It is the original behaviour.

### 3.8 Proximity tests (same point R)
"In its garage" and "in its stall" compare the world position of **R** (`sub_595520`) to the AIW location:
- garage: |R − GarPos|² < 4 (`sub_595840`) or < 3 (`sub_4245B0`);
- stall: |R − PitPos|² < 3 (`sub_424630`);
- arrival at the stall: |R − PitPos| ≤ 1.75 m (`sub_42D560`);
- tow triggered if |R − GarPos|² ≥ 0.25 (`sub_59D8E0`).

### 3.9 Player and AI
- **No difference of reference point.** Both use the same physics object, the same choice of location
  (`sub_486A50`), the same pose (`sub_59C540`) and the same setting back.
- Garage assigned in the same way (`sub_480190`). The team is the index of the vehicle's `PitGroup` among the 52 groups
  (fallback: slot identifier modulo 15). The spots are tried in the order **0, 2, 1**, without taking a spot already
  occupied.
- Only differences:
  - after the pose, the local player triggers one more notification (camera/relay, `sub_56AF30`);
  - at the change of phase, an AI still in its garage is necessarily placed again.

---

## 4. Comparison with the port

(Corrected on 22 November 2026: the port before phase 3, kept as history with §5; today `physics.c` `phys_place_aiw` puts the point of the body's front (`front_z`, measured from the model, `spin.c` `measure`) on the AIW location, on the CG axis, the origin behind it, and sits the car on the ground under its wheels, for the player and for the AIs (`ai.c` with `b->front_z`; manual "Phase 3: multibody (13 November 2026, `spec_multicorps.md` §2–§10, §14, §15; `spec_placement.md` §3.4, §3.5)", §7 of this spec).)

| Subject | rFactor | Port (file: lines) | Difference |
|---|---|---|---|
| Point placed on the location | R = nose (zmin) on the CG's axis, at front ground level; the origin of the model is at `P − M·Q` | `physics.c` 1938–1977 `phys_place`: `c->pos` (origin of the model) = AIW `pos` in x and z (1962, 1964) | **origin too far forward by −Q.z** (≈ 2.34 m for the AE86) |
| Drawing | GEN drawn at `CG + M·d` = origin of the model (`sub_588BB0`) | `spin.c` 3262–3267: model drawn at `pos` = physical origin | **identical**, nothing to change |
| Ground probing | 4 wheel supports, after the pose; closest surface, at most 1.2 m above | `physics.c` 1949: a single probe **at the AIW point** (the nose), highest surface under `y+2`; `ai.c` 279–297 `snap`: the same at the AIW point, rejected outside [−2, +1.5] m | the probe falls at the nose, even outside the garage (door sill, slope of the lane) |
| Final height (flat) | `ground + GOy + max RideHeight` (AE86 0.0945) | `physics.c` 1950–1963: `ground + mean(radius − hub_y)` (AE86 ≈ 0.1025); `ai.c` 292: `ground + spin_ground_lift()` (= −miny of the model, `spin.c` 1446) | ~1 cm, secondary; `GOy` ignored |
| Orientation | `Ry(b)·Rx(a)·Rz(c)`, pitch and roll of the AIW kept | `physics.c` 1946–1948, `ai.c` 203–216: yaw `b` alone, same direction (nose towards (−sin b, 0, −cos b)); `track.c` 1209–1210, 1605–1606, 1612–1614 indeed read the 2nd component (3rd for `GarOri`) | conforming for the yaw; pitch and roll neglected (≤ 0.005 rad at Brianza) |
| Grid | stored by `GridIndex`, holes extrapolated | `track.c` 1199–1213 `aiw_slot`: order of the file, `GridIndex` ignored; `track_grid` 1777–1791 returns location 0 out of bounds | without effect on the well-ordered stock AIW |
| Garage, stall | same pose R | `race.c` 885–909 `to_start` → `phys_place` (898); `race.c` 1001–1010 grid; `ai.c` 1259–1272 (`b->pos` = AIW then `snap`), 945–958 `plant` → `phys_place`; `ai.c` 1544–1556 `park_home`, 1593–1598 `begin_stop` | same offset everywhere, player and AI |
| AI "home" memory | — | `ai.c` 1273–1282: `home` = raw AIW for an AI on the grid; 1305–1307: `home` = physical pose (origin) for an AI in the garage | two conventions mixed: trap of a double conversion |
| Detection of the stall | |R − PitPos| (§3.8) | `race.c` 556–565 `slot_offset` and 858–865: origin `g_pos` against `PitPos`, "along" window [−5; +1.5] | measured on the wrong point; tolerant, therefore masked |
| Position of the CG | `CGx = xG + fD·(xD − xG)`, `fD` = share on the **right**; `CGz` without fuel | `physics.c` 1081, 1180, 1256: `CGRight` treated as the share on the **left**; 1148–1156 and 1258: z with fuel | lateral mirror if `CGRight ≠ 0,5` (off topic, to be noted) |
| Bounding box | root (LOD 0) + tyres + spindles + FWING + RWING | `spin.c` 1415–1446 `measure`: all the exterior pieces; only the centre and the radius are kept | `zmin` absent, to be added |

---

## 5. Advised correction

1. **At the loading of each bodywork** (player and each AI, since the AIs have their own GEN):
   - remember `zmin`, the minimal z of the box joining the root (meshes `LODIn = 0`), the 4 tyres, the 4 spindles,
     `FWING` and `RWING`. These are the same vertices as `measure()` (`spin.c` 1415); taking the min z over all the
     exterior pieces is an acceptable approximation (difference of the order of a centimetre);
   - compute `CGx` and `CGz` the way rFactor does (§3.2): positions of the wheels after `AlignWheels`, tracks and
     wheelbases, `fR` and `fD` of the setup, **without fuel**. Read `GraphicalOffset` in the HDV;
   - deduce from it `Q.x = CGx − GOx` and `Q.z = zmin + CGz − GOz`.
2. **A single conversion "AIW location → origin of the model"**, used everywhere an AIW pose is applied:
   `O.x = P.x − Q.x·cos b − Q.z·sin b` and `O.z = P.z + Q.x·sin b − Q.z·cos b`. The provisional y coordinate is `P.y` (front
   supports at the level of the AIW).
   - Expected direction for the AE86: `Q.z < 0`, therefore the origin moves back by 2.34 m along the rear axis `(sin b, cos b)`.
3. **Vertical setting back the way of §3.5**:
   - probe under the **four wheel supports**, at their world x and z, after the conversion; not at the AIW point;
   - take the surface closest vertically, at most 1.2 m above;
   - place the lowest support exactly on the ground. Target on flat ground: origin at `ground + GOy + max RideHeight`. Failing that,
     keep the port's current height but probe under the wheels;
   - do not tilt the car on the slope at the moment of the pose.
4. **Connect the conversion**:
   - at the entry of the physical placement: either a variant dedicated to the AIW poses, or a conversion made by
     the caller, but not both;
   - on the player's side: garage, rescue teleport and grid (`race.c` 895–898, 1004–1005);
   - on the AI's side: start (`ai.c` 1259–1272, before `snap` and `plant`), `park_home` (1544–1556), `begin_stop` (1593–1598).
   - **Make `home` uniform**: store it everywhere as an AIW pose and always convert, or everywhere as an origin and never
     convert again. Today the lines 1273–1282 and 1305–1307 mix the two.
5. **Stall and garage tests** (`race.c` 556–565, 858–865, and the AI's stall logic): compare the world position
   of `R = origin + M·Q` to `PitPos` or `GarPos`, not the origin. Original radii in §3.8.
6. **Do not touch the drawing** (`spin.c` 3200–3267): the port's physical origin is already the origin of the model, as
   in rFactor.
7. If `physics.c` is modified: run the harness `sim.exe wall` again as `AGENTS.md` requires.
8. Separately (outside the placement): `CGRight` is the share **on the right** in the original code. The port applies it mirrored
   (`physics.c` 1180, 1256). It is visible only with `CGRight ≠ 0,5`.

---

## 6. Uncertainties

- **Level of detail filter** of the root's box (`sub_5893A0`, `sub_589310`). It keeps the meshes of which a
  field (probably `LODIn`) is 0 and whose flags pass a threshold. I did not decode the threshold exactly. For
  the AE86, `FWING` imposes `zmin` anyway. Elsewhere, the expected difference is of the order of a centimetre.
- **R.y before setting back** depends on the current loaded radius, a filtered estimate of the tyre, and on the static deflection.
  This has a visible effect only for the poses without setting back (§3.6), to within a few centimetres.
- **Special branch** of `sub_5A1630`: for a particular type of vehicle (global variable, probably the safety
  car or a temporary multiplayer instance), `d` is taken from stored values minus a global offset. Not
  treated.
- **Raw `zmin`**: R.z is the `zmin` of the model's frame used without correction by `d.z`. It is checked at the level of the
  instructions (direct reading of the box field, nothing added). It is not a reading error. A faithful port therefore keeps
  `Q.z = zmin + CGz − GOz`, and not `zmin` alone.
- **Service test at the stall**: I did not isolate which of the tests of §3.8 triggers the service for the player. They
  all use R.
- The choice of grid or garage according to the session and the phase (`sub_486A50`) is described only roughly. The port
  already handles it: garage before driving, grid at the start of the race.

## 7. Uncertainties resolved (16 November 2026, third pass, copy `p2_3`)

- **Filter of the root's box** (`sub_589310`, `sub_5893A0`) [H]: each mesh receives a score: 0 if its `LODIn` (+224) is not 0; otherwise 4, or 2 with the flag 0x200 (shadow object created), minus 1 with 0x100000 (`CollTarget`); only the meshes of the best score of the instance count (the same rule as the feelers, `spec_contact` §13). The front `zmin` is the smallest z of the union of this box, of the four tyres, of the four spindles, of `FWING` and `RWING`. Ported (`spin.c` `measure`, with the box of the port's feelers): at Brianza_JR, the front of the safety car's Hammer moves back by 17 cm (a mesh outside these instances went further), that of the rTrainers does not change.
- **Particular branch of `sub_5A1630`** [H for the test, M for the meaning]: the vehicle whose object is `dword_B1DADC` (the one that carries the full model, the player's car) takes `d` = its kept values (+702 to +704) minus `dbl_B1CD60` to `dbl_B1CD70` (the offset of the body of the full model). Neither the safety car nor a network instance. The port places the player's car through its multibody model (`phys_place_aiw`): nothing to change.
- **Trigger of the service at the stall** (`sub_563750` state 2 → `sub_562FD0` → state 3 → `sub_562CA0`) [H]: R less than 5 m from `PitPos` (3-D); along the rear axis of `PitOri` (third column of the matrix of `sub_60BE80`), a = (R − PitPos) · rear: a > 1.5 → not yet; a < −5 → missed; lateral |·left| > 1.5 → not yet (a ≥ 0) or missed; heading (rear axis of the car · that of the stall) < 0.85 → not yet or missed; speed at most 0.2 m/s before the mark (a ≥ 0), 2 m/s after. Then the service starts when |v|² ≤ 0.04, tried at each frame without the window. Missed with Autopit (`dword_752CEC`): stop cancelled (state 4). The port had the window the wrong way round (5 m before, 1.5 m after): corrected (`race.c`, `g_pit_arrived`).

## 8. The place by session, and an open stage (1 December 2026, copy `tr_1`)

- `sub_47FA60` (a car's reset) asks `sub_486A50` for its place, then poses the car on it (`sub_59C540`, §3.4, with the
  setting back of §3.5) when asked so or when `sub_469F00` lets it (not followed). `sub_486A50` gives the grid (`sub_482DF0`) when the
  session is the race (7) and the start's phase (`dword_9C8150`, with `dword_9D4B3C`) or the formation calls for it and
  the car has no reason of its own to stay (`sub_47FC20`), else the garage of its team (`sub_482E80`); a special vehicle
  takes the `[AUX]` places (`sub_41B740`). In the race's phases 3 and 4 it also calls `sub_595480(1)` (not
  followed). **H** for the choice, **M** for the phases' meaning.
- Nothing reads the track's shape: an open stage (a rally's special, its start and its finish apart) is placed as a
  circuit, by the AIW's places alone (`spec_circuits` §14.5). A place under which the HAT has no surface (none below,
  none within 1.2 m above) sets back no wheel: the car keeps the place's height (§3.5).
- The port's survey (manual, "Open tracks and rally stages") lists every place of the AIW with the ground under it and the
  walls a car's box there cuts.
