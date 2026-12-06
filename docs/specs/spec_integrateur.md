# Clean-room specification — Integration of the human player's car (rFactor 1)

Source: `rFactor.exe` 1.255, private copy of the annotated database (`integ/rf.i64`, queries `integ/q.py`, raw outputs `integ/a1.txt` to `a14.txt`). The disassembly and the decompilation were read for the behaviour only. The `sub_XXXXXX`, the addresses and the offsets ("car+0x8C", "wheel+0xD4") are **landmarks**. No file of the game or of the mods was opened. Written on 12 November 2026.

Neighbouring notes: `spec_perf.md` §2.3 (catching up by steps of 1/360 s), `spec_tick.md` (general pass at 40 Hz), `spec_reglages.md` §3 (sampling of the inputs), §4 (digital controls), "Head movement" (springs of the head) and part D (`sub_571920`, tyres).

Notation: h₀ = 1/360 s, the nominal step; t₀ the car's clock at the start of the step; h the duration of an integration trial; "stage" = one of the two halves of a Runge-Kutta step.

---

## 0. What to remember

1. **A step of 1/360 s is a single Runge-Kutta integration of order 2, midpoint method.** The forces are evaluated twice: at the start of the step, then at the middle (t₀ + h/2), on a state predicted by explicit Euler over h/2. The full step then starts again from the initial state with the derivatives of the middle. There are **no fixed sub-steps**. The "half-step" of the previous note is this middle stage.
2. **Refinement**: after the full step, each rigid body compares the total force and torque of the middle with those of the start. The relative difference is e = |F_middle − F_start| / (|F_start| + 128·m), and likewise for the torque with 128·I_min. The threshold is s = 0.5, or s = 1.25 when the body exceeds 2.5 m/s. If the largest difference E exceeds s, one goes back to the state of the start and redoes the trial with:
   - h/2 if E < 2s;
   - 0.999·(s/E)·h if E ≥ 2s;
   - **never less than 2⁻¹⁸ s**.

   This second trial is accepted without a new check. The rest of the step is then integrated in the same way. Neither the slip, nor the rotation of the wheels, nor the stiffness, nor the contact enters the criterion directly.
3. **Rotation of the wheels, engine, gearbox shaft**: they follow the same midpoint. The tyre's torque is **explicit**: taken as evaluated at the stage, without a stiffness term. Only the couplings are implicit: wheel held stopped by the brake, clutch stuck, gearbox shaft in gear. They are solved together as a linear system with 6 unknowns. The stage is cut at the exact instants when a wheel goes through zero or when two speeds meet. The torque of the limited-slip differential is bounded so as never to invert the speed difference between the two wheels.
4. **The driver's inputs**: they are read once per step of 1/360 s, before the two stages, for the instant of the end of the step. With `Fixed Rate Inputs` = 1, the value is interpolated between the samples of the input thread. It stays constant during the two stages and during the sub-steps of a reduction.
5. **Once per step, after the integration, with a fixed dt = 1/360 s**:
   - fuel consumed and mass of the "tank" body;
   - oil and water temperatures, oil pressure, engine life;
   - tyres: thermal and wear;
   - brakes: temperature, disc wear, fading and inertia of the wheel.

   The hits between cars are computed at 40 Hz. An impulse J becomes a constant force J × 40, applied during the next 9 steps.
6. **The port** (Corrected on 22 November 2026: this point describes the port of the morning of 12 November 2026; the game's scheme was ported the same day (manual "Phase 2: integrator (12 November 2026, `spec_integrateur.md` §2–§7; inventory §6.2 "Phase 2" and §8; `spec_pneu_joueur.md` §3.12; `spec_transmission_joueur.md` §3, §4.5, §5, §7.2)"): today the player's step of 1/360 s is that of the multibody (phase 3, `spec_multicorps.md`): `player_step` calls `mb_step` (`physics.c`), the commands and the rack once (`player_controls`, `mb_rack`), then trials until the step is covered (`mb_trial`: evaluations at the start and at the middle, `mb_eval`, shortened on the game's force criterion), the scalars saved and restored (`scalars_save`, `scalars_load`), the drivetrain's locks by the game's rule (`trans_pass`); kept as history) (`physics.c`) differs on several points, and each makes the result depend on the step, which the game's scheme avoids:
   - semi-implicit Euler of order 1, with a single evaluation of the forces per pass;
   - rotation of the wheels implicit in the tyre's stiffness;
   - speed of the dampers by finite difference of the deflection;
   - clutch and differential locks expressed as "inertia / h";
   - rotation of the body without a gyroscopic term;
   - controls frozen over 1/60 s;
   - hits handled at each pass.

   **The difference of 1 to 3 % between 600 and 360 Hz comes from these choices, not from a missing refinement.** Given the form of the criterion, a wheelspinning start on flat ground should normally not trigger the game's reduction. It is an inference, without a measurement (§2.5).

---

## 1. Call chain of a step

- **Catching up** (`sub_4625A0`, `spec_perf.md` §2.3): at each step of 1/360 s, if the human player drives, his car goes through `sub_5A7520`, then through `sub_581500`, **once**:
  - steps that are not multiples of 9: direct call;
  - steps that are multiples of 9: through the general pass (`sub_4441B0` → `sub_443F20`, object of vehicle type → `sub_5A7520`).

  The player is thus integrated once at each step, neither more nor less.
- **`sub_5A7520`, human driver** (type field 0):
  1. state machine of the pits (`sub_563750`, without physics);
  2. physics step (`sub_581500`);
  3. timestamping;
  4. copy of the state (double precision) to the single-precision structure read by the rendering, the HUD and the telemetry (`sub_593310`).

  An AI goes through its own model (`sub_5A1290`), outside the scope of this note.
- **`sub_581500`**:
  - it always advances by the duration stored at car+0x8C, which the initialisation (`sub_581220`) sets to **1/360 s**;
  - at the end, it sets the car's clock to the instant requested by the catching up;
  - no other writer of this field was found in the physics functions of the car (0x568000–0x5B0000).
- The player's physics object is a global (landmark `dbl_B1AF30`). This detail serves in §5 (hits).

---

## 2. Splitting of a step (question 1)

### 2.1 Course of events (`sub_581500`)

1. **Reading of the controls**, once only (`sub_57BE30`, §4).
2. **Integration loop.** At the start, the remainder to integrate is R = h₀ and the first trial has the duration h = R.
   1. Evaluation of the forces at the current instant t (§3.2).
   2. **Stage 1**, prediction over h/2 (`sub_575510`, §3.3).
   3. Car's clock ← t + h/2. Evaluation of the forces at the middle.
   4. **Stage 2**, full step over h (`sub_5756C0`, §3.4). It returns a ratio r in ]0; 1] (§2.2).
   5. If the speed of the body, taken **at the end of the trial**, exceeds 2.5 m/s (|v|² > 6.25), then r ← 2.5·r.
   6. If r < 1: **reduction** (§2.3), once only.
   7. If the integrated duration covers the remainder (R ≤ h), the loop ends. Otherwise: clock ← t + h, R ← R − h, and it starts again with a trial of duration **the whole R**. The reduced step is not remembered.
3. **After the loop**: slow quantities (§5), then clock ← requested instant.

Without a reduction, the step counts exactly two evaluations of the forces and one integration of 1/360 s.

### 2.2 Criterion (`sub_623640` per body, minimum taken by `sub_6361E0`)

The criterion concerns **each rigid body** of the car's multibody model. Among them are the body, the wheels and their uprights, the rigid axle if any, the "tank" body (§3.2) and the driver's head. The exact inventory per car was not recorded.

- F₀ and τ₀: total force and torque applied to the body at the start of the trial, reactions of the joints included. These are the values kept by stage 1.
- F_m and τ_m: the same at the middle, kept by stage 2.
- Differences:
  - e_F = |F_m − F₀| / (|F₀| + 128·m), with m the mass of the body;
  - e_τ = |τ_m − τ₀| / (|τ₀| + 128·I_min), with I_min the smallest of the three principal moments of inertia of the body.
- Ratio of the body: r_body = min(1; 0.5/e_F; 0.5/e_τ). A term counts only if its difference exceeds 0.5. The code takes a shortcut: when |F_m − F₀| ≤ ½·|F₀|, it does not compute e_F. The result is the same.
- r = min(1; minimum of the r_body), then ×2.5 if the body exceeds 2.5 m/s.

**Equivalent form.** Let E be the largest difference (force or torque) over all the bodies, and s the threshold: 0.5 if the body drives at 2.5 m/s or less, 1.25 beyond. The trial is accepted if E ≤ s.

The terms 128·m (in N) and 128·I_min (in N·m) serve as floors. An acceleration of 128 m/s², that is about 13 g, serves as a scale. Thanks to them, a body almost without forces is not judged on a difference relative to a zero force.

### 2.3 Reduction

- **New duration**:
  - strong overshoot, E ≥ 2s (that is r ≤ 0.5): h' = 0.999·r·h = 0.999·(s/E)·h;
  - moderate overshoot, s < E < 2s: h' = h/2;
  - floor: h' ≥ 2⁻¹⁸ s = 3.814697265625 µs.
- **Return to the state of the start** (`sub_56B670`):
  - for each body: position, orientation, velocity, angular momentum, and the forces accumulated at the start;
  - the scalar quantities of §3.1.
- **Second trial**: the forces of the start are **not** evaluated again, the kept ones are taken again. Then:
  1. stage 1 over h'/2;
  2. clock ← t + h'/2, evaluation at the middle;
  3. stage 2 over h'.

  The ratio of this second trial is **ignored**, even if it is still less than 1.
- **Rest of the step**: the loop then integrates h₀ − h'. It starts again with a trial of the whole remaining duration, with a new evaluation of the forces at the new start. The controls are not read again.

A step can thus be made of several successive trials, each reduced at most once.

### 2.4 What does not exist

- No fixed number of sub-steps.
- No criterion on the slip, the rotation speed of the wheels, the stiffness or the contact.
- No enlargement of the step, no setting key.

Constants of the code: 1/360; 0.5; 128; 6.25 (that is 2.5 m/s); 2.5; 0.999; 2⁻¹⁸.

### 2.5 When does the refinement trigger? (inference, not measured)

- **Body**: about 1,000 kg, that is a floor of the order of 130 kN. It practically never triggers.
- **Bodies of the wheels and uprights**: a few tens of kilos, that is a floor of a few kN. They trigger on a sudden variation of force within 1/720 s: kerb hit, bottoming out, landing, wall, bump stop, sharp contact of the tyre. Beyond 2.5 m/s, the force must in addition vary by more than 1.25 times (|F₀| + 128·m) between the start and the middle of the step.
- **Wheelspinning start on flat ground**: the forces vary gently. Such a start should not trigger the reduction. The game very probably makes there a single midpoint step per 1/360 s.

---

## 3. Integration scheme and order of the operations (question 2)

### 3.1 Integrated state

- **Each rigid body**:
  - position of the centre of gravity;
  - orientation matrix;
  - velocity;
  - **angular momentum** in the world frame.

  The angular velocity is not integrated. It is deduced after each update: ω = R·diag(1/I)·Rᵀ·L (`sub_622FD0`, `sub_557620`).
- **Each wheel**:
  - own rotation angle (wheel+0xC4);
  - own rotation speed (wheel+0xD4), a scalar around the wheel's axis;
  - **static grip anchor** of the tyre: point on the ground and date of its last update (wheel+0xFC to +0x114, §3.6).
- **Engine**: rotation speed (car+0x2790).
- **Gearbox input shaft**, clutch side: rotation speed (car+0x2AB8).

The scalars (angles, wheel speeds, anchors, engine, shaft) are saved by stage 1 and restored by stage 2 and by the reduction (`sub_575510`, `sub_56B5A0`).

### 3.2 Evaluation of the forces (`sub_57B8C0`)

This function only **accumulates forces**. It integrates nothing. Order:

1. Reset of the forces and torques of all the bodies.
2. If the global option `byte_752F5C` is active: contact of the body with the scenery objects at 13 points.
   - Normal force = 150,000 N/m × penetration − 25,000 N·s/m × normal speed, if it is positive.
   - Tangential component bounded to half the normal force.
3. `sub_575890`:
   - surface factor of each wheel;
   - **forces of the four tyres** (`sub_56DD80`), computed at the stage's clock (t₀ or t₀ + h/2);
   - 12 points of the body against the ground, with a spring, damper and friction of the car's own;
   - four holding springs (160,000 N/m, 6,500 N·s/m), only if a flag of the car is set (role not established).
4. `sub_576000`: suspension springs and dampers. The length and the **extension speed are instantaneous**, computed from the positions and velocities of the two bodies at the attachment points. The anti-roll bars and the third elements are added to them. The bump stops are part of the spring's law.
5. `sub_5765D0`: aerodynamics (body according to the ride heights, wings, other elements). It also sets a term read by the engine curve (car+0x2900).
6. Empty tank, under conditions: a low-speed push (`sub_57B810`, below 8 m/s, proportional to the throttle). It exists only without fuel.
7. Gravity, 9.81 m/s², on each body.
8. `sub_575720`: a "tank" body linked to the body by a damped spring. The stiffness is proportional to its mass, the damping is a fraction of the critical damping. Its mass follows the fuel (§5).
9. `sub_56D990`: springs of the driver's head (`spec_reglages.md`, head).
10. External forces added to the body:
    - those set by the reading of the controls (help to point the car back when stopped off the track: yaw torque of ±19,000 N·m, push of 2,000 N);
    - those of the hits of the general pass (§5).

### 3.3 Stage 1: prediction (`sub_575510`, duration h/2)

1. Saving of the scalars of §3.1 and of the forces of each body.
2. Transmission and wheels over h/2 with the torques of the start (`sub_573720`, §3.5).
3. Solving of the joints (`sub_636A50`), then addition of the reactions to the forces of the bodies (`sub_635FC0`, §3.7).
4. For each body (`sub_623410`), saving of the state and of the total forces, then explicit Euler over h/2:
   - position += v₀·h/2 (old velocity);
   - v += F₀/m·h/2;
   - orientation: **exact rotation** of axis ω₀ and angle |ω₀|·h/2 (`sub_634B20`);
   - L += τ₀·h/2;
   - recomputation of the world inertia and of ω.
5. The wheels are set back on their uprights, with the own rotation angle (`sub_56BA40`).

### 3.4 Stage 2: full step (`sub_5756C0`, duration h)

1. Return of the scalars to their values of the start (`sub_56B5A0`).
2. Transmission and wheels over h, from these values, with the torques of the middle (§3.5).
3. Joints, then reactions.
4. For each body (`sub_623640`): computation of the ratio r (§2.2), then full step from the saved state:
   - position = p₀ + v_m·h;
   - v = v₀ + F_m/m·h;
   - orientation = exact rotation of ω_m·h applied to R₀;
   - L = L₀ + τ_m·h;
   - recomputation of the world inertia and of ω.
5. Wheels set back.

This is the **midpoint method**, of order 2. As the angular momentum is integrated and ω recomputed with the new orientation, the gyroscopic effect is taken into account without an explicit term.

### 3.5 Transmission and rotation of the wheels (`sub_573720`)

**Input torques**

- **Rotation torque of each wheel** (`sub_5695E0`): it is the component, on the wheel's axis, of the torque accumulated on the wheel's body by the stage's evaluation (tyre at the contact, etc.). This component is removed from the body and becomes the scalar torque of the own rotation. The tyre's torque is thus **explicit**: constant over the whole stage, without a longitudinal stiffness term. It is evaluated:
  - at the wheel speed of the start for stage 1;
  - at the speed predicted at the middle for stage 2.
- **Engine torque** (curve `sub_56C800`): it is read at the **revs of the start of the step** in both stages, because the revs are restored before stage 2 then read again. It depends on the effective throttle set by the reading of the controls and on the aerodynamic intake term. The reaction of the engine torque is applied to the body.
- **Friction on the input shaft**: linear up to ±2 rad/s, constant beyond, reduced to 35 % in neutral.

**Limited-slip differential**

- The locking torque depends on the left–right speed difference **predicted at mid-stage**: current speeds plus torques × duration/2. To it are added the preload, power and coast terms (the last two proportional to the shaft's torque), as well as a term proportional to the difference.
- If this torque were to invert the difference over the half-duration, it is brought back to just what is needed to cancel it.
- With four-wheel drive, there is a front, a rear and a centre differential, with a split. The other cases are the rear-wheel drive (wheels 2 and 3) and the front-wheel drive (wheels 0 and 1).

**Implicit couplings** (linear system 6 × 6, Gaussian elimination `sub_60CD10`)

Unknowns: the brake torque of each of the four wheels, the torque transmitted by the gearbox shaft, the clutch torque.

- **Wheel stopped** (speed exactly zero): the brake holds it as long as the torque needed does not exceed the current brake torque (wheel+0xF4, set by the reading of the controls). Beyond, it starts again, braked by this torque.
- **Turning wheel**: the brake torque is this same torque, opposed to the rotation.
- **Clutch stuck** (engine revs = shaft speed) as long as the torque needed does not exceed its capacity. The capacity is the maximum torque multiplied by (1 − clutch command) and by a second factor. Beyond, it slips and transmits ± the capacity.
- **Shaft in gear**: the shaft speed is equal to the overall ratio × the average of the driven wheels. The equality is tested within 10⁻⁹. In neutral or out of gear, the torque is bounded by a limit.
- After each solving, the locks whose limit is exceeded switch, and the system is solved again until the whole is consistent.

**Splitting of the stage at the events**

- With the accelerations obtained, the game computes three instants:
  - the one at which a wheel would reach zero speed;
  - the one at which the shaft would join the speed imposed by the wheels;
  - the one at which the engine would join the shaft.
- The segment stops at the first of these instants. The speed is set there exactly (zero for the wheel, equality for the clutch or the shaft) and the corresponding lock is engaged. It starts again for the rest of the stage.
- In each segment:
  - wheel angle += speed at the start of the segment × duration;
  - then speed += acceleration × duration;
  - same rule for the engine and the shaft.
- The reaction torques applied to the bodies (body or axle, uprights, wheels) are the **average weighted by the duration** of the segments.

The angle of each wheel is brought back into [0; 2π[ once per step, after the loop.

It is the only "reduction of the step" specific to the rotation of the wheels. It does not aim at precision: it serves the sticking and unsticking of the brake, the clutch and the gearbox.

### 3.6 Tyres: the static grip anchor

The tyre carries an internal state, the anchor, which the integrator saves and restores with the other scalars.

- **When it acts**: the slip of the contact is small (less than 5 m/s) and the contact stays within 3 cm of the anchor. A damped spring then links the contact to the anchor point.
- **Stiffness**: 75·f·Fmax (and not proportional to the load alone), reduced beyond 1.5 cm (correction of 12 November 2026, `spec_pneu_joueur.md` §3.12).
- **Damping**: c = 2√(k·Fz), × **0.4 laterally** and × **0.1 longitudinally** (the opposite was written here; settled in the disassembly 0x57165C–0x571684, `spec_pneu_joueur.md` §3.12).
- **Slide of the anchor**: when this force exceeds the grip limit, the anchor is moved to respect it.
- **Advance**: at each evaluation, the anchor advances with the wheel by effective radius × rotation speed × time elapsed since its last update. It is updated **during the evaluation of the forces**, with the stage's clock (t₀ then t₀ + h/2). As stage 2 restores it to its value of the start, it stays consistent with the midpoint.
- **Forgetting**: beyond these limits, or if the wheel goes faster than a threshold of the tyre's own, the anchor is forgotten.

The rest of the tyre model is outside the scope of this note.

### 3.7 Suspension joints

- The uprights are linked to the body by **rigid joints** (arms, links). Their reactions are recomputed at each stage by the solving of a linear system of multipliers (`sub_636A50`).
- The drift of the joints is corrected by a critically damped return: position error × ω₀², plus velocity error × 2·ω₀ (`sub_624AE0` and neighbours).
- **ω₀ = 288 s⁻¹, that is 0.8 × 360.** This value is set by the initialisation of the player's physics (`sub_581220`: 82,944 and 576). The module has as defaults 128 s⁻¹ (16,384 and 256).
- The springs, dampers, bump stops and bars are **forces** of the evaluation (§3.2), not joints.

---

## 4. The driver's inputs (question 3)

- **Reading**: `sub_57BE30` is called once per step of 1/360 s, **before** the integration loop. It calls `sub_4AD200` with Δt = 1/360 s, for the instant **t₀ + 1/360**, the end of the step.
- **According to `Fixed Rate Inputs`**:
  - 1 (default): each axis is interpolated linearly between the timestamped samples of the input thread, taken about every 9 ms (`spec_reglages.md` §3.1);
  - 0: the value of the last update per frame is taken again.
- **Digital controls**: keyboard and buttons follow ramps integrated with Δt = 1/360 s (`spec_reglages.md` §4).
- **Car side, in the same function and once per step**:
  - steering, with L(v) and φ(v) at the current speed;
  - effective throttle (car+0x08), read by the engine curve;
  - **brake torque of each wheel** (wheel+0xF4), fixed for the whole step;
  - clutch, gear requests, launch control;
  - help to point the car back.

  The aids that modulate the throttle and the brake thus very probably follow this same rate. Their detail was not followed here.
- **Constancy**: these values change neither between the two stages, nor during the sub-steps of a reduction.

---

## 5. Quantities integrated at another rate (question 4)

| Quantity | Rate | Time step and scheme | Landmark |
|---|---|---|---|
| Rigid bodies, wheels, engine, shaft, anchors | 360 Hz | midpoint, with possible refinement (§2, §3) | `sub_581500` |
| Forces: springs, dampers, bump stops, bars, aero, gravity, tyres, body–ground and body–scenery contacts, head, tank | at each evaluation, that is 2 per trial (720/s without reduction) | — | `sub_57B8C0` |
| Reactions of the joints; transmission and locks | at each stage | §3.5, §3.7 | `sub_636A50`, `sub_573720` |
| Controls | 360 Hz, before the loop | Δt = 1/360 s, instant of the end of the step | `sub_57BE30` |
| Fuel consumed; mass of the tank body (ballast + 0.74 kg/L × fuel + 0.5 kg) | 360 Hz, after the loop | consumption × fixed dt of 1/360 s (the consumption factor includes dt from the loading) | `sub_572E80` |
| Oil and water temperatures, oil pressure, engine life | 360 Hz, after the loop | explicit Euler, dt = 1/360 s; oil pressure as a first order at 4 /s | `sub_572E80` |
| Tyres: thermal, wear, wear grip | 360 Hz, once per wheel, after the loop | dt = 1/360 s | `sub_571920` |
| Brakes: temperature, disc wear, fading; resulting inertia of the wheel | 360 Hz, once per wheel, after the loop | dt = 1/360 s | `sub_569330` |
| Wheel angle brought back into [0; 2π[ | 360 Hz | — | `sub_581500` |
| Rack force for the force feedback (difference of two joint reactions); average over 4 steps of a quantity of the two front wheels | 360 Hz | values of the last stage | `sub_581500` |
| Copy to the rendering, the HUD and the telemetry | 360 Hz | the rendering reads the last state, without interpolation | `sub_593310` |
| **Hits of the general pass** (`sub_5A7BD0` → `sub_5A7780`) | **40 Hz** | see the box below | `sub_572390`, buffer reset in `sub_4625A0` |
| Telemetry to the plugins | 90 Hz | — | `spec_perf.md` §2.3 |

**Hits of the general pass, in detail.**

- An impulse J at the point P becomes a force J × 40 and the corresponding torque around the body. Both accumulate in a buffer of the player's car.
- The buffer is added to the body **at each evaluation**.
- It is emptied at the next general pass, just after the integration of the step that is a multiple of 9 and before the computation of the new hits.
- The impulse is thus spread over 9 steps, that is 1/40 s.

---

## 6. In the port (question 5)

Corrected on 22 November 2026: this section is the port of the morning of 12 November 2026, line numbers included; the game's scheme was ported the same day (manual "Phase 2: integrator (12 November 2026, `spec_integrateur.md` §2–§7; inventory §6.2 "Phase 2" and §8; `spec_pneu_joueur.md` §3.12; `spec_transmission_joueur.md` §3, §4.5, §5, §7.2)"): today the player's step of 1/360 s is that of the multibody (phase 3, `spec_multicorps.md`): `player_step` calls `mb_step` (`physics.c`), the commands and the rack once (`player_controls`, `mb_rack`), then trials until the step is covered (`mb_trial`: evaluations at the start and at the middle, `mb_eval`, shortened on the game's force criterion), the scalars saved and restored (`scalars_save`, `scalars_load`), the drivetrain's locks by the game's rule (`trans_pass`). §9 to §11 speak of the port's later trials. Kept as history.

The port calls `race_update` at 60 Hz, with a catching up capped at 0.5 s per frame (`main.c` l. 731–745). Each call does `phys_step(1/60)` (l. 4012), then `integrate` (l. 3963) with 6 passes of h = 1/360, each through `step` (l. 3207).

| Point | Game | Port | Difference |
|---|---|---|---|
| **Splitting** | One midpoint integration per 1/360 s; single reduction on a force criterion (§2) | 6 fixed passes of one evaluation each; no criterion | No refinement. The game's criterion concerns bodies (wheels, uprights, joints) that the port does not model: it does not carry over as it is (§7) |
| **Scheme of the bodies** | Midpoint; angular momentum integrated; exact rotation; implicit gyroscopic effect | Semi-implicit Euler: v then ω (τ/I in body axes, without a gyroscopic term), then position with the new velocity, then R += h·[ω]×R and reorthonormalisation (l. 3532–3557) | Order 1 against order 2; no gyroscopic term; linearised rotation |
| **Evaluations of the forces** | 2 per 1/360 s (start, middle) | 1 per pass | The port has no middle stage |
| **Rotation of the wheels** | Explicit tyre torque (taken at the stage); midpoint; locks solved as a system; splitting at the events | Implicit in the longitudinal stiffness: the denominator inertia + h·r·∂Fx is re-evaluated at each pass (l. 3456–3462); the brake stops the wheel only if h·torque/I exceeds \|ω\| | The implicit term adds a damping proportional to h. It is the most probable source of the difference between 600 and 360 Hz in wheelspin |
| **Engine** | Torque at the revs of the start of the step; speed integrated in the system of the locks | Explicit Euler per pass, at the revs of the start of the pass (`driveline` l. 2877, `engine_output` l. 2848) | Similar rate. The engine–wheels coupling differs (next line) |
| **Clutch, gearbox** | Exact locks: stuck or slipping according to the capacity, equality of the speeds set at the instant when they meet | `lock_torque` = Δω / (h·(1/I₁ + 1/I₂)), capped, plus a share of the engine torque (l. 2197, 2944–2953) | Depends on h; no sticking event |
| **Differential** | Locking law (preload, power, coast, difference term), difference predicted at mid-stage, without overshoot | Torque = inertia / h × (ωa − ωb), capped by a fixed capacity (l. 2976–2982) | Depends on h; different form |
| **Suspension** | Instantaneous extension speed, from the velocities of the bodies; rigid joints with a return ω₀ = 288 s⁻¹ | Deflection speed by finite difference (x − x_previous)/h (l. 3275); spring per corner, without joints | Delay of one pass on the damper's speed, which depends on h |
| **Tyres at low speed** | Static grip anchor integrated (§3.6) | Minimum slip speed (`min_speed`) | Mechanism missing from the port |
| **Inputs** | Once per 1/360 s, for the instant of the end of the step, interpolated (`Fixed Rate Inputs`); steering and gear at each step | Read once per frame (`drive_frame`), without interpolation; steering (`player_steer`) and gear (`gear_input`) once per call of 1/60 s (l. 3977–3987), held for 6 passes | Rate 60 Hz against 360 Hz |
| **Tyres: thermal, wear** | Once per step, after the integration, dt = 1/360 s | In each pass, during the evaluation (`tyre_heat` l. 3433, `wear_step` l. 3434) | Same rate; computation made in the pass rather than after |
| **Brakes: temperature** | Once per step, after; disc wear, fading and wheel inertia updated | In each pass (l. 3463–3468); fading by a law of the port's own | Same rate; no disc wear nor inertia update found |
| **Fuel, engine thermal** | Once per step, dt = 1/360 s; mass carried by a tank body | In each pass (`engine_output` → `engine_heat`); mass of the body recomputed once per call of 1/60 s (`end_of_call` l. 3927) | Rate of the mass: 60 Hz against 360 Hz; no tank body |
| **Head** | Body of the multibody system, integrated in the midpoint | Separate `head_step`, once per pass (l. 3994) | Not coupled back to the body |
| **Hits with the other cars** | 40 Hz; impulse spread as a constant force J × 40 during 9 steps | Feeler contacts by penalty, at each pass (`body_contacts` l. 3530), plus returned impulses | Different rate and form |

---

## 7. Findings for the port

These are findings, not settings. They say what must be reproduced so that the physics does not depend on a choice of step.

1. **Midpoint at 1/360 s**:
   - evaluate all the forces at the start of the step;
   - predict over h/2 by explicit Euler (wheel speeds, engine revs and shaft included);
   - evaluate again at the middle;
   - start again from the initial state for the full step with the derivatives of the middle;
   - for the body: position with the velocity of the middle; exact rotation; angular momentum integrated.

   Cost: 720 evaluations of the forces per second, against 600 in the old port at 600 Hz and 360 today.
2. **Rotation of the wheels**:
   - remove the implicit stiffness term of the tyre: the tyre's torque is explicit at each stage;
   - replace the "h·brake/I ≥ |ω|" by the game's lock: a stopped wheel stays so as long as the torque needed does not exceed the brake torque, and the instant at which it reaches zero is computed in the stage.
3. **Engine and clutch**:
   - engine torque at the revs of the start of the step for both stages;
   - clutch and gearbox as stuck or slipping locks, with a capacity and a sticking event, instead of the formulas in Δω/h.
4. **Differential**: locking torque computed on the difference predicted at mid-stage, then brought back so as not to invert the difference. The locking law itself belongs to another note.
5. **Dampers**: extension speed taken from the velocities (body and wheel), not from the difference between two passes.
6. **Controls**: to be read at each step of 1/360 s, for the instant of the end of the step. On the Vita, without a sampling thread, it comes down to one value per frame, like `Fixed Rate Inputs` = 0. Steering and gear are then computed at each step, at the current speed.
7. **Slow quantities**: do them once per step after the integration, dt = 1/360 s. Update the mass carried by the fuel at each step.
8. **Hits between cars**: at 40 Hz, as a constant force J × 40 during 9 steps. A choice to make with the user, because the port has its own contact scheme.
9. **Refinement**: the game's criterion applies to each body of the multibody model, joint reactions included. The port has only a body and scalar wheels. Applied to the body alone, with the same formula and the same constants, it would almost never trigger (§2.5). It can be reproduced identically only with wheel bodies and joints. Without them, the midpoint alone is the part that counts.

---

## 8. Uncertainties

1. **Inventory of the bodies**: body, wheel bodies, uprights, rigid axle, tank, head. It is deduced from the calls. The exact list and the masses per car were not recorded, and they condition the real frequency of the refinement.
2. **Real frequency of the refinement**: not measured. §2.5 is an inference drawn from the form of the criterion.
3. **Unknowns of the transmission system**: the structure is sure (four brakes, shaft, clutch; stuck or slipping; events). The precise meaning of some fields is less so: torque limit of the shaft out of gear, second factor of the clutch capacity, coefficient of the gearbox friction.
4. **Current brake torque** (wheel+0xF4): written by the reading of the controls, once per step. The detail of the ABS and of the traction control in this function was not followed.
5. **Option `byte_752F5C`** (body–scenery contact at 13 points): the PLR key that controls it was not identified.
6. **Holding springs** at 160,000 N/m, under a flag: role not established (garage or jacks, very probably).
7. **Quantity of the front wheels** averaged over 4 steps, and rack force: their use by the force feedback is probable, not proven.
8. **Stabilisation of the joints**: the values 288 s⁻¹ (and 128 by default) are sure. Their reading as Baumgarte gains (position × ω₀², velocity × 2ω₀) rests on the form of the terms in `sub_624AE0`.
9. **Hits at 40 Hz**: the mechanism (impulse × 40, buffer emptied at each general pass) is sure. The inventory of the hits handled by `sub_5A7BD0` (cars between themselves, objects) was not detailed.

**Levels of certainty**

- **Strong** (disassembly read, floating-point stack followed):
  - splitting of the step and constants;
  - midpoint of the bodies and of the scalars;
  - single reduction without a new check;
  - reading of the controls once per step, before the loop, for the instant of the end of the step;
  - slow quantities once per step, fixed dt;
  - engine torque at the revs of the start of the step in both stages;
  - explicit tyre torque.
- **Medium**: precise meaning of some fields (points 3 to 7 above).

## 9. Additions of 16 November 2026, evening (work item 10) [H]

- **Uncertainty 6**: the springs of 160,000 N/m under a flag are the pit jacks (`spec_annexes_physique` §13.1).
- **Freewheeling below `MinSpeed`**: with the multibody (full wheel bodies in the criterion), the NSC freewheeling decelerates by 0.36 m/s² at 14.8 and 13.6 m/s, by 0.24 to 0.34 m/s² below 13 m/s; the wheel speeds vary by ±0.2 rad/s, without the oscillation of ±1 rad/s at 100 Hz of the one-body model (harness `coastw`).

## 10. Additions of 16 November 2026, night (end of work item 10) [H]

- **Uncertainty 3 (unknowns of the transmission)**: resolved by `spec_transmission_joueur` §2.1, §5 and §10. Torque
  limit of the shaft out of gear: `BaulkTorque` (no limit with the gearbox stuck, 0 in neutral); second factor of the clutch
  capacity: the factor c_s of the semi-automatic shifts, multiplied with the pedal, capacity × (1 − c)(1 − c_s);
  gearbox friction: `ClutchFriction` on the input shaft, linear below 2 rad/s, × 0.35 in neutral.
- **Number of trials of a step**: no bound (§2.4). The floor of 2⁻¹⁸ s of a reduced trial bounds a step of 1/360 s to
  729 trials. The port no longer has a bound at 64 trials (it was never reached: harness identical without it).
- **Precision**: `sub_581500` sets the 53-bit precision at its entry (`spec_multicorps` §19): remainder, duration of the
  trials, clock and criterion are computed in double.

## 11. Additions of 16 November 2026, night (work item 9, cost of the simulation) [H]

Read in the copy `p1_trans` (queries `cost_08` to `cost_11`).

- **Criterion of a body** (`sub_623640`, called for each body by `sub_6361E0`, which keeps the smallest ratio):
  - force: nothing if |F_m − F₀|² ≤ ¼|F₀|²; otherwise e = |F_m − F₀| / (|F₀| + 128·m), m the field of the body that follows the mass
    (its inverse is stored just after); ratio 0.5/e if it is below 1;
  - torque: nothing if |τ_m − τ₀|² ≤ ¼|τ₀|²; otherwise e = |τ_m − τ₀| / (|τ₀| + 128·I_min), I_min the smallest of the three
    principal moments of the body (`sub_6231C0` stores the three moments then their inverses: they are indeed the moments,
    not their inverses); the ratio of the body is the smaller of the two.
  Same result as the form of §2.2 (the two shortcuts change nothing).
- **Wheel bodies**: `sub_5695E0` removes from the body's torque the component on the wheel's axis (first column of
  R), at the start of the transmission of each stage; the end of `sub_573720` gives back to the wheel body its own rotation
  torque on this axis (and −B to the carrier, the reaction of the shaft on the casing): `spec_multicorps` §8.4. This torque is thus
  in τ₀ and τ_m of the criterion.
- **Consequence**: in wheelspin (start, throttle back on in a short gear), the net torque of the own rotation of a
  wheel changes sign or magnitude between the start and the middle of a trial. With the floor 128·I_min (GT ONE of
  RallyWorld: I_min 0.524 kg·m², that is 67 N·m), almost every trial is then reduced. Harness (`mbtime`, 20 s, throttle 0.6
  from standstill): GT ONE 11,070 trials for 7,200 steps (1,373 reduced, up to 1.5 per step during the start), NSC 843,
  Hammer 243, rTrainer 2; the body of the smallest ratio is **always a wheel** (`prof phys:` of the port, "cut: wheels").
  The port does the same operations as the game (criterion, removal of the axis torque, torque given back): **the game redoes
  as many**, and the port has nothing to correct. Only the cost is specific to the console (each reduced trial redoes an
  evaluation of the middle and a solving).
