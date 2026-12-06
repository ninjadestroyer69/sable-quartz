# Clean-room inventory — Physics of the player's car (rFactor 1.255) compared to the rfvita port

12 November 2026. This is the work plan of the porting of the player's physics.

**Sources.**
- `rFactor.exe` 1.255: private working copy `physinv/rf.i64`, made from `integ/rf.i64`. The master was not touched.
- Queries: `physinv/q.py`. Raw outputs: `physinv/r1.txt` to `r4.txt`, `physinv/cles_lues.txt` (strings referenced by each file reader) and `physinv/dec/*.txt`.
- These decompilations were read for the behaviour only. For a few functions, the full dump `pits/all_dec.txt` also served.
- Files of the installed vehicles (`GameData/Vehicles/`), read without modification: 32 HDV, 49 TBC, 29 engines, 21 gearboxes, 21 PM, damage and upgrade files.
- Port: `game/physics.c` (5,384 lines), read without modification.

**Conventions.**
- The `sub_XXXXXX`, addresses and offsets are **landmarks**. No output of the exe is reproduced.
- Frame: x to the left, y upwards, z backwards (nose towards −z).
- Wheels: 0 FL, 1 FR, 2 RL, 3 RR.
- Physics object of the player: global `dbl_B1AF30` ("car"). The block of wheel i is at car + 0x448 + 0x600·i ("wheel").
- A setting `XxxRange=(min, step, n)` / `XxxSetting=k` is **v = min + step·k**, with k bounded to [0 ; n−1].

**Notes cited, not redone here.**
- `spec_integrateur.md`: step, midpoint, joints, locks, slow quantities.
- `spec_reglages.md`:
  - A: `FWCenter` and engine braking map;
  - B §5: steering on the car's side;
  - C §3: head;
  - D: wear, thermals, fuel.
- `spec_aides.md`: aids of the player.
- `spec_contact.md`: hits between cars, feelers, consequent damage.
- `spec_hdvkeys.md`, `spec_ai_physics.md`, `spec_ia_pneus.md`: AI, a different model.
- `spec_placement.md`: positions of the wheels drawn from the 3D model.
- `spec_perf.md` §2.3: catching up.

---

## 0. What to remember

1. **Architecture.**
   - The player's car is a **real multibody system**. Rigid bodies:
     - the body;
     - 4 wheels;
     - 2 or 4 uprights;
     - a rigid axle if there is a body `rear_axle`;
     - a moving "tank" body;
     - the head.
   - These bodies are connected by the joints of the PM file: ball joints, hinges, bars of fixed length, ball joint + hinge. The joints are solved by multipliers at each stage, with a stabilisation correction at ω₀ = 288 s⁻¹.
   - Everything is integrated by a **midpoint at 1/360 s**.
   - Spring, damper and bump stops form **a single force along a strut**, from a point of the upright or of the axle (`PushrodSpindle`) to a point of the body (`PushrodBody`). Anti-roll bar and third element are added to it.
   - The tyre acts on the **wheel body**, at the ground point. The spin draws its torque from it explicitly.
   - Brake, clutch and gearbox shaft are locks solved as a 6×6 system.
   - Dynamic camber, anti-dive, roll centre, Ackermann, bump steer and unsprung masses **emerge from the geometry of the PM**. No key gives them.
2. **The port** (`physics.c`) has a single body, scalar wheels without mass, a vertical spring per corner in series with the tyre, and an Euler integrator. The geometry of the PM serves only to estimate a camber gain, a pivot and a roll centre.
3. **Inventory.**
   - 22 groups of components (§4.1 to §4.22), plus the reading of the files and the upgrades (§3). About 95 sub-components described.
   - About 570 key strings read by the readers concerned (detail in §5): about 330 in the HDV reader, 52 per wheel block, 44 engine, 56 TBC + 5 curve, 12 PM + 15 body names, 2 gearbox, 16 head, 37 patterns of the damage file, plus the upgrades, the VEH and the TDF materials.
   - About 70 of these keys have no physical effect on the player: pits, AI, garage, sound.
4. **The five most serious differences** (§6), all checked in the port's code.
   1. **Files misinterpreted before any computation.**
      - The `HDV=` lines of the upgrades are not applied. For the NSC, this removes the front wing, the tyre set, the restricted engine, the brakes ×1.37 and the track setting.
      - The aero settings (wings, radiator, ducts) are read as the **notch** instead of the value. On the NSC, the rear wing gives **+0.32 of lift instead of −0.12 of downforce**.
      - `kv_find` keeps the first occurrence instead of the last.
      - `CURVE_MAX` = 4: the AE86 has 6, its driven rear wheels take the front lateral curve under traction and under braking.
      - Default of `MinSpeed`: 3 m/s instead of 13 (48 TBC out of 49).
   2. **No multibody model.** No unsprung masses, no rigid axle nor real Panhard. No real motion ratio: on the NSC's axle, the rear roll stiffness is about 2.2 times too high. Neither dynamic camber, nor anti-dive, nor jacking.
   3. **Wrong suspension rules**, even in the current model.
      - Compression bump stop without the ride height: NSC, bump stop after 1 cm instead of about 12 cm.
      - `ApplySlowToFastDampers` added instead of copying the notch: NSC fast dampers 2.7 to 3 times too hard.
      - `CGRight` mirrored; toe doubled; no rebound stop.
   4. **Tyre different in substance.**
      - Combined slip as a normalised ellipse instead of the raw |s|, of the blend λ and of a force opposed to the slip.
      - Camber replaced by `CAMBER_THRUST` 0.84.
      - Curves: natural spline, whole peak, geometric drop.
      - No static anchor, rim, tyre damper nor pneumatic trail.
      - Thermals with one zone and fitted constants.
   5. **Transmission.**
      - After each shift, clutch ramp of about 0.5 s instead of an engagement with a `BaulkTorque` synchro of about 0.1 s.
      - Differential of the player replaced by the AI's "per gear" cap.
      - `ClutchFriction` replaced by `DRIVELINE_EFFICIENCY` 0.95.
5. **Proposed porting order** (§6.2).
   - **Phase 0:** faithful reading of the files. Cheap, no change of model, and it corrects a large part of the NSC.
   - **Phase 1:** durable local laws: tyre, aero, engine, transmission, brakes, aids.
   - **Phase 2:** midpoint integrator and locks (`spec_integrateur` §7).
   - **Phase 3:** multibody core, full PM reading, placement, struts, geometric rack, contact of the tyre on the wheel body.
   - **Phase 4:** annexes (engine life and failures, slipstream, 4WD, geometric damage, rain).
   - The "per corner" suspension corrections of phase 1 are **provisional**: phase 3 replaces them.

---

## 1. Method

- **File readers.** Each was found by its strings; the list of the strings it references, in the order of the code, is in `physinv/cles_lues.txt`.
  - `sub_5AB930` HDV; `sub_5A9470` wheel block `[FRONTLEFT]`…; `sub_5AA540` HDV constructor (defaults);
  - `sub_5AAD90` engine;
  - `sub_584DD0` TBC file, `sub_584160` compound, `sub_5831E0` curve, `sub_583AE0` defaults of a wheel block;
  - `sub_636BF0` generic PM, `sub_5697F0` body names;
  - `sub_5B3040` gearbox;
  - `sub_56D3D0` head;
  - `sub_5A8C90` damage (defaults `sub_5A8B60`);
  - `sub_586E20` upgrades;
  - `sub_47D9D0` VEH;
  - `sub_49A1E0` TDF materials (defaults `sub_499F90`).
- **Computation functions.** Located by the call tree of `sub_581220` (initialisation) and of `sub_581500` (step), then decompiled by group in `physinv/dec/`.
- **Division.** Four readings by group (tyres; multibody, suspension, steering and body; engine, transmission, brakes and aids; aero, contacts, damage and upgrades). The major differences were then checked again directly in `physics.c`:
  - l. 14 `CURVE_MAX`;
  - l. 24 `SLIP_MIN_SPEED`;
  - l. 437 `kv_find`;
  - l. 1337–1348 dampers and bump stops;
  - l. 1413–1432 aero by notch.

  Also checked again: the default 13.0 of `MinSpeed` in `sub_583AE0` and the base HDV of the NSC, without `[FRONTWING]` and with `RWRange=(55, 1, 16)` and `RWSetting=15`.

The certainties are given per component: **strong** (read and cross-checked), **medium** (read, a part deduced), **weak** (deduced).

---

## 2. Architecture

### 2.1 Chain of a step (reminder of `spec_integrateur`)

- `sub_4625A0` (catching up) calls, at each step of 1/360 s, `sub_5A7520` then `sub_581500`, once per step.
- `sub_581500` proceeds as follows:
  1. commands (`sub_57BE30`), once;
  2. midpoint loop: evaluation `sub_57B8C0` → stage 1 `sub_575510` → evaluation → stage 2 `sub_5756C0`; single reduction on a force criterion, floor 2⁻¹⁸ s;
  3. slow quantities at a fixed dt of 1/360 s: `sub_572E80` (fuel, oil, water, life, mass of the tank), `sub_571920` (thermals and wear of the tyres), `sub_569330` (brakes);
  4. random failures (§4.21);
  5. copy to the rendering (`sub_593310`).
- Hits of the general pass: 40 Hz, impulse × 40 over 9 steps (`spec_integrateur` §5, `spec_contact`).

### 2.2 Order of an evaluation (`sub_57B8C0`)

1. Reset of the forces.
2. Contact body–scenery at 13 points, if the constant `byte_752F5C` is true (§4.19). This flag is never written: it is a compile-time constant, its value remains to be read.
3. `sub_575890`:
   - heights of the 12 body points (for the aero and the body–ground contact);
   - height of the front wing;
   - wetness of each wheel;
   - **4 tyres** (`sub_56DD80`);
   - body–ground contact;
   - pit jacks.
4. `sub_576000`: struts (spring, damper, bump stops), anti-roll bars, third elements.
5. `sub_5765D0`: aerodynamics and intake term (car + 0x2900).
6. "Empty tank" push (`sub_57B810`).
7. Gravity.
8. Spring of the tank (`sub_575720`).
9. Head (`sub_56D990`).
10. External forces: aids and buffer of the hits.

Then, at each stage:
- transmission and locks (`sub_573720`);
- joints (`sub_636A50`), then reactions (`sub_635FC0`);
- integration of each body (`sub_623410` / `sub_623640`);
- the wheels are set back on their carrier (`sub_56BA40`, `sub_569640`).

### 2.3 Simulated bodies

| Body (PM name) | Mass | Inertia | Role |
|---|---|---|---|
| `body` | `Mass` of the HDV − Σ of the masses of the other bodies, except `driver_head` (the tank counts there for 0.5 kg) | `Inertia` of the HDV − Σ (own inertia + m·d) of the other bodies, d = distance to the axis through the body's CG (uncertainty: distance and not distance², §7) | mass and inertia of the PM ignored |
| `fl_wheel` … `rr_wheel` | PM | PM; around the spin axis: `SpinInertia` + `BrakeDiscInertia` × thickness of the disc, recomputed at each step | orientation and angular velocity slaved to the carrier + scalar spin |
| `fl_spindle` … `rr_spindle` | PM | PM | absent at the rear if there is a rigid axle |
| `rear_axle` | PM | PM | its presence decides the rigid axle |
| `fuel_tank` | 0.5 kg + 0.74 kg/L × fuel + aid penalties + administrator penalty | PM (without effect, point attachment) | 3D spring towards the body |
| `driver_head` | HeadPhysics file | same | does not react on the car (`spec_reglages` C §3.2) |

`fl_steering` and `fr_steering` are **bars**, mandatory. The rack moves their end on the body's side.

### 2.4 Joints of the PM

| Section | DOF removed | Typical use |
|---|---|---|
| `[JOINT]` | 3 | ball joint (torque tube of the base Rhez) |
| `[HINGE]` | 2 rotations | (no file) |
| `[BAR]` | 1 (fixed distance) | arms, links, axle links, `track_bar` |
| `[JOINT&HINGE]` | 5 | wheel on an upright or on an axle |

Examples:
- NSC06: 4 ball joints + hinges, 14 bars, that is 34 rows. Front: 5 bars per upright. Rear: rigid axle with 3 links + Panhard, with 2 DOF (heave, roll).
- `doublewishbone.pm`: 40 rows.

The game requires 4 bars not named "steering" per front upright (message "only support independent 5-link front suspensions").

### 2.5 Solver and stabilisation

- **At the reading of the PM:** reordering of the rows into a band (`sub_6358D0`), then choice between a specialised or dense solver (`sub_633406`, `sub_635D80`, `sub_634F80`).
- **At each stage:**
  - assembly (`sub_6369E0`, `sub_6258C0`, `sub_635F60`);
  - solving (`sub_6347A0`);
  - reactions (`sub_635FC0`): force for a ball joint, two torques for a hinge, λ × direction for a bar.
- **Stabilisation:** position error × 82,944 (= 288²) and velocity error × 576 (= 2 × 288) (`sub_624AE0`, `sub_624CC0`).
- **Cost on the Vita:** about 34 to 40 rows, solved 2 times per 1/360 s, that is 720 solutions per second. The game computes in double precision.

### 2.6 Loading of a vehicle (`sub_581220`)

1. **VEH** (`sub_47D9D0`): `HDVehicle`, `HeadPhysics`, `Upgrades`, `AIUpgradeClass`, `Graphics`. The wheel centres in x and z come from the 3D model (`spec_placement` §3.1).
2. **HDV constructor** `sub_5AA540`: defaults.
3. **Merging of the upgrades** (`sub_585DF0`, §3.3): base HDV + `HDV=` lines of the chosen levels, in a file in memory (`?|TEMP%03d_H_D_V`, or the name set at the entry into the simulation by `sub_480B90`).
4. **Reading of the merged HDV** (`sub_5AB930`, mode 0): the engine (`Normal=` or `RestrictorPlate=`) and the gearbox (`GearFile`) are loaded there. Then registering of the factory notches (`sub_5B3730`).
5. **Rereading of the setup `.SVM`** (`sub_5AB930`, mode 1: only the lines `…Setting=`, `Notes`, `Downforce`, `Balance`, `Ride`, `Gearing`, `Custom`, `Symmetric`).
6. **PM** (`sub_636BF0`) and attachment of the names (`sub_5697F0`).
7. **Placement** (`sub_578840`, §4.4): the setup moves the geometry, the lengths of the bars and the free lengths of the springs are recomputed.
8. **Preparation of the physics** (`sub_57F6F0`):
   - fitting of the compounds (`sub_57AC20`);
   - engine table (`sub_5A9E80`);
   - aero (`sub_56A250`);
   - masses, penalties, fuel;
   - constants of the brakes, of the clutch and of the differential.
9. **Aids** (`sub_5786A0`); setting the head at rest (`sub_57F5B0`).

### 2.7 Table of the landmark functions per component

| Component | Reading | Preparation | Computation (per evaluation / stage) | Slow (after the step) |
|---|---|---|---|---|
| Upgrades | `sub_586E20`, `sub_47BA20` | `sub_585DF0`, `sub_47FD30` | — | — |
| PM, bodies, joints | `sub_636BF0`, `sub_5697F0` | `sub_578840`, `sub_6356D0`, `sub_635620` | `sub_636A50`, `sub_635FC0`, `sub_624AE0` | — |
| Suspension | `sub_5A9470`, `sub_5AB930` | `sub_578840`, `sub_569000`, `sub_569A90`, `sub_56A130` | `sub_576000`, `sub_569150`, `sub_569220` | — |
| Garage rules | — | `sub_5B53C0`, `sub_5B3670`, `sub_5B36A0` | — | — |
| Steering | `sub_5AB930` | `sub_571F60`, `sub_569A00` | `sub_57BE30` (rack) | — |
| Body, tank | `sub_5AB930` | `sub_578840`, `sub_57F6F0` | `sub_575720` | `sub_572E80` (mass) |
| Tyres | `sub_584DD0`, `sub_584160`, `sub_5831E0` | `sub_57AC20`, `sub_583FB0`, `sub_5830F0` | `sub_56DD80`, `sub_56C940`, `sub_583A60` | `sub_571920`, `sub_569300`, `sub_569260`, `sub_56C8B0` |
| Wheel–ground contact | — | — | `sub_575890` → `sub_56DD80`, `sub_5541F0`, `sub_554130` | — |
| Aero | `sub_5AB930`, `sub_5A9960`, `sub_5A9B50` | `sub_56A250`, `sub_56A160/1B0/200`, `sub_568E60`, `sub_568FC0` | `sub_5765D0`, `sub_568D30`, `sub_568EB0` | — |
| Slipstream | — | `sub_462E50` | `sub_45FA80`, `sub_595F60` | — |
| Engine | `sub_5AAD90`, `sub_5A9DA0` | `sub_5A9E80`, `sub_56C1B0` | `sub_56C800`, `sub_577170` | `sub_572E80` |
| Transmission | `sub_5AB930`, `sub_5B3040` | `sub_57F6F0` | `sub_573720`, `sub_5695E0`, `sub_60CD10`, `sub_56C330` | — |
| Brakes | `sub_5A9470` | `sub_57F6F0` | `sub_57BE30` (torque), `sub_573720` (locks) | `sub_569330` |
| Aids | PLR, `sub_5786A0` | — | `sub_57BE30`, `sub_577170` | — |
| Body contacts | `sub_5AB930` | `sub_57F6F0` | `sub_575890`, `sub_57B8C0`, `sub_56B0D0` | — |
| Damage | `sub_5A8C90` | — | `sub_5A5250`, `sub_572730/760/7B0`, `sub_5728A0`, `sub_569260` (40 Hz) | — |
| Failures | PLR `Failure Rate` | `sub_57F6F0` | — | end of `sub_581500` |
| Head | `sub_56D3D0` | `sub_57F5B0` | `sub_56D990` | — |

---

## 3. Reading of the files: common rules

### 3.1 Line reader (`sub_60AE60`, `sub_60B7F0`, `sub_60BB20`, `sub_60BDA0`)

- The `//` comments are removed, except between quotes.
- Everything is put **in capitals** outside quotes: the keys are **case-insensitive**. `DropOffFunction` of the AE86 is indeed read. The PM `Esp_GTR1_Susp.pm` writes `Name=`, `Mass=`, `Posbody=` and must be read (to be confirmed for the PM in `sub_60BDA0`).
- The spaces between parentheses are removed.
- **An empty line ends the section** in the HDV and the TBC. A comment line alone is skipped.
- All the keys are tried on each line: **the last occurrence wins**.
- **Operators** `+=`, `*=`, `-=`, `/=` on the numeric keys read by `sub_60BB20`, for example `HDV=BrakeTorque*=1.37` or `HDV=GeneralTorqueMult*=0.984`. The keys read by `sub_60B7F0` (`…PeakYaw`, `WedgePushrod`…) accept no operator.
- **Settings** `Range` / `Setting`: value = min + step·notch, notch bounded (`sub_5B5140`). The angles are converted from degrees to radians at the reading: camber, toe, caster, steering lock, `…PeakYaw`, `CamberLatLong[0]`, `HeatDistrib[0]`.

**In the port:**
- `kv_find` (l. 437) returns the **first** occurrence.
- A section goes up to the next header, not up to an empty line.
- No operators.
- `pm_field` (l. 460) is case-sensitive.
- Several aero settings are taken as the **notch** (§4.14).
- Difference: **different**. Prerequisite of the merging of the upgrades.

### 3.2 Files and keys that touch the player's physics, outside the HDV

| File | Keys (player's physics) | Note |
|---|---|---|
| VEH | `HDVehicle`, `HeadPhysics`, `Upgrades`, `AIUpgradeClass` (AI) | `Graphics` gives the model from which the x and z of the wheels come |
| GDB (track) | `RestrictorPlate` (true/yes/1), `PlayerTireWear`, `PlayerFuelMult`, `TireHeatMult`, `FrontTireHeatMult`, `RearTireHeatMult`, `TireBrandOverride`, `TrackName` (configuration of the upgrades), temperatures and humidity | no installed track gives the multipliers |
| TDF (material) | `DRY`, `WET`, `RESISTANCE`, `WEAR`, `BUMPAMP`, `BUMPWAVELEN`, `SPARKS`, `SCRAPING`, `COLLFRICT`, `WALLSKIDS`; `SPRING`, `DAMPER`, `SINK`, `TOPSPEED` without a reader found | §4.13.19 |
| PLR | `Tire Wear Multiplier`, `Fuel Consumption Multiplier`, `Damage Multiplier`, `Failure Rate`, aids (`spec_aides` §1.1) | |
| Controller file | `Speed Sensitive Steering`, `Steer Ratio Speed`, `Auto Reverse`… | `spec_reglages` B |
| RFM | `Drafting{}` (fallback slipstream parameters) | §4.14.9 |
| Upgrades | `UpgradeType`, `UpgradeLevel`, `UpgradeClass`, `Instance`, `HDV=`, `GEN=`, `SFX=`, `CPIT=`, `Description`, `Price`, `MinimumClass`, `ClassScore`, `IconLevel`, `Incremental`, `ResaleValue`, `MaxScoreForClass`, `AILIST`, `BaseVehiclePrice`, `UnlockExperience`, `DisplayClassOverride` | §3.3 |
| `trackconfig*.ini`, `vehicleconfig*.ini` | `"Track"="Class"`, or `"Track":` followed by lines `Type=level` | §3.3 |

### 3.3 Upgrades and merged HDV

**The game's rule.**
- **Upgrades file** (`sub_586E20`; its reading in full: `spec_son` §19.1). One reading for everything: the physics, the
  GEN's tokens, the cockpit info, the sounds and the menus take the same object.
  - Every line is normalised by the game's line reader (`sub_60AE60`: leading blanks off, upper case outside quotes,
    `//` ends it, no blank between parentheses). **No brace is counted**: `UpgradeType=` starts a type (found again by
    its name) wherever it stands, `UpgradeLevel=` a level of the current type, and every line after it belongs to that
    level up to the next `UpgradeLevel` line, past a following `UpgradeType` line too.
  - The levels of each `UpgradeType` are numbered 0, 1, 2… in the order they first appear (a level named again is the
    same level). A type without any level is dropped at the end of the reading.
  - In a level, each line `HDV=xxx` is kept as the normaliser leaves it, without the prefix (so `HDV=TireBrand=Trainer_Tires_lvl2`
    is `TIREBRAND=TRAINER_TIRES_LVL2`, which the HDV's reader takes without case); likewise `GEN=<TOKEN>=value`, `SFX=`,
    `CPIT=`.
  - In a type: `Incremental` (0 by default) and `ResaleValue` (0.5 by default), read for the current type on any line
    after its `UpgradeType` (§3.4).
  - The `trackconfig*.ini` of the folder are read.
- **Choice of the level** (`sub_47FD30`):
  1. Base: the vehicle's list (choice of the player, career, network). **A type absent from the list is level 0.**
  2. If the track has a `vehicleconfig*.ini` (`sub_47BA20`) with a line for the vehicle's class, that line applies.
  3. Otherwise, the line of `trackconfig` whose name equals the `TrackName` of the GDB (case ignored), or `*`, applies.
  4. A class replaces the whole list; a list `Type=level` fixes only the types it names.
- **Merging** (`sub_585DF0`): copy of the base HDV, then, for each type in the order of the file, an empty line and the `HDV=` lines of the chosen level, without the prefix. The rules of §3.1 make the last occurrence win and apply the operators.
- **Merging of the cockpit info** (`sub_5662B0`, called by `sub_590CB0` at each vehicle's graphics load; read on 26 November 2026, copy `p2_code7`): the reader of the upgrades file (`sub_586E20`) keeps in each level its `CPIT=` lines (the line beginning with `CPIT=`, exactly, kept without the prefix) beside its `HDV=` and `SFX=` lines. At the load, the cockpit info (the file the VEH's `Cockpit=` names, found as the VEH's other files; the VEH file itself when it names none that is found) is copied line by line into a temporary file `~tempcockpit.ini~`; then, for each `UpgradeType` in the order of the file, when the vehicle's level of that type exists (the vehicle's list of `sub_47FD30`, the one the HDV is merged with: a type it does not name is level 0, a level past the type's last adds nothing), an empty line and that level's `CPIT=` lines, each followed by a line end. The cockpit reader (`sub_5641F0`) reads the merged file, which is then deleted: it takes every line in order and each key it finds sets its value, so an upgrade's line replaces the file's value of the same key (the last one read wins); an `Eyepoint` line also sets `CameraTarget` and `MirrorPos` when none was read before it, as in the file. Installed: only `Hammer_Upgrades.ini` has such lines (the "Racing Cockpit" level of "Cockpit": the ranges of the fuel level, fuel pressure, water and oil temperatures and oil pressure, the fuel level clockwise; the "Sport" and "Racing" levels of "Tires": `WheelOffsets`).
- **Moments:**
  - at the entry into the simulation (`sub_480B90`);
  - at the physics initialisation (`sub_581220`);
  - for the AI (`AIUpgradeClass`).

**NSC06 (`NSC06_Upgrades.ini`, single type "Track Configuration")**

| Level | Tracks | Effects |
|---|---|---|
| 0 "Speedway" | default, including Brianza_JR (absent from `TrackConfigsBase.ini`, no `*`) and Orchard Lake | adds **the whole `[FRONTWING]`**, absent from the base HDV: `FWRange=(0, 1, 1)`; `FWLiftParams` (−0.625; −0.085; 0); `FWLiftHeight` 1.0; `FWMaxHeight` 0.5; tables, `FWRot`, `FWCenter` (0; 0.28; −0.38). `FWPeakYaw` is not read (key unknown to the exe) |
| 1 "SuperSpeedway" | Jacksonville | `Mass` 1,598.01; tyres `platetires`; engine `NSC06_restricted_engine`; gears; rear wing notch 0; radiator; `SteerLock`; `SpringMult` 0.5 at the front; rear springs; cambers; pressures |
| 2 "Short Track" | Joesville | tyres `shorttires`; front wing; ducts; `BrakeOptimumTemp` 475; `BrakeTorque` ×1.37 |
| 3 "Road Course" | 22 ISI road circuits | tyres `roadtires`; `CGRightSetting` 25; wings notch 6; ducts; front anti-roll bar; casters; Panhard 20/20; `SteerLockSetting` 30 (20°); final drive; cambers; pressures; heights; brakes ×1.37 |

Other cars whose level 0 changes something: Panoz EspGT, GTLM and JRD (64 to 144 lines), Rayzor, rF3. The AE86 has **no** `HDV=` line at level 0: this is why it validates without the merging. The Rhez upgrade even replaces the PM (`HDV=PhysicalModelFile=`).

**Landmarks:** `sub_586E20`, `sub_47FD30`, `sub_47BA20`, `sub_585DF0`, `sub_480B90`, `sub_581220`, `sub_5B3730`.

**Certainty:** strong (code read). Medium on the origin of the default list outside the career; the rule "absent type = level 0" is sure.

**In the port** (30 November 2026): `upfile.c` `upfile_load` is the game's reading (no brace counted), for the physics
(`physics.c` `veh_hdv_merged`, `up_merge`), the cockpit info (`phys_cockpit_text`), the sounds (`phys_sfx_text`), the
race models' GEN tokens (`spin.c` `parse_upgrade_defs`) and the menus (`career.c` `upgrades_load`). The levels:
`physics.c` `up_levels` (the player's installed levels, an AI car's `AIUpgradeClass` or a replayed vehicle's code, then
`VehicleConfig*.ini` or `TrackConfig*.ini`), the player's race model taking the same list (`phys_veh_levels`). Until
that day the physics and the cockpit read the file with a reading of their own that counted the braces (an
`UpgradeType` line read only at depth 0, an `UpgradeLevel` line at depth 1), the menus with another, and the GEN's
tokens with a third: in the installation, 1,534 cars of 3,966 (four mods: Shift_Street, RALLYWORLD4.0, F1_2000_RVR and
the stock Rayzor) merge another HDV since (`docs/PORTING.md`, "The upgrade file read once, the upgrades bought as in the
game, a replayed car's levels (the game's rule)").

### 3.4 Buying, selling and installing an upgrade (read on 30 November 2026, copy `p2_upgrades`) [H unless marked]

The user's report (30 November 2026): the port made the player buy an upgrade's level 1 before its level 2, and so on;
the game does not.

**Where.** The vehicle page's upgrades tab (`VEHICLE_PAGE_PARTS`, `spec_menus_avant_piste` §4.5), an owned car of the
series' career. Its three buttons, `APP_BUTTON_CAREER_BUYUPGRADE`, `..._SELLUPGRADE`, `..._INSTALLUPGRADE`, run the
action of the level picked in the tree (`sub_4CEF70`) and are greyed at each frame while its test fails
(`sub_4CF2A0`: the same test without the action). The action and the test take no message from the page: a refused
action is a greyed button, never a message (the tests' strings below are what they would say).

**The tree** (`APP_SELBOX_UPGRADETREELIST`, made by `sub_4E7650`, its lines written near 0x4D3D80): every type of the
upgrade file in its order, each with **all its levels**, from 0 to its last, whatever the car owns and whatever the
credits; a level shows "(installed)" or "(owned)" (an owned car's only) or nothing, then " *" when it is its type's
level in the **showroom's list** (`unk_B1DB5C`, read again on 30 November 2026, copy `p2_upgrades`): the levels the
showroom's car is drawn with (`sub_4E8190`, `sub_4CD6F0`). That list is the owned car's installed levels (every type at
0 for a car not owned) when the vehicle page is set up again (`sub_4E86D0`: `sub_586650` of the owned record, else
`sub_4724A0`); a level picked in the tree sets its type's entry to it, the other types' entries as they were; a class
picked sets every type to the class's level (`sub_4E1420`). When the file has more than two types and more than one
class (the reader's flag +16, set at the end of `sub_586E20`), a folder "CLASS PACKAGES" (translated) comes first, one
leaf per class in the file's order: "(installed)" when the owned car has every type installed at the class's level,
"(owned)" when it owns every such level, nothing otherwise (or for a car not owned), then " *" when the showroom's list
holds every type at the class's level.

**The description** (`APP_SELBOX_UPGRADEDESCRIPTION`, `sub_4CC710` on the fields `sub_4E1420` sets at the pick):
"Price: <price>" when the price is not 0, "Description: <text>", "Prerequisite: <text>", "Minimum Class: <text>", each
heading followed by a blank and its part by an empty line, a part only when it is not empty. For a level: its `Price`,
its `Description`, as prerequisite **the name of the level below it** for an `Incremental` type's level above 1, its
`MinimumClass`. For a class: as price the sum, for each type, of the `Price` of its class level (an `Incremental` type's
levels from 0 to it) that the owned car does not own (a car not owned owns none), and as description "This is a
standard class package which is used by AIs.  It is also used in multiplayer if the server has set fixed upgrades."
(translated).

**Buy** (test `sub_46FA70`, action `sub_46FBB0`). The test, in this order:
1. the type exists ("Non-existent upgrade type"); the vehicle is still in the list of vehicles ("Vehicle no longer
   available!?"); the level exists, below the type's count of levels ("Upgrade level doesn't exist");
2. **only for a type with `Incremental=1`** and a level above 1: each level from 1 to the one below it is owned ("Must
   purchase each level of this upgrade type incrementally"). A type with `Incremental=0`, the default (`sub_586E20`'s
   new type: 0), sells any of its levels directly: level 3 without levels 1 and 2;
3. the level is not owned ("You already own this upgrade level"; level 0 is always owned: `sub_5857E0`);
4. the credits less the level's `Price` are not below 0 ("Insufficient funds to purchase upgrade"). A level dearer than
   the credits cannot be bought: its button is greyed; nothing is bought on credit.

The price is the level's whole `Price`, whatever level the car has installed or owns (no difference, no trade-in). The
action: the owned car's `MoneySpent` += price, the credits (`Money`) −= price (`sub_46EDE0`: held at the bounds of a
32-bit integer), and the level becomes **owned and installed** (`sub_586570`: its bit set in the type's record, made
when the car had none, with its level 0 owned; the installed level set to it). A negative `Price` (Shift Street's
`Price=-1`) gives credits back the same way.

The stock files say it in their comments: Hammer's exhaust, "You can buy any exhaust system at any time"
(`Incremental=0`), its weight reduction, "You must reduce weight incrementally" (`Incremental=1`). The manual (p. 39,
"The Shop - Vehicle Upgrades"): the weight reduction upgrades "must be purchased and installed in sequence", which makes
them "unique"; of the brakes, upgrade in stages "if you cannot afford to make the jump to the race setup right away".

**Install** (`sub_46E910`, `sub_46E9D0`): the level is owned ("Upgrade level is not currently owned"), the vehicle in the
list, and it is not the installed level ("Upgrade is already installed"); the action makes it the installed level
(`sub_586570`). Free, any owned level, up or down, whatever the type's `Incremental`.

**Sell** (`sub_46E880`, `sub_46FC20`): the level is owned ("Upgrade level is not currently owned"), it is not level 0
("Cannot sell base level"), and the type's `ResaleValue` is above 0 ("Cannot be sold"; Hammer's tyres:
`ResaleValue=0.0`, "Nobody's gonna buy your used tires"). `ResaleValue` is a value of the type (`sub_586E20`, a float,
0.5 when the file gives none; Hammer's brakes 0.25). The action: `MoneySpent` −= price, the credits += the game's
conversion of price × `ResaleValue` (`sub_433340`, to the nearest, `spec_carriere` §2.1), the level is no longer owned,
and the installed level becomes **the highest level still owned** (`sub_585880`: at least 0), whichever level was
installed. There is no order: owning a higher level does not stop the sale of a lower one; going down by installing a
lower level gives nothing back.

**The car's sale** (`sub_46F8D0`, for the record): the car's price × the depreciation (× 0.09 for a free car), plus, for
each type, each owned level from its last down to level 2 (level 1 is not counted), the conversion of its price × the
depreciation × 0.8. Selling the car sells its levels with it (`spec_menus_avant_piste` §4.3).

**Class packages** (the leaves of "CLASS PACKAGES": `sub_46FC90` buy, `sub_46FE10` sell, `sub_46FEF0` install; read
again on 30 November 2026, their arguments in the disassembly: the career, the owned car's record, the class; a type's
class level is the class's `AIList` entry of that type, 0 when it names none, `sub_585790` on the class's list):
- **Buy** (`sub_46FC90`): for each type in the file's order, when the owned car does not own its class level, the
  credits less that level's `Price`, or, for an `Incremental` type, less the `Prices` of its levels from 0 to the class
  level, **owned or not** (a level the type does not have counts nothing), type after type: refused as soon as they go
  below 0; refused too when every type already owns its class level. The action: for each type, each level from 0 (an
  `Incremental` type) or from the class level up to the class level, bought (`sub_46FBB0`, whose own test lets only a
  level not owned and paid for through) then installed (`sub_46E9D0`, an owned level that is not the installed one). So
  every type ends installed at its class level, the levels bought cost what each costs alone, and `MoneySpent` rises by
  the same.
- **Sell** (`sub_46FE10`): some type's class level can be sold (`sub_46E880`: owned, not 0, `ResaleValue` above 0);
  the action sells, for each type, its class level when it can be (`sub_46FC20`).
- **Install** (`sub_46FEF0`): every type owns its class level (else refused) and some type has another level installed
  (else refused); the action installs each type's class level (`sub_586570`: a type without a record gets one).
- Saved as the single levels are (`UpgradeList:` lines); the package itself is not written anywhere.

**What is saved, and where.** The career file of the series (`<profile folder>\<rFm stem>.cch`, `spec_carriere` §3):
`[CAREER]` `Money=` (the credits), and the owned car's `[VEHICLE]` block: `MoneySpent=`, then after `UpgradeList:` one
line per type the car has a record of, `Type=installed,owned bits 0-31,owned bits 32-63` (`sub_585740`: `"%s=%d,%d,%d"`,
three signed numbers; a type bought from a car with no record has bit 0 too: `Exhaust=3,9,0` for its level 3 bought
directly). Nothing goes into the VEH, the HDV or the player file (PLR). The file is written with the profile
(`sub_474F20`, from `sub_4599B0`) [M: at which moments of the menus].

**The levels the game then uses.** The installed levels are the owned car's list; at a session's load they are the base
of the vehicle's list (+0x5F30, `sub_47FD30`, §3.3), which merges the HDV, gives the GEN's tokens, the cockpit info and
the sounds (`spec_son` §19.3).

### 3.5 The upgrade code: replays, results and setups (read on 30 November 2026, copy `p2_upgrades`) [H unless marked]

A vehicle's list of levels (+0x5F30, after the track's configuration) is written as an **upgrade code** of 8 bytes:
- **Packing** (`sub_585CE0`, called for a vehicle by `sub_47FB50`): the bytes cleared; for each type of the upgrade file
  in its order, its level in as many bits as its count of levels needs (`sub_585640`: 1 bit under 3 levels, 2 under 5,
  3 under 9, 4 under 17, 5 under 33, else 6; 65 levels or more logs "Only 64 levels allowed for each upgrade type,
  sorry"), from bit 0 of the first byte upwards, each level from its lowest bit; a type whose bits would pass the 64th
  ends the packing ("Too much data in vehicle upgrade list to pack into 8 hardcoded bytes"). A type with one level takes
  1 bit (not 0).
- **Unpacking** (`sub_5866F0`, through `sub_480A90` for a vehicle): the same walk; each level read is held to the type's
  last (at least 0) and set in the vehicle's list (`sub_586570`: owned and installed); a type past the code's end keeps
  what the list had (none for a new vehicle: level 0); then `sub_47FD30` applies the track's configuration again.
- **Who writes it**: each replay entry (`sub_44A3D0`; `spec_replay` §8.3, the 8 bytes after the livery's name); the
  results file's `<UpgradeCode>` (`sub_48C600`: `"%02x%02x%02x%02x %02x%02x%02x%02x"`, the bytes in order); the setup
  file's `UpgradeSetting=(%d,%d)` (`sub_5B77B0`: the two 32-bit halves, signed); the monitor's replay text
  `APP_TEXTVALUE_REPLAYUPGRADECODE` (`sub_4E06B0`, from the followed vehicle's list); the multiplayer's messages
  (§3.6).
- **Who reads it**: a replay's load (`sub_44E5B0`): for each of the 105 slots with an entry, the vehicle's VEH and skin,
  then `sub_480A90(code, 8)`: the replayed vehicle takes the levels its entry recorded, then the track's configuration,
  not the player's installed levels nor an AI's `AIUpgradeClass`; its physics, GEN, cockpit info and sounds follow from
  that list (§3.3). The code belongs to the slot: two vehicles of one VEH each take their own entry's. Also the
  multiplayer (§3.6).
- **The port** (30 November 2026): each replay entry's code recorded (`race.c` `rp_entry`); at a replay's load the
  player's car takes its entry's code by its VEH (`phys_set_upgrade_code`), each AI car its own entry's while its
  physics, body, cockpit info and sounds are read (`phys_ai_code_begin`, `ai.c`, `race.c` `other_sound_load`); the
  results' `<UpgradeCode>` and the setup's `UpgradeSetting` packed as the game packs them.

### 3.6 The upgrade code in the multiplayer's messages (read on 30 November 2026, copy `p2_upgrades`) [H unless marked]

The port has no multiplayer yet. What the game puts in its messages, for the one to come (`docs/ROADMAP.md`, "The
upgrade codes of the multiplayer"):
- **A slot's vehicle record** (`sub_521B40`, records of 114 bytes in a table at +78136 of the network object, one per
  slot): the driver's name at +0 (23 characters and a 0), a word at +24 (−1), the nationality at +26 (the player file's
  `Nationality`), the slot's byte at +32, the VEH's file name without its folders at +33 (`sub_521AC0`, then
  `sub_480AE0`), a name at +53 (23 characters), and **the upgrade code at +101** (8 bytes, §3.5): packed from the levels
  the list of vehicles keeps for that VEH (+92 of its entry; M: the levels the menus last gave it).
- **The client's ready message** (`NetComm::SetSelfAsReady`, `sub_52C6E0`): its vehicle's record, whose code is the
  owned car's **installed levels** (`sub_585CE0` on the career's owned record, +20), or, when the server's information
  has its flag 0x20 at +106 (the option "Fixed Upgrades", `APP_SpinBox_GameOpt_FixedUpgrades`: "whether multiplayer
  vehicles use the closest standard upgrade class package"), the **levels of the class package** its installed levels
  score (`sub_585940`, the class as configured, `spec_menus_avant_piste` §4.3: that class's `AIList`).
- **A vehicle's message received** (`sub_530560`): byte 8 the slot, bytes 9 to 12 a word (its top 13 bits a lap count,
  its low 19 bits a time in milliseconds, 0 for none), **bytes 13 to 20 the upgrade code**, from byte 21 the driver's
  name, a byte (his nationality), the VEH's file name, then a text (the record's +53). A slot without a record gets one (`sub_521B40`), its code copied to +101 byte by
  byte, then `sub_480A90(code, 8)` gives that slot's vehicle those levels (then the track's configuration, §3.5). A slot
  that already has a record compares the 8 bytes with its own first (M: what a difference changes).
- **An AI the server adds** (`NetComm::AddAIToNetGame`, `sub_52FF90`): its record made from its VEH by `sub_521B40`,
  its code given to its vehicle the same way (`sub_480A90`).
- **A driver who leaves** (`sub_52A480`, "left the game.", the slot unloaded) is kept in a list with his name, his VEH
  and his vehicle's code (`sub_47FB50`, at +76 of the kept record); one who joins again with the same VEH and code
  (`sub_530820`) gets his laps back: "%s returned with matching vehicle/upgrades: restoring score (%d laps)%s",
  otherwise "%s may have returned with a different vehicle or upgrades (all session joins recorded)".
- The results file writes the session's `<FixedUpgrades>` (`sub_4871F0`) and each driver's `<UpgradeCode>` (§3.5);
  another structure takes the code at +104 for each vehicle (`sub_428730`; M: the plugins' vehicle information).

---

## 4. Components

Each record gives:
- the game's **rule**;
- the **keys** (file or section, name, number of values, meaning and unit, default of the constructor, presence in the installed files);
- the **landmarks**;
- the **certainty**;
- what the **port** does, with the nature of the difference: missing, different, approximated or added.

In the column of the defaults, "—" means "not seen". The defaults of the HDV's wheel blocks come from `sub_5A9330` and `sub_5A9350`, which are not decompiled.

### 4.1 Multibody model: reading of the PM, bodies, joints

**Reading of the PM (`sub_636BF0`).**
- Two passes: counting of the sections, then reading.
- A `[JOINT&HINGE]` counts as a ball joint and a hinge.
- Errors written to `pmodel_error.txt`.
- After the reading, the attachments are created in local coordinates of each body:
  - ball joint: `sub_6232C0`;
  - hinge: `sub_623310`;
  - bar: `sub_6233C0`, with its initial length.

| Section | Key | n | Meaning | Default | Presence (21 PM) |
|---|---|---|---|---|---|
| `[BODY]` | `name` | 1 | name, mandatory, case ignored | — | everywhere |
| `[BODY]` | `mass` | 1 | kg (the body's is rewritten) | 1.0 | everywhere |
| `[BODY]` | `inertia` | 3 | kg·m², principal moments x, y, z | (1, 1, 1) | everywhere |
| `[BODY]` | `pos`, `ori` | 3 | m; Euler angles in rad | 0 | everywhere (`ori` always zero) |
| `[BODY]` | `vel`, `rot` | 3 | m/s; rad/s | 0 | no file |
| joints | `posbody`, `negbody` | 1 | names of the two bodies, mandatory | — | everywhere |
| joints | `pos` | 3 or a name | point in m, or name of a body whose position is copied | 0 | everywhere; `pos=fl_wheel` in the J&H |
| joints | `neg` | 3 | point on `negbody` (bars) | — | all the bars |
| joints | `axis` | 3 | hinge axis (norm and sign free) | 0 | J&H |
| joints | `name` | 1 | `f?_fore_upper`, `f?_fore_lower`, `f?_steering`, `track_bar` | — | named bars |

**Names attached (`sub_5697F0`).**
- Bodies: `body`, `fl/fr/rl/rr_wheel`, `fl/fr/rl/rr_spindle`, `rear_axle`, `fuel_tank`, `driver_head`.
- Bars: `fl_steering`, `fr_steering`.
- `track_bar`: if no bar carries this name and there is **exactly one** bar between body and axle, it receives it.
- There is a rigid axle **if and only if** a body is called `rear_axle`. Files concerned: NSC06, Hammer, Hammer_PC, Panoz GTS, AE86, base Rhez 2005.

**Joints and solver:** §2.4–2.5.

**Landmarks:** `sub_636BF0`, `sub_5697F0`, `sub_635E70`, `sub_635EC0`, `sub_636A50`, `sub_635FC0`, `sub_624AE0`, `sub_624CC0`, `sub_6347A0`.

**Certainty:** strong for the reading and the attachment; medium for the exact form of the Jacobians (assembly functions not decompiled).

**Port:**
- `load_pm` (l. 497) and `pm_record` (l. 480) keep only `[BODY]` (position) and `[BAR]`, without mass, inertia or axis.
- Ball joints, hinges and J&H are ignored. `pos=<name>` is not understood.
- The keys are case-sensitive: the GTR1 PM is badly read.
- There are neither bodies nor joints: a single body and scalar wheels.
- Difference: **missing** (model), **different** (case).

### 4.2 Body: mass, inertia, centre of gravity, `GraphicalOffset`

**Mass.** Mass of the body = `Mass` − Σ (wheels + uprights + axle + 0.5 kg of tank). `Mass` is therefore "everything except the fuel, wheels included".
- NSC example: 1,573.86 − 226.5 = 1,347.4 kg sprung.
- The SuperSpeedway upgrade brings `Mass` to 1,598.01.

**Inertia.** See the table of §2.3. Only the principal moments are handled.
- Order of magnitude for the NSC: body roll ≈ 345 kg·m² against 474.6 in the HDV; pitch ≈ 2,174 against 2,507.7.
- The total inertia emerges from the bodies carried dynamically. The fuel, carried by the tank, adds no rotational inertia.

**Centre of gravity** (`sub_578840`). The target T is the CG of everything except the fuel.
- T_x = x_G + f_D·(x_D − x_G), where **`CGRight` is the share of the weight on the right wheels**. The ISI comment says "left", but two readings agree (`spec_placement`).
- T_z = z_AV + f_AR·(z_AR − z_AV), where `CGRear` is the share on the rear.
- The body's CG B is chosen so that the combined CG falls on T in x and in z, with **B_y = reference plane + `CGHeight`**. It is therefore the height of the sprung body alone.
- `GraphicalOffset.y` lowers the reference plane; x and z shift the model relative to the physics.

| Section | Key | n | Meaning | Default | Presence |
|---|---|---|---|---|---|
| `[GENERAL]` | `Mass` | 1 | kg, everything except the fuel | — | 32/32 (NSC upgrade) |
| `[GENERAL]` | `Inertia` | 3 | kg·m² (pitch, yaw, roll) | — | 32/32 |
| `[GENERAL]` | `CGHeight` | 1 | m above the reference plane, body alone | 0.2 | 32 |
| `[GENERAL]` | `CGRightRange` / `Setting` | 3/1 | share on the right | — | 32; NSC 0.45; Road upgrade 0.50 |
| `[GENERAL]` | `CGRearRange` / `Setting` | 3/1 | share on the rear | — | 32 |
| `[GENERAL]` | `GraphicalOffset` | 3 | m | 0 | 32 |

**Landmarks:** `sub_578840`, `sub_57F6F0`. **Certainty:** strong, except the form of the inertia subtraction (medium).

**Port** (l. 1211–1217, 1280–1289, 1386–1395; `end_of_call` l. 3929):
- single mass `Mass` + 0.742·L, updated at 60 Hz;
- HDV inertia taken for the whole car;
- **`CGRight` mirrored** (share on the left);
- `CGHeight` applied to the whole mass;
- fuel mixed into the shares.
- Difference: **different**.

### 4.3 Positions of the wheels

**Rule** (`sub_578840`, like `spec_placement` §3.1):
- x and z come from the tyre centres of the 3D model.
- `AlignWheels`: mean of the z per axle, then recentring of the x.
- `CenterWheelsOnBodyX`: centre = middle of the bodywork's box, otherwise mean of the 4 x.
- **In all cases**, a non-zero value of `FrontWheelTrack`, `RearWheelTrack`, `LeftWheelBase` or `RightWheelBase` imposes the dimension, symmetrically around the current middle.

| `[SUSPENSION]` | Default | Presence |
|---|---|---|
| `AlignWheels` | 1 | 32 (3 at 0, including the three NSC) |
| `CenterWheelsOnBodyX` | 0 | 26 |
| `FrontWheelTrack`, `RearWheelTrack`, `LeftWheelBase`, `RightWheelBase` | 0 | 32 |

**Certainty:** strong.

**Port** (`geometry` l. 1164):
- dimensions imposed **only if `AlignWheels`**: the NSC keeps the raw positions;
- centre in x = 0;
- `LeftWheelBase` used for both sides, `RightWheelBase` and `CenterWheelsOnBodyX` ignored.
- Difference: **different**, weak to medium.

### 4.4 Placement: ride height, camber, toe, caster, inner points, axle, Panhard

**Rule (`sub_578840`).**

- **Static pose.**
  - Sprung loads of the corners W_i distributed bilinearly from the sprung CG.
  - Deflection of the tyre δ_p = (g·m_ns + W_i)/k_p, with k_p the vertical stiffness of the compound **at the setup's pressure** (`sub_583D50`). Without a compound: 275,000 N/m and a radius of 0.325 m.
  - Wheel centre, relative to the body's CG: y = R − δ_p − RideHeight − CGHeight.
  - The car therefore rests exactly at the set height **without fuel**. The fuel, added afterwards, presses it down.
  - Unequal heights from one corner to another give a base roll to the independent wheels.
- **Static camber and toe.**
  - Rotation per wheel: left (0, +toe/2, −camber), right (0, −toe/2, +camber).
  - `ToeIn` is the **total toe**.
  - Independent suspension: the upright turns with the wheel, and the outer ball joints and the steering arm turn around the wheel centre.
  - Rigid axle: the angles stay in the wheel.
- **Caster** (`sub_569A90`).
  - Among the 4 body–upright bars not "steering", the two closest pairs of ends give the upper and lower ball joints.
  - They are moved forwards and backwards by ±½·(tan c·Δy − Δz) so that the pivot axis has the wanted angle in side view.
  - Only at the front.
- **Inner points.**
  - By default, the body-side ends of the body–upright bars follow the displacement of the wheel.
  - `FixInnerSuspHeight` ≠ −1 fixes their vertical displacement.
  - `CorrectedInnerSuspHeight` ≠ −1 fixes it at this value − `CGHeight`, and wins.
  - Setting the height then changes the angle of the arms (roll centre, camber gain).
  - `PushrodBody` always follows the wheel.
- **Rigid axle and Panhard.**
  - The axle is translated by the mean displacement of the rear wheels and oriented by the two wheel centres.
  - The ends of `track_bar` are set at the height "ground interpolated between the rear contacts + setting":
    - body side: **`RightTrackBarSetting`**;
    - axle side: **`LeftTrackBarSetting`**.
  - The NSC's PM puts the body end on the left: the name/side attachment seems inverted (to be checked in the game).
  - `sub_56A030` changes the Panhard in the pits.
- **End of the placement.** All the bar lengths are recomputed (`sub_6356D0`), then the free lengths of the springs (§4.5). The starting configuration is compatible with the joints and in static equilibrium.

| Section | Key | n | Meaning | Default | Presence |
|---|---|---|---|---|---|
| wheel block | `RideHeightRange` / `Setting` | 3/1 | m | — | 128 (NSC upgrade) |
| wheel block | `CamberRange` / `Setting` | 3/1 | ° → rad | — | 128 |
| `[SUSPENSION]` | `FrontToeInRange` / `Setting`, `RearToeInRange` / `Setting` | 3/1 | total toe, ° → rad | — | 32 |
| `[SUSPENSION]` | `LeftCasterRange` / `Setting`, `RightCasterRange` / `Setting` | 3/1 | ° → rad, front only | — | 32 (NSC upgrade 35/35) |
| `[SUSPENSION]` | `FixInnerSuspHeight` | 1 | m | −1 | 1 HDV (−1) |
| `[SUSPENSION]` | `CorrectedInnerSuspHeight` | 1 | m | −1 | 31 HDV (29 between 0.10 and 0.254) |
| `[SUSPENSION]` | `LeftTrackBarRange` / `Setting`, `RightTrackBarRange` / `Setting` | 3/1 | height above the ground, m | — | 12 (NSC: 65 notches) |
| `[SUSPENSION]` | `PhysicalModelFile` | name | PM, relative to the HDV | — | 32 |

**Landmarks:** `sub_578840`, `sub_569A90`, `sub_56A030`, `sub_6349D0`, `sub_583D50`. **Certainty:** strong; medium for the direction of the Panhard and the detail of the distribution of the loads.

**Port:**
- **Ride height**: hub y = visual y − (RH − RH_min) (l. 1317) and body raised (`place_core` l. 2768–2781). Neither loaded radius nor tyre deflection; fuel included in the pose. Difference: **approximated**.
- **Toe**: `w->toe` receives **the whole** value for each wheel (l. 1354): **toe doubled**.
- **Camber**: input angle of the tyre. Gain and pivot estimated by `pm_wishbone` (l. 540) on the raw PM. The caster acts only when steering (l. 3356).
- **Inner points**: absent.
- **Panhard**: the mean of the two settings gives the height of the rear roll centre (l. 1292–1306), where the rear lateral force applies (l. 3436–3449). The axle torque is approximated by ± shaft torque / track (l. 3335).
- Differences: **missing** and **approximated**.

### 4.5 Springs, `SpringRubber`, `Wedge`

**Rule.**
- **Springs.**
  - c_i = |vertical component of the strut's direction|; s_i = 1/c_i² if `AdjustSuspRates`, otherwise 1.
  - Strut stiffness k_i = Spring_i × SpringMult_i × s_i.
  - Free length L₀ = L_static + W_i/(k_c·s_i·c_i), with k_c = Spring × SpringMult + ½·k of the axle's third element.
  - Force = k·(L₀ − L) along the strut.
  - The **real motion ratio** is not a key: it comes out of the kinematics.
    - NSC front: about 0.93.
    - NSC rear, axle: 1 in heave; in roll, spring base / track ≈ 0.52/0.77, that is about 0.45 × the roll stiffness of a spring mounted at the wheel.
- **`SpringRubber`.** If the notch ≠ 0: k = k_base + m × value (m not identified), without recomputing the free length. Without effect on the installed files (a single notch).
- **`Wedge`** (`sub_56A130`): (value − previous value) × (−c_RL·`WedgePushrod`) is added to the free length of the **RL** spring. It is the rear left jacking nut; it changes the cross weight.

| Section | Key | n | Meaning | Default | Presence |
|---|---|---|---|---|---|
| wheel block | `SpringRange` / `Setting` | 3/1 | N/m | — | 128 (NSC upgrade at the rear) |
| wheel block | `SpringMult` | 1 | factor | 1.0 | 148 occurrences (NSC 0.70; upgrade 0.50) |
| wheel block | `PushrodSpindle` | 3 | m from the wheel centre, strut point on the carrier | (0, −0.1, 0) | 128 |
| wheel block | `PushrodBody` | 3 | m from the wheel centre, strut point on the body | (0, 0.2, 0) | 128 |
| wheel block | `SpringRubberRange` / `Setting` | 3/1 | N/m | — | 3 HDV |
| `[SUSPENSION]` | `AdjustSuspRates` | 1 | boolean | 1 | 32 (20 at 0) |
| `[GENERAL]` | `WedgeRange` / `Setting` | 3/1 | turns | — | 25 (NSC (−14.4; 0.48; 61)) |
| `[GENERAL]` | `WedgePushrod` | 1 | m per turn | 0 | 25 (NSC −0.000591) |

The 5 Esperante HDV write `SpringMult` twice, the second instead of `DamperMult` (ISI typo). The second wins and `DamperMult` is 1.

**Landmarks:** `sub_578840` (end), `sub_569000`, `sub_57F6F0`, `sub_569FE0`, `sub_56A130`. **Certainty:** strong, except the factor of `SpringRubber`.

**Port:**
- k = Spring × SpringMult × mr², with mr = cosine of the strut only if `AdjustSuspRates` = 0 (l. 1320–1332), in series with the tyre (l. 3284), applied vertically at the hub.
- No spring base nor kinematics: NSC axle about **2.2 times too stiff in rear roll**.
- `SpringRubber` and `Wedge` absent.
- Differences: **approximated** (spring), **missing** (wedge, rubber).

### 4.6 Dampers and garage rules

**Rule** (`sub_569000`, `sub_569150`).
- Coefficients × `DamperMult` × s.
- In compression: slow up to the strut speed s·`BumpStage2`, then fast, with continuity. In rebound, likewise with `ReboundStage2`.
- Zero threshold (default): everything is fast.
- The speed is **instantaneous**, drawn from the velocities of the two bodies at the strut's points.

**Garage rules, not physics** (`sub_5B53C0`, at the end of the reading of the HDV and at each modification):
- `ApplySlowToFastDampers` = 1: the fast **notch** takes the slow notch if the two ranges have the same number of notches (`sub_5B3670`).
- `LimitFastDampers` = 1 (default): as long as the fast value exceeds 1.0001 × the slow one, the modified notch is corrected (`sub_5B36A0`).
- `Symmetric`: left/right copy.

| Section | Key | n | Meaning | Default | Presence |
|---|---|---|---|---|---|
| wheel block | `SlowBumpRange` / `Setting`, `FastBumpRange` / `Setting`, `SlowReboundRange` / `Setting`, `FastReboundRange` / `Setting` | 3/1 | N·s/m | — | 128 |
| wheel block | `DamperMult` | 1 | factor | 1 | 108 |
| wheel block | `BumpStage2`, `ReboundStage2` | 1 | m/s | 0 | 128 |
| `[SUSPENSION]` | `ApplySlowToFastDampers` | 1 | garage rule | 0 | 32 (11 at 1, including the NSC) |
| `[SUSPENSION]` | `LimitFastDampers` | 1 | garage rule | 1 | 20 |
| `[GENERAL]` | `Symmetric` | 1 | garage rule | 1 | — |

**Certainty:** strong.

**Port:**
- Continuous slow/fast law, conforming (l. 3316–3323), but on a speed **by finite difference** (l. 3275).
- `ApplySlowToFastDampers` **adds** the slow one to the fast one (l. 1337–1340): NSC fast in compression 7,005 instead of 2,627, in rebound 21,015 instead of 7,005.
- `LimitFastDampers` ignored. Thresholds divided by mr without the factor s.
- Difference: **different**, strong for the NSC.

### 4.7 Bump stops and packers

**Rule.** Thresholds on the compression of the strut:
- compression: x_b = (BumpTravel + RH + δ_s − Packer)/√s;
- rebound: x_r = (ReboundTravel + RH + δ_s)/√s.

From the static position, the bump stop engages after **BumpTravel + RH − Packer** of wheel travel.
- Compression bump stop: (k_b + k_bm·e)·e + v·(c_b + c_bm·e), added only if it is positive.
- Rebound stop: same coefficients, added only if it is negative.
- NSC: 0.117 m of travel before the bump stop at the front; 0.229 and 0.279 m at the rear.

| Wheel block | n | Meaning | Default | Presence |
|---|---|---|---|---|
| `BumpTravel`, `ReboundTravel` | 1 | m | 0 | 128 |
| `BumpStopSpring` | 1 | N/m | 0 | 128 |
| `BumpStopRisingSpring` | 1 | N/m² | 0 | 128 |
| `BumpStopDamper` | 1 | N·s/m | 0 | 128 |
| `BumpStopRisingDamper` | 1 | N·s/m² | 0 | 128 |
| `PackerRange` / `Setting` | 3/1 | m | — | 128 (NSC: one notch at 0) |

**Certainty:** strong.

**Port** (l. 1348, 3327):
- threshold (|BumpTravel| − Packer)/mr, **without RH**: NSC 1 cm at the front and 2.5 cm at the rear;
- rising terms in d³ and d²·v instead of e² and e·v, without a sign limitation;
- `rebound_travel` read but **never used**;
- defaults −0.06 and 50,000 against 0.
- Differences: **different** (strong) and **missing**.

### 4.8 Anti-roll bars

**Rule.**
- Value v of the setting:
  - front (`sub_5AA2F0`): 0 if `AllowNoAntiSway` and v = 0;
  - otherwise v + Base if `SpringBasedAntiSway`, otherwise Rate₀·v^Rate₁ + Base;
  - rear (`sub_5AA350`): the same, without the `AllowNoAntiSway` test.
- K = ½ × value × a, with a = ½(1/c²_G + 1/c²_D) if `AdjustSuspRates`.
- Force ±K·(L_D − L_G) on the **strut lengths**, along the struts, active if both wheels are attached.
- `Base` is an added stiffness. The NSC comment ("diameter") is wrong for the exe.

| `[SUSPENSION]` | n | Default | Presence |
|---|---|---|---|
| `SpringBasedAntiSway` | 1 | 0 | 32 (15 at 1) |
| `AllowNoAntiSway` | 1 | 1 | 32 |
| `FrontAntiSwayBase`, `RearAntiSwayBase` | 1 | 0 | 15 / 25 |
| `FrontAntiSwayRate`, `RearAntiSwayRate` | 2 | (0, 0) | 31 / 31 |
| `FrontAntiSwayRange` / `Setting`, `RearAntiSwayRange` / `Setting` | 3/1 | — | 32 |

**Certainty:** strong.

**Port** (l. 1437–1455, 3330–3333):
- by diameter: / track², without the ½;
- by spring: **2 × the game**;
- `AllowNoAntiSway` on both axles;
- force at the hub, vertical.
- Difference: **different**, medium (strong for the 15 HDV by spring).

### 4.9 Third elements

**Rule.**
- Same law as §4.5 to §4.7 (spring, slow/fast dampers, bump stops), on one object per axle.
- Inputs: **mean compression of the two struts** and its speed.
- Without `SpringMult` or `DamperMult`.
- **Half** of the force is added to each strut.
- Active if a parameter is non-zero.

**Keys** (`[SUSPENSION]`, default 0, present in FBMW07 and FormulaIS only):
- `Front3rd` / `Rear3rd` + `BumpTravel`, `ReboundTravel`, `BumpStopSpring`, `BumpStopRisingSpring`, `BumpStopDamper`, `BumpStopRisingDamper`, `BumpStage2`, `ReboundStage2`;
- ranges and notches `…3rdPacker`, `…3rdSpring`, `…3rdSlowBump`, `…3rdFastBump`, `…3rdSlowRebound`, `…3rdFastRebound` (`Range` / `Setting`).

**Certainty:** strong; medium for the factor ½.

**Port:** **missing** (strong for FBMW07 and FormulaIS, nil for the NSC).

### 4.10 Application of the strut forces (`sub_576000`)

The force F (spring + damper + bump stops + bar + ½ third element) is applied along n: to the carrier at its strut point, to the body at its own. The corner must be active (wheel byte + 0x228, which the damage can cut). The computation is done at each evaluation, therefore twice per step.

**Port:** force applied at the hub, vertically. Difference: **different**.

### 4.11 Tank

**Rule** (`sub_575720`, `sub_572E80`).
- Anchor: middle of the rear wheels at the reference plane + `FuelTankPos`, in the body's frame.
- k = FTM₀·m and c = 2·FTM₁·√(k·m): isotropic 3D spring, of angular frequency √FTM₀ and damping ratio FTM₁. Reaction on the body.
- Mass: §2.3, updated at each step, aid penalties included (`spec_aides` §2).

| `[GENERAL]` | n | Meaning | Default | Presence |
|---|---|---|---|---|
| `FuelTankPos` | 3 | m from the middle of the rear axle, reference plane | — | 32 |
| `FuelTankMotion` | 2 | stiffness per kg; damping ratio | (560; 0.7) | 32 (150 to 560) |
| `FuelRange` / `Setting` | 3/1 | L at the start | — | 32 |

**Certainty:** strong.

**Port:** fixed point that serves the shares and the CG height (l. 1217, 1284–1288, 1390). No sloshing; 0.742 kg/L put on the body at 60 Hz; no 0.5 kg nor penalties. Difference: **missing** (body) and **approximated** (mass).

### 4.12 Steering

**Rule.**
- **Command**: `spec_reglages` B §5. L(v) as a half-cosine on `Steer Ratio Speed`, φ(v) = 1 − S·… with S = 0.95 × `Speed Sensitive Steering`, Opposite Lock, Steering Help. Rack f = u₁·L(v)/L_max, once per step of 1/360 s.
- **Geometry** (`sub_571F60`).
  - u = unit vector (upper ball joint − lower ball joint), at the upright ends of `f?_fore_upper` and `f?_fore_lower`, after the caster. P = upright end of `f?_steering`.
  - Gain G_i = |sin L_max|·[u × (P − upper ball joint)]_x.
  - The body point of the link moves in x by G_i·f.
- **Angle of each wheel**: it **results from the joints**, which gives Ackermann, bump steer from the suspension, camber and lift when steering. At small angles, the angle is about (sin L_max/L_max)·u₁·L(v).
- **Rack force** (difference of two joint reactions) and mean over 4 steps of the front lateral force: force feedback.

| Section | Key | n | Meaning | Default | Presence |
|---|---|---|---|---|---|
| `[CONTROLS]` | `SteerLockRange` / `Setting` | 3/1 | ° → rad; L_set = value, L_max = top of the range | — | 32 (NSC upgrade 10 or 30) |
| `[CONTROLS]` | `SteeringFFBMult` | 1 | force feedback | — | — |
| PM | bars `fl/fr_steering`, `f?_fore_upper`, `f?_fore_lower` | — | geometry | — | — |

**Landmarks:** `sub_571F60`, `sub_57BE30`, `sub_57EB80` (Mimic Steering). **Certainty:** strong.

**Port** (`player_steer` l. 3943):
- L(v), φ and Opposite Lock conforming.
- Angle u₁·L(v) **identical for both wheels**, computed once per call of 1/60 s (l. 3986).
- No Ackermann, bump steer nor pivot geometry; no Steering Help.
- Difference: **approximated** (weak to medium as long as there is no multibody).

### 4.13 Tyres

Common landmarks:
- reading: `sub_584DD0`, `sub_584160`, `sub_5831E0`;
- defaults: `sub_583AE0`; copy: `sub_583D80`;
- fitting: `sub_57AC20`;
- forces: `sub_56DD80`;
- lens: `sub_56C940`;
- curve: `sub_583A60`;
- load sensitivity: `sub_583FB0`; peak: `sub_5830F0`;
- after the step: `sub_571920`;
- pressure: `sub_569300`; puncture: `sub_569260`; wear grip: `sub_56C8B0`.

Overall certainty **strong**: disassembly, offsets and defaults are consistent between reader, constructor and fitting. The reservations are given per point.

#### 4.13.1 Reading of the TBC

**Rule.**
- **Two passes.** Counting of the `[SLIPCURVE]` and `[COMPOUND]`, exact allocation **without a cap**, then reading.
- **Wheel blocks.** The labels are `NONE:`, `FRONTLEFT:`, `FRONTRIGHT:`, `REARLEFT:`, `REARRIGHT:`, `FRONT:`, `REAR:`, `LEFT:` (FL + RL), `RIGHT:` (FR + RR) and `ALL:`.
  - The keys fill a record of 87 doubles.
  - At the next label, it is **copied into the wheels aimed at then reset to the defaults**.
  - Keys placed before any label are lost.
- **At the compound's level**: `Name`; `WetWeather` (flag without physical use); dry and wet means; an integer drawn from `Softness`, without a use found.
- **Fitting**: wheel i takes block i of the front compound (i ≤ 1) or of the rear one. The compounds come from `Front/RearTireCompoundSetting`; the brand, from `TireBrand` or from the GDB key `TireBrandOverride`.

**Port** (`default_tyre` l. 911, `load_tyres` l. 984):
- two half-compounds only: the per-corner blocks are lost (left/right radius offset of the three NSC06 TBC: 0.3535 against 0.3583 m);
- `LEFT:` and `RIGHT:` applied to both axles;
- no reset to the defaults between blocks;
- **`CURVE_MAX` = 4** (l. 14). The AE86 has 6 curves: `curve_index` (l. 885) returns curve 0 (`LatFront`) for `LongRearAccel` / `LongRearDecel`.
- Difference: **different**, strong.

#### 4.13.2 Keys of the TBC

| Section | Key | n | Meaning and unit | Exe default | Reading / fitting | Port |
|---|---|---|---|---|---|---|
| COMPOUND | `Name`, `WetWeather` | — | name; flag | —; 0 | — | `WetWeather` not read |
| wheel | `DryLatLong` | 2 | dry μ lat., long. | 1.3; 1.3 | — | default 1.1 |
| wheel | `WetLatLong` | 2 | wet μ | 1.0; 1.0 | stored as Dry − Wet | **not read** |
| wheel | `Radius` | 1 | m | 0.325 | — | radius of the 3D model at the contact |
| wheel | `RadiusRPM` | 1 | m per rpm | 4·10⁻⁶ (internal) | × 60/2π | read, not at the contact |
| wheel | `Width` | 1 | m | 0.365 | half-lens 0.45·W; step of the ground | **not read** |
| wheel | `SpringBase`, `SpringkPa` | 1, 1 | N/m; N/m per kPa | 50,000; 1,000 | — | default 40,000 |
| wheel | `Damper` | 1 | N·s/m, damper of the tyre | 500 | — | read, **unused** |
| wheel | `SpeedEffects` | 2 | S₀ (m/s), S₁ (N per m/s) | 0; 0 | — | ✓ (threshold S₀ > 1) |
| wheel | `LoadSensLat`, `LoadSensLong`, `LoadSens` | 3 | (slope 1/N, final mult., load N) | (−2·10⁻⁵; 0.1; 45,000) | cubic | quadratic |
| wheel | `LatPeak`, `LongPeak` | 3 | (peak at 0 N, peak at c, c in N) | (0.1; 0.2; 30,000) | half-cosine | linear |
| wheel | `PneumaticTrail` | 1 | m per N | 0 | — | **not read** |
| wheel | `HeatBasePeak` | 2 | (h₀, h₁) | (0.15; 0) | — | ✓ |
| wheel | `MinSpeed` | 1 | m/s | **13.0** | bounded ≥ 0.1 | **default 3.0** |
| wheel | `CamberLatLong` | 3 | (γ_peak in °, thrust × Fmax, long. loss at 90°) | (2.5°; 0.1; 0) | ° → rad | another law |
| wheel | `RollingResistance` | 1 | N·m per m of deflection | 1,000 | — | default 3,000 |
| wheel | `Heating`, `Transfer`, `HeatDistrib`, `AirTreadRate` | 2, 3, 2, 1 | thermals | (0.487; 0.01), (0.006; 0.004; 10⁻⁴), (0.18 rad; 36 kPa), 0.005 | GDB multipliers | own model |
| wheel | `WearRate`, `WearGrip`, `WearGrip1`, `WearGrip2` | 1, 8, 8, 8 | wear | `spec_reglages` D | × 3.2 | ✓ |
| wheel | `OptimumTemp`, `Temperatures` | 1, 2 | °C | 90; (90; 86.7) | + 273.16 | default (80; 20) |
| wheel | `OptimumPressure`, `OptimumPressureBase`, `OptimumPressureMult` | 2, 1, 1 | kPa; kPa per N | (139; 0) | — | Base and Mult not read |
| wheel | `GripTempPress`, `TempAndPressGrip` | 3, 2 | (cold, hot, pressure) | (0.9; 0.9; 0.6) | — | `TempAndPressGrip` not read |
| wheel | `Rim` | 4 | (radius m, stiffness, damper, speed of the sparks) | (0 → Radius/2; 750,000; 7,500; 3) | — | **not read** |
| wheel | `LatCurve`, `BrakingCurve`, `TractiveCurve` | name | curves | — | search case ignored | ✓ (4 curves at most) |
| wheel | `Softness`, `AIGripMult`, `AIPeakSlip`, `AITireModel`, `AIWear`, `AIPitThreshold` | 1 | without effect on the player / AI | 0.5; 1; 0.0625; −1; 10⁻⁸; 0.85 | — | AI |
| SLIPCURVE | `Name`, `Step`, `DropoffFunction`, `DATA:` | — | curve | `Step` 0.01, `Dropoff` 1.0 | rejected if `Step` ≤ 0, fewer than 3 points, or first point ≠ 0 | ✓ |

**Installed files** (196 blocks, 49 TBC).
- Only key present and not read: `AISens`.
- Read but absent everywhere: `WetWeather`, `OptimumTemp`, `OptimumPressureBase`, `OptimumPressureMult`, `TempAndPressGrip`, `AIPitThreshold`, and the labels `NONE:`, `ALL:`, `LEFT:`, `RIGHT:`.
- `MinSpeed`: only in the AE86.
- `WetLatLong`: absent from the AE86.

**Outside the TBC**:
- HDV wheel block `PressureRange` / `Setting` (kPa, cold pressure);
- `[GENERAL]` `TireBrand`, `Front/RearTireCompoundSetting`;
- GDB `*TireHeatMult`, `PlayerTireWear`, `TireBrandOverride`;
- PLR `Tire Wear Multiplier`.

#### 4.13.3 Slip curves

**Rule.**
- Between two points, **Hermite cubic** with centred tangents. At the first point, extrapolated tangent; at the last, **zero tangent**; beyond, constant.
- Normalisation by the **real maximum** of the cubic, of fractional abscissa X_p.
- Evaluation C(s ; s_p):
  - s ≤ s_p: X = X_p·s/s_p;
  - beyond: X = X_p·[1 + (s/s_p − 1)·(D + (1 − D)·s_p/(`Step`·X_p))].
  - D = `DropoffFunction`, **linear** blend.

**Port** (`finish_curve` l. 942, `curve_at` l. 2128):
- natural spline: initial slope about 8 % lower on `LatFront` of the AE86;
- normalisation at the largest data point;
- peak at a whole index;
- **geometric** drop f^(1−D), identical only for D ∈ {0 ; 1}.
- Difference: **different**, medium.

#### 4.13.4 Peak grip and load sensitivity

**Rule.**
- Fmax = μ(Fz, λ)·μ_s·Φ·Fz·[S₀/(S₀ + V) if S₀ > 0].
- μ = μ_T + λ(μ_L − μ_T), with μ_T = p_lat(min(Fz, c))·(Dry − w·(Dry − Wet)).
- p is a **cubic**: p(0) = 1, p′(0) = −|a|, p(c) = b bounded to [0 ; 1], p′(c) = 0, constant beyond.

**Port** (`load_sensitivity` l. 2161, l. 3397–3412):
- quadratic;
- lateral and longitudinal μ applied separately;
- no wet term;
- the cubic already exists for the AI (`ai_load_curve` l. 2174).
- Difference: **different**, weak.

#### 4.13.5 Slip peak

**Rule.**
- s_peak(F) = (a + b)/2 + (a − b)/2·cos(π·F/c) for F ≤ c, b beyond.
- F = Fz + S₁·V (`SpeedEffects[1]`).
- Blended peak: s_p = s_T + λ(s_L − s_T).

**Port** (`peak_slip` l. 2155): linear ramp, one peak per axis. Difference: **different**, weak to medium.

#### 4.13.6 Combined slip and force

**Rule.**
- **Frame of the contact.** C = centre of the wheel body; P = ground point; n = (C − P)/|C − P|; a = wheel axis; L = a × n normalised; T = n × L.
- **Slips.** s_L and s_T = velocities of the slip point (P − n·d/2, velocity of the wheel body, spin included) on L and T, divided by max(V, `MinSpeed`).
  - V = planar velocity of the hub.
  - s_T is the **sine** of the slip angle, not the tangent (correction of `spec_reglages` D §3.3).
- **Blend.** |s| = √(s_L² + s_T²); λ = |s_L|/(|s_L| + |s_T|).
- **Normalised force.** F̂ = F_T + λ(F_L − F_T), **all the curves at the same |s| and at the same s_p**.
  - Longitudinal curve: braking or traction according to the sign of the hub's longitudinal velocity and of s_L.
  - Below 1 m/s: continuous blend of the two.
- **Force.** F = −(s/|s|)·F̂·Fmax: **opposed to the raw slip vector**.
- **Stored quantities.**
  - g = min(1 ; K·F̂·s_p/|s|) (wheel + 0x15C), read by the ABS, the traction control and the automatic gearbox.
  - u_wear, for the wear and the heat.

**Port** (l. 3384–3430):
- sx = κ/peak_L and sy = sin α/peak_T normalised separately;
- one curve per axis;
- force not opposed to the slip;
- κ divided by |v_long|;
- velocity taken on the body.
- Difference: **different**, strong (braking in a corner, oversteer under acceleration).

#### 4.13.7 Camber

**Rule.**
- γ = arcsin(a·n), camber of the wheel body relative to the ground.
- **Additive thrust** P_γ = `CamberLatLong[1]`·Fmax·g·shape(γ): a sine up to γ_peak, then a cosine decrease up to 90°.
- Longitudinal force × (1 − |γ|·`CamberLatLong[2]`·2/π).
- **No grip gain.**
- Values: AE86 0.01; NSC 0.10; FBMW07 0.13.

**Port** (`camber_effect` l. 2189, l. 3351–3370): invented parabolic grip gain, and **`CAMBER_THRUST` 0.84** added to the steering angle (l. 38). γ comes from the port's geometry. Difference: **added and different**, strong.

#### 4.13.8 Pneumatic trail and self-aligning

**Rule.**
- The tangential force applies to the wheel body at the point P + L·(√g·`PneumaticTrail`·Fz). The self-aligning moment **emerges** from this lever arm, through the upright and the steering.
- The normal force applies at the centre of the wheel body.

**Port:** key not read. Lateral force applied at the roll centre (l. 3436–3449), no aligning torque. Difference: **missing**, medium (force feedback, yaw).

#### 4.13.9 `SpeedEffects`

**Rule:** S₀ reduces Fmax (S₀/(S₀ + V)); S₁ adds S₁·V to the load of the peak's computation only.

**Port:** conforming in substance (threshold S₀ > 1, body velocity). Difference: weak.

#### 4.13.10 `MinSpeed`

**Rule:**
- floor of the denominator of the slips;
- if V ≥ `MinSpeed`, the anchor is forgotten; below, its stiffness is × (1 − V/`MinSpeed`);
- default **13.0 m/s** (`sub_583AE0`, checked).

**Port:** `SLIP_MIN_SPEED` = 3.0 (l. 24): wrong default for 48 TBC out of 49. Difference: **different**, strong below 47 km/h (hairpins, starts, pits).

#### 4.13.11 Radius and width

**Rule.**
- Radius of the contact sphere r(ω) = `Radius` + `RadiusRPM`′·|ω|.
- Implicit kinematic radius r − d/2. Arm of the tangential force ≈ r − d.
- Half-width of the lens 0.45·W; step of the ground grid max(0.636·W ; 0.22) m.

**Port:** radius of the 3D model at the contact, without growth; `roll_radius` = `Radius` + `RadiusRPM`·|ω| without deflection (l. 1380, 3385); `Width` not read. Difference: **different**, medium (about 3 % on the rpm and the driving force).

#### 4.13.12 Vertical stiffness and damper, pressure

**Rule.**
- Fz = k·d − c·(v_C·n) + rim, with k = `SpringBase` + `SpringkPa`·P (recomputed at each step) and c = `Damper`. No force if Fz < 0.
- **Relative** pressure P = (P₀/T_dép)·T_carcass, P₀ = `PressureSetting`.

**Port** (l. 1364–1365, 2235–2236, 3283–3340):
- tyre **in series** with the suspension spring, without a wheel body;
- `Damper` unused;
- load along the body's up axis;
- absolute pressure (130 kPa at 20 °C give about 177 kPa at 80 °C, against about 157 in the exe).
- Difference: **different**, strong (wheel bounce, kerbs).

#### 4.13.13 Rim

**Rule:** below R_rim, spring + damper `Rim[1]`, `Rim[2]`; sparks beyond `Rim[3]` m/s if the material has `SPARKS`.

**Port:** absent. Difference: **missing**, weak (strong on a puncture).

#### 4.13.14 Rolling resistance

**Rule:** torque (`RollingResistance` + `RESISTANCE` of the material) × d, opposed to the rotation, linear below 1 rad/s.

**Port** (l. 3432): same sum, deflection estimated by load/stiffness. Difference: **approximated**, weak.

#### 4.13.15 Static grip anchor

**Rule** (completes `spec_integrateur` §3.6).
- **State**: point and date, saved and restored by the midpoint.
- **Forgotten** if:
  - V ≥ `MinSpeed`;
  - distance ≥ 3 cm;
  - |v_c| ≥ 5 m/s;
  - Fz < 0;
  - no contact.
- **Advance** of (r − d/2)·ω·Δt.
- **Stiffness** 75 m⁻¹·f·Fmax, with f = (1 − |v_c|/5)(1 − V/`MinSpeed`), reduced beyond 1.5 cm.
- **Damping** c = 2√(k·Fz), with the factors 0.4 and 0.1 on the two axes: **lat./long. attribution contradictory** between two readings (§7).
- **Cap** (1 + 0.1·f)·Fmax, which makes the anchor slide.

**Port:** absent for the player (it exists for the AI). Difference: **missing**, medium to strong at low speed. Depends on the midpoint and on `MinSpeed`.

#### 4.13.16 Wetness

**Rule:**
- w per wheel, according to the distance to the racing line (`sub_575890`, `sub_593F50`, `sub_5C1FC0`, globals `flt_B2455C` and `flt_B24560`);
- μ of the tyre dry → wet; μ_s of the material; heat exchange.

**Port:** no rain, `WetLatLong` not read. Difference: nil on a dry track.

#### 4.13.17 Thermals (after the step)

**Rule:** annex A of `spec_reglages` D, confirmed.
- Three zones and carcass.
- Rolling |ω|·H₀·d; sliding (1 − √min(u, 1))·Fz·μ_s²·H₁·K.
- Weights of the zones according to the camber and the pressure.
- Conduction towards the track in contact; convection towards the air according to the speed; zone–carcass exchange.
- Carcass bounded to [273.16 ; 546.32] K, then pressure and stiffness.

**Port** (`tyre_heat` l. 2230):
- a single temperature;
- fitted constants `TYRE_ROLL_HEAT`, `TYRE_SLIDE_HEAT`, `TYRE_COOL`;
- fixed 20 °C; no zones, no K nor GDB multipliers;
- computation in each pass.
- Difference: **different and added**, medium to strong (Φ, pressure, wear).

#### 4.13.18 Wear, puncture, total grip Φ

**Rule:**
- `spec_reglages` D §2–§4, confirmed.
- Puncture: `SpringBase` × 0.18, `Damper` × 4, Dry × 0.7, pressure min(P₀/4 ; 10 kPa).
- Φ = (1 − ½·g²)·WG, with g = min(1 ; G_T·|ΔT|/T_opt + g_P·|ΔP|/P_opt).

**Port:**
- `wear_mount` (l. 2252) and `wear_step` (l. 2335): faithful formula, but on the quantities of the port's tyre.
- Puncture: ×0.18 on the whole stiffness, ×4 on the rolling.
- Φ as a product of squares bounded to 0.3 (`tyre_condition` l. 2220): about 2 times too much loss for the same temperature gap.
- Difference: **different**, medium.

#### 4.13.19 TDF material

| Field | TDF key | Exe default | Use on the tyre's side |
|---|---|---|---|
| +8, +12 | `DRY`, `WET` | 0; stored as `DRY` − `WET` | μ_s = `DRY` − w(`DRY` − `WET`) |
| +16 | — | 0.65·`DRY` + 0.35 | AI grip |
| +20 | `RESISTANCE` | 0 | rolling resistance |
| +24 | `WEAR` | 1 | wear |
| +28, +32 | `BUMPAMP`, `BUMPWAVELEN` | 0; 2π/0.1 | relief: height + (`BUMPAMP`/4)(sin kx + sin kz) |
| +48 | `SPARKS` | 0 | rim sparks |
| +36, +40, +104, +112 | `SPRING`, `DAMPER`, `SINK`, `TOPSPEED` | 0; 0; 0; 1/max(v ; 1) | without a reader found |

**Port** (`track.c` l. 690–725):
- relief of double amplitude and of a different shape;
- `Sink` subtracted from the ground's height;
- default `DRY` 1.
- Difference: **different**, weak to medium.

#### 4.13.20 Wheel–ground contact

**Rule.**
- **Shape of the tyre**: a **lens**, intersection of two balls (radius r(ω), cut at ±0.45·W from the wheel plane).
- **Ground**: 4×4 grid of points **fixed in the world**; height of each point by a vertical ray from C.y + 0.1 m, relief of the material included (`sub_5541F0`, `sub_554130`); 18 triangles tested against the lens.
- **Contact**: the most penetrated triangle gives d, P and n (normal of an edge or of a vertex on the edges of a kerb); the material comes from the triangle under P.
- **Forces**: applied to the **wheel body**.
- A torn-off wheel produces none.

**Port** (l. 3249–3268, 3307–3312): a vertical ray under the hub (reach 0.3 m), radius of the 3D model, normal of the triangle, no lens, no wheel body. Difference: **different**, medium (kerbs, edges).

### 4.14 Aerodynamics

Landmarks: `sub_5765D0` (at each evaluation, therefore 2 times per step), `sub_568D30`, `sub_568EB0`, `sub_568E60`, `sub_56A250`, `sub_56A160` / `1B0` / `200`, `sub_568F50` / `FC0`, `sub_5A9960`, `sub_5A9B50`, `sub_5722A0`. Strong certainty, unless stated.

#### 4.14.1 Common frame

**Rule.**
- **Value of an aero setting**: v = min + step·notch. It enters a polynomial of the second degree:
  - front wing: setting No. 28;
  - rear wing: No. 29;
  - radiator: No. 30;
  - ducts: No. 31;
  - fenders: No. 10 and 11.
- **"Directional" element** (body, wings): table of 6 triplets (`Left`, `Right`, `Up`, `Down`, `Aft`, `Fore`) in u², chosen by the sign of each component of the velocity relative to the air, and a triplet `Rot` (−Rot·ω|ω|).
- **Yaw factor** on the lift of the wings, of the diffuser and of the fenders:
  - f(ψ) = [1 − S(1 − cos⁸ψ)]·P(ψ), with S = `*Sideways`;
  - P(ψ) = 1 + ½(M − 1)(1 − cos(πψ/ψ_p)) if ψ < 2ψ_p, otherwise 1, with (ψ_p, M) = `*PeakYaw`.
- **Application**: each force applies at the centre of its element, torque around the CG included. Coefficients in N/(m/s)².

**Port** (`step` l. 3473–3528):
- the body has the table and `Rot`;
- the wings have neither a table, nor `Rot`, nor the velocity at the point, nor yaw;
- **wings, radiator and ducts are read as the notch instead of the value** (l. 1413–1432, checked).
- Difference: **different**, strong.
  - NSC06, `RWRange=(55, 1, 16)`, notch 15: the game gives C_L = 0.44 − 0.008·70 = **−0.12**, the port **+0.32** (rear lift).
  - NSC radiator (`RadiatorRange=(100, −5, 21)`): 75 in the game against 5 in the port.
  - Also touches the Panoz ALMS and GTS, rF3 and all the `RadiatorRange=(100, …)`. The AE86 is not touched.

#### 4.14.2 Front wing `[FRONTWING]`

**Rule.**
- **Activation**: the wing acts only if `FWDragParams` was read and if it is not torn off.
- **Height h_FW**: height of its centre above the track, bounded to [0 ; `FWMaxHeight`].
- **Fore.y** = f(ψ)·(C_L(v) + `FWLiftHeight`·h_FW), with C_L(v) = l₀ + l₁v + l₂v².
- **Fore.z** = C_D(v).
- **Velocity** taken at the point, minus the wake.

| Key | n | Meaning | Default | Presence |
|---|---|---|---|---|
| `FWDragParams` | 3 | C_D(v); its presence activates the wing | 0 | 23 HDV; NSC by upgrade |
| `FWLiftParams` | 3 | C_L(v) | 0 | same |
| `FWDraftLiftMult` | 1 | wake on the lift velocity | 1.0 | 18 |
| `FWMaxHeight`, `FWLiftHeight` | 1, 1 | m; ∂C_L/∂h | 0 | — |
| `FWLiftSideways`, `FWLiftPeakYaw` | 1, 2 | S; (°, M) | 0; (0; 1) | 22 |
| `FWLeft`, `FWRight`, `FWUp`, `FWDown`, `FWAft`, `FWFore`, `FWRot` | 3 each | table, rotation | 0 | — |
| `FWCenter` | 3 | m from the middle of the front axle, reference plane | 0 | — |
| `FWRange` / `FWSetting` | 3/1 | setting | — | — |

`FWPeakYaw` (`HDV=` lines of the NSC) is **not** read by the exe.

**Port** (l. 1399–1435):
- **missing**: height, yaw, table, `Rot`, `FWDraftLiftMult`;
- `wing_off` set by the damage but not tested;
- **added**: default y = 0.3; wing active as soon as C_D or C_L ≠ 0.
- AE86: the game gives −0.23 + 0.3·h, weighted by the yaw; the port a fixed −0.23.

#### 4.14.3 Rear wing `[REARWING]`

**Rule:** like the front wing, without a height term. Centre = middle of the rear axle + `RWCenter`.

**Keys:** `RWDragParams` (activates the wing), `RWLiftParams`, `RWDraftLiftMult`, `RWLiftSideways`, `RWLiftPeakYaw`, `RWLeft` … `RWFore`, `RWRot`, `RWCenter`, `RWRange` / `RWSetting`. 27 HDV. `RWPeakYaw` (Rayzor) is not read.

**Port:** same differences as the front wing. The yaw factor is missing too: NSC `RWLiftPeakYaw=(3 ; 1,5)`, that is up to ×1.5 of downforce at 3° of yaw.

#### 4.14.4 Body `[BODYAERO]`, radiator, ducts

**Rule.**
- The velocity is that of the **CG** minus the wake.
- **Fore.y** = BodyFore.y + `BrakeDuctLift`·v_BD + `RadiatorLift`·v_R (+ damage).
- **Fore.z is rewritten**: `BodyDragBase` + `BrakeDuctDrag`·v_BD + `RadiatorDrag`·v_R + `BodyDragHeightAvg`·(h_F + h_R)/2 + `BodyDragHeightDiff`·|h_F − h_R| (+ damage).
- No yaw factor.
- The radiator also sets the engine cooling; the ducts, the cooling of the brakes.

| Key | n | Default | Presence |
|---|---|---|---|
| `BodyDragBase`, `BodyDragHeightAvg`, `BodyDragHeightDiff` | 1 | 0 | 32 |
| `BodyMaxHeight` | 1 | **0** (also bounds the diffuser) | 32 |
| `BodyLeft` … `BodyFore`, `BodyRot` | 3 | 0 | 32 |
| `BodyCenter` | 3 | 0, from the middle of the rear axle | 32 |
| `DraftBalanceMult`, `BodyDraftLiftMult` | 1 | 1.0 | 17 |
| `RadiatorDrag`, `RadiatorLift`, `RadiatorRange` / `Setting` | 1, 1, 3/1 | 0 | 32 |
| `BrakeDuctDrag`, `BrakeDuctLift`, `BrakeDuctRange` / `Setting` | 1, 1, 3/1 | 0 | 29 |

**Port** (l. 1228–1238, 1412–1421, 3477–3512):
- table and `Rot` conforming;
- heights taken at the wheels;
- radiator and ducts by notch;
- **added defaults**: `BodyMaxHeight` 0.2, `BodyDragBase` 0.4, centres at y = 0.3.
- Difference: **different**.

#### 4.14.5 Diffuser `[DIFFUSER]`

**Rule.** Active if `DiffuserBase` was read and if the car moves forwards.
- C = B₀ + B₁h_r′ + B₂h_r′² + `FrontHeight`·h_F + R₁r + R₂r², with:
  - h_r′ = min(h_R ; `Limits[1]`);
  - r = h_R − h_F − R₀, bounded to ±`Limits[2]`.
- **Stall** below `Limits[0]`, according to `DiffuserStall`.
- F = f(ψ)·C·v_d² along the y axis of the body, applied only if it is downforce.

| Key | n | Meaning | Default |
|---|---|---|---|
| `DiffuserBase` | 3 | B₀, B₁, B₂; its presence activates the diffuser | 0 |
| `DiffuserFrontHeight` | 1 | ∂C/∂h_F | 0 |
| `DiffuserRake` | 3 | optimal rake, R₁, R₂ | 0 |
| `DiffuserLimits` | 3 | stall height, max h_R, max rake | 0; +∞; +∞ |
| `DiffuserStall` | 2 | blend, loss | 0 |
| `DiffuserDraftLiftMult`, `DiffuserSideways`, `DiffuserPeakYaw`, `DiffuserCenter` | 1, 1, 2, 3 | — | 1; 0; (0; 1); 0 |

23 HDV.

**Port:** **missing** (`diffuser_add` l. 3629 acts on nothing). Difference: medium to strong. NSC: −150 to −250 N at 50 m/s, very sensitive to the rake.

#### 4.14.6 Fenders `[LEFTFENDER]` / `[RIGHTFENDER]`

**Rule:**
- active if `FenderCenter` was read;
- C_L(φ) and C_D(φ) quadratic in the flare value φ (settings No. 10 and 11);
- lift weighted by the yaw, drag in u_z²;
- at the centre of the fender.

**Keys:** `FenderCenter`, `FenderDragParams`, `FenderLiftParams`, `FenderSideways`, `FenderDraftLiftMult`, `FenderPeakYaw`, `FenderFlareRange` / `Setting`, as well as `Left/RightFenderFlareRange` / `Setting` of `[SUSPENSION]`. NSC only.

**Port:** **missing**. The garage's setting is without effect. Difference: weak to medium.

#### 4.14.7 Aero heights

**Rule:**
- h_F and h_R = means of the heights above the track of the **body points 0–1 and 2–3** (§4.19), relief included, bounded to [0 ; `BodyMaxHeight`];
- the front wing has its own height.

**Port:** wheel heights minus the deflection. Difference: **different**, medium.

#### 4.14.8 Effects of vertical and lateral velocity and of rotation

Triplets `Up` / `Down` / `Left` / `Right` and `Rot`, on the body and the wings. The wings and the fenders take the velocity at the point.

**Port:** body only. Difference: **missing** (wings).

#### 4.14.9 Slipstream (wake)

**Rule.**
- Table of the leader: 137 × 16 cells (`sub_462E50`), from `BaseDropoff`, `LeadingExponent`, `FollowingExponent`, `VehicleWidth`, `SideEffect`, `SideLeadingExponent`, `SideFollowingExponent`.
- These parameters come from the HDV's `[BODYAERO]`; otherwise from the RFM's `Drafting{}`; otherwise from the coded defaults 0.195; 2; 2; 1.9; 0.35; 2; 5.
- Two samples per follower (± 1 m), blended by `DraftBalanceMult`.
- The relative velocity and the "lift velocity" of the elements are reduced by it (`*DraftLiftMult`).

**Certainty:** medium (sign for the body and the diffuser, rate of `sub_45FA80`).

**Port:** **missing**. Nil effect in solo, strong in a pack (NSC ovals).

#### 4.14.10 Centres of pressure and intake term

**Centres:** all at the reference plane.
- Front wing and fenders: middle of the front axle + key.
- Rear wing, body, diffuser and `RamCenter`: middle of the rear axle + key.

**Intake term** (car + 0x2900): forward velocity at the point `RamCenter` − `RamDraftMult`·|wake|. It is read by the engine (§4.15.4).

**Port:**
- `FWCenter` already corrected;
- centres referred to the CG with fuel;
- intake term absent.

### 4.15 Engine

#### 4.15.1 Reading, restrictor plate, `[ENGINE]` of the HDV

**Rule.**
- The engine reader `sub_5AAD90` also reads the `[ENGINE]` section of the HDV.
- `Normal=` (without a plate) or `RestrictorPlate=` (if the GDB key `RestrictorPlate` is true) loads the file **at that place**. A key written before this line is overwritten by the file; written after, it wins.
- `RPMTorque`: points in order, without sorting.

**Keys of the engine file** (44 strings read):
- `SpeedLimiter`, `BoostEffects`, `BoostTorque`, `BoostPower`, `RamCenter`, `RamDraftMult`, `RamEffects`;
- `GeneralTorqueMult`, `GeneralPowerMult`, `GeneralEngineBrakeMult`, `TorqueCurveShift`;
- `FuelConsumption`, `FuelEstimate`, `EngineInertia`, `IdleThrottle`, `IdleRPMLogic`;
- `LaunchEfficiency`, `LaunchVariables`, `LaunchRPMLogic`;
- `RevLimitLogic`, `RevLimitAvailable`, `RevLimitRange` / `Setting`;
- `LifetimeEngineRPM`, `LifetimeOilTemp`, `LifetimeAvg`, `LifetimeVar`;
- `OnboardStarter`, `StarterTiming`;
- `OptimumOilTemp`, `CombustionHeat`, `EngineSpeedHeat`, `OilMinimumCooling`, `OilWaterHeatTransfer`, `WaterMinimumCooling`, `RadiatorCooling`;
- `RPMTorque`, `EngineEmission`, `EngineSound`, `EngineBoostRange` / `Setting`, `EngineBrakingMapRange` / `Setting`.

**Present in the files but not read:** `RamDraftEffect` (12 engines), `EngineMapRange` / `Setting` (27).

**Port:**
- `load_files` (l. 1684) always loads `Normal`: no plate;
- `load_engine` (l. 732) does not see the keys of the HDV's `[ENGINE]` (for example `SpeedLimiter=0` in 9 HDV).
- Difference: **missing**.

#### 4.15.2 Torque curve, engine braking, inertia

**Rule.**
- **Table** (`sub_5A9E80`): one entry every 8 rad/s up to 2·ω_last, with T₀ (throttle closed) and D = T₁ − T₀, interpolated and **extrapolated linearly**.
- **Torque** (`sub_56C800`): T(γ) = T₀ + γ(T₁·M − T₀) + γ(ω/8)·P, with M = boost × ram and P the power term.
- **Near 0 rad/s**: ramp on the closed-throttle part below 2 rad/s.
- **Rate**: rpm at the start of the step.
- **Reaction** on the body.
- **Inertia**: `EngineInertia` alone.
- **Engine braking map**: `spec_reglages` A.2.

**Port** (`torque_at` l. 2105): direct interpolation, value frozen beyond the points, no ramp; default `EngineInertia` 0.2 added. Difference: weak.

#### 4.15.3 General multipliers and `TorqueCurveShift`

**Rule**, at the preparation:
- ω′ = ω/`TorqueCurveShift`;
- `GeneralEngineBrakeMult` acts on the negative torques;
- `GeneralTorqueMult` and `GeneralPowerMult` act through a Gaussian bell around the rpm of maximum power.

Present only in the upgrades (about 100 lines `HDV=…*=` each).

**Port:** **missing**. Depends on §3.3.

#### 4.15.4 Boost and ram effect

**Rule.**
- **Boost**: torque × (1 + b·`BoostTorque`); + γ·ω·b·`BoostPower`; limiter + b·`BoostEffects[0]`; fuel × (1 + b·`BoostEffects[1]`); wear × (1 + b·`BoostEffects[2]`). b = notch, −1 without a setting. FBMW07 and Form06 only.
- **Ram**: torque × (1 + `RamEffects[0]`·v_r), power `RamEffects[1]`, fuel `[2]`, wear `[3]`. 12 engines, effect of about 0.2 %.

**Port:** **missing**. Difference: weak.

#### 4.15.5 Idle, rev limiter, starter

**Rule.**
- **Idle** (`sub_577170`): if ω < idle₁, γ ← max(γ ; `IdleThrottle`·bound((idle₁ − ω)/(idle₁ − idle₀))). No hysteresis. Defaults `IdleThrottle` 1.0 and `IdleRPMLogic` (100; 200) rad/s.
- **Limiter**: γ ← min(γ ; max(0 ; (ω_lim + L/2 − ω)/L)), with ω_lim = setting + boost and L = `RevLimitLogic` (default 150 rpm).
- **Stall** at ω ≤ idle₀/128.
- **Automatic start** according to `OnboardStarter`, in neutral or with the clutch down, after the delay `StarterTiming` (default (1.4; 0.4; 1.5) s).

**Port:**
- idle with an added hysteresis and `IdleThrottle` > 1 × 0.01;
- limiter as a product;
- `phys_starter` instantaneous.
- Difference: weak.

#### 4.15.6 Launch control

**Rule:**
- state machine car + 0x293C;
- arming in neutral below 2 m/s if `LaunchEfficiency` ≠ 0;
- throttle window `LaunchRPMLogic`;
- clutch computed on Σ(r·Fmax of the driven wheels)·`LaunchEfficiency`/(ρ₁·`ClutchTorque`);
- traction control forced to `LaunchVariables` & 3.

FBMW07 and Form06 only.

**Port:** **missing** for the player. Difference: medium on these two cars.

#### 4.15.7 Heat, fuel

**Rule:** PORTING "Engine heat" and `spec_reglages` D §7, confirmed.
- Oil and water (`OptimumOilTemp`, `CombustionHeat`, `EngineSpeedHeat`, `OilMinimumCooling`, `OilWaterHeatTransfer`, `WaterMinimumCooling`, `RadiatorCooling`).
- Fuel `FuelConsumption`·γ·|ω|·(boost)(ram) × multipliers.
- Mass carried by the tank.

**Port:** `engine_heat` (l. 2808) and `engine_output` (l. 2866) conforming, but computed in each pass; no boost nor ram. Difference: weak.

#### 4.15.8 Life and failure of the engine

**Rule:**
- initial life `LifetimeAvg` + `LifetimeVar`·N(0, 1);
- consumed at each step according to 2^((ω − ω_ref)/ω_½) and 2^((T_oil − T_ref)/T_½) (`LifetimeEngineRPM`, `LifetimeOilTemp`);
- at 0: outright failure (throttle cancelled) or partial failure (jerks);
- PLR option `Failure Rate` (0: infinite life and no wear of the brakes).

**Port:** **missing** (`engine_dead` comes only from the hits). Difference: medium in a long race or when over-revving.

### 4.16 Transmission

#### 4.16.1 Clutch and input shaft

**Rule.**
- Capacity `ClutchTorque`·(1 − c)·(1 − c_s), in the 6×6 system.
- **`ClutchInertia` is the inertia of the input shaft, on the gearbox's side.** This contradicts PORTING l. 436, which holds only for the engaged clutch.
- Automatic clutch: c = 1 in neutral or below idle₀, ramp between idle₀ and idle₁, otherwise the pedal. Progressive engagement `ClutchEngageRate` only at the start (1st after N, or reverse).
- **Friction of the shaft** = `ClutchFriction` (× 0.35 in neutral), linear up to 2 rad/s.
- **Synchro** ±`BaulkTorque` as long as the shaft does not turn at the speed of the wheels.

| `[DRIVELINE]` | n | Meaning | Default | Presence |
|---|---|---|---|---|
| `ClutchTorque` | 1 | N·m | — | 32 |
| `ClutchInertia` | 1 | kg·m², input shaft | — | 32 |
| `ClutchFriction` | 1 | N·m, friction of the shaft | — | 32 (7.4 to 25) |
| `ClutchEngageRate` | 1 | /s, start | 0.5 | 31 |
| `ClutchWear` | 1 | not implemented | — | 32 |
| `BaulkTorque` | 1 | N·m, synchro | — | 32 |

**Port** (`driveline` l. 2932–2953):
- `lock_torque` as Δω/h;
- `ClutchInertia` on the engine's side;
- **`DRIVELINE_EFFICIENCY` 0.95** instead of `ClutchFriction` (on the AE86, 12.5 N·m constant, that is 7 % at maximum torque, which also brake when lifting off);
- target 0/1 × `CLUTCH_RATE_SCALE` 2.5;
- no rpm logic nor clutch pedal.
- Difference: **different and added**, strong.

#### 4.16.2 Gearbox, shifts, semi-automatic

**Rule.**
- **Gearbox file**: PORTING "Gear and final drive ratios". Resampling if the number of `GearNSetting` differs from `ForwardGears`.
- **Shift**: neutral during `Up/DownshiftDelay`, engagement, then synchro `BaulkTorque`.
- **Semi-automatic** (`SemiAutomatic` = 1, default; AE86, FBMW07, Form06):
  - downshift: γ ≥ `DownshiftBlipThrottle` if r* > ω;
  - upshift: γ ≤ `UpshiftLiftThrottle` if r* < ω;
  - after the engagement, c_s = 1 − t/`ClutchTime`;
  - end of the shift at the synchronisation.
- **Other gearboxes**: the same if Auto Lift / Auto Blip (`spec_aides` §9.3).

| `[DRIVELINE]` | Default | Presence |
|---|---|---|
| `GearFile`, `ForwardGears`, `Gear1..7Setting`, `ReverseSetting`, `FinalDriveSetting`, `AllowGearingChanges`, `AllowFinalDriveChanges` | —; locks 1 | 32 |
| `UpshiftDelay`, `DownshiftDelay` | 0.1 s | 32 |
| `UpshiftClutchTime`, `DownshiftClutchTime` | 0.2 s | 32 |
| `UpshiftLiftThrottle` | **0** | 12 |
| `DownshiftBlipThrottle` | 1.0 | 32 |
| `SemiAutomatic` | **1** | 32 |
| `AllowManualOverride` | 1 | 32 |
| gearbox file: `ratio`, `bevel` | (30; 42) | 21 |

**Port** (`request_gear` l. 3886, `integrate` l. 3979–4004):
- after engagement, clutch at 0 then a ramp of about 0.5 s (AE86) instead of an immediate engagement with synchro;
- blip only with Auto Clutch;
- no lift.
- Difference: **different**, strong (acceleration at each upshift).

#### 4.16.3 Automatic gearbox (aid `Shift Mode`)

**Rule.**
- **Upshift** at U = `UpshiftAlgorithm[0]`·ω_lim (or an absolute value).
- **Downshift** per gear: D_k = max(idle₁ ; U·(ρ_k/ρ_{k−1})·f_k), with f_k drawn from `DownshiftAlgorithm`.
- Grip thresholds `Auto(Up/Down)shiftGripThresh` on wheel + 0x15C.
- Automatic shifts N → 1 and 1 → N.

| `[CONTROLS]` | Default | Presence |
|---|---|---|
| `UpshiftAlgorithm` | (0.975; 0) | 14 |
| `DownshiftAlgorithm` | (0.91; 0.8; 0.6) | 14 |
| `AutoUpshiftGripThresh`, `AutoDownshiftGripThresh` | 0.63 | 32 |

**Port** (`gear_input` l. 3900): own thresholds, defaults 0.6. The game's algorithm already exists on the AI's side (`ai_upshift_rpm` l. 5159, `ai_downshift_rpm` l. 5179). Difference: **different**, medium with the aid.

#### 4.16.4 Differential

**Rule** (`sub_573720`, at each stage).
- **Locking torque**: L = P·Δ + sign(Δ)·(c_A·|A| + Pre), with:
  - Δ = left–right gap **predicted** over h/2;
  - A = torque of the axle (previous stage);
  - P = setting × `DiffPumpTorque`;
  - c_A = `DiffPower` under traction, `DiffCoast` when coasting;
  - Pre = `DiffPreload`.
- ∓L/2 per wheel, **brought back so as not to invert Δ**.
- **4WD**: a quarter per wheel, split correction `RearSplit`, three differentials (centre, front, rear) with `Pump/Power/Coast/Preload4WDEffect`. The centre one is released by the handbrake (`Handbrake4WDRelease`).

| Key | n | Default | Presence |
|---|---|---|---|
| `DiffPumpTorque` | 1 | 200 | 32 |
| `DiffPump`, `DiffPower`, `DiffCoast`, `DiffPreload` (`Range` / `Setting`) | 3/1 | — | 32 |
| `RearSplitRange` / `Setting` | 3/1 | — | 6 |
| `WheelDrive` | text REAR / FOUR / FRONT | REAR | 32 |
| `Pump4WDEffect`, `Power4WDEffect`, `Coast4WDEffect`, `Preload4WDEffect` | 3 | (1, 1, 1); 0; 0; 0 | 6 |
| `[CONTROLS]` `Handbrake4WDRelease` | 1 | 2.0 | 3 |

**Port** (`diff_lock_cap` l. 2209, l. 2976–2982):
- "per gear" cap + (I/h)·Δω: it is the **AI's model** (`spec_ai_physics` §2.6); PORTING l. 430–434 is to be corrected;
- 4WD without a differential.
- Difference: **different**, strong (corner entry and exit).

### 4.17 Brakes

#### 4.17.1 Command, bias, handbrake

**Rule** (end of `sub_57BE30`):
- front (1 − r)·p·B, rear r·p·B (`RearBrake`, `BrakePressure`);
- handbrake hb·`HandbrakePress` on both rear wheels;
- Stability Control, then ABS;
- torque per wheel = command × `BrakeTorque` × fading + `FrictionTorque`, fixed for the step;
- a detached wheel cuts the brakes of the axle;
- brake held in neutral at the start.

| Key | n | Presence |
|---|---|---|
| wheel block `BrakeTorque`, `FrictionTorque` | 1 | 32 |
| wheel block `BrakeTorqueAI` | 1 | 3 (AI) |
| `[CONTROLS]` `RearBrakeRange` / `Setting`, `BrakePressureRange` / `Setting`, `HandbrakePressRange` / `Setting` | 3/1 | 32 |
| `[CONTROLS]` `OnboardBrakeBias` | 1 (default 1) | 32 |

**Port:** conforming structure; handbrake taken on `REARLEFT`; no loss with a detached wheel nor holding. Difference: weak.

#### 4.17.2 Temperature, wear, fading, inertia, failure (`sub_569330`, after the step)

**Rule.**
- **Temperature**: dT/dt = [`BrakeHeating`·e₀·P + (T_a − T)·(`BrakeCooling[0]`·e₀ + (`BrakeCooling[1]` + `BrakeDuctCooling`·duct)·e₀·v)]/e, with:
  - P = |ω| × useful torque;
  - T_a = mean of air/track;
  - e = thickness, e₀ = that of the last notch.
- **Wear** ∝ P·T³·`BrakeWearRate`/T_mid³.
- **Fading**: 1 in [T_min ; T_max], cosine on each side, **floor 0.5** beyond `BrakeResponseCurve` (cold; T_min; T_max; hot). Otherwise the bounds come from `BrakeOptimumTemp` ± `BrakeFadeRange`.
- **Failure** at the thickness `BrakeFailure`.
- **Wheel inertia** = `SpinInertia` + `BrakeDiscInertia`·e.

| Wheel block | n | Presence |
|---|---|---|
| `BrakeOptimumTemp`, `BrakeFadeRange` | 1 | 14 |
| `BrakeResponseCurve` | 4 (°C) | 18 (AE86 included) |
| `BrakeHeating`, `BrakeCooling`, `BrakeDuctCooling` | 1, 2, 1 | 32 |
| `BrakeDiscRange` / `Setting`, `BrakeDiscInertia`, `SpinInertia` | 3/1, 1, 1 | 32 |
| `BrakeWearRate`, `BrakeFailure` | 1, 2 | 32 |
| `BrakeGlow` | 2 (visual) | 17 |
| `BrakePadRange` / `Setting` | not implemented | 32 |
| `SpinInertiaAI` | AI | 6 |

**Port** (l. 1367–1379, 3285–3291, 3464–3468):
- fading 1/(1 + d⁴) only if `FadeRange` > 1: the AE86 and 17 other HDV have **no fading**;
- ambient 20 °C;
- ducts not tied to the speed;
- no scale of thickness, of wear nor of failure;
- inertia conforming.
- Difference: **different**, medium to strong.

### 4.18 Driving aids (what touches the physics)

Detail: `spec_aides.md`. Order in `sub_57BE30`: `spec_aides` §12.

| Aid | The game's rule (summary) | Keys | Port |
|---|---|---|---|
| ABS | `ABS4Wheel`=1: factor per wheel bound(g·A₀ + A₁); `ABS4Wheel`=0 (AE86): single factor drawn from the min of the 4 wheels; level `ABSLevel[0/1]`; forced to level 2 by Stability or Brake Help | `ABS4Wheel` (1), `ABSGrip` (1; 0.2), `ABSLevel` (0.3; 0.9) | wheel by wheel, only if sx < 0; no forcing: **different** |
| Traction control (`Throttle Control`) | f = bound(ḡ_driven·`TCGrip[0]` + `[1]`); level 1 `[0]`, level 2 **mean**, level 3 `[1]`; neutralised by `TC Override` | `TractionControlGrip`, `TractionControlLevel` | levels 2 and 3 = `[1]`: **different**, weak |
| Stability Control | differential braking ±k and throttle floor (`spec_aides` §5) | — | **missing** |
| Spin Recovery | yaw torque ±19,000 − 1,100·r N·m below 2 m/s (`spec_aides` §6) | — | **missing** |
| Steering / Brake Help, Autopit | `spec_aides` §3, §4, §7 | — | **missing** |
| Speed limiter | γ ≤ (V_p − v_engine)/k, in gear; availability `SpeedLimiter` | `SpeedLimiter` (engine or the HDV's `[ENGINE]`) | all or nothing, on the body's speed (`race.c`): **different**, weak |
| Weight penalty | `[AIDPENALTIES]` × `Mass`, in the tank (`spec_aides` §2) | `TC`, `ABS`, `Stability`, `Autoshift`, `Steering`, `Braking`, `Clutch`, `Invulnerable`, `Opposite`, `SpinRecovery`, `AutoPit`, `AutoLift`, `AutoBlip` | **missing** |
| Push of the mechanics | without fuel, in the lane, (8 − v)·93.75 N·γ (`spec_aides` §10) | PLR `Pitcrew Push` | **missing** |
| Invulnerability | spares the damage | PLR | present |

### 4.19 Body–ground and body–scenery contacts, feelers, jacks

**Body points against the ground** (`sub_575890`, preparation `sub_57F6F0`).
- **Frame of the 12 points**:
  - without an `Undertray%02d` key: points 0–1 relative to the middle of the front axle, 2–3 to the rear axle, 4–11 to the middle of the wheelbase;
  - with at least one `Undertray%02d` key: all relative to the middle of the wheelbase.
- Default of each point: (0; 0.1; 0).
- **Penetration**: height by ray, relief of the material included. If it is negative:
  - F_n = |k|·penetration − |c|·(v·n);
  - F = F_n·(n − μ·μ_mat·v_t/max(1 ; |v_t|)) at the point.
- Points 0–3 also give the aero heights (§4.14.7).

| `[GENERAL]` | n | Default | Presence |
|---|---|---|---|
| `FLUndertray`, `FRUndertray`, `RLUndertray`, `RRUndertray` | 3 | (0; 0.1; 0) | 5 |
| `Undertray00` … `Undertray11` | 3 | same; a single key switches the frame | 27 |
| `UndertrayParams` | 3 | **(385,000; 17,500; 2.0)** | NSC: absent |

**Body–scenery contact at 13 points:** `spec_integrateur` §3.2 (150,000 N/m, 25,000 N·s/m, friction 0.5). It exists only if the constant `byte_752F5C` is true; otherwise the walls go through the pass at 40 Hz (`spec_contact`).

**Feelers:**
- `FeelerFlags`;
- **`FeelersAtCGHeight` (default 1**, and not 0 as in `spec_contact` l. 105);
- 13 `Feeler…`;
- `CollisionBodyChecksum`;
- `FeelerOffset` is not read by the exe.

**Pit jacks:** 4 springs of 160,000 N/m and 6,500 N·s/m (`sub_56B0D0`, `sub_596180`), lift from 0 to 0.096 m in 0.6 s, side by side.

**Port:**
- `undertray_contact` (l. 2998) reads only `FL/FR/RL/RRUndertray`, with a default of 0: **the NSC has no body–ground contact** and the AE86 has its points badly placed. Vertical force only.
- `body_contacts` (l. 3042): wall spring 1.5·10⁷ and critical damping, **added**.
- Jacks absent.
- `load_feelers`: default 0 and `FeelerOffset` **added**.
- Differences: **different** and **added**, medium.

### 4.20 Physical damage

**Reading** (`sub_5A8C90`, `[PHYSICAL]`, file `DamageFile` looked for from the HDV; defaults `sub_5A8B60` almost all at **0**):

| Key | Default |
|---|---|
| `RadiusAdd`, `RadiusMult`, `RadiusMax`, `Engine`, `AeroDiv`, `AeroMin`, `VertMult` | 0 |
| `FrontWing` / `RearWing` + `Detach`, `Random`, `Pos`, `MassInertia`, `CollParams` | 0; (10; 1; 1; 1); (2,500; 60; 0.7) |
| `TireCutDull` | (8,000; 0.3) |
| `TireCutSharp` | (1,000; 0.6) |
| `WheelBend`, `WheelDetach`, `WheelRandom` | 0 |
| `Wheel%dMassInertia`, `Wheel%dCollParams` | like the wings |
| `FL/FR/RL/RRSuspIns` | text |
| `Part%d` (0 to 11) `Detach`, `Random`, `Pos`, `MassInertia`, `CollParams` | 0, then like the wings |
| `RadiatorCoverInstance`, `DeactivateInstance`, `ActivateInstance` | text |
| `WallSkidThresh` | 3.4·10³⁸ |

- Not read by the physics but present: `FL/FR/RL/RRSuspConn` (read by the graphics, `sub_58F0A0`: the suspensions drawn along with the wheels, `spec_circuits.md` §11.4), `Part12*` (AE86).
- With the exe, a file without `Engine` breaks the engine at the slightest hit.

**Effects** (`sub_5A5250`, at 40 Hz per contact record; `spec_contact` §11):
- **Aero**: +0.23x on the base lift and +0.18x on the drag (with caps) of the wing, of the body or of the diffuser, according to the zone of the hit.
- **Torn-off wings**: their force stops.
- **Radiator cover lost**: the radiator setting changes (drag, lift, cooling).
- **Wheel**:
  - buckled: toe and camber up to 5° applied **to the geometry** (`sub_5728A0`);
  - torn off: removed from the physics (`sub_57B3F0`);
  - punctured (`sub_569260`).
- **Engine**: life at 0 if the impulse exceeds `Engine` and `Failure Rate` ≠ 0.
- **Suspension**: corner deactivated (wheel byte + 0x228).

**Port:**
- `load_damage` (l. 1587): defaults of the `damage.ini`, **added**.
- `aero_damage` and `apply_impact` (l. 3577–3637) conforming on the aero.
- Torn-off wing still lifting.
- Radiator cover without effect.
- Buckle on the tyre with a random sign **added**.
- Torn-off wheel: `w->x = −0,1`, engine killed even if `Failure Rate` = 0.
- Cumulation over the duration of the contact (`spec_contact`).
- Difference: **different**, medium after a hit.

### 4.21 Random end-of-race failures (end of `sub_581500`)

**Rule.**
- **A single failure per race**, drawn at each step.
- In the last 4 minutes or the last 3 laps.
- Conditions: above 25 m/s, without Steering or Brake Help, after 6 km and 299 s.
- Cases, drawn by `rand()` % 4:
  - 0: engine failure;
  - 1: failure of the front right disc;
  - 2: rear right tyre (puncture likely);
  - 3: loss of the highest gear.

**Certainty:** medium (globals not identified).

**Port:** **missing**. Difference: weak.

### 4.22 Head of the driver

See `spec_reglages` C §3. A body of the system, integrated at the midpoint, without reaction on the car. Keys of `HeadPhysics` (16): `HeadMass`, `HeadInertia`, `MinPos`, `MaxPos`, `MinOri`, `MaxOri`, `Spring` (`SLIDING`, `NORMAL`, `FREEDAMPING`), `SpringDir`, `SpringHead`, `SpringBody`, `SpringCollLen`, `SpringParams`, `SpringSquared`.

**Port:** `head_step`, once per pass. Difference: without effect on the driving.

---

## 5. Summary of the keys

| Reader (landmark) | Distinct key strings | Remarks |
|---|---|---|
| HDV `sub_5AB930` | ≈ 330 | of which about 70 without the player's physics: pit menu (≈ 33), AI (14), lines of the `.SVM` (≈ 8), garage. The aid penalties (13) touch the mass |
| Wheel block `sub_5A9470` | 52 | × 4 blocks |
| Engine `sub_5AAD90` | 44 | + the HDV's `[ENGINE]` |
| TBC `sub_584160` + curve `sub_5831E0` | 56 + 5 | wheel labels included |
| PM `sub_636BF0` + names `sub_5697F0` | 12 + 15 | |
| Gearbox `sub_5B3040` | 2 | `ratio`, `bevel` |
| Head `sub_56D3D0` | 16 | |
| Damage `sub_5A8C90` | 37 patterns | `Wheel%d…`, `Part%d…` |
| VEH, upgrades, TDF, GDB, PLR | ≈ 60 | §3.2 |

**Keys present in the installed files but not read by the exe** (do not implement them):
- `AISens` (TBC);
- `RamDraftEffect` and `EngineMapRange` / `Setting` (engines);
- `FWPeakYaw` and `RWPeakYaw` (`HDV=` lines);
- `FeelerOffset`;
- `FL/FR/RL/RRSuspConn` and `Part12*` (damage);
- `AICornerReductionBase` (`spec_hdvkeys`).

**Keys read but without physical effect on the player:**
- `CGOffsetX` ("NOT IMPLEMENTED");
- `ClutchWear`;
- `BrakePadRange` / `Setting`;
- `Softness`, `WetWeather`;
- `RevLimitAvailable` (garage);
- `FuelEstimate`;
- `EngineEmission`, `EngineSound`, `BrakeGlow`;
- `SteeringFFBMult` (force feedback);
- the AI keys.

**Keys read but absent from all the installed files:**
- PM: `vel`, `rot`, `[HINGE]` alone;
- TBC: `OptimumTemp`, `OptimumPressureBase`, `OptimumPressureMult`, `TempAndPressGrip`, `WetWeather`;
- engine: `RamDraftMult`;
- `FenderDraftLiftMult`, `FenderPeakYaw`;
- `GeneralTorqueMult`, `GeneralPowerMult`, `GeneralEngineBrakeMult`, `TorqueCurveShift` (present only in the upgrades).

**Constructor defaults that count in practice.** When a key is missing, the port must take the game's default, not its own:
- `MinSpeed` 13.0 (48 TBC);
- `UndertrayParams` (385,000; 17,500; 2.0) (NSC);
- `UpshiftLiftThrottle` 0 (20 HDV);
- `SemiAutomatic` 1;
- `BodyMaxHeight` 0;
- `FeelersAtCGHeight` 1;
- values of the damage file at 0.

---

## 6. Synthesis of the differences and porting order

### 6.1 Differences ranked by probable effect on the driving

**Phases** (§6.2): P0 reading of the files, P1 local laws, P2 integrator, P3 multibody, P4 annexes.

**Nature**:
- "durable": stays true after the multibody;
- "provisional": phase 3 replaces it.

**Strong effect**

| # | Difference (§) | Cars touched | Phase | Depends on | Nature |
|---|---|---|---|---|---|
| 1 | `HDV=` lines of the upgrades, `trackconfig` / `vehicleconfig` not applied (§3.3) | NSC (front wing, tyres, engine, brakes, track setting), Panoz, Rhez | P0 | #3 | durable |
| 2 | Aero settings (wings, radiator, ducts) taken as the notch instead of the value (§4.14.1) | NSC (+0.32 of rear lift instead of −0.12), Panoz, rF3 | P0 | — | durable |
| 3 | Line reader: first occurrence instead of the last, section not closed by an empty line, no operators `*=`…, PM case-sensitive (§3.1) | all with upgrades; GTR1 | P0 | — | durable |
| 4 | `CURVE_MAX` = 4: the 6 curves of the AE86 truncated, the driven rear on the front lateral curve (§4.13.1) | AE86 | P0 | — | durable |
| 5 | Default `MinSpeed` 3 instead of 13 m/s (§4.13.10) | 48 TBC out of 49 | P0 | — | durable |
| 6 | Compression bump stop without RH, no rebound stop, wrong rising laws (§4.7) | all; NSC bump stop after 1 cm | P1 | — | durable thresholds, provisional point of application |
| 7 | `ApplySlowToFastDampers` added instead of copying the notch; `LimitFastDampers` ignored (§4.6) | 11 HDV including the NSC (fast ×2.7 to 3) | P0 | — | durable (garage rule) |
| 8 | `CGRight` mirrored (§4.2) | all with `CGRight` ≠ 0.5 (NSC on an oval) | P0 | — | durable |
| 9 | Combined slip, force not opposed to the slip, separate μ and peaks (§4.13.4–4.13.6) | all | P1 | — | durable |
| 10 | Camber: `CAMBER_THRUST` 0.84 and grip gain invented instead of the `CamberLatLong` thrust (§4.13.7) | all | P1 | real γ in P3 | durable |
| 11 | Re-engagement after a shift (ramp of about 0.5 s) instead of the engagement + synchro `BaulkTorque` + semi-auto c_s; no lift (§4.16.1–4.16.2) | all, above all semi-auto (AE86, formulas) | P1 | exact locks in P2 | durable |
| 12 | `DRIVELINE_EFFICIENCY` 0.95 instead of `ClutchFriction`; no input shaft; `ClutchInertia` on the wrong side (§4.16.1) | all | P1 | shaft in P2 | durable |
| 13 | Differential: the AI's cap instead of the player's law without inversion (§4.16.4) | all | P1 | Δ predicted at mid-stage in P2 | durable |
| 14 | Front wing without height; yaw, tables and `Rot` of the wings absent; diffuser and fenders absent (§4.14.2–4.14.6) | NSC, formulas, GT | P1 | aero heights (#33) | durable |
| 15 | No multibody model: unsprung masses, PM joints, rigid axle, Panhard, anti-dive, dynamic camber, jacking (§4.1, §4.4, §4.10) | all; NSC, Hammer, AE86 (axles) | P3 | P2 | durable |
| 16 | Motion ratio reduced to the cosine, spring base of the axle ignored: NSC about 2.2 times too stiff in rear roll (§4.5) | rigid axles | P3 | #15 | provisional in P1 |
| 17 | Tyre in series with the spring, without a wheel body; `Damper` of the tyre unused; load along the body's axis (§4.13.12) | all | P3 | #15 | durable |
| 18 | Integrator: Euler instead of the midpoint; implicit wheel spin; locks as Δω/h; steering and gear at 60 Hz (`spec_integrateur` §6–§7) | all | P2 | — | durable |

**Medium effect**

| # | Difference (§) | Cars touched | Phase | Depends on |
|---|---|---|---|---|
| 19 | Static grip anchor absent (§4.13.15) | all, low speed | P2 | #5, #18 |
| 20 | Slip curves: Hermite, fractional peak, linear drop in `DropoffFunction` (§4.13.3) | all | P1 | — |
| 21 | Tyre thermals with 3 zones + carcass; relative pressure; Φ (§4.13.12, §4.13.17, §4.13.18) | all | P1 | weather |
| 22 | Pneumatic trail and self-aligning (§4.13.8) | all (yaw, force feedback) | P3 (ground point of the wheel body) | #15, #17 |
| 23 | Fading of the brakes (`BrakeResponseCurve`, floor 0.5), cooling (ambient, ducts × speed, thickness) (§4.17.2) | 18 HDV without fading today | P1 | — |
| 24 | Anti-roll bars: ×2 by spring, /track² by diameter, `AllowNoAntiSway` (§4.8) | 15 HDV by spring | P1 | — |
| 25 | Third elements (§4.9) | FBMW07, FormulaIS | P1 → P3 | — |
| 26 | `Wedge` (§4.5) | NSC | P1 → P3 | — |
| 27 | Panhard, inner points (`CorrectedInnerSuspHeight`), geometric caster and pivot (§4.4) | NSC; 31 HDV | P3 | #15 |
| 28 | Toe doubled (§4.4) | all | P0 | — |
| 29 | Wheel–ground contact: lens, width, ground grid, radius `Radius` + `RadiusRPM` (§4.13.11, §4.13.20) | all (kerbs, rpm) | P1 (radius) / P3 (lens) | #17 |
| 30 | Per-corner TBC blocks, `LEFT:` / `RIGHT:`, reset to the defaults (§4.13.1) | NSC (left/right radius offset) | P0 | — |
| 31 | Body points: `Undertray%02d` not read, `UndertrayParams` at 0, vertical force only (§4.19) | NSC (no bottoming out), AE86 | P0 / P1 | — |
| 32 | Positions of the wheels: dimensions imposed even without `AlignWheels`, `RightWheelBase` (§4.3) | NSC | P0 | — |
| 33 | Aero heights taken at the body points 0–3 (§4.14.7) | all | P1 | #31 |
| 34 | Automatic gearbox: tables `Up/DownshiftAlgorithm`, N ↔ 1 (§4.16.3) | with the aid | P1 | — |
| 35 | ABS (single mode, forcing), traction control (level 2), Stability, Spin Recovery, Steering and Brake Help (§4.18) | with the aids | P1 | `spec_aides` |
| 36 | Engine life, failure, `Failure Rate` (§4.15.8) | all, long race | P4 | — |
| 37 | Launch control (§4.15.6) | FBMW07, Form06 | P4 | #9 (Fmax) |
| 38 | Slipstream (§4.14.9) | pack, ovals | P4 | #14 |
| 39 | Tank: mass 0.74 + 0.5 kg + penalties at each step (P1), moving body (P3) (§4.11) | all | P1 / P3 | — |
| 40 | Geometric steering (Ackermann, bump steer) (§4.12) | all | P3 | #15 |
| 41 | Residual mass and inertia of the body, `CGHeight` of the body alone (§4.2) | all | P3 (P1 for `CGHeight`) | #15 |
| 42 | Damage: torn-off wing still lifting, radiator cover, buckle applied to the geometry (§4.20) | after a hit | P1 / P3 | — |
| 43 | Walls: spring added instead of the impulse at 40 Hz (§4.19, `spec_contact`) | contacts | to be decided with the user | — |
| 44 | Restrictor plate (GDB) and keys of the HDV's `[ENGINE]` (§4.15.1) | NSC at Jacksonville; `SpeedLimiter` | P0 | — |

**Weak effect**

| # | Difference (§) | Phase |
|---|---|---|
| 45 | Linear peak, quadratic load sensitivity (§4.13.4–4.13.5) | P1 |
| 46 | Rim, puncture (§4.13.13, §4.13.18) | P1 |
| 47 | Engine: table at 8 rad/s, ramp near 0, idle with hysteresis, limiter as a product, starter (§4.15) | P1 |
| 48 | Boost, ram, general multipliers (§4.15.3–4.15.4), the latter through #1 | P0 / P4 |
| 49 | Speed limiter (§4.18) | P1 |
| 50 | Wear and failure of the brakes, loss of brake with a detached wheel (§4.17) | P4 |
| 51 | End-of-race failures (§4.21) | P4 |
| 52 | Full 4WD (§4.16.4): strong for the Rayzor RC alone | P4 |
| 53 | Pit jacks (§4.19) | P4 |
| 54 | Wetness, `WetLatLong` (§4.13.16) | P4 |
| 55 | TDF relief doubled, `Sink` (§4.13.19) | P1 |
| 56 | Defaults specific to the port for keys always present (§5) | P0 |

### 6.2 Proposed porting order

**Phase 0 — Faithful reading of the files** (no change of model; differences 1–5, 7, 8, 28, 30–32, 44, 56).
1. Line reader (§3.1):
   - capitals;
   - section closed by an empty line;
   - **last occurrence** wins;
   - operators `+= *= -= /=`;
   - PM case-insensitive.
2. Value of the settings = min + step·notch **everywhere**, starting with the aero. Check all the uses of `->setting` in `physics.c`.
3. Merging of the upgrades (`HDV=`), track configuration (`trackconfig*.ini`, `vehicleconfig*.ini`, `TrackName` of the GDB, `*`, absent type = level 0). Restrictor plate (GDB). Keys of the HDV's `[ENGINE]` in the order of the lines.
4. TBC:
   - per-corner blocks;
   - `LEFT:` / `RIGHT:`;
   - reset to the defaults;
   - curves without a cap;
   - constructor defaults (`MinSpeed` 13).
5. Garage rules (`ApplySlowToFastDampers`, `LimitFastDampers`, `Symmetric`); `CGRight` (share on the right); toe / 2; positions of the wheels; `Undertray%02d` and `UndertrayParams`.

Validation: NSC at Brianza_JR (level 0 Speedway), then AE86 with `sim.exe wall` and `aicap`. These corrections also touch the AI, which reads the same files.

**Phase 1 — Durable local laws, in the current integrator** (differences 6, 9–14, 20, 21, 23, 24, 33–35, 39, 42, 45–47, 49, 55).
- **Tyre**: combined slip λ, force opposed to the slip, blended μ and peak, Hermite, half-cosine peak, cubic sensitivity, `CamberLatLong`, Φ, relative pressure, thermals with 3 zones, rim. Removal of `CAMBER_THRUST` and of the fitted heating constants.
- **Aero**: height of the front wing, yaw, tables and `Rot` of the wings, diffuser, fenders, heights at the body points, torn-off wing without force.
- **Engine and transmission**: `ClutchFriction`, synchro `BaulkTorque`, semi-auto c_s, lift and blip according to r*, the player's differential law, automatic clutch according to the rpm, automatic gearbox by tables. Removal of `DRIVELINE_EFFICIENCY` and `CLUTCH_RATE_SCALE`.
- **Brakes**: fading and `BrakeResponseCurve`, cooling. **Aids**: ABS, traction control, Stability, Spin Recovery, weight penalties.
- **Per-corner suspension**, provisional and pending phase 3: bump stop thresholds with RH, rebound stop, bump stop laws, anti-roll bars, `CGHeight` of the body alone.

**Phase 2 — Integrator** (`spec_integrateur` §7; differences 18, 19).
- Midpoint at 1/360 s, two evaluations per step.
- Explicit wheel spin, brake, clutch and shaft locks as a system with splitting at the events, single reduction.
- Commands, steering and gear at each step.
- Slow quantities after the step.
- Static grip anchor.

**Phase 3 — Multibody** (differences 15–17, 22, 25–27, 29, 40, 41, 42 buckle).
1. Core: bodies (body, wheels, uprights, axle, tank), attachments, ball joint, hinge, bar, band solver with stabilisation at ω₀ = 288, integration of each body (angular momentum, exact rotation).
2. Full PM reading, then placement `sub_578840`: static pose without fuel, camber, toe, caster, inner points, axle, Panhard, recomputation of the bars and of the free lengths.
3. Struts between `PushrodSpindle` and `PushrodBody` (spring, damper on the instantaneous speed, bump stops), anti-roll bars and third elements on the strut lengths, `Wedge`, moving tank.
4. Tyre on the wheel body: lens, ground grid, pneumatic trail, reactions of the brake and of the transmission on the carriers.
5. Geometric rack; force feedback by the rack force.
6. Residual mass and inertia of the body.

**Vita cost to measure before committing**: 34 to 40 rows solved 720 times per second, in double precision in the game. The choice of the precision is to be decided with the user.

**Phase 4 — Annexes** (differences 36–38, 43, 48, 50–54):
- engine life, failure, `Failure Rate`, end-of-race failures;
- wear and failure of the brakes;
- launch control, boost, ram;
- slipstream;
- 4WD;
- jacks;
- rain;
- walls (the user's choice, `spec_contact`).

**Main dependencies**

| Prerequisite | What depends on it |
|---|---|
| Line reader (P0) | merging of the upgrades; engine multipliers |
| Merging of the upgrades | NSC front wing, NSC tyres, restricted engine; for the axles, the Rhez PM |
| Midpoint (P2) | static anchor; predicted Δ of the differential; exact locks; multibody |
| Multibody (P3) | real pneumatic trail; dynamic camber; geometric steering; axle and Panhard; unsprung masses; geometric buckle |
| Body points (P0 / P1) | aero heights; diffuser; bottoming out |
| Outputs of the tyre (g, Fmax, loaded radius) | ABS, traction control, automatic gearbox, launch control |

### 6.3 What phase 0 changes for the NSC at Brianza_JR (level 0, Speedway)

These differences explain most of "the driving has nothing to do with it".
- **Front wing present**: C_L between −0.625 and −0.125 according to the height of the nose, C_D 0.025.
- **Rear wing**: −0.12 instead of +0.32. Radiator: 75 instead of 5.
- **Fast damper settings**: 2,627 / 7,005 instead of 7,005 / 21,015.
- **`CGRight`**: 0.45 on the right (55 % on the left) instead of the reverse.
- **`MinSpeed`**: 13 m/s.
- **Tyres**: distinct left/right radii.
- **Body–ground contact** with the default `UndertrayParams`.
- **Toe**: half.
- **Positions of the wheels**: dimensions of the HDV.
- **Bump stops**: threshold with RH (≈ 12 cm instead of 1 cm), in phase 1.
- **Remaining after phase 1**: the rigid axle and its spring base (rear roll ≈ 2.2 times too stiff), the Panhard and the mass of the axle, which only the multibody gives.

---

## 7. Uncertainties and detailed specs to write

### 7.1 Uncertainties to resolve, in order of importance

1. **Damping of the static anchor.** The factors 0.4 and 0.1 are attributed lateral/longitudinal one way by `spec_integrateur` §3.6, the other way by the reading of the tyres. The decompilation reuses its variables: settle it on the disassembly of `sub_56DD80`, near 0x00571700. Also resolve the stiffness ∝ Fmax.
2. **Inertia of the body.** Subtraction in m·distance and not in m·distance² (`sub_578840`, near the message "zero or negative inertia"): to be checked on the disassembly.
3. **Jacobians and solver**: `sub_6369E0`, `sub_635F60`, `sub_6258C0`, `sub_624CC0` (hinge), `sub_6347A0`, `sub_633406`, `sub_634F80`, `sub_635D80`. Euler convention of `ori` (`sub_6246E0`, `sub_633D80`).
4. **`byte_752F5C`**: initial value in .data, which decides whether the body–scenery contact at 13 points exists. Same question for `byte_752D7C`.
5. **Defaults not decompiled**:
   - HDV wheel blocks (`sub_5A9330`, `sub_5A9350`): `BrakeTorque`, `FadeRange`, `OptimumTemp`, sentinel of `BrakeResponseCurve`;
   - gearbox (`sub_5B3000`);
   - global ratio and sign of the reverse gear (`sub_5B38B0`, `sub_5B38E0`), sorting (`sub_5B2E60`);
   - nested loading of the engine (`sub_5A9DA0`);
   - default of a setting without `Range` (`sub_4CD040`, `sub_5B52B0`, `sub_5B34C0`);
   - defaults of `EngineInertia`, `ClutchTorque`, `ClutchInertia`, `ClutchFriction`, `BaulkTorque`, `WheelDrive`, `ForwardGears`.
6. **Ground search**: `sub_554130`, `sub_5576D0`, `sub_553B20`, `sub_5533A0` (diagonal of the cells, reach of the ray). Wheel body `sub_56BA40` and force at a point `sub_624920`. Local axis of the PM's wheels (direction of L, sign of γ).
7. **Left/right direction of the Panhard** (`Right` on the body's side, `Left` on the axle's side); factor ½ of the third element; factor of `SpringRubber`; term GO.z of the corner loads.
8. **Starter and final throttle**: `sub_56BD50`, `sub_56BDD0`, `sub_56BED0`. Coefficient of the radiator `sub_56A1B0`. Initial values of the boost when b = −1.
9. **Slipstream**: sign of the wake for the body and the diffuser, reference z₀, rate of `sub_45FA80`.
10. **Globals**: weather (`flt_B2455C`, `B24558`, `B24560`, `B24564`, `B24568`), oval (`byte_9D4B56`), failures (`dbl_9D5C54`, `dbl_9D5C78`, `flt_9D4B2C`, `flt_9D4B30`).
11. **ABS `ABS4Wheel`=0**: absence of an upper bound of the single factor.
12. **Origin of the upgrade list outside the career**; reloading of the engine when `[ENGINE]` reappears in the merging.
13. **Removal of a torn-off wheel** (`sub_57B3F0`); fields of the puncture and of case 2 of the failures.

### 7.2 Detailed specs to write, in the order of the phases

| Spec | Content | Landmarks to read |
|---|---|---|
| `spec_lecture_fichiers` (P0) | line reader, operators, Range/Setting, merging of the upgrades, track configuration, plate | `sub_60AE60`, `sub_60B7F0`, `sub_60BB20`, `sub_60BDA0`, `sub_5B5140`, `sub_586E20`, `sub_47FD30`, `sub_47BA20`, `sub_585DF0`, `sub_5A9DA0` |
| `spec_pneu_joueur` (P1) | force (§4.13.3–4.13.10), thermals, pressure, Φ, rim, then anchor (P2) and lens (P3) | `sub_56DD80`, `sub_583A60`, `sub_583FB0`, `sub_5830F0`, `sub_571920`, `sub_56C940` |
| `spec_aero_joueur` (P1) | elements, yaw, tables, diffuser, fenders, heights, slipstream | `sub_5765D0`, `sub_568D30`, `sub_568EB0`, `sub_56A250`, `sub_462E50`, `sub_45FA80` |
| `spec_transmission_joueur` (P1–P2) | clutch, shaft, synchro, semi-auto, 2WD and 4WD differential, automatic gearbox, 6×6 system | `sub_573720`, `sub_56C330`, `sub_577170`, `sub_57F6F0`, `sub_60CD10` |
| `spec_freins_moteur` (P1) | brakes, engine, physical aids | `sub_569330`, `sub_56C800`, `sub_5A9E80`, `sub_572E80`, `sub_57BE30` |
| `spec_multicorps` (P3) | bodies, joints, solver, placement, struts, rack | `sub_636BF0`, `sub_578840`, `sub_636A50`, `sub_576000`, `sub_571F60`, `sub_569A90`, `sub_569640` |
| `spec_degats_joueur` (P3–P4) | physical effects, geometric buckle, torn-off wheel, failures | `sub_5A5250`, `sub_5728A0`, `sub_57B3F0`, end of `sub_581500` |

---

## 8. Corrections made to the existing notes

- **`spec_integrateur.md`**
  - §3.6: the stiffness of the anchor is proportional to Fmax (μ·Φ·μ_s·Fz·speed factor), not only to the load. The attribution 0.4 / 0.1 is disputed (§7.1 point 1).
  - §8.3: resolved.
    - The friction of the input shaft is `ClutchFriction`.
    - The limit out of gear is `BaulkTorque`.
    - The second capacity factor of the clutch is c_s (semi-auto).
    - `ClutchInertia` is the inertia of the input shaft.
- **`spec_reglages.md` D §3.3**: the lateral slip is the lateral velocity divided by max(V, `MinSpeed`), that is the **sine** of the slip angle, not its tangent.
- **`spec_contact.md` l. 105**: the default of `FeelersAtCGHeight` is **1**.
- **PORTING.md**
  - l. 430–434: the "per gear" cap of the differential is the model of **the AI**, not that of the player (§4.16.4).
  - l. 436: `ClutchInertia` is on the gearbox's side (input shaft). The port's finding holds only for the engaged clutch.
  - "Physics (state)": the fitted constants (`CLUTCH_RATE_SCALE`, `DRIVELINE_EFFICIENCY`, `TYRE_*`, `CAMBER_THRUST`, `BODY_COLL_*`) each replace a law of the game identified here. Remove them over phases 1 and 3.
  - "Physics files": `MinSpeed` is 13 m/s by default in the constructor, not 3.



## 9. Additions of work item 10 (16 November 2026, evening) [H]

### 9.1 Defaults of the damage file (§4.20, confirmed on the disassembly of `sub_5A8B60`)

0 for all the keys, except `TireCutDull` (8,000; 0.3), `TireCutSharp` (1,000; 0.6), `WallSkidThresh` 3.4·10³⁸, and the masses and collision parameters of the parts (10; 1; 1; 1; 2,500; 60; 0.7). Without `Engine`, the slightest hit breaks the engine (with `Failure Rate` ≠ 0). No installed file lacks a key that is read.

### 9.2 Malformed files (§4.13, §4.15): what the game does

The game refuses almost nothing: it writes a message to its trace (`trace.txt`, level ≥ 1) and continues.
- Engine (`sub_5AAD90`, `vehload.cpp`): "Too many RPM-torque points @ %f" (255 points and more), "RPM-torque brake > throttle @ %f" (closed-throttle torque larger than open-throttle), "RPM-torque curve out of order @ %f" (rpm not larger than the previous one); the point is kept as it is.
- Slip curve (`sub_5831E0`, `tire_manager.cpp`): "Tire slip curve step must be positive for curve "%s"", "Need at least %d data points found for tire slip curve "%s"" (3), "First data point must be zero in tire slip curve "%s"": the curve stays **without points** (count 0, null table); a tyre that evaluates it (`sub_583A60`) then reads before its table (index −1). "Skipping unexpected data point" for a token that is not a number. A curve without a positive value is divided by its maximum, 0: its coefficients become infinite.
- Fitting (`sub_57AC20`, `hdvehicle.cpp`): "Could not find one of tire slip curves %s/%s/%s": the curve pointer stays null; "Tire optimum camber angle should be less than 90 degrees": the value is kept.
- "Tire load factor should be positive" (`sub_5830F0`): 1/value is kept (infinite at 0).
- "Sorry, only support independent 5-link front suspensions right now" (`sub_569A90`): message only, the reading of the bars continues.
- "Vehicle has zero or negative inertia in at least one direction" (`sub_578840`): message only.

For an empty curve, an absent one or one without a positive value, the game cannot drive the car (reading outside the table, null pointer, infinities). The port writes the same messages to its journal and refuses the player's vehicle whose fitted compound depends on it, as it refuses a PM it cannot run; no installed TBC has such a curve (700 curves read again).

### 9.3 Keys without a default (§4.16, `spec_transmission_joueur` §9.5)

`ClutchTorque`, `ClutchInertia`, `ClutchFriction`, `BaulkTorque`, `WheelDrive`, `ForwardGears` (`sub_5AB930`) and `EngineInertia` (`sub_5AAD90`) are read into the definition of the vehicle, which `sub_581220` keeps in its local variables; its constructor (`sub_5AA540`) sets none of these cells (only + 9040 = 1). Without the key, the value is what the stack holds: undefined, impossible to reproduce. The port keeps a named fallback in the state line ("the port's fallback"). No installed file lacks one.

### 9.4 `CenterWheelsOnBodyX` (`sub_578840`)

With the key (HDV byte + 2110), the middle in x is (min + max)/2 of the box of the vertices of the meshes of the root instance of the racing model (`sub_5893A0`, stored in the graphics object + 120 and + 132), keeping only the meshes of the highest level (`sub_589310`: level 4 − bit 0x100000, or 2 − this bit with the bit 0x200, 0 for a mesh whose float + 224 is not zero). Without the key: the mean of the four x. No installed car has the key; ported since (§9.6).

### 9.5 `VehicleConfig*.ini` (`sub_47BA20`, `setup.cpp`)

Read in the folder of each circuit (`vehicleconfig*.ini`), once per GDB of the catalogue: a line `"name"="value"` or `"name":` followed by lines `key=a, b, c` (upgrade types, like the `TrackConfig`). The entries go into a list of the circuit's entry (+ 0x144). "Couldn't figure out line in VehicleConfigs file "%s":" for a line without closed quotes. `VehicleClassSetting` is something else: the class written in a `.svm` (`sub_5B77B0`) and compared to that of the vehicle in the list of setups (`sub_4EB4B0`, interface). No `VehicleConfig*.ini` file installed.

### 9.6 `VehicleConfig*.ini` and `TrackConfig*.ini` in use, `CenterWheelsOnBodyX` (16 November 2026, night, end of work item 10) [H]

- **Use** (`sub_47FD30`, levels of the upgrade types of a vehicle): the base list (installed levels of the
  player, or the VEH's `AIUpgradeClass` for an AI), then the configuration of the circuit. If the circuit has
  `VehicleConfig` entries, the **first** whose name equals the vehicle's key is taken; otherwise (no entry, or none of that
  name), the vehicle's `TrackConfig` entry. An entry with a value (`"name"="class"`) replaces the whole list with that
  `UpgradeClass` (nothing if the upgrades file does not have that class: the base list stays, and `TrackConfig` is not
  consulted); an entry with a list sets the types it names.
- **Vehicle's key** (`sub_4786C0`, called by `sub_47FD30`): the words of the VEH's `Classes` (cut at spaces,
  commas and tabs), minus those that name an `UpgradeClass` of its upgrades file and minus `NO_AI`,
  `AI_ONLY`, `PACECAR`, joined by a space.
- **`TrackConfig*.ini`** (`sub_585B80`): the entry named after the circuit (`TrackName`, case ignored), otherwise the **last**
  `*` entry of the list (files read in the order of the names), not the first.
- **Messages**: "Couldn't figure out line in VehicleConfigs file "%s":" followed by the line, for each line that the
  reader does not understand (quote not closed, `=` without the class between quotes, neither `=` nor `:`).
- **Port**: `physics.c` `vc_load` (folder of the GDB, at each circuit), `vc_key`, `up_levels`, `up_track_entry`; messages
  to the journal (`load_note`). Checked on test files outside the installation (test GDB): an entry with a list
  named after the NSC's key comes before `TrackConfig`; the class `HammerGT` of an entry with a value is applied; an entry
  that names an absent class leaves the base list without consulting `TrackConfig`; the malformed lines give the
  game's message.
- **`CenterWheelsOnBodyX`** (§9.4): ported. The port takes the middle in x of the box that the generation of the
  feelers already reads (`SpinFeelShape`: vertices of the meshes of the root instance at the best level, `sub_5893A0`,
  `sub_589310`); without a racing model (harness), the mean of the four x. Checked on a test copy of the rTrainer
  outside the installation with the key: middle −0.0032 m (box −0.6109 to 0.6046 m, mean of the wheels −0.0004 m).
