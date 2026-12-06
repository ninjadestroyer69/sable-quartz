# Clean-room specification — AI: suspension of the simplified model, bump stops, jacks, wheel inertia, retirements (rFactor 1.255)

16 November 2026. Read in `rFactor.exe` 1.255, private copy `p1_susp/rf.i64` (queries `q.py`, raw outputs `p1_susp/ia1.txt` to `ia52.txt`), for the behaviour only. The `sub_XXXXXX` and the offsets are landmarks. Player files read without modification: engines, HDV and TBC of `GameData/Vehicles` (among them `RALLYWORLD4.0`), `UserData/xfg/xfg.PLR`, `UserData/LOG/Results/*.xml` (written by the real game).

Notes completed: `spec_ai_physics.md` §2.3, §2.4 f, §2.7, §2.8; `spec_ia_pneus.md` §3.5, §3.8; `spec_annexes_physique.md` §2.12, §3.4, §7.1; `spec_hdvkeys.md` (composition of ρ); `spec_replacements.md` §3; `spec_erreurs.md` §3.7; `spec_stands.md` §3.8.

---

## 0. What to remember

1. **The serial retirements of the RallyWorld AIs are the game's rule**, not a driving defect: the AI's engine timer wears at (1 + boost notch × `BoostEffects[2]`) per second, and 68 of the 99 RallyWorld engines write `BoostEffects=(…, …, 1)` with a notch from 1 to 9: wear × 2 to × 10. With `Failure Rate` 2 (the user's PLR), the timer is in addition divided by s (9 for 5 laps at Brianza_JR, 13.5 for 3 laps). Without failures (`Failure Rate` 0), the 12 AIs finish (§1).
2. **The AI's corner uses neither the radius of the 3D model, nor the motion ratio, nor an undertray**: wheel point set by `RideHeight`, `Radius` of the TBC and the static deflection; springs and dampers of the setup × `SpringMult` / `DamperMult` as they are; one bump stop per axle; nothing else carries the body (§2, §3).
3. **The inertia of an AI wheel is twice `SpinInertiaAI`** (or twice `SpinInertia`) (§4).
4. **An AI's retirement status goes to 2 only when `Vehicle Removal` falls due** (or at its stall, gearbox stuck): in the meantime the car stays at the side, still "racing" (§7).

---

## 1. Engine failures of the AI with RallyWorld (completes `spec_annexes_physique` §2.12 and §3.4)

**Chain read** (high certainty, each link reread):
- `Game::Restart` (`sub_463DD0`) calls `Steward::Restart` (`sub_489470`, which sets s) **before** the reset of the cars (`sub_461680` → `sub_480D90` → `sub_5A71A0` → `sub_5A1630` → `sub_59F140`): the timers are thus drawn with the s of the session that starts.
- `sub_59F140`: with `Failure Rate` 1 or 2, T_i = k·`LifetimeAvg` + n·k·`LifetimeVar` (k = 1; 1.5; 1.65; 1.8); in the race with `Failure Rate` 2, T_i/s.
- s (`sub_489470`): by the laps, (`RaceLaps`·120/`RaceTime` + 1)/(N + 1); "laps" criterion of the PLR (`Race Finish Criteria` 1): no time term.
- `sub_59E800` (1 Hz, at the green, outside status 10): if the engine timer is positive, it first loses dt·(b·`BoostEffects[2]` + v_r·`RamEffects[3]`) **whatever the sign of this term**, brought back to 10⁻⁷ if it goes to 0 or below; then each positive timer loses dt.
- b = the notch of the setting `EngineBoost` of the AI's setup (`sub_5A1630` reads the setting's index in the setup object, `sub_597410` stores it); `sub_5B5140` bounds the index read to [0; number − 1]; the constructor of a setting (`sub_5B34C0`) sets base 0, step 0, **number 1, index 0**: without `EngineBoostRange`, b = 0 (the test "index = −1" of the preparation is never true with a setup built normally: resolves uncertainty 14 of `spec_annexes_physique` §11).
- `BoostEffects`: three values read as they are by the engine reader (`sub_5AAD90`), only the first is converted (rpm → rad/s). The third is thus an **extra wear per notch** (0.052 = +5.2 % for the FBMW07; 1 = +100 %).
- v_r of the AI (`sub_593820`) = speed of the wake along the body × `RamDraftMult` − speed of the body along its axis (front = −z).

**Installed engines** (148 engine files reread): 49 without boost; RallyWorld: 21 with wear × 5 (b = 4), 20 × 2, 13 × 10 (b = 9), 6 × 3, 3 × 7, 2 × 6, 2 × 8; 2 FBMW07 × 1.052. No engine has `BoostEffects` without `EngineBoostRange`.

**Figures.** Hillclimb 4x4 (`HILLCLIMB4X4_engine.ini`: `LifetimeAvg` 9,000, `LifetimeVar` 4,000, `EngineBoostRange=(0.01, 1, 10)`, `EngineBoostSetting=10` → b = 9, wear × 10): at Brianza_JR (`RaceLaps` 53), 5 laps → s = 9, timer 1,000 ± 444 s, emptied in **100 ± 44 s** of green; 3 laps → s = 13.5, 67 ± 30 s. RallyCross (`LifetimeAvg` 15,000, b = 5, × 6) at Lienz_GP (`RaceLaps` 40, `RaceTime` 120), 2 laps → s = 13.67: 183 ± 104 s, that is before the end of the first lap of 7.2 km. Even at `Failure Rate` 1 (s = 1), an engine with wear × 10 lasts 15 minutes on average.

**What the real game thus does**: in a short race with the "time scaled" failures, most of the AIs of these classes break their engine in the first or second minute, leave the road (retirement, §7) and stay at the side. This is what the port shows. No results file of the real game (`UserData/LOG/Results`) contains a RallyWorld race of more than a few seconds: no direct trace; the proof is the reading of the exe.

---

## 2. Preparation of the AI's corner (`sub_5A1630`)

Per wheel i (0 FL, 1 FR, 2 RL, 3 RR), with the setup (setting = base + step × index) and the wheel block of the HDV:

- **Spring** k_s,i = (`Spring` + `SpringRubber`, 0 if its index is 0) × `SpringMult` + ½ × third spring of the axle (`Front3rdSpring` / `Rear3rdSpring`); k_s′ = k_s + (average of the four − k_s) × `AIEvenSuspension`; tyre stiffness k_t (`sub_583D50`: `SpringBase` + `SpringkPa` × the setup's pressure × (T_opt + 273.16) / (T_start + 273.16), the pressure at the optimum temperature, `spec_ai_physics.md` §34); series S_i = k_s′·k_t/(k_s′ + k_t); **k_i = `AISpringRate` × S_i**; share of the spring in the travel of the series φ_i = k_t/(k_t + k_s′).
- **Damper**, four slopes: (`SlowBump`, `FastBump`, `SlowRebound`, `FastRebound`) × `DamperMult` + ½ × the corresponding third damper of the axle, each × (`AIDamperSlow` + `AIDamperFast`); thresholds −`BumpStage2` (bump) and −`ReboundStage2` (rebound), **as they are** (a `ReboundStage2` written positive gives a negative threshold: the rebound is then always on the fast slope).
- **No motion ratio**: the AI's preparation reads neither `PushrodSpindle` / `PushrodBody` nor `AdjustSuspRates` (440 installed HDV have `AdjustSuspRates=0`). `SpringMult` and `DamperMult` are modified nowhere after their reading.
- **Dry static weight** W_i = `Mass` × 9.81 × share of the wheel by `CGRight` and `CGRear` (FL: (1 − CGRight)(1 − CGRear), etc.); static deflection e_i = W_i / S_i (the series **without** `AISpringRate`).
- **Wheel point** (body's frame, origin at the total CG): x and z of the model; height = −(height of the CG above the reference plane) − `RideHeight`_i + `Radius`_i (TBC) − e_i. At rest (the spring carries `AISpringRate` of the weight, the compensation the rest), the body is at its ride heights minus half the tyre's deflection.
- **The object's CG** (*read on 22 November 2026*, `sub_5A1630` with `sub_593A30`), which the wheel points are taken from: x between the means of the left and right wheels' x by `CGRight`, z between the means of the front and rear wheels' z by `CGRear` (the setup's values as they are, no fuel); height over the reference plane h₄₀ = [m_f × `FuelTankPos`.y + (`Mass` − m_u) × `CGHeight` + Σ m_b × y_b] / (m_f + `Mass`), m_f = 0.4 × 0.74 × the tank (the setup's `FuelRange` at its top) + 0.5 kg, the bodies b the PM file's `fl_wheel`, `fl_spindle` … `rr_spindle` (at their corner's r_eff at the mounting − `RideHeight`) and `rear_axle` (at its PM height above the rear wheels' PM mean, on their mean), m_u their sum. It is fixed at the preparation: the fuel's mass changes, not this point. The tables' CG height +0x3CC0 is h₄₀ + 0.75 × Σ (dry share × `RideHeight`) (`spec_hdvkeys`, AITableParams). (`GraphicalOffset`'s y cancels out of this height; its x enters the frame's x: every installed HDV has x = 0 and z = 0, not followed further.)
- **Effective radius** r_eff: set **at the fitting of the tyre** (`sub_5A0870`, preparation and change of tyres) to 0.98 × (`Radius` + 50 × `RadiusRPM`′ / `Radius`) (`RadiusRPM`′ per rad/s); then, at the end of each call of 1/40 s (`sub_5A1290`), r_eff += 0.25 × (`Radius` + |ω|·`RadiusRPM`′ − ½·F_z/k_t − r_eff).
- **Bars**: (setting of the bar, by the law `AntiSwayParams`) × `AISpringRate` × 0.5, brought closer to their average by `AIEvenSuspension`.
- **Bump stop per axle**: threshold = average over the two wheels of max(`Packer`; ½ × third packer of the axle) − `BumpTravel`; stiffnesses c₁ = ¼ Σ `BumpStopSpring`·`SpringMult`, c₂ = ¼ Σ `BumpStopRisingSpring`·`SpringMult` (sums over the two wheels).
- **Reference of the remaining travel** per axle: average of the e_i + average of the `RideHeight`.
- **Initial state**: kept compression 0, rate of its variation 0, ring of the last four travels at 0, index 0, jack lift 0.
- **Wheel inertia**: see §4. **Brakes**: torque of the axle = ½ × (sum of the two `BrakeTorqueAI` if **both** are > 0, otherwise sum of the two `BrakeTorque`) × share of the axle (`RearBrake`).

Certainty: high (read line by line, keys identified by the HDV reader `sub_5A9470` and the setup writer `sub_5B77B0`); high since 22 November 2026 for the height of the CG too (the mass and height `sub_593A30` returns are those of the PM file's wheel and spindle bodies and `rear_axle`, read).

---

## 3. The pass (`sub_597FB0`, `sub_592930`), in order

1. Position and speed of the point of each wheel (rigid body).
2. Per wheel: ground of `spec_ia_pneus` §3.8; d = (y_point − h_relief − jack lift) × n_y; x = r_eff − d.
   - x ≥ 0: v = ½ × (n · speed of the point + (x_kept − x) × c), c the rate (§ below); bump (v ≤ 0): F = v × slow slope if v ≥ −`BumpStage2`, otherwise v × fast slope − `BumpStage2` × (slow − fast); rebound: symmetric with −`ReboundStage2`; **load = k·x − F, without a floor**; x_kept ← x; bar input = φ·n_y(body)·x; contact point (body's frame) = wheel point − n·d.
   - x < 0 or no triangle: load 0, bar input 0, **x_kept ← 0**; the contact point keeps that of the last pass that touched.
3. Bars, front then rear: t = (left input − right input) × bar, brought back to ±max(0; min(left load; right load)); left += t, right −= t.
4. Remaining travel of the axle: ring of four values (one per pass) of [reference − average of the x_kept of the axle], H = their average. If threshold > H: e = threshold − H, the two wheels of the axle take e × (c₁ + c₂ × min(e; 0.01)).
5. Front and rear heights at the points of the undertray (interpolation of H_av and H_ar along the wheelbase), floor 0; below −3.3 mm, above 5 m/s and on a material with sparks: shower. **No force**: these heights serve only for the sparks and the AI's drag (`sub_593820`: coefficient = base + average × `BodyDragHeightAvg` + |difference| × `BodyDragHeightDiff`).
6. Compensation (`spec_ia_pneus` §3.5) added, with the fade-out on the **raw** x.
7. Tyres (a load ≤ 0 gives nothing), forces at the contact point; new compensation; loads along the normal applied at the wheel point.

**Rate c**: set to 1/(duration of the pass) at the **end** of each call (`sub_5A1290`); **reset to 0, with x_kept, by any placement** (`sub_59C540`, with or without setting back on the ground: grid, garage, stall, `CrashRecovery`). The passes of the call that follows a placement thus read no variation of compression.

**No undertray**: nothing in the pass probes the ground under the body. The body of an AI meets the track only through its feelers, in the collision pass at 40 Hz. **The position correction** of this pass (`sub_594850`) moves the body and nothing else (neither x_kept, nor anchors).

**Suspension failure** (`sub_59E800`): +0.05 m on the **height of the wheel point** of a wheel drawn at random: the corner sinks by 5 cm (and not the opposite).

Certainty: high. Not reread: how a torn-off wheel is handled in the pass (the port puts it in the air); the z heights of the undertray's points (order of the fields).

---

## 4. Inertia of the AI's wheels

`sub_5A1630`: base inertia of the wheel = **2 ×** (`SpinInertiaAI` if it is not zero, otherwise `SpinInertia`), without the disc. `sub_59D770` (start of the pass, at a gear change): effective inertia = base + (total ratio)² × engine inertia × ½ (two driven wheels) or × ¼ (four). The tyre and the tables (`sub_598D90`) read these values. Certainty: high.

**Four-wheel drive**: `sub_597890` spreads the torque by two coefficients (front, rear) stored at the preparation: 0.5 × (1 − `RearSplit`) and 0.5 × `RearSplit` (`spec_ai_physics.md` §11, reread on 16 November 2026, evening).

---

## 5. Tables: front share of the roll stiffness (`sub_598D90`)

ρ = A/(A + B), A = front track × (front bar + k₀ + k₁) × (φ₀ + φ₁ of the weight: 1 − `CGRear`), B = rear track × (rear bar + k₂ + k₃) × `CGRear`. The k are those of the pass (§2), the bars too. Resolves "exact composition of ρ" of `spec_hdvkeys`. Certainty: high.

---

## 6. Pit jacks (`sub_563220`, `sub_596180`)

During a service (player as AI), at each step, with t the time since the start of the service, A = `TireTime[0]`, B = `TireTime[1]`, lift from 0 to 0.096 m in 0.6 s:
- line "four tyres" or "front tyres" requested: front wheels from 0.2 s to 0.8 s, set back at A;
- "four tyres" or "rear tyres": rear wheels from B − A + 1.0 s to B − A + 1.6 s, set back at B;
- "left tyres" or one left tyre: left wheels from B − A + 0.6 s to B − A + 1.2 s, set back at B;
- "right tyres" or one right tyre: right wheels from 0.6 s to 1.2 s, set back at A;
- nothing after the end of the tyre part of the service (time of the tyres + its random amount); everything at 0 at the end of the service.

For an AI, the lift ℓ of a wheel raises the ground that its suspension reads (§3, point 2): its physics thus runs during the service. For the player, it is the anchors of the jack springs (`spec_annexes_physique` §7.1). The law as it is may never lift a car (a single left tyre: B − A + 0.6 s after the end of the tyre part). Certainty: high for the timetable; the flags per line of the menu are set by the planning (`sub_560670`) when the line has a choice.

---

## 7. Retirement of an AI: when the status goes to 2 (completes `spec_erreurs` §3.7, `spec_replacements` §3)

- Checks every 5 s (`sub_42B5B0`): mechanical state 2, fuel ≤ 0.001 or fewer than four wheels → "retirement" state (off the road, brake at the side, engine cut at each check **in the race**). **Outside the race** only, below 1 m/s: stint recomputed (`sub_4278F0`), car put away.
- **In the race, the status of the record (0 racing, 1 finished, 2 retired) does not change at that moment.** It is written by the handling of a retirement event (`sub_467BF0`, status 2 if 0, the car's reason if none), posted by `sub_467C70`, called for an AI:
  - by **`Vehicle Removal`** (`sub_5A0DA0`), when it falls due (30 s of standstill below 2 m/s within 1 + 0.08 × 30 m, after the green, outside its garage): failure smoke turned off, event posted; near the track (less than 7 m beyond the edge, or walled edge): mechanical state 2 and, in the race, car placed in its garage; further away, the AI puts it away at its next tick (retirement status and less than 1 m/s);
  - by the computation of the stint **at its stall** (`sub_562CA0` → `sub_4278F0`) when its race is over for `sub_422C60`: status already set, laps done, **gearbox stuck**, or a test of the physics object not followed.
- **Gearbox stuck** (gearbox failure, state 1): at the 5 s checks, state 1 **and** gearbox stuck **and** lap + 2 < laps of the race → pit request; at the stall, retirement (reason 2).
- `Vehicle Removal` does not exclude a car that is retiring; its timer restarts from 0 at each check made above 2 m/s.
- **AI finished or disqualified** (status 1 or 3), stationary for 15 s within 2.2 m: failure smoke turned off and, in the race, a byte of the physics object set to 0; the graphics update (`sub_5A6500`) copies it and changes the visibility of an instance of the model: the **driver** leaves the car (byte at 1 at the preparation).

Certainty: high for the writers of the status and the conditions; medium for "driver" (deduced from the visibility call on an instance of the car).

---

## 8. What the port does since 16 November 2026

Addition of 16 November 2026 (evening): the timetable of the jacks of §6 also applies to the player's service (`race.c` `pit_update`, `physics.c` `phys_set_jacks4`, one lift per corner).

`physics.c`: `ai_rates_now`, `step_ai` (points 2 to 7 of §3), `ai_radius_mount`, inertia × 2, rule of the two `BrakeTorqueAI`, `ai_roll_front` (§5), intake speed, signed wear of the timer, `phys_ai_jacks`, `phys_ai_box_stuck`, `phys_ai_effects_off`; `undertray_contact` and `UNDERTRAY_REACH` removed. `ai.c`: `jack_lifts` and the served car whose physics runs, `bot_removal` (recorded retirement, AI finished), retirement at the stall with the gearbox stuck, `ai_driver_out`.

**Not ported, with the reason**:
- ~~the AI's drag according to its heights and its lateral and vertical drags~~: ported on 16 November 2026 (night), `spec_ai_physics.md` §16;
- the sparks of the AI's undertray and the driver out: drawing side (no separate driver instance in the port); the state is exposed (`ai_driver_out`);
- ~~the front/rear split of the torque of a four-wheel drive AI~~: reread and ported on 16 November 2026 (evening), `spec_ai_physics.md` §11;
- ~~the CG height of the AI's preparation (fuel at 40 %): the port keeps its own~~: ported on 22 November 2026 (the object's CG, x, z and height, `ai_cg`; the tables' +0x3CC0, `ai_hcg`).
