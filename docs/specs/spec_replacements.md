# Clean-room specification — Car replacements: what the game moves in one go, and when (rFactor 1.255)

15 November 2026. Note written for the user's observation: "there is indeed something that respawns the vehicles and is not part of the game", "it happens a lot during a collision, wall or another car".

**Sources.**
- `rFactor.exe` 1.255, private copy `p1_susp/rf.i64` (queries `p1_susp/q.py`, raw outputs `p1_susp/rs1.txt` to `rs15.txt`). Read for the behaviour only.
- Player's files, read without modification: `UserData/xfg/xfg.PLR` (`CrashRecovery`, `Vehicle Removal`, `No AI Control`).
- Notes cited, not redone here: `spec_collisions_joueur.md` §7 to §10, §14, §16; `spec_contact.md`; `spec_tick.md` §4.8; `spec_placement.md` §3.3 to §3.6; `spec_formation.md`; `spec_drapeaux.md` §3.5; `spec_garage.md` §3.6; `spec_stands.md` §3.10; `spec_erreurs.md` §3.7; `spec_safetycar.md`; `spec_controle_ia.md` §2.6; `spec_multicorps.md` §8.3.

**Conventions.** The `sub_XXXXXX`, addresses and offsets are landmarks. "Check" = one pass of the rule, every 0.125 s (45 steps of 1/360 s). The cars concerned are those whose control type is 0 (local player) or 1 (local AI).

---

## 0. What to remember

1. **A collision never replaces a car.** The pass at 40 Hz gives a plastic impulse and translates the car by the depth δ along the normal (`spec_collisions_joueur` §7 to §10, `spec_contact`). No safeguard of position or speed was found in this pass: no reset of a crazy value, no cap on the correction, no going back.
2. **Only two automatic rules** move a car on the track, both called every 0.125 s by the world loop (`sub_4625A0` → `sub_5A6E50`, which always ends with `sub_5A0DA0`):
   - **`CrashRecovery`** (§2): a car **turned over** for more than 4 s is put back on its wheels on the spot; a car whose wheels **no longer have a ground triangle under them** goes back to its last sound pose.
   - **`Vehicle Removal`** (§3): a car **still for 30 s** near the track is put out of use; in a race, it is placed in its garage.
3. **"Without a ground triangle" is not "in the air".** The field that `CrashRecovery` counts is the pointer of the triangle found under the wheel by a search **without a limit downwards**. A wheel off the ground, by 5 cm or by 10 m, keeps its triangle. Only a car beyond the edge of the ground mesh, in a hole of the mesh or under the track is counted. A car lifted by a hit, resting on another one or on a wall, is **never** replaced by this rule.
4. The other replacements of the game are session rules already described (grid, formation, stall, garage, safety car, Esc): §5.

---

## 1. Where the two rules are

- `sub_5A6E50(0,125)`: called by `sub_4625A0` every 45 steps for each car (`spec_tick` §4.8). It does nothing if the control type of the car (physics object + 8112) is above 1.
- Bits of the option: byte `byte_7563B0`, the session copy of `CrashRecovery` (option object at `unk_7525D8` + 0x3DC4, step of 0x24 per session type, value at + 0x14). PLR: `QUICK CrashRecovery="3" // 0=none, 1=artificially keep cars on track, 2=flip cars upright, 3=both`.
- `sub_5A0DA0(0,125)`: called at the end of `sub_5A6E50` **in every case**, even with `CrashRecovery` at 0 (first return when bit 1 is absent, final return otherwise). It reads `flt_756344`, the value of the option object registered under the name **`Vehicle Removal`** (`unk_7525D8` + 0x3D58, value at + 0x14; help "Seconds until stationary vehicle is removed from track"; default 30, minimum 0). Its neighbours in the same registration block are `Debris Removal` and `Parts Duration`.

Certainty: **high** (read in the code and in the registration table of the options).

---

## 2. `CrashRecovery` (`sub_5A6E50`)

### 2.1 Bit 2: put back on its wheels

- u_y = vertical component of the "up" axis of the body (object + 10372), v = norm of the speed of the state at 40 Hz.
- If u_y ≥ 0.5 or v ≥ 5 m/s: the turning-over timer goes back to 0.
- Otherwise it gains 0.125 s. Beyond **4 s**:
  - the car is stopped (§2.3, point 1);
  - new orientation: the **yaw is kept** (computed from the longitudinal axis), **pitch and roll set to 0**;
  - the car is placed again by the common placement function (`sub_59C540`) with its **last argument at 0: without setting back on the ground** (`spec_placement` §3.6). The point that the placement holds fixed is the **reference point R** (`sub_595200`, `spec_placement` §3.3: on the lateral axis of the CG, at the front of the car's box, at the level of the front supports). The car therefore turns about R, and R stays where it was.

### 2.2 Bit 1: keep on the track

**Count of the wheels** (object + 3180 + 356·i for the presence, + 10952 + 488·i for the field read):
- R = wheels present (not torn off).
- S = wheels present whose field + 10952 + 488·i is **null**. It is a **pointer** (compared as an integer, and read elsewhere as a pointer to the ground triangle and its material: `sub_5A0430` takes the surface sounds from it, `sub_596F10` the name of the material for the telemetry).

**What this pointer is worth.**
- **Player's car**: `sub_593310`, at each step, copies the field + 0x2D4 of each wheel of the full model. This field is written by the evaluation of the tyre (`sub_56DD80`):
  - wheel torn off: 0;
  - otherwise, the game probes the ground at the four corners of the mesh of 3p that contains the low point of the tyre's lens (p = max(0.22; √2·0.45·width), `spec_multicorps` §8.3; the four probes start 0.1 m above the centre of the wheel, without a limit downwards). The field takes **the triangle of the first probe**, that of the corner (⌊x/3p⌋·3p, ⌊z/3p⌋·3p), **before** the penetration test;
  - if the tyre does not touch, the function leaves at that moment: the field keeps this triangle;
  - if the tyre touches, the field is replaced by the triangle under the contact point, or failing that by that of a point of the 4 × 4 grid.
  - The field is therefore null only if **no triangle** exists under this corner, at whatever depth.
- **AI car**: the ground probe of each wheel (`sub_592930`, called by `sub_597FB0` at each pass) stores in the wheel (+ 0x184 of the wheel, that is + 10952 + 488·i of the object) the triangle **vertically nearest to the hub, at most 1.2 m above, without a limit below**, trying first that of the previous pass, kept as long as the hub is above its footprint (detail: `spec_ia_pneus` §3.8). The compression, the load and the damper come next; the pointer stays the same whether the wheel touches or not.

**Sound pose** (only recorded, no reset):
- condition: no pose recorded yet (the kept position is exactly (0, 0, 0)), **or** S = 0 and R ≥ 3 and u_y > 0.7071 and v² > 1 and counter zero;
- it is then taken if the car has moved more than 1 m (squared distance > 1) away from the kept pose;
- the kept pose = the position of the object (its CG) **and its three angles** (pitch, yaw, roll, object + 10404 to + 10412).

**Reset**: if the recording condition is not met, and if (S = R and counter > 0) or counter > 24:
- the car is stopped (§2.3, point 1);
- its position and its **three angles** take those of the kept pose again;
- it is placed again by `sub_59C540` **without setting back on the ground** (same path as in §2.1): exactly at the kept pose.

**Counter** (byte, capped at 255): reset to 0 if S ≤ 1, otherwise +1. It is not reset to 0 by a reset: a car that still has two wheels or more without a triangle is reset at each check.

**Consequences.**
- All the wheels without a triangle two checks in a row (0.125 to 0.25 s), or two wheels or more for more than 3 s: back to the sound pose.
- Cases that trigger: car thrown **over the edge of the ground mesh** (beyond a wall without ground behind), fallen **into a hole** of the mesh, gone **under the track**.
- Cases that do not trigger: car in the air above the track (jump, hit), car on two wheels against a wall, car resting on another car, car stuck on a kerb or an edge: their wheels all have a triangle under them.

### 2.3 What the reset touches, and what it does not touch

1. **Stop** (`sub_596240`): linear and angular speeds of the state at 40 Hz at 0, rotation speed of the four wheels at 0.
   - **AI**: request of gear 0 (`sub_5952D0(0)`: neutral).
   - **Player**: the whole full model stopped (`sub_56AE60`: speeds of all the bodies, rotation of the wheels, shafts of the transmission) and request of a shift to **neutral** (`sub_56C330(0, 4)`).
2. **Placement** (`sub_59C540`, last argument 0): orientation set from the angles (`sub_60BE80`), position such that R falls at the wanted place, then:
   - the two compression fields of each wheel of the object at 0;
   - nearest waypoint searched again;
   - **player**: the full model is moved **as a block** to the new pose (`sub_56AF30` → `sub_636250`: all the bodies undergo the same translation and the same rotation, their relative positions kept), and the contact memories of the tyres are erased;
   - a "has just been placed" flag forces the next step of the AI.
3. **Nothing else**: neither the engine (it keeps running), nor the tyres (wear, temperatures), nor the brakes, nor the fuel, nor the damage, nor the failure timers. The car is **not** set back on the ground: it takes the sound pose again as it was, on its wheels (u_y > 0.7071).

**Angles of the game** (`sub_593310`, `sub_60BE80`), with M the matrix of the object (rows = world components, columns = left, up, back axes of the car): pitch = −asin(M₁₂), yaw = atan2(M₀₂, M₂₂), roll = atan2(M₁₀, M₁₁) (if |M₁₂| = 1: yaw = atan2(−M₂₀, M₀₀), roll 0); and in return, with s/c the sines and cosines of pitch p, yaw y, roll r: M₀₀ = s_y s_p s_r + c_r c_y, M₀₁ = s_y s_p c_r − s_r c_y, M₀₂ = s_y c_p, M₁₀ = s_r c_p, M₁₁ = c_r c_p, M₁₂ = −s_p, M₂₀ = c_y s_p s_r − c_r s_y, M₂₁ = s_p c_y c_r + s_y s_r, M₂₂ = c_y c_p.

Certainty: **high** for the rule, the count, the pose (position and three angles), the absence of setting back and the stop; **medium** for the exact meaning of a few fields reset to 0 in `sub_59C540` (compressions, contact memories), not followed further.

---

## 3. `Vehicle Removal` (`sub_5A0DA0`)

At each check, for a car of type 0 or 1:

1. The stillness timer T (object + 15496) is read then **reset to 0**; it takes back its value + 0.125 only if all that follows allows it.
2. If v² > 4 (more than 2 m/s): end.
3. **Finish status** of the car (score record, vehicle + 15652: 0 racing, 1 finished, 2 retired, 3 disqualified):
   - **0 (racing)**:
     - if the car is more than (1 + 0.08·VR) m (VR = `Vehicle Removal`; 3.4 m with 30) from the kept reference point (object + 15484, position of the CG) **and** u_y ≥ 0.5: this point becomes the current position; end;
     - **AI**: if its AI state is 12 (waiting after a stop in a race): end;
     - **player**: if `No AI Control` (`dword_752D58`) is 1: end; if its four wheels are present and its engine runs (rpm > 0.1): end;
     - if the phase of the session has reached the green (`sub_484360`: phase ≥ 5), the pit state of the car (vehicle + 10140) is not 3 (service under way) and it is not less than 2 m from its garage place (`sub_595840`: point R against `sub_482E80`): T = T + 0.125;
     - if T exceeds VR:
       - the three intensities of the engine failure effects (object + 14356 to + 14364: the smoke) at 0;
       - nearest waypoint to the CG (`sub_41AEE0`), lateral d = (CG − wp_pos)·perp; on the side of d: excess e = |d| − road width on that side (+ 0x58 on the left, + 0x5C on the right), and "wall at the edge" if the collision width on that side (`wp_dwidth`, + 0x98 / + 0x9C) is not larger than the road width;
     - the retirement event of the car is posted (`sub_467C70(1)`, in a race only; it sets its finish status 2: complement below and §8);
       - if e < 7 m or wall at the edge: **mechanical state 2** (object + 14384, "out of use", `spec_degats_ia` §1); **in a race** (session type 7): the car is placed **in its garage** (`sub_482E80` → `sub_59C540`, without setting back) and the pit state starts again from 0 (`sub_562E30(0)`);
     - **player** (type 0), near the track or not (the write is outside the test of the 7 m): exit state `dword_AB8AE0` = 2, that is **immediate return to the monitor**, and retirement in a race (§8.2);
       - T is not reset to 0: as long as the car stays there, the rule runs again at each check.
   - **1 or 3 (finished, disqualified), AI only**: if it has not moved more than 2.2 m from the kept point, T gains 0.125; beyond **15 s**, T = 0, failure effects at 0 and, in a race, the "driver present" byte of the object (+ 15545, set to 1 by the repair, read by the graphics update `sub_5A6500`) goes to 0: the driver disappears from the car (§8.3). Otherwise the kept point follows the car. No move.
   - **2 (retired)**: nothing.

**Consequences.**
- A stuck AI (against a wall, against another car, in the gravel trap) that does not move more than 3.4 m away in 30 s after the green is put out of use; in a race it disappears into its garage. Outside a race, mechanical state 2 makes it retire by its own logic (`spec_erreurs` §3.7: under 1 m/s, garage).
- A still car far from the track (more than 7 m beyond the edge, on a clear side) is never removed.
- The player is concerned only if `No AI Control` is 0, engine stopped (or a wheel missing). The supplied PLR has `No AI Control="1"`: the rule does not touch him.
- The safety car is **never** subject to this rule, nor to `CrashRecovery`: it is not in the list of cars that the call walks through (§8.1).

Certainty: **high** for the conditions, the thresholds (2 m/s, 1 + 0.08·VR, 7 m, 2 m, 15 s, 2.2 m), mechanical state 2 and the garage in a race; **high** too, since 16 November 2026, for the retirement event, the byte + 15545 and the state `dword_AB8AE0` = 2 (§8).

---

## 4. What the game does in the hits

- **Wall and scenery**: plastic impulse with the effective mass at the point, friction 0.25, sharing of the stronger, translation by δ without speed; for the player, force 40·J during the next 9 steps (`spec_collisions_joueur` §7 to §10).
- **Between cars**: same model, the translation shared according to the masses, the opposite impulse given back to the other car (`spec_contact` §5 to §9).
- **Penetration**: erased by translation, without a cap and without speed; a deep penetration creates no force.
- **Car turned over, stuck, out of the world**: only §2 and §3. No return to the garage on a hit, no "recovery" of the AI by teleportation (the recovery modes of the AI, `spec_erreurs` §3.5, are manoeuvres: brake, reverse, set off again).
- **Endless fall**: with `CrashRecovery` = 0 or 2, a car under the map is never brought back; it falls. No altitude limit was found.

Certainty: **high** for the pass at 40 Hz (read in full for `spec_collisions_joueur`); **medium** for the absence of a safeguard in the integrator of the full model (not read again for this precise point).

---

## 5. The other replacements of the game (session rules)

| Replacement | When | Note |
|---|---|---|
| Grid cell | change of phase (0, 2, 3, 4) if the car is not aligned there; start of the lights after a formation, player included | `spec_formation.md` §3.6 |
| Grid cell, every 6 s | AI in mode 1, stopped badly aligned after the formation | `spec_drapeaux.md` §3.5 |
| `[TELEPORT]` at 0.75·Vf | skip of the formation of a rolling start | `spec_formation.md` §3.8 |
| Stall (`PitPos/PitOri`) | AI stopped (< 0.5 m/s) less than 0.5 m from its stall or having passed it | `spec_garage.md` §3.6 |
| Garage | AI after a stop outside a race; AI finished; AI retired under 1 m/s; Boot | `spec_stands.md` §3.10, `spec_erreurs.md` §3.7 |
| `[AUX]` 1 | safety car coming in | `spec_safetycar.md` |
| Garage, car repaired | player: Esc, back to the monitor, start of the session | `spec_placement.md` §1 |
| Garage, without repair | `Vehicle Removal` in a race | §3 |
| Sound pose, on its wheels | `CrashRecovery` | §2 |

The pit jacks (`spec_annexes_physique` §7.1) do not move the car: they are springs anchored where the body points are at the start of the service.

---

## 6. What the port did differently (rfvita before 15 November 2026)

1. **`CrashRecovery`, count of the wheels**: the player counted the tyres **that did not touch** the ground, the AI the wheels without a surface **or more than 0.25 m** from their surface. A car lifted for a quarter of a second by a hit, or resting on another, went back to its sound pose, and at each check as long as it stayed resting there. That is the cause of the user's observation.
2. **`CrashRecovery`, the reset**: pose with the yaw alone (pitch and roll at 0) and **set back on the ground** under the position; for the AI, the pose prepared the car again (tyres at the starting temperature, brakes, failure timers, engine at idle); for the player, the full model kept the rotation of its wheels and the engaged gear.
3. **Net at −1,000 m**: the player fallen below −1,000 m was brought back to the garage and his car repaired. The game has none.
4. **AI held at the closed pit exit**: stopped dead, put back to its state before the step that crossed the exit. No AI is held at the exit in the game (`spec_nombre_adversaires` §6.5).
5. **Retired AI**: parked only if it stopped in the last quarter of a metre of the road; stopped elsewhere (on the road, against another), it stayed there. The game: retirement status and less than 1 m/s, wherever it is (`spec_erreurs` §3.7, `spec_stands` §3.10).
6. **`Vehicle Removal`**: missing.

Measurements of the port (PC without a window, rfpc 2c252e9 with rfvita 2287e18 then the correction; journal `reloc:` of `log.txt`):

| Test | Before | After |
|---|---|---|
| Brianza_JR, RALLYWORLD4, 20 AIs, player thrown straight ahead (`walldrive`), 5 min 30 | 277 (the player, `crash-track`, a loop of one reset per second after the hit) | 3 (the player, out of the ground mesh) |
| Jacksonville500, NSCRS06, 40 AIs, 8 laps, 11 min | 19,681 (19,663 `crash-track` of 33 AIs, cars piled up after a pile-up reset at each check) | 21: 3 `crash-track` (out of the mesh), 2 `crash-flip`, 1 `removal`, 8 retirement garages, 6 stalls, 1 safety car |
| Jacksonville500, RALLYWORLD4, 20 AIs, `walldrive` | 1 `crash-track` | 0 |
| Brianza_JR, NSCRS06, 20 AIs, `walldrive` | 1 `crash-track` (AI on its roof, resting on another) | 1 `removal` (AI stuck for 30 s) |
| Brianza_JR, 9, 12, 20 (AE86) and 40 AIs | 0, 1, 0, 40 (retirement, finishes) | the same |

---

## 7. Uncertainties

1. The first probe of the player (corner of the mesh of 3p): read in `sub_56DD80`; the order of the four probes and the choice of the first are clear, the computation of the corner in double precision has not been redone to the byte.
2. `sub_467C70(1)` (race event of `Vehicle Removal`), the byte + 15545 and what follows `dword_AB8AE0` = 2 are not followed. **Resolved on 16 November 2026 (§8.2, §8.3; the event: complement below).**
3. The safety car and `Vehicle Removal`: it has type 1 and a garage place (`[AUX]` 1), but its finish status and its AI state have not been read again for this case. `spec_safetycar` describes a broken-down safety car that stays at the edge, in the lead, until the end; with `Vehicle Removal`, it could be placed on `[AUX]` 1 after 30 s in a race. **Resolved on 16 November 2026 (§8.1): it is never subject to the rule.**
4. The retirement status of an AI (score record at 2): set at the decision to retire (state 5) according to the use, not read again.
5. The integrator of the full model has not been read again for a safeguard of values (NaN, speed); none was seen in the functions read.
6. The ground probe of the AI in its suspension (not `CrashRecovery`): the game takes the nearest surface at most 1.2 m above the hub; the port keeps the highest under 0.3 m above (`GROUND_REACH`, an old choice of the port for the edges). Known difference, outside this note: an AI whose hub goes more than 0.3 m under the road does not find it again in the port. **Resolved on 15 November 2026**: the probe of the AI is read again in full and ported (`spec_ia_pneus` §3.8); `CrashRecovery` now reads the triangle of the last pass of each wheel, like the game.


**Complement of 16 November 2026** (`spec_ia_suspension.md` §7): `Vehicle Removal` is the place where the retirement status of an AI goes to 2 in a race (retirement event `sub_467C70`, read by `sub_467BF0`); it does not exclude a car in the middle of retiring; mechanical state 2 is set only near the track. The branch of the finished AIs (15 s, 2.2 m) puts out the smoke and, in a race, makes the driver get out (byte copied by the graphics update). Resolves uncertainty 4 of §6.


---

## 8. Complements of 16 November 2026 (copy `p2_3b`)

Read again to resolve uncertainties 2 and 3 of §7. Landmarks: `sub_4625A0`, `sub_45F700`, `sub_5A0DA0`, `sub_467C70`, `sub_467BF0`, `sub_4BD440`, `sub_4BD0B0`, `sub_4BC7C0`, `sub_482F60`, `sub_563750`, `sub_531170`, `sub_5A6500`, `sub_58D060`, `sub_5A1630`.

### 8.1 The safety car is never subject to `CrashRecovery` nor to `Vehicle Removal` [H]

- `sub_5A0DA0` has only one caller, `sub_5A6E50`, and the latter is called only in the loop of `sub_4625A0` that walks through the list of cars (`dword_756A78`, `Value` entries).
- This list is filled by `sub_45F700` with slots 0 to 103 only (from `unk_756CA0` to `byte_9C21E0`, step of 24,392 bytes; the table has 104 entries). The safety car occupies slot 104, just beyond: it never enters it.
- Consequences: no stillness timer, no retirement event, no mechanical state 2, no placing on `[AUX]` 1 by this rule; no putting back on its wheels or return to a sound pose either. Turned over or out of the ground mesh, it stays there.
- What becomes of a broken-down safety car under yellow: `spec_safetycar.md` §3.8.
- **Current port** (16 November 2026; Corrected on 22 November 2026: the port now excludes the safety car from both `crash_recovery` and `bot_removal`, as the game, `ai.c`, the line numbers below no longer match): `ai.c:8305` excludes the safety car from `bot_removal` (conforming); `ai.c:8304` applies `crash_recovery` to it (difference: the game does not).

### 8.2 The state `dword_AB8AE0` = 2 of the player: return to the monitor [H unless stated]

**What this word is.** It is the "exit state" field (+0x0C) of the object of the driving interface placed at `0xAB8AD4` (the same object carries at +8 the byte `byte_AB8ADC`, dedicated server). Three values:
- 0: driving;
- 1: exit menu (Esc) open: the menu `0xAB8ABC` is drawn (`sub_4BAE20`), the pause and the instant replay are refused (`sub_48F620`, `sub_4527B0`);
- 2: leave the track.

**Who writes 2.**
- `Vehicle Removal`, after VR s, for the player's car in type 0, whether it is near the track or not.
- `sub_563750`: player's car in type 0, stop state 2 (in the lane), stopped at its stall (`sub_562FD0`) while no stop is allowed to it (`sub_55E630` false), with `No AI Control` = 0; the stop is closed (state 4) at the same time.
- The network message 0x29 of a server (`sub_531170`), except on a dedicated server.

**Who reads 2.**
- The loop of the interface `sub_4BD440`, called by the main loop `sub_463F90`: when the state is 2, outside a dedicated server, it calls `sub_4BD0B0`, which calls `sub_4BC7C0(1)` then sets the state back to 0. A launch mode (+0x18 of the same object) equal to 1 sends game state 6 instead (not followed, M; the command line option `skipoptions` sets this mode to 2).
- The Restart Race command (`sub_482F60`) is refused when the state is 1 or 2.
- Nothing else: no driving command, no camera, no page of the HUD reads the value 2.

**What `sub_4BC7C0(1)` does** (the path of "back to the monitor", `spec_menus_seance_options.md` §2.9):
- in a race (type 7), phase ≥ 5 (or `dword_73E5A0` = 6), if the player's car is driven locally (`sub_41A570`: type 0 or 1): retirement event on its record (`sub_467C70(1)`), finish status 2;
- in a race before the green, the race is restarted (except `dword_755B88` = 5 or `dword_7531F4`); this case does not arise here, since `Vehicle Removal` requires phase ≥ 5;
- then: recording closed, player's car reloaded and given back to type 0 (`sub_480D90`), cameras reset (`sub_439D70`, `sub_436970(0)`, `sub_4369D0(0)`, `sub_437960(0)`), page of the monitor (`sub_4BF500`, "Bounce Back to Main"), each car passed again through `sub_481640(1)`.

**So, for the removed player:**
- he is brought back to the monitor at the next pass of the interface loop (one frame); state 2 does not last: no command is "cut" in a lasting way, the camera and the HUD are those of the monitor;
- no message of its own for the removal;
- in a race he is classified as retired (the event is posted twice, by `Vehicle Removal` then by the return to the monitor; the second changes nothing);
- outside a race: simple return to the monitor, car reloaded;
- far from the track (more than 7 m beyond the edge, on a clear side): return to the monitor and retirement all the same, without mechanical state 2 or placing in the garage;
- end of the state: `sub_4BD0B0` sets it back to 0 just after the return.

**Current port** (16 November 2026; Corrected on 22 November 2026: today `race.c` `player_removal` puts the car out near the track (mechanical state 2) and, near or far, sets the interface state 2: back to the monitor at the next frame, retired in a race after the green, the car reloaded in its garage through `race_stop_drive`; the case of `sub_563750` was not compared again): `race.c:1834–1876` (`player_removal`) places the car in the garage and the driving goes on: no retirement, no return to the monitor; far from the track (`race.c:1861`), nothing at all. Difference: after VR s, set mechanical state 2 near the track, then call `race_stop_drive()` (`race.c:3921`), which already does the game's return to the monitor (retirement after the green). The case of `sub_563750` (stall without an allowed stop) has not been compared.

### 8.3 AI finished or disqualified, still for 15 s: the driver leaves the car [H unless stated]

**Rule** (`sub_5A0DA0`, finish status 1 or 3, car of type 1 only):
- the timer T is read then reset to 0 at each check; above 2 m/s it stays at 0;
- beyond 2.2 m from the kept point, the kept point takes the position of the car and T stays at 0;
- otherwise T gains 0.125 s; beyond 15 s: T = 0, the three intensities of the engine failure effects (the smoke, object + 14356 to + 14364) at 0 and, in a race only (session type 7), the "driver present" byte of the object (+ 15545) at 0. The rule starts again: the smoke is set back to 0 every 15 s as long as the car stays there.
- No event, no message, no move.

**Effect of the byte:**
- It is set to 1 by the repair of the car (`sub_5A1630`), and only there: it stays at 0 until the end of the session.
- At each graphics update of the car (`sub_5A6500`, called for each vehicle of the scene by `sub_441A00` and `sub_4420A0`), it is compared with the "driver present" byte of the graphics object (+0xCE6); if it differs, it is copied there and the current display mode is forcibly applied again (`sub_58D060`).
- Result (`spec_modeles_voiture.md` §3.8.3): in an outside view, the instances `HELMET` and `BODY`/`DRIVER` (and `ARMS`) are off: the car is shown **empty**. There is neither an animation of getting out, nor a character next to the car. In cockpit and TV cockpit of this car, `ARMS` is no longer on (M for `ARMS` on the watched car: the update of each frame switches it on again, not read again for this case).
- Its headlights go off as soon as its engine rpm is exactly 0, wherever it is (`spec_phares.md` §3.1, point 5: "the driver is not in the car" is enough, without the condition of place).
- The replay playback keeps it (second word of the sample, bit 0x200000, `spec_phares.md` §7).

**Current port** (16 November 2026; Corrected on 22 November 2026: today a finished AI parked 15 s has its engine smoke put out and, in a race, its driver out (`ai.c`, the parked branch included), `ai_driver_out` is read by the drawing (`race.c`, `driver_out` of the drawn car) and by the headlights (`car_ai_head`); the disqualified AI and the replay's byte were not checked again):
- `ai.c:6338–6349` (car still on its physics) and `ai.c:7951–7956` (parked car) set `driver_out`, but nothing reads it: `ai_driver_out` (`ai.c:8802`) has no caller. The driver stays drawn.
- The branch of the parked cars (`ai.c:7953`) does not put out the smoke.
- The headlights of an AI go off with the engine stopped only in the garage (`race.c:5125`), not when the driver is absent.
- The port has no disqualified AI (status 3): the rule applies only to the finishes.
- The replay playback does not carry the byte.
