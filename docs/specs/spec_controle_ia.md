# Clean-room specification — "Toggle AI Control": the player's car handed to the AI (rFactor 1)

14 November 2026. Behaviour note for rfvita. Read in the exe 1.255 (private copy `p1_aero/rf.i64`, never the master) and in the player's files, read-only (`UserData/xfg/xfg.PLR`, `UserData/xfg/Controller.ini`, `UserData/xfg/Multiplayer.ini`, the eight presets of `UserData/Controller`). The `sub_XXXXXX`, addresses and offsets are **search landmarks**; no code of the exe is reproduced.

Neighbouring notes, read first and not repeated here: `spec_aides.md` (§11 "No AI Control"), `spec_cameras.md` (§5), `spec_tick.md` (§2, §3.6, §4.5), `spec_steer.md` (§3.9), `spec_formation.md` (§3.8, §3.10), `spec_stands.md` (§3.4, §3.5), `spec_ia_pneus.md` (§1.3), `spec_hdvkeys.md` (AI Power Calibration), `spec_peloton.md`, `spec_contact.md`, `spec_replay.md`, `spec_freins_moteur.md` (§2.6, §3.3), `spec_menus_seance_options.md` (§1.5, §6.3, §10.5), `spec_hud.md` (§10).

---

## 0. What to remember

1. **The command does not read `No AI Control`.** It works whether the key is 0 or 1. `No AI Control` only governs the game's **automatic** takeovers (after the finish, car immobilised, pit stop, lap quota in qualifying): §2.6.
2. **Player → AI: at once** (at the next frame), message "Vehicle is now controlled by AI". **AI → player: after `Driver Hotswap Delay`** (PLR, 3.0 s by default), with the countdown "Player Control: n seconds". During a pending switch, a new press is ignored: it cannot be cancelled.
3. **The car changes physics**, not only driver. The control type (+0x1FB4 of the vehicle, +0x1FB0 of its physics object) is also the **physics mode**: 0 = full physics of the player at 360 Hz, 1 = AI physics at 40 Hz. Under the AI, the player's steps of 1/360 s no longer run. The car is driven by **the same controller** (`sub_4318C0`) and integrated by **the same physics** (`sub_5A1290`) as the opponents.
4. **At the switch, the state goes from one model to the other**: pose shifted in time onto the AI's 40 Hz clock; speed, fuel, tyre wear W and a second quantity per wheel; on the return to the player, pit lane limiter and holding of the brake at the pit. On the return, the full model is put down again **in motion** (`sub_5780E0`): wheels at the rolling speed, gear chosen by a revs rule (f = min(0.85; 0.45 + 0.01·|v|) of the reference revs), immediate starter.
5. **The player's AI is not in every way that of the opponents.**
   - The strength (`AI Driver Strength`, `AI Power Calibration`) is not applied to it: it is applied only to the cars already AI at the initialisation.
   - It makes no mistakes, no weave, no race form, no draw of a preferred line, no 5 s checks.
   - At the pits, it comes in only by the fuel rule, or when the session is over.
   - Its pace is that of the default talent, 1.0, for lack of a talent file in the player's name.
6. **Results**: each lap carries two bits, "the AI drove" and "the player drove", set at 1 Hz. `ControlAndAids` groups the consecutive laps of the same content: `PlayerControl`, `AIControl`, `MixedControl` or `UnknownControl`, followed by the aids. No lap is invalidated. The player's flags and penalties are not evaluated while the AI drives.
7. **The game's default key**: `Control - Toggle AI Control="(0, 23)"`, that is the keyboard, DirectInput code 0x17, the key **I**. The port keeps the command in its list, **without a key** (`(0, 89)`, the game's "unassigned" value), the user's choice.

---

## 1. Vocabulary and landmarks

- **Vehicle**: object of 24,392 bytes per slot (`unk_756CA0` + 24,392·i). Car of the local player: `dword_756A6C`. Flag "there is a car of the local player": `byte_73476D`.
- **Physics object of the vehicle**: vehicle + 4. It is the 40 Hz state, AI or copy of the player. **Full physics of the player**: the single object `dbl_B1AF30` (360 Hz).
- **Control type** T (vehicle +0x1FB4 = physics object +0x1FB0): −1 empty, 0 local player, 1 local AI, 2 remote, 3 replay (`spec_cameras.md` §5). It also serves as the physics routing: `sub_5A6490` (1 Hz) and the world loop `sub_4625A0` (player's steps only if T = 0) read it.
- **Session clock** t (`dbl_9D5C80`): it stops in pause.
- **Step counter** c (`dword_756C20`), +1 after each step of 1/360 s. General pass (40 Hz) when c ≡ 0 (mod 9) at the start of the step.
- **Game state** `dword_9C8144`: 5 during the whole real-time session (monitor **and** driving), see §8.
- **Pending switch**: a single deadline `flt_734770` (∞ = nothing pending) and a byte of kind `byte_756C25` (0 = AI/player switch, 1 = change of driver on the network, "hot swap").
- Functions: in-car commands `sub_461870` (called once per frame at the head of `sub_4625A0`, except during the instant replay); switch `sub_47F710`; change of type and transfer of state `sub_59F670`; putting the full model down in motion `sub_5780E0`.

---

## 2. The command

### 2.1 Controller file and interface

| Item | Value | Landmark |
|---|---|---|
| Key of the controller file | `Control - Toggle AI Control` | binding table `sub_4A0310` (0x4A0E06) |
| The game's default | `(0, 23)`: device 0 = keyboard, code 0x17 = **I** | same call (arguments 0, 0x17) |
| Player `xfg` and the 8 presets shipped | `(0, 23)` everywhere, including `AZ Keyboard.ini` | files read |
| "Unassigned" value | `(0, 89)`: a new binding is code 89 (`sub_4A4C40`, `sub_4A63A0`) | — |
| Name shown in the list | "Toggle AI Control" (`sub_4A6EF0`, 0x4A6FF3), binding column beside it | lists `ControlConfigList` / `ControlConfigListRT` (`spec_menus_seance_options.md` §6.3) |
| Neighbour in the file | `Control - Driver Hot Swap` (default `(0, 17)`, W), change of driver on the network | — |

The internal name `CC_ToggleAIControl` exists in the exe with no reader found. `UI.OSC` does not contain it.

### 2.2 Reading

- Each command has a binding of 116 bytes (table of 133 bindings). The update of the inputs (`sub_4B0DA0` → `sub_4A66E0`) draws a value and a "pressed" byte (+0x1C) from it. For Toggle AI Control, it is `byte_AB3DB0`; binding `unk_AB3D94`.
- `sub_461870` tests only this byte; the command has **no "previous" state of its own**.
- The edge comes from the input layer. An ordinary pad button gives "pressed" only **at the first read** where it is down; a latch holds it until the release (`sub_4A6350`). No repeat while the button is held. The same rule is **deduced** for the keyboard keys: the "pressed" bit of the keyboard table is set by code not found again.
- **Debounce**: no delay of its own. The only guard is the pending switch. As long as a deadline runs (§2.3), a press is not even read.
- The update of the inputs (`sub_4B3BB0` → `sub_4B0DA0`) and the world loop run at every frame **during the whole real-time session** (state 5, `sub_463F90`), at the monitor as in the car. Nothing in the command tests "the player is in his car". Only the demo mode (`unk_B23C4C`) sets all the commands back to zero. The effect of a press at the monitor is not established (Uncertainty 13).

### 2.3 Request, delay and countdown (`sub_461870`)

At every frame, at the start: the pending kind and deadline are read again, then the global deadline goes back to ∞. It is written again only if the wait goes on. The command is skipped entirely if there is no car of the local player, or if the flag `byte_AB8ADC` is set: dedicated server, the most probable meaning, see `spec_perf.md`.

**Nothing pending** (neither switch nor hot swap) **and command pressed**:
- **single player**, or network with the server's permission (§2.5): the deadline becomes t if the car is of type 0, or **t + `Driver Hotswap Delay`** otherwise. The kind becomes "AI/player switch". No message at this instant.
- network without permission: message "Server has disallowed toggling to AI control", level 3.

**AI/player switch pending**:
1. The messages that **contain** "AI Control:" or "Player Control:" are removed from the centre (`sub_4B4A30` → `sub_4B44E0`, substring search).
2. If the deadline has not passed (deadline ≥ t):
   - **T = 0 or 1**: the wait goes on. Message "`<prefix>` n `second(s)`", level 3, with n = integer part of (deadline + 0.5 − t), so the remaining time rounded. The prefix is "AI Control:" if T = 0, "Player Control:" otherwise. The word is "second" if n ≤ 1, "seconds" beyond. The message is put again at every frame, at the end of the list.
   - **T ≥ 2** (remote, replay): the wait is given up without a message.
3. If the deadline has passed (t > deadline): **switch** (`sub_47F710`, §3). If the car is then of type 1: message "Vehicle is now controlled by AI", level 3. On the return to the player, **no** message: the countdown has just been removed.

**Consequences, values of the PLR `xfg`**:
- Player → AI: deadline = t. The switch happens at the first frame where the clock has moved on, that is the next frame. No countdown (in pause only: "AI Control: 0 second").
- AI → player, delay 3.0: "Player Control: 3 seconds" about 0.5 s, then "2 seconds" 1 s, "1 second" 1 s, "0 second" 0.5 s, then the switch.
- With `Driver Hotswap Delay` = 0, the return is immediate too.
- A second press during the wait is ignored: no cancellation. A press just after a switch to the AI starts the return at once, with its delay.

Colour: level 3 = white (`spec_hud.md` §10). The colour code 0x01020304 passed with the text is the "default" of the message centre.

### 2.4 When it is allowed or refused

| Situation | Effect | Landmark |
|---|---|---|
| Test day, practice, qualifying, warm-up, race | allowed; no test of the session type | `sub_461870` |
| In the garage, car in its box | allowed. The reset of the AI sets the state "way out of the garage" (11) if the car is within `GarageDepth` of its place | `sub_42D560`, `spec_tick.md` §3.6 |
| Pit lane | allowed: state 9 (in the lane); within 1.75 m of the stall with a service under way, state 2 (at the stall) | same |
| Formation lap, rolling start | allowed; the AI drives in formation mode (17, 24, 25 according to the phase) | `spec_formation.md` §3.10 |
| Under the safety car | allowed; states 21 / 22 of the queue | `spec_tick.md` §3.3 |
| After the chequered flag | allowed (no test of the finish status) | — |
| Pause | the deadline cannot pass: nothing switches | session clock |
| Instant replay | the command is not read (the world loop is skipped). The types are given back at the end (§5.2) | `sub_4625A0`, `sub_44CAD0` |
| Playback of a replay | all the cars of type 3: a request falls away by itself | §2.3 |
| Player out of the car (monitor) | **not established**. The inputs and the command are read; the car is put back in the garage in type 0. A press would make it leave by the AI (state 11) if the keyboard does reach the game at the monitor | `sub_463F90`, `sub_4BC7C0`, Uncertainty 13 |
| Dedicated server, no local car | command skipped | `byte_AB8ADC`, `byte_73476D` |
| Network hot swap pending | press ignored | `byte_756C25` = 1 |
| `No AI Control` = 1 | **no effect** on the command | §2.6 |

### 2.5 Multiplayer (description only)

- Server key `Allow AI Toggle` (`Multiplayer.ini`, default 0, bounds 0–1, `sub_447130`): "Whether users are allowed to toggle to AI control on the fly". The client receives its value (`byte_74FFD1`, written by `sub_5259A0`); without it, message of §2.3.
- The same deadline and the same countdown serve the **change of driver** ("Driver Hot Swap", server key `Allow Hotswaps`): message "You Lose Control In: n seconds", or "HotSwapping Disallowed". A remote car is of type 2; the hot swap takes it from 0 to 2 or the other way round (not detailed).

### 2.6 `No AI Control` (completes `spec_aides.md` §11)

PLR key `[ DRIVING AIDS ] No AI Control`, comment "AI never has control over car (except autopit)". Global of the value `dword_752D58`: the key object follows `Stability Control` (+0x748) in the block of the PLR keys, with the step of 0x24 of the integer keys. The step and the order are those that place `AI Controls Driver` at `dword_752980` and `Driver Hotswap Delay` at `flt_7529A4`; it is a deduction.

**It has no reader on the command's path**: neither `sub_461870`, nor `sub_47F710`, nor `sub_59F670`. The complete list of its readers:

| Reader | With 0 | With 1 |
|---|---|---|
| `sub_4BD950` (a car crosses the finish; if it is the player) | track camera (mode 10), player's car **directly** in type 1 (`sub_59F670`, without `sub_47F710`: no reset of the AI nor lap bit at that very moment). Then: an event for the winner (`sub_519450(18)`); for the others, return to the monitor (`sub_4BCE50`), under a condition of time on the winner not detailed | nothing |
| `sub_51BF50` (after-race sequence) | when the leader has finished and the player has finished: player's car in type 1, track camera on the leader | nothing |
| `sub_4BCF20` → `sub_4BCE50` (player finished or disqualified) | black bands in 0.5 s, return to the monitor after 5 s (0.2 s and 2 s for a disqualification on the network) | only the disqualification on the network |
| `sub_5A0DA0` (player's car in type 0, still, < 2 m/s, has not moved more than 1 + 0.08·`Vehicle Removal` m) | beyond `Vehicle Removal` (PLR, 30 s): removed (in a race, sent back to its garage) and interface state `dword_AB8AE0` = 2 | never removed |
| `sub_562CA0` (start of the service of the player's car, once per stop) | an interface action posted (`pfnAPC`, 0x12 or 0x13 according to `sub_41BDD0`) | nothing |
| `sub_563750` (player's car in type 0 arrived at the stall without a planned stop, crew state 2; probable reading) | `dword_AB8AE0` = 2, then stop closed (state 4) | stop closed only |
| `sub_46A5C0` (qualifying, last lap allowed, type 0) | nothing | "Enter Pits To Avoid Exceeding Lap Allowance"; then "n Laps" beyond the quota |
| `sub_4E3400` (line of the standings) | laps shown capped at the quota ("n/limit") | real number |
| `sub_4D8370` (a gizmo of the monitor, most likely the button that sends back onto the track) | disabled when all the cars have finished, in qualifying beyond the quota − 1, in a race after the player's finish | more permissive (partial reading) |

**Link with the command.** `No AI Control` = 1 prevents the game from **taking** the car by itself; it does not prevent the player from **giving** it. Autopit (`spec_aides.md` §7) stays a driving in the full physics (type 0). It is not a takeover by the AI.

---

## 3. The switch

### 3.1 Player → AI (`sub_47F710` on a car of type 0)

In this order:

1. **Type 1** (`sub_59F670`). The transfer to the AI (points 1 to 4) takes place **every time** the old type is 0, whatever the caller: the command, but also the start of a session and the finish (§5.2). Point 5 takes place only in a real-time session, when the car becomes of type 1:
   1. **Shift in time.** Δ = k/360 s, k being the number of steps of 1/360 s done since the last general pass (0 to 8: (c + 8) mod 9). The car's pose goes back by Δ along its velocity (position − V·Δ). The object's clock goes back by Δ. The AI object is thus at the instant of the last 40 Hz pass, like all the other AIs. Position, orientation, velocity and fuel of the 40 Hz object are already the copy of the full model redone at every step (`sub_593310`, `spec_collisions_joueur.md`): they are not copied here.
   2. The object's **starter's timer** (+0x31E0) takes the corresponding value of the full model (+0x291C), without a draw (§10.2 and its correction in §15; Corrected on 22 November 2026: this said "launch revs, drawn by LaunchRPMLogic").
   3. The object's **engine revs** (+0x3178, copied from the full model at every step, §10.1) are brought into [0; 8·(n − 1)], n being the number of points (+0x3190) of the AI's torque table, one point every 8 rad/s (deduced). `spec_meteo.md` took it for a headlights field (corrected).
   4. **Tyres**, for each of the 4 wheels: wear W and the wheel's rotation angle (drawing, §10.2) copied from the full model; wear grip WG recomputed from W by the AI curve (`sub_597640`). The AI's warming up Θ is not touched (`spec_ia_pneus.md` §1.3).

   The gear, the revs, the rotation of the wheels, the pose, the velocities and the fuel are not copied here: the object already has them, copied from the full model at every step (§10.1). So the AI sets off with the player's gear and revs.
   5. Only in a real-time session, and if the old type was not 1:
      - vehicle byte +15869 (0x3DFD) = 1, read by the choice of the car to follow in formation (`sub_481D70`);
      - nearest waypoint refreshed (cache redone beyond 0.25 m, `sub_593F50`);
      - `sub_427C00`: imposed latitude at 0 and, if the AI state is 0, state 6 (except state 4).
2. **Lap bit "AI"**: vehicle +23580 |= 1 (§3.4).
3. **Force feedback** reset to zero (`sub_4B3C90`, same call as "Reset Force Feedback").
4. **Reset of the AI without a placement index** (`sub_42D560(−1)`, `spec_tick.md` §3.6):
   - aimed waypoints cleared; brake 1; no forced throttle history (that is the case "with an index");
   - **state according to the position**:
     - on the track: branch 0, state according to the phase (`sub_427E40`: 6 in a race, 17 / 25 in formation, 21 under a caution, 0 before the start);
     - in the lane: 2 within 1.75 m of its stall with a service under way, 11 within `GarageDepth` of its garage, 9 otherwise;
   - bounds ±100, ρ = 0, steering 0, deadline t + 5;
   - following of the waypoint, reset of the offsets, line lock t + 5 + 0.1·U{0..29}, ratio v/v_attendue 0.3, parity line.
5. **Line 8 set at once** (`sub_427DF0(8)`): fade cancelled, start-lane offset at 0, offsets reset.
6. At the **next AI tick**, prologue of `sub_4318C0`, the human → AI transition is detected (type changed since the previous tick). `spec_tick.md` §4.5, `spec_steer.md` §3.9:
   - lateral offset = latitude of the car − latitude of the current line, reset to 0 if it takes the car farther from the line than the car is;
   - line 8;
   - imposed latitude cleared.

   So the car comes back towards the dry line by the limited lateral step (0.025 m per tick, `spec_steer.md`), without a jolt.
7. Message "Vehicle is now controlled by AI" (§2.3).

### 3.2 AI → player (`sub_47F710` on a car of type 1)

1. **Limiter kept** before the change: that of the AI object (byte +12852), but **off** in two cases (`sub_5960C0`): the car's pit state (vehicle +10140) is not 2, 3 or 4 (towards the stall, at the stall, service over), or it is almost stopped (< 1 m/s) within 2 m of its place (`sub_595840`).
2. **Type 0**. The transfer AI → player (points 3 to 8) takes place only if the caller asks for it and in a real-time session (state 5). Asking for the transfer: the command, the skip of the formation, the change of driver at the pit, that is everything that goes through `sub_47F710`. Elsewhere (start of a session, end of the real time, §5.2), only the type changes.
3. **Shift**: same Δ as in §3.1, the other way. The pose moves forward by V·Δ, the object's clock by Δ. The AI object was at the instant of the last pass, the full model sets off again at the instant of the current step.
4. **Putting the full model down in motion** (`sub_5780E0`, with the car's velocity):
   - all the bodies take the car's linear velocity; their angular velocity is set to zero (§10.3);
   - each wheel turns at the rolling speed: rotation = longitudinal speed / radius;
   - **gear**:
     - f = bound(0.45 + 0.01·|v_l|; 0; 0.85), v_l being the speed along the car's axis (m/s);
     - ω_t = mean rotation of the driven wheels (rear, front or all four according to the transmission);
     - for each forward gear, from the highest to the 1st, revs = |overall ratio| × ω_t;
     - **the lowest gear whose revs stay below f × the reference revs** (+10264, most likely the top of the revs range) is kept;
     - if none is suitable, the last gear;
     - if the revs retained are below the idle (+10168), neutral and revs = idle;
     - the gear is engaged without a shift time; the engine revs and their copies take this value;
   - **immediate starter** (`sub_56BDD0`): engine at least at idle (`spec_freins_moteur.md` §2.6);
   - holding of the brake (+0x284) at 0;
   - the wheel bodies are put back under the body.

   Examples: at 30 m/s, f = 0.75; at a standstill, f = 0.45, hence neutral; beyond 40 m/s, f = 0.85.
5. **Fuel** of the full model = that of the AI object.
6. **Limiter** set to the value kept at point 1, without a message or a sound (`sub_56C000` in silent mode).
7. **Tyres**: W and the rotation angle of each wheel copied from the AI to the full model.
8. **Holding of the brake at the pit**: car in the lane (vehicle byte +10152) and pit state 3 (service) → mode 2, brakes held during the service, like `sub_596130` at the start of a stop. Otherwise, a mode 2 under way goes back to 0.
9. Lap bit "player": vehicle +23580 |= 2.

**The player's controls on the return.** They are neither smoothed nor faded: the next step of the full model reads the inputs as they are, after the usual keyboard ramps (`spec_reglages.md` B §4). The position of the player's steering and pedals at this instant therefore applies at once.

### 3.3 What the transfer does not do

- No reloading: neither GEN, nor textures, nor settings (`spec_cameras.md` §5.2.5).
- No copy of the damage, the temperatures (tyres, brakes, engine), the state of the AI's gearbox, Θ. Each model keeps its own while the other drives (**not checked in detail** for the damage).
- No change of camera or of watched car.
- No change of the player's aid levels.

### 3.4 Control and aid flags per lap

Word of 3 bytes of the vehicle at +23580:
- bit 0: the AI drove;
- bit 1: the player drove;
- bits 2–3, 4–5, 6–7, 10–11, 12–13: highest levels of the lap of TC, ABS, Stability, Steering, Braking; bits 8–9: AutoShift (OR of the bits of the mode);
- bit 14: Clutch; bit 15: Invulnerable;
- 3rd byte: Opposite, SpinRecovery, AutoPit, AutoLift, AutoBlip.

Writing:
- **at 1 Hz** (`sub_5A6490`): type 1 → bit 0; type 0 → `sub_59D340` (bit 1 and maximum of the effective levels);
- **also** at every copy of the aids (`sub_5786A0`) and at the switch (§3.1 point 2, §3.2 point 9);
- at every timing point (`sub_46C6F0`), a copy (+23583) of it is kept if the word has changed; at the crossing of the line (sector 0), the word starts again from 0; then `sub_46A5C0` copies the kept copy into the record of the lap that ends (24 bytes per lap, bytes 19 to 21), which the results read.

---

## 4. While the AI drives

### 4.1 Controller and physics

- **Controller**: `sub_4318C0`, the same as for the opponents and the safety car. It is called for **each** car at each general pass, in the order of the slots after the safety car; the player is usually slot 0. For the player's car in type 0, only the prologue runs; it stores the type for the transition. The following of the waypoint (`sub_425CC0`) runs for all the cars all the time: at the switch, the AI already knows the player's waypoint and lap distance.
- **Physics**: the AI physics (`sub_5A1290`, `spec_ai_physics.md`), N passes of 1/(40·N) s, in the general pass. The player's steps of 1/360 s run only if T = 0 (`sub_4625A0`, branch 0x462BAA): the full model is **frozen** while the AI drives.
- **Update at 1 Hz** (`sub_5A6490`): wear, Θ, grip, failures of the AI physics (`sub_59E800`), as for an AI.
- Contacts: the car is of type 1. A pair with another AI follows the rate `AI to AI Collision Rate` (`spec_contact.md` §1.2). The impulse received follows the AI branch (`spec_contact.md` §8, point 4: AI reaction). The force spread over the full model, specific to type 0, does not take place.
- Still car: like an AI, it is removed beyond `Vehicle Removal`, except in state 12 (`sub_5A0DA0`), whatever `No AI Control` is.

### 4.2 Parameters: strength, talent, settings

| Parameter | Value for the player's car under the AI | Landmark |
|---|---|---|
| Strength (`AI Driver Strength` → S) and `AI Power Calibration` (grip × S, torque × S^0.45, ratios × S^−0.27, consumption × S^0.25) | **not applied** (S = 1) | `sub_5A0750` is called only by `sub_430000`, at the initialisation, for a car **already** of type 1. The player's car is of type 0 there; even with `AI Controls Driver`, the type 1 comes afterwards (§5.2) |
| Talent | file of the car's current driver (the player's name); without a file, defaults: Speed 1, Aggression 1 × (`AI Realism` + 1)/2, MinRacingSkill 0.88 blended by `AI Limiter`, Composure 0.005, Reputation and Courtesy 1 | `sub_428B90` (PORTING "Talent") |
| Pace | target 1 − (1 − Speed)·`AIRange` = **1.0** without a file; the race form is not applied (§4.3), the current pace stays the target | `sub_428B90`, `sub_4316E0` |
| Car settings | those of the player (the car is not reloaded); AI physics taken from the same HDV, TBC and setting | `spec_cameras.md` §5.2.5 |
| Performance tables | those of the car, built at the initialisation, with S = 1 | `sub_5A71A0` (all the cars) |

Checked on 19 November 2026 on the telemetry of the real game (`spec_ai_physics.md` §28.1): the player's BMW handed to the AI at Montreal (recording 024, `AI Power Calibration` 7, strength of the field 0.967) keeps the gearbox ratios of the setting to within 5·10⁻⁵; `sub_5A0750`, which would have multiplied them by S^−0.27 at the same time as the grip, did not touch its object.

### 4.3 Exclusions specific to the player's car

The controller recognises the player's car (`sub_47FC20`: slot of the local car) and skips:

| Block | Skipped | Landmark |
|---|---|---|
| Deliberate mistakes (`AI Mistakes`) | yes | `sub_42D0F0`, `spec_tick.md` §2.2 point 10 |
| Rise of the weave ρ | yes (ρ stays 0 after the reset) | `sub_4316E0` |
| 5 s checks: chat messages, preferred line (360 s), decay of the advantage, retirement, damage, parking | yes | `sub_4316E0` → `sub_42B5B0`, `sub_423610` |
| Race form (5 s) | yes | `sub_42D820` |
| Pit decision: stint plan, finish status, tyres, damage, window, season strategy | yes | `sub_4314E0` (`spec_stands.md` §3.4 c to g) |
| Pit decision under yellow | yes | `spec_stands.md` §3.5 |

What remains:
- the complete state machine; the retirement prologue (damage "out of use" or fuel at 0 → state 5) is part of it;
- the pack (`sub_430A90` runs for every car of type 1, `spec_peloton.md` §1);
- lateral, steering, pedals, cap in the last gear, gearbox, recovery from a spin and from being stuck, smoothing;
- `CrashRecovery`.

### 4.4 Pits

- **Decision** (2 s after the line):
  - if a pit team-mate is in the "requested" state, nothing;
  - otherwise the **fuel rule** (`spec_stands.md` §3.4 b): come in if f ≤ m + 2 and f < laps remaining;
  - the session over (phase 8) makes all the cars come in, the player's included.
- **Route**: as an AI. Lane at `Vp`, line `pitlanepaths`, approach of the stall by the planner (state 2), way out (10, 19, 9). Autopit does not play: it lives in the full physics, which is frozen.
- **Service**: the service is common to the player and the AI (`sub_560670`) and reads the team's pit menu, therefore **that of the player** (fuel, tyres, repairs chosen by him). **Deduced**, not followed step by step. The messages reserved for type 0 ("Crew Is Ready For Pitstop", `sub_563750`) are not shown.
- **Change of driver at the pit** (§5.2): it can give the car back to the player or give it to the AI according to `AI Controls Driver`.

### 4.5 Path, overtaking, formation, caution

- Line: 8 (dry) after the switch, lateral offset brought back towards 0 at the limited step. Line changes by the pack (overtaking, draft, side by side) and the flag states, as an AI; no draw of a preferred line.
- Formation and rolling start: modes 17 / 24 / 25 by the phase, queue law, approach of the cell; at the green, mode 7 then 6 (`spec_formation.md` §3.7). Standing start: stop handler (states 0 to 4), lights, throttle blips and holding the revs at the start (`spec_drapeaux.md` §3.6).
- Caution: states 21 / 22, queue law, pit request in 14 (without the decision under yellow, §4.3).

### 4.6 What the other cars see

The player's car under the AI is an AI (type 1) for the others:
- ~~in the pack, it no longer has the "human player" treatment: ranked normally, and not "behind" down to −0.8·a·L (`spec_peloton.md` §4.1);~~ **Corrected on 23 November 2026** (`spec_peloton2.md` §7.2): the pack's tests of the player (`sub_47FC20`: the local player's vehicle, whoever drives it) hold for it under the AI too: behind down to −0.8·a·L, candidate when slower than its expected speed (frozen under the AI), the very slow player's bonus;
- in the draft, **its line** is aimed at, and not the mean of its last 4 latitudes;
- it no longer puts the obstacle marks of a slow human car (`sub_425CC0` → `sub_4237E0(1)`, `spec_formation_stop.md` §2.3), but those of an AI (slow, in recovery, retiring);
- contact with another AI at the AI-AI rate (§4.1).

### 4.7 Aids, gears, clutch, limiter

- **Aids**: the AI physics has none (`spec_ai_physics.md`). The player's levels do not change and stay shown on the aids page. The in-car aid switches stay read by `sub_461870` (no test of the type found at that place); their effect counts only on the return.
- **Gears**: gearbox of the AI (`sub_421E40`, `UpshiftAlgorithm` / `DownshiftAlgorithm`), whatever the option `Shift Mode`. On the return: rule of §3.2 point 4.
- **Clutch**: that of the AI physics (engine tied to the wheels in gear, launch from neutral). No pedal.
- **Limiter**: that of the AI in the lane; taken up on the return (§3.2 points 1 and 6). The command "Speed Limiter" acts meanwhile on the frozen full model (`sub_45F5F0`), then the return overwrites it.
- **Starter, ignition**: the AI physics has no stalling. On the return, immediate starter.

### 4.8 Camera, cockpit, HUD, sounds

- **Camera**: the command imposes none. The view stays the player's (cockpit included). Only the takeover **after the finish** with `No AI Control` = 0 imposes the track camera, mode 10 (§2.6).
- **Steering wheel shown**: the AI's steering command, raw, at the rate of the tick (`spec_cameras.md` §5.1.2, type 1). The PLR option `Steering Wheel` (1 fixed, 2 hidden) is **ignored**: its case requires type 0 (§5.1.5). So the steering wheel reappears if it was hidden.
- **Cockpit instruments**: data of the car's state (type 1) instead of the full physics (`spec_cameras.md` §5.3).
- **Driver's head** (Δp, ϑ, `spec_reglages.md`): computed only in the full physics, therefore frozen under the AI (**deduced**).
- **HUD**:
  - the messages of §2.3;
  - no icon specific to the AI;
  - speed, gear and revs read on the watched car, therefore on the AI state;
  - "Enter Pits This Lap To Serve Penalty" reserved for type 0 (`sub_46A5C0`).
- **Sounds**: the engine sound reads the 40 Hz object (§10.4): under the AI, it follows the AI's revs and throttle.
- **Page 5 "Extra info"** (HUD and LCD): it reads the full model, frozen under the AI (§10.4).

### 4.9 Laps, standings, results, penalties, replay

- **Lap times**: counted normally. No test of the control type in the lap score (`sub_46A5C0`) for the time, the best lap, the sectors or the standings. The laps under the AI count in the results.
- **Results** (`sub_48C600`). For each lap, the word of §3.4 is compared with that of the next lap. An element `<ControlAndAids startLap="a" endLap="b">` is written at each change and at the last lap. Control text:
  - bits 0 and 1 → `MixedControl`;
  - bit 0 alone → `AIControl`;
  - bit 1 alone → `PlayerControl`;
  - none → `UnknownControl`.

  Then, if they are not zero: `,TC=n`, `,ABS=n`, `,Stability=n`, `,AutoShift=n`, `,Steering=n`, `,Braking=n`, `,Clutch`, `,Invulnerable`, `,Opposite`, `,SpinRecovery`, `,AutoPit`, `,AutoLift`, `,AutoBlip`.

  Example: 3 laps for the player without an aid, the switch on lap 4, the AI on laps 5–6:
  - `<ControlAndAids startLap="1" endLap="3">PlayerControl</ControlAndAids>`
  - `<ControlAndAids startLap="4" endLap="4">MixedControl</ControlAndAids>`
  - `<ControlAndAids startLap="5" endLap="6">AIControl</ControlAndAids>`
- **The player's flags and penalties**: `sub_46B7D0` (speed in the lane, blue, cutting, etc., `spec_drapeaux.md` §3.2) is called only if the player's car is of type 0 (0x462AA9). Nothing is measured or penalised while the AI drives; a counter under way stays where it was.
- **Replay**: the car is recorded like any car, by its compact state (`spec_replay.md` §3). The entry "who drives what" changes only at a change of driver or of VEH, not at the switch. The instant replay puts everyone into type 3 and then gives each car back **its type from before** (`sub_44CAD0`): a player's car under the AI stays so.
- **Hot lap** (`Record Hotlaps`, `sub_44DBA0`): not read again, see Uncertainties.

---

## 5. Return to the player and automatic switches

### 5.1 Return by the command

§2.3 and §3.2: press, then `Driver Hotswap Delay` with a countdown, then the putting down in motion. The car's AI state is not reset on the return. The controller stops producing commands (stage 2 of `sub_4318C0`) and will set off again from the transition of §3.1 at the next switch.

### 5.2 Switches the game makes by itself

| Case | Direction | Details | Landmark |
|---|---|---|---|
| **Skip of the formation, rolling start** (type 2, SPACE or fast rolling start at t_F + 1.5 s), with a `[TELEPORT]` | 0 → 1, then back | Only if the car is of type 0 and nothing is pending: `sub_47F710`, kind "switch", deadline **t + 3.0 s fixed** (not `Driver Hotswap Delay`). §2.3 does the countdown "Player Control" then hands back control. A car already under the AI stays so | `sub_4863B0` |
| **Change of driver at the pit** (single player, or network without a remote driver) | according to the bit | After the change of driver: driver whose bit of `AI Controls Driver` is set and car of type 0 → AI; bit cleared and car of type 1 → player. Through `sub_47F710`, without delay | `sub_560670` (0x561C64) |
| **Start of a session** | 0 then 1 | The player's car is put in type 0, driver = `Starting Driver`, then initialised. It goes into type 1 if the bit of the starting driver is set in `AI Controls Driver`, or if `byte_AB8ADC` is set. Directly through `sub_59F670` (transfer to the AI of §3.1, points 1 to 5), without a reset of the AI by `sub_47F710` nor a message | `sub_480D90` |
| **Finish**, `No AI Control` = 0 | 0 → 1 | §2.6, without return | `sub_4BD950`, `sub_51BF50` |
| **End of the real time** (next session, restart) | 1 → 0 | Without transfer | `sub_4BD440` |
| **Return to the monitor** then resuming | → 0 (then bit) | The car is put back in order in the garage by `sub_480D90`; in a race after the green, the player retires (`spec_menus_seance_options.md` §2.9) | `sub_4BC7C0` |
| **Instant replay** | given back | Types saved then given back | `sub_44CAD0` |

`AI Controls Driver` (PLR `[ DRIVER ]`, default 2, bounds 0 to 2³¹ − 1): "Bitfield defining which drivers the AI controls". The player `xfg` has 2: driver 2 is driven by the AI. With a car with a single driver (index 0, bit 1), the value 2 changes nothing.

---

## 6. Keys and values

| Key | File | Default | Bounds | Role here |
|---|---|---|---|---|
| `Control - Toggle AI Control` | controller | `(0, 23)` (key I) | — | the command |
| `Driver Hotswap Delay` | PLR `[ DRIVER ]` | 3.0 s | 0 to 10,000 | delay AI → player (`flt_7529A4`, object +0x3B8 of the PLR block) |
| `AI Controls Driver` | PLR `[ DRIVER ]` | 2 | 0 to 2³¹ − 1 | automatic switches (start of a session, change of driver); `dword_752980` |
| `Starting Driver` | PLR `[ DRIVER ]` | 0 | — | starting driver (`dword_75295C`) |
| `No AI Control` | PLR `[ DRIVING AIDS ]` | 1 (`spec_aides.md`) | 0–1 | automatic takeovers (§2.6), **not** the command |
| `Allow AI Toggle` | `Multiplayer.ini` (server) | 0 | 0–1 | permission on the network |
| `Vehicle Removal` | PLR | 30 s | — | delay before a still car is removed (`No AI Control` = 0) |

Constants of the command and of the switch:
- delay of the skip of the formation: 3.0 s;
- rounding of the countdown: + 0.5 then integer part;
- shift Δ = k/360 s, k from 0 to 8;
- gear rule: 0.45 + 0.01·|v_l|, cap 0.85, floor 0.

---

## 7. Uncertainties

1. **Edge of the keyboard.** *Resolved* (`spec_commandes.md` §14: mode 0 of `sub_4AB1D0`, edge on the keyboard as on the buttons). The latch "one press = one read" is read for the pad buttons (`sub_4A6350`). For the keyboard, the "pressed" bit of the state table (`byte_AB1DC4`) is written by code not found again. The edge is deduced: the command, the limiter and the aids have no memory of their own; a "held" read would make the command unusable, since the switch to the AI is immediate and a second press starts the return.
2. **Secondary fields of the transfer**: *resolved* (§10.2, corrected by §15): the starter's timer (first read as launch revs), engine revs bounded to the AI's torque table, rotation angle of the wheels.
3. **Angular velocity on the return**: *resolved* (§10.3): `sub_624710` writes the zero vector as the angular velocity of each body.
4. **Service of the player's car under the AI**: pit menu of the player's team (deduced from the common service). The crew's preparation delay was not followed.
5. **Sounds**: *resolved* (§10.4): the engine sound reads the 40 Hz object, therefore the AI under the AI.
6. **Damage between the two models**: no copy seen in `sub_59F670`. How the two models share the detached parts and the mechanical state was not read.
7. **Hot lap and track records**: hot lap *resolved* (§10.6: `sub_44DBA0` does not test the type); the `.hat` files (records) were not read again.
8. **Name of the driver of the player's car for the talent**: the car carries the player's name (results). The talent defaults assume that no file carries this name.
9. **`sub_4D8370`**: condition of the gizmo partly read; its identity (button to go back onto the track) is probable.
10. **Action `pfnAPC` 0x12 / 0x13** at the start of a service with `No AI Control` = 0, and state `dword_AB8AE0` = 2: meaning not established (already reported by `spec_aides.md`, uncertainty 7).
11. **After the chequered flag, under the AI, with `No AI Control` = 1**: the rule "finish status → come in" is excluded for the player's car. It would therefore keep driving until phase 8 (session over). Deduced, not seen in the game.
12. **`dword_9C8144` = 6**: set at the exit from the real time (`sub_4634C0(6)` in `sub_4BD440`, `sub_4BCE50`). Exact meaning not established (§8, point 1).
13. ~~**Press at the monitor.**~~ Resolved on 23 November 2026 (`spec_commandes.md` §22.2): `sub_461870` returns at once at the monitor (`byte_AB8ADC`), I does nothing there; the command acts in the car, pause included. Text before: the commands and the world loop also run at the monitor (§2.2). Two points remain open: whether the interface lets the keyboard (DirectInput, `Keyboard Flags`) fill the state table during the monitor's menus, and what the AI does with a parked car given to it there. To be checked in the real game on the PC: press I at the monitor, in practice, the car in the garage.

---

## 8. Errors or inaccuracies found in the other notes (without rewriting their section)

1. **`spec_menus_seance_options.md` §1.5**: "`dword_9C8144`: … 5 = session loaded (at the monitor), 6 = in the car". The value 5 **also covers the driving**:
   - the transfer of state of the switch takes place only in 5, and it is done while driving;
   - the update of the inputs and the world loop, therefore all the driving, run only in state 5 (`sub_463F90`);
   - 6 is set when the real time ends (`sub_4634C0(6)` in `sub_4BD440`, `sub_4BCE50`).

   "6 = in the car" is therefore contradicted. `spec_menus_avant_piste.md` ("Loaded session" = state 5) stays right.
2. **`spec_cameras.md` §5.4, uncertainty 7** ("Player's car loaded under AI" with `AI Controls Driver` … "opponent settings"). In single player, the car's model is loaded (`sub_47FF90` by `sub_480B90` / `sub_481640`) **before** `sub_480D90`, which applies the bit of `AI Controls Driver`. At that moment the car is of type 0: `sub_472580` creates it so, and the end of the real time brings a type 1 back to 0. So it is loaded with the **player's** detail. The hypothesis is wrong in single player. It stays possible for a reloading on the network (`sub_481640`), not checked.
3. **`spec_erreurs.md`, line "`Spin Recovery`"**: "Hypothesis: the aid puts the player's car under AI control". This is wrong:
   - the only callers of the switch `sub_47F710` are the command, the skip of the formation and the change of driver at the pit;
   - none of the 21 callers of `sub_59F670` (start of a session, finish, end of the real time, replays, vehicles added or removed, network) comes from the player's step (`sub_57BE30`), where the aids live;
   - Spin Recovery is a yaw torque in the full physics (`spec_aides.md` §6).
4. **`spec_formation.md` §3.10**: "The only automatic switch is that of the skip of a rolling formation". There are others:
   - during the formation, the start of a session with `AI Controls Driver` (§5.2);
   - outside the formation, the finish with `No AI Control` = 0 and the change of driver at the pit.
5. **`spec_aides.md` §11**: the note suggests that `No AI Control` governs the AI in general. It does not touch the command (§2.6). Three readers are not in the list of §11: the line of the standings (`sub_4E3400`, laps capped at the quota with 0), the monitor's gizmo (`sub_4D8370`) and the return to the monitor (`sub_4BCE50`).
6. **`spec_steer.md` §3.9 and `spec_tick.md` §4.5**: the first speaks of a "request of line 8, forced", the second of a line set to 8 that makes the request without effect. The two are compatible. The command also sets line 8 **before** the tick (`sub_427DF0(8)` in `sub_47F710`, §3.1 point 5): the prologue's request is without effect in this case.

---

## 9. For the port (read-only reading of `game`, 14 November 2026)

### 9.1 What the port already has

- **`controls.c` / `controls.h`**:
  - "Toggle AI Control" is in the list of the 133 commands (`k_cmds`, line 26), therefore in the commands page, unbound: `unbind_all()` sets `(0, 89)` everywhere and `defaults()` does not bind it;
  - there is **no `CTL_*` action** for it: `k_names`, `controls.h` (`CTL_COUNT` = 44 actions);
  - `controls_read` already gives the press edge (`pressed[a]`: value > 0.5 and ≤ 0.5 at the previous read, line 499), in line with §2.2.
- **`main.c`**: reading of the in-car commands into `RaceInput` (lines 917–929, `cs.pressed[...]`); test words read in `autotest.txt` (`autotest_read`, lines 1620 and following; model to follow: `autotest_ai`, line 1498).
- **`race.c`**:
  - `race_update` (line 4218) handles the commands once per frame: limiter (lines 4250–4255, `hud_clear_messages` then `say`), starter, then `pit_update`, `aid_context`, opponents, `phys_step(&p, dt)` (line 4305, the player's full physics), `player_crash_recovery`, `g_speeding` (speeding penalty in the lane), `step_field` → `ai_update` (line 3711, with the player's position);
  - `say()` (line 562): message level 3, also recorded in the replay;
  - display of the steering wheel: `state->steer = g_steer_input` (line 4633);
  - results: `player_aids` (line 5450) writes **a single** `PlayerControl,…` for the whole session; the AIs have `AIControl` (line 5507).
- **`ai.c`**:
  - AI controller at a fixed 40 Hz (`ai_update` → `ai_tick`, line 7052);
  - safety car as a car apart, handled **before** the field (`sc_bot()`, `g_bot[SC_I]`, loop `for (i = -1; …)` line 7197): it is the model of a car outside the field;
  - `g_bot[AI_MAX + 2]`: the index `AI_MAX` is already "the player" in the opponents' tables (`Opp opp[AI_MAX + 1]`, `draft`, `follow`), but no `Bot` lives there;
  - the player's position serves as an opponent (`g_player_rival` by `phys_body`, lines 7063–7069); its "human" obstacle marks are put lines 7089–7141;
  - pit decision `decide_pit` (line 2701): session over, team-mate, fuel, plan, tyres, damage, window, yellow;
  - mistakes `arm_mistake` (5539), form `form_check` / `fade_advantage` (1821, 6038), recovery `crash_recovery` (5863), lines `choose_line` / `line_request` / `bot_line_init` (3170, 3252, 4126).
- **`physics.c` / `physics.h`**:
  - the player is the multibody model (`phys_step`, step of 1/360 s);
  - an AI is a marked copy (`phys_ai_launch`), integrated by `phys_step_ai` (dedicated AI physics) and swapped by `phys_state_save` / `phys_state_load`;
  - `phys_def_load`, `phys_ai_rates`, `phys_set_fuel`, `phys_ai_tyres`, `phys_new_tyres`, `phys_speed_limiter`; `phys_place` / `phys_place_aiw` put a car down **at a standstill**;
  - the aids (ABS, TC, Stability, Steering, Brake Help, Autopit…) exist only in the full step.
- **`spin.c`** (lines 5173–5181): steering wheel = s·R/2; `Steering Wheel` 1 / 2 applied in the cockpit view of the player's car.
- **`hud.c`**:
  - `hud_message`, `hud_message_keyed` (replacement by key);
  - `hud_message_remove` removes only an **identical** text (line 425);
  - the same text put again sets its counter back to 5 s (line 435).
- **`results.c`** (lines 468–470): a single `ControlAndAids` from 1 to n laps.
- **Absent**: the command itself, `Driver Hotswap Delay`, `AI Controls Driver`, `No AI Control` (not read by the port), the skip of the rolling formation (`START_FAST_ROLLING` exists, line 1658, without a skip nor `[TELEPORT]` at the green).

### 9.2 Porting plan (files to touch)

Advised order. Each stage is tested alone.

1. **`controls.h`, `controls.c`**:
   - add an action `CTL_TOGGLE_AI` before `CTL_COUNT`; its name in `k_names` is "Toggle AI Control";
   - **do not** add it in `defaults()` (§9.3);
   - the existing `PS Vita.ini` already have the line at `(0, 89)`: nothing to migrate.
2. **`race.h`, `main.c`**: a field `toggle_ai` in `RaceInput`, filled by `cs.pressed[CTL_TOGGLE_AI]` like the other commands (in `main.c`, the only file of the Vita's commands).
3. **`race.c`, the command (§2.3)**:
   - a state "control type of the player" (0 / 1), a deadline (∞ = nothing) and its kind;
   - handled **once per frame, at the start of `race_update`**, before the steps (the game does it at the head of the world loop), on the session clock `g_clock`;
   - delay `Driver Hotswap Delay` read in the PLR (`settings_value`, default 3.0, bounds 0–10,000);
   - messages: "Vehicle is now controlled by AI", "AI Control: n second(s)", "Player Control: n second(s)", level 3, through `say()`. Before each countdown, remove the messages that **contain** the two prefixes: a removal function by substring is needed in `hud.c`, `hud_message_remove` being exact. Do not clear the centre (the limiter clears it, not this command);
   - allowed in all the sessions, in the garage, in the lane, in formation, after the chequered flag; ignored in instant replay and in replay;
   - at the monitor: the port reads the race commands only in the car (`race_update` returns if `!g_driving`). It is a possible difference with the game, to be decided after the test of Uncertainty 13;
   - network: not applicable on the Vita.
4. **`physics.c`, `physics.h`, the AI copy of the player's car and the two transfers**:
   - At the start of each session, build an AI copy of the player's car: definition 0, its current setting, `phys_ai_rates` of its HDV, marked AI like `phys_ai_launch` but without the launch draw. **Without** `phys_pace_skill`, `phys_gear_skill` or `phys_power_skill`: S = 1 (§4.2).
   - **Player → AI** (§3.1):
     - pose and velocity of the full model, moved back by Δ along the velocity. Δ = time elapsed since the last AI tick, `g_tick_acc` of `ai.c`, the equivalent of the game's k/360;
     - fuel, wear W of the four wheels and wear grip recomputed; Θ unchanged.
   - **AI → player** (§3.2): a new **putting down in motion** of the multibody. `phys_place` / `phys_place_aiw` put down at a standstill, they are not enough. It must:
     - give the body's velocity to all the bodies;
     - make the wheels turn at the rolling speed;
     - choose the gear by the rule of f;
     - set the revs, start the immediate starter, set the holding of the brake to 0, or to mode 2 if the car is at the stall in service;
     - take up limiter, fuel and wear from the AI copy.
   - The player's full step does not change outside a switch: the harness `sim.exe wall` must stay identical (instruction of `AGENTS.md`). A harness mode that switches and comes back would be useful; at the choice of the port's agent.
5. **`ai.c`, the controller of the player's car**:
   - a `Bot` at the index `AI_MAX` (already "the player" for the opponents), active only in type 1;
   - handled **just after the safety car and before the field**: the player is slot 0;
   - following of the waypoint of the player's car continuously, or taken up at the switch: the game always does it;
   - at the switch, the points 4 to 6 of §3.1: state according to the phase and the position (track, lane, stall, garage), line 8 set, offset = latitude of the car − latitude of the line (kept if it does not take the car farther), imposed latitude cleared;
   - **exclusions of §4.3**:
     - no `arm_mistake`, no weave ρ (no ramp), no `form_check` / `fade_advantage` nor drawn preferred line;
     - `decide_pit` limited to session over + team-mate + fuel;
     - no `yel_pit_decision`;
   - pace = talent of the player's name (default 1.0);
   - service at the pit according to the **player's pit menu** (`race.c`), not `service_plan` / `relay_fuel`;
   - for the other cars, when this `Bot` is active, the "player" is an AI:
     - normal ranking in the pack (not the "human" case);
     - draft on its line;
     - no human obstacle marks: skip the block of lines 7089–7141 and put its AI marks;
     - pair subject to the rate `AI to AI Collision Rate`;
     - `g_player_rival` taken from this `Bot`, and not from `phys_body`.
6. **`race.c`, while the AI drives**:
   - do not call `phys_step`, nor `pit_update` for the player's stop (it is the AI that drives), nor `aid_context`, `player_crash_recovery` (the AI has `crash_recovery`), nor the accumulation `g_speeding` and the player's flag rules (§4.9);
   - pose, velocity, gear, revs, fuel and steering for the drawing, the camera, the HUD, the cockpit, the timing (`timing`), the sound (`car_sound`) and the replay: read on this `Bot` or its copy, like a watched AI (`ai_dash`).
7. **`race.c`, drawing**: `state->steer` = steering command of the AI. The mode `Steering Wheel` 1 / 2 of `spin.c` must ignore the player's car under the AI: pass `spin.c` an indicator "driven by the player".
8. **Results** (`race.c` `player_aids`, `results.c`):
   - lap word of §3.4, updated at 1 Hz (AI → bit 0; player → bit 1 and maxima of the effective levels) and at the switches, reset to 0 at each lap;
   - at the writing, grouping into elements `ControlAndAids startLap/endLap` with `PlayerControl` / `AIControl` / `MixedControl` / `UnknownControl` and the aids.
9. **Later**:
   - the skip of the formation of type 2 (`spec_formation.md` §3.8) will call the same switch with a fixed 3.0 s;
   - `No AI Control` and its automatic takeovers (§2.6) form a separate task: the command does not depend on it;
   - `AI Controls Driver` has an effect only with several drivers per car, which the port does not have.

Documentation to be written by the port's agent: PORTING §13, list "Without a default key", add Toggle AI Control.

### 9.3 The command in the list, without a default key (the user's choice)

- The command stays in the commands page (already the case), with the empty binding. The port shows it like the other unbound commands.
- `PS Vita.ini` writes it `Control - Toggle AI Control="(0, 89)"`, the game's "unassigned" value, and not the key I `(0, 23)` of the PC.
- The player can give it a button through the page's detection (`POPUP_CONTROL_SET`); from then on, the rule of §2.3 applies.
- "Basic Controls = PS Vita" (`controls_reset_defaults`) leaves it unbound.

### 9.4 Test word in Vita3K (`autotest.txt`)

Proposed word: **`aitoggle`** (no existing word is a substring of it, and it contains none; `autotest_read` searches by `strstr`). With `drive`:

- **When**:
  - 20 s after getting into the car (in a race: after the green), a simulated press of Toggle AI Control, as if the command had a key;
  - 60 s later, a second press.

  Variant `aitoggle=A,B`: the two delays in seconds.
- **Journal**:
  - one line `aitoggle` per second, from the first press to 10 s after the return: t, type (0/1), deadline, message shown, state of the `Bot` (state, line, latitude, speed, gear), speed and gear of the car drawn;
  - one line at each switch: displacement of the pose (must be V·Δ to within 1 cm), speed difference (0), gear chosen and f on the return, holding of the brake.
- **Example**: `race drive log aitoggle laps=5 track=Brianza_JR`. Add `rfm=OWChallenge06.rfm` for the rTrainer; otherwise the Vita3K copy keeps the car of its profile.
- **Expected**:
  - "Vehicle is now controlled by AI" from the next frame;
  - at the second press, "Player Control: 3 seconds", "2 seconds", "1 second", "0 second", then the control;
  - no jump of position;
  - the cockpit's steering wheel follows the AI;
  - in the results file, `PlayerControl` then `MixedControl` then `AIControl`… according to the laps.
- **For the pits**: with a reduced fill, let the AI drive until its fuel stop (fuel rule alone) and check that the service follows the player's menu.

### 9.5 Expected cost per frame

Measures of the console (PORTING, "Simulation CPU optimisation" and "Simulation on several cores", test `run3`, rTrainer, Brianza_JR, 9 AIs, per step of 1/60 s):
- physics of the player 3.9 ms;
- AI 4.7 ms in total: controllers 2.5, physics passes 0.9, after the passes 0.9, before and state 0.4.

That is, **per AI car**, about 0.28 + 0.10 + 0.10 + 0.04 ≈ **0.5 ms per step of 1/60 s**.

- **While the AI drives the player's car**:
  - the core of the simulation does **one more controller** (the player's `Bot`, 40 Hz), its AI physics passes (3 per tick for the rTrainer, `AIMinPassesPerTick`) and two more state copies per tick (`phys_state_load` / `save`, about 10 KiB): **about +0.5 ms per step**, like one more AI;
  - but the player's full step, multibody at 360 Hz, **no longer runs** (the game's rule, §4.1): **−3.9 ms**. Balance **≈ −3.4 ms per step**, about −7 ms per frame at 2.1 steps per frame (PORTING's estimate for the parallel mode).
- **When the player drives**: zero cost apart from the "pending" state and the following of the waypoint of the player's car, which `ai.c` already partly does (`player_line`, `nearest_branch`).
- **Switches**: negligible one-off costs (one pose, a few copies). The AI copy of the player's car is built at the start of the session, like an AI of the same HDV (perf tables already built for vehicle 0).
- **Rendering**: unchanged. The car, its cockpit and its textures are not reloaded; the steering wheel stays drawn even with `Steering Wheel` = 2, which costs one more mesh in the cockpit view.

---

## 10. Complements of 16 November 2026 (copy `p2_2`, outputs `ta1.txt` to `ta4.txt`)

### 10.1 The 40 Hz object of the player's car, kept up to date at every step (`sub_593310`) — H

At every step of 1/360 s of the full model (car in type 0), the vehicle's 40 Hz object receives from the full model:

- the **pose**: the origin (the point of the body brought back through its matrix), the orientation matrix, and the three angles drawn from it (pitch by the arc sine, heading and roll by arc tangents);
- the **velocity** of the body in the world, the same in the car's axes, and the **angular velocity** in the car's axes;
- for each wheel: its **rotation speed**, an indicator copied as it is, three position quantities and two other quantities (not named), and a value computed by `sub_56BBA0` (not read again); then the mean of the rotation speeds of the driven wheels (rear, front or all four according to the transmission);
- the **gear engaged** (full model +0x2B98, the one that `sub_56C330` sets back to 0 during a shift);
- the **engine revs** (full model +0x2790, rad/s), bounded to [0; maximum revs +0x2830]: it is the field +0x3178 of the object, the one the engine sound receives with the throttle (`sub_5A6500` → `sub_449DA0`);
- the **fuel**, then the mass = empty mass + 0.74 × fuel, and its inverse;
- a few quantities not named (three from the start of the full model, a block of three when a quantity of the full model is negative or zero, a vector brought back to the world).

Consequences:
- at the switch to the AI, the object already has the player's pose, velocities, wheel rotation, **gear, revs** and fuel: the AI physics sets off with them, not in neutral;
- not kept up to date while the player drives, and therefore keeping the object's values: wear and grip of the AI's tyres (copied only at the switch), warming up Θ, mechanical state and damage specific to the object, failure timers, the object's limiter. The object's update at 1 Hz (`sub_5A6490`) does, in type 0, only the control and aid bits (§3.4).

### 10.2 The secondary fields of the transfer (§3.1 point 1) — H, name of the first field M

- **+0x31E0, launch revs** (Corrected on 22 November 2026: §15 reads it as the **starter's timer**, set by `sub_595480` from `StarterTiming` and run down; this paragraph is the first reading, kept as history). For an AI, getting into the car (`sub_595480`) draws it: a value of a random table times a range, plus two bases (LaunchRPMLogic). `sub_5A0430` compares the revs with this threshold in the same way: object +0x31EC against +0x31E0, full model +0x2934 against +0x291C. At the switch, the object takes the value of the full model (+0x291C): **no draw** for the player's car.
- **+0x3178, engine revs** (§10.1). At the switch it is brought into [0; 8·(n − 1)], n = +0x3190: the number of points of the AI's torque table, one point every 8 rad/s (**deduced** from the step of 8). `spec_meteo.md` §4.5 took it for a headlights field: corrected.
- **"Second wheel quantity"** (object +0x2968 + 488·i, full model `dbl_B1B43C` + 1536·i): it is **the rotation angle of the wheel**, that of the drawing. For a remote car, `sub_5A6500` advances it by dt × the rotation speed (+0x2974) and brings it back modulo 2π beyond 16π, then gives it to the drawing of the wheel (`sub_588C70`). So the transfer keeps the drawn wheel at its angle, in both directions.

### 10.3 The putting down in motion (`sub_5780E0`) — H

- Each body of the model (+7648 bodies, 580 bytes each) takes the linear velocity V; its **angular velocity is set to zero** (`sub_624710`, zero vector).
- Rotation of the wheels = −(z axis of the body · V) / radius of the wheel, and the same in its copy from before.
- Gear: the rule of §3.2 is confirmed. The first try is the highest gear (revs and gear set by default), then each gear, from the highest to the 1st, whose revs stay below f × the reference revs (+10264) replaces it: the lowest that is suitable is kept, the highest if none. Below the idle (+10168): neutral and revs = idle. The gear is engaged by `sub_56C330(g, 4)`: immediate shift (mode 4), without a duration.
- The reference revs (+10264) are **the revs of the set limiter**: base + step × notch of the limiter's setting, written at the preparation of the physics (`sub_57F6F0`); the maximum revs of §10.1 (+10288) are twice the revs of the last point of the torque curve (the limiter if there is none) (H).
- The revs are copied into their copies (+10136, +10936, +10944); immediate starter (`sub_56BDD0(…, 1)`); holding of the brake (+644) at 0.
- The first two wheel bodies, if they exist and are not detached, are put back in place under the body.

### 10.4 Sound, HUD and instruments under the AI — H

- The revs of the full model (+0x2790) have only three readers: the copy of §10.1 and the two displays of the text "RPM:", the page 5 "Extra info" of the HUD (`sub_51C600`, `spec_hud.md` §7.6) and of the LCD (`sub_567BC0`, `spec_lcd_tableau.md` §4.6). So the engine sound reads the object: **under the AI it follows the AI's revs and throttle**.
- Page 5 (HUD and LCD) reads the globals of the full model (revs, water, oil, brake temperatures): **under the AI it shows the frozen values of the full model**, those of the instant of the switch.
- The rest of the HUD, the dashboard and the steering wheel follow the watched car (object), as in §4.8.

### 10.5 Finish with `No AI Control` = 0 (`sub_4BD950`) — H, condition of time M

At the finish of the local player's car:
- if `dword_756800` is 1: `sub_539AF0(0)` (not named);
- with `No AI Control` = 0: track camera (mode 10); car in type 1 directly (`sub_59F670(…, 1, 0)`): the transfer to the AI of §3.1 point 1 takes place, and point 1.5 in a real-time session; neither reset of the AI by `sub_42D560`, nor line 8 set, nor lap bit, nor force feedback;
- then, if the player is not the winner (status +15648 ≠ 1): if the leading car (`sub_483F60(0)`) has finished (+15652 = 1), its finishing time + `flt_9D4B24` − the clock exceeds 60 s (literal reading; meaning of `flt_9D4B24` not established) and the interface state is not 18: return to the monitor (`sub_4BCE50`);
- the winner (status 1): event `sub_519450(18)`.

### 10.6 Hot lap (`sub_44DBA0`) — H

The saving of the hot lap ("<file> HOT LAP.Vcr", "Saving Hotlap") does not read the control type: a best lap made by the AI is recorded like another.

### 10.7 Vehicle Removal (`sub_5A0DA0`) — H

- Under the AI (type ≠ 0), the player's car is removed like an AI: still below 2 m/s, within 1 + 0.08 × `Vehicle Removal` m of the same point, beyond `Vehicle Removal` s; only exception, the AI state 12. `No AI Control` is read only in type 0.
- The interface state `dword_AB8AE0` = 2 is set only in type 0.
- In type 0, the test of the wheels present reads the object's flags: the object therefore follows the vehicle's lost wheels (the writer was not read again: **deduced**).

### 10.8 For the port (completes §9)

- The AI copy of the player's car sets off with **the gear, the revs, the rotation and the angle of the wheels, the pose, the velocities and the fuel** of the full model at the instant of the switch (§10.1), its starter's timer being the player's (§10.2, corrected by §15: +0x31E0 is the starter's timer, not the launch revs).
- What the object keeps of its own from one switch to the next (the AI's wear outside a switch, Θ, mechanical state, timers): the AI copy is **persistent during the session** and is not remade at each switch.
- The sound follows the car that is driving (the AI under the AI); the page 5 "Extra info" reads the frozen full model.
- On the return: angular velocity of all the bodies at 0, gear engaged without a duration.

## 11. State of the port (16 November 2026, rfvita branch `agent-toggleai`, manual "Toggle AI Control: the player's car handed to the AI")

Ported: the command (§2.3, deadline, countdown, messages), the two switches with their transfers (§3.1, §3.2, §10.1 to §10.3), the persistent AI copy, the bot of slot 0 in the controller and the port's AI physics with the exclusions of §4.3, the pits by the fuel rule and the player's menu (§4.4), the formation and the caution (§4.5), what the other cars see (§4.6), aids, gears, limiter (§4.7), steering wheel, sound, page 5, force feedback (§4.8, §10.4), laps, control word per lap and `ControlAndAids` (§3.4, §4.9), the player's flags and penalties suspended, replay, `No AI Control` = 0 at the finish (§10.5: takeover, track camera, black bands and return to the monitor after 5 s), `AI Controls Driver` at the start of the driving (§5.2), end of the real time without transfer.

What remains outside the command: the readers of `No AI Control` that do not take the car (lap quota in qualifying, line of the standings, monitor's gizmo, `pfnAPC` at the start of a service, after-race sequence that shows the leader), the skip of the rolling formation (`[TELEPORT]`, absent from the port), the press at the monitor (uncertainty 13; the port reads the car's commands only in the car). At the finish with `No AI Control` = 0, the game does not reset the AI; the port's bot takes its state from the position (deduced).

## 12. What remains of `No AI Control`, third pass (16 November 2026, copy `p2_3`)

- **Lap quota in qualifying** (`sub_46A5C0`): already ported (messages "Enter Pits To Avoid Exceeding Lap Allowance", disqualification "n Laps", `spec_seances` §5).
- **Line of the standings** (`sub_4E3400`) [H]: in qualifying (5) and in a race (7), the laps column is "laps/limit", the limit "--" without a limit (2³¹ − 1); the laps are **capped at the limit only with `No AI Control` = 0**; in the other sessions, the laps alone. Ported (`apps.c` `monitor_row`, `race_lap_limit`).
- **After-race sequence** [H]: the HUD's module 18, "CLASSIFICATION" (`sub_51A7F0`: 60 s), is posted when a car takes the flag in the lead (`sub_4BD950`), and every 5 laps of the leader (`sub_4BB640`, laps ≡ 2 mod 5). `sub_51BF50`: at the start, title 2 s if the leader is still driving; then the lines of the cars that have at least the leader's laps (taken once), 6 per page; a pause of 2 s (`sub_51B600`) when the lines finish a page, are the whole field, or reach the player's line (once, unless cars behind are still driving). Finished (`sub_51A9C0`) at its 60 s, or outside a pause when the leader has finished, the lines reach the player's place and the player has finished, or when the whole field is shown. Finished, with `No AI Control` = 0, the leader and the player finished: the player's car to the AI, track cameras (mode 10) on the leader, the module 16 (winner's banner, `sub_51BD30`: time and average of the watched car that finished first, 20 s); taken up at every frame; otherwise the module ends. Ported (`race.c` `classif_start`, `classif_step`); the drawing of the modules 16 and 18 is in the HUD (INVENTAIRE §5).
- **Start of a service** (`sub_562CA0`) [H]: player's car, once per stop, with `No AI Control` = 0: `pfnAPC(0x13)` or `0x12` according to `sub_41BDD0` (an interface action, that of the display of the service: without a rule effect) [M on the meaning].

## 13. The car handed to the AI in its garage: when it leaves (18 November 2026, copy `p2_3`, outputs `g01.txt` to `g14.txt`)

What the user sees in the real game: the car given to the AI in the garage does not leave it until the lights are green, which keeps it from leaving too early. §3.1 point 4 did not say where the state given by the reset comes from: it is the session's phase, and it is the phase that holds the car.

### 13.1 The reset of the command takes the state from the phase (`sub_42D560(-1)`, `sub_427E40`) [H]

At the command (`sub_47F710`), after the change of type (`sub_59F670`), the reset of the AI:
1. Car in the lane (byte +10152 of the vehicle, which also holds for its garage), or whose nearest point is on the pit branch: the state is first taken from the **session's phase** (`sub_427E40`):
   - phases 0, 2 and 4 (before the start, presentation, lights): **0**;
   - phases 1 and 3 (pits open of the reconnaissance, formation): 17 with a rolling start, 25 (with the aimed cell) with a formation followed by a standing start, **nothing** (the state stays) with a standing start;
   - phases 5, 7 and 8 (green, chequered flag): **6**;
   - phase 6 (caution): **21**.
2. Then, in order: within 1.75 m at most of its stall with a service under way (pit state neither 0 nor 4): 2, end; within `GarageDepth` of its garage place, **11 only if the state is 6**; elsewhere in the lane, 9 only if the state is 6; the AI's "in the lane" indicator (+0x5988) at 1.
3. On the track: the state of the phase, branch 0.

Outside the green, the state 0 (or 17, 25, 21) is therefore neither 11 nor 9: the car does not leave its garage. With `GarageDepth` at 0 (key absent), the garage rule never applies: 9 in the lane at the green.

### 13.2 The wait: state 0 (`sub_4318C0`, `sub_430FC0`) [H]

The controller handles the states 0 to 4 through `sub_430FC0`: at every tick brake 1, throttle 0, steering 0; the car stays where it is, its AI physics runs as for any car of type 1 (an armed AI starter starts the engine during the wait). At the lights (phase 4), throttle blips and holding the revs (`spec_drapeaux` §3.6), including in the garage.

At the **change of phase** (the last one seen is kept in +0x5814, updated only during the wait):
- towards a phase other than 5, or car at its stall (state 2): the phase is noted, nothing else;
- towards the green (5), according to the session (`dword_9C814C`):
  - test day (0): the learning mode if allowed (a single AI, grid 1), otherwise as practice;
  - practice, qualifying, warm-up (1 to 6): **the player's car** (`sub_47FC20`) does its reset again (`sub_42D560(-1)`): phase 5 gives 6, therefore 11 in its garage, and it leaves; an AI of the field goes into 13 (waiting in the garage, the authorisation of `sub_55D530` every 4 s, `spec_stands` §3.10);
  - race (7): imposed latitude at 0, 6 from 0, start lanes, line lock; the car sets off from where it waits.
- in the formation phase (3), a waiting car that is not stopped on its cell after the formation (state 1) goes into 20, then 17 or 24 by the type of the start (`sub_42C020`).

At the first tick in state 0 outside the green, no other condition makes it leave: neither the exit light (no function of the AI reads it, `spec_drapeaux_joueur` §3.13), nor the authorisation of `sub_55D530` (state 13 only).

**What this gives in the garage**:
- practice, qualifying, warm-up before the green (exit light red): the car waits, then leaves at the green of the session, at the moment the exit light turns green (same change of phase, `sub_488900`); it is what the user sees;
- after the green: 6, therefore 11: it leaves at once;
- test day: phase 5 from the opening: it leaves at once (light open);
- reconnaissance (race, phases 0 and 1): in phase 0 (exit red) it waits; in phase 1 (exit open) with a standing start the reset keeps the state, 0 since the placement (§13.4): it waits too; it does not go out for the reconnaissance. At the procedure, the placement puts it on its cell (§13.4), it waits for the green of the race;
- race after the green: 6 then 11: it leaves (exit light of the race: `spec_seances` §16);
- reconnaissance with a rolling start or a formation (17, 25 in phase 1): the state of the formation from the garage, without the straight-line way out (§13.6).

### 13.3 The takeover by the change of type alone (`sub_59F670`, `sub_427C00`) [H]

`sub_59F670`, when the car becomes of type 1 in a session under way (`dword_9C8144` = 5) from another type: byte +15869 at 1, nearest point refreshed (`sub_593F50`), then `sub_427C00`: imposed latitude at 0 and, **from state 0, state 6** (except 4). §3.1 point 5 said so; what follows makes precise who goes only through there:
- **the command** (`sub_47F710`): `sub_59F670`, then the reset (§13.1) that takes the state from the phase again: the 6 of `sub_427C00` is replaced;
- **`AI Controls Driver`** (`sub_480D90`, on getting into the car): the car is first placed (`sub_47FA60`, state 0), then goes to type 1 through `sub_59F670` alone: **6 where it is**, without the garage rule (neither 11, nor the lane's limit); outside a race, it leaves its garage at once, even at red (an AI is not fined, `spec_penalites` §13); in a race, the start procedure then puts it on its cell, waiting (§13.4);
- **the finish with `No AI Control` = 0** (`sub_4BD950`) and **the end of the classification** (`sub_51BF50`, a neighbour: it calls `sub_59F670` then sets the track cameras, `sub_439840`): `sub_59F670` alone; the car is driving, its state (6 or the one the AI kept) does not change.

The callers of `sub_42D560` are `sub_430FC0`, `sub_464AE0` (formation: all the cars, `-1`), `sub_47F710` and `sub_4863B0` (skip of the formation); those of `sub_47F710` are the command (`sub_461870`), the skip of the formation (`sub_4863B0`) and the change of driver at the pit (`sub_560670`).

### 13.4 The placements of the race (`sub_464AE0`, `sub_47FA60`, `sub_4304B0`) [H]

At each change of phase 0, 2, 3 and 4 (and on getting into the car, `sub_480D90`), **all** the cars are placed (`sub_47FA60`) then their AI remade (`sub_4304B0`: state 0, line 8, bounds ±100, offsets and timers at their starting value), **without changing their type**: a player's car handed to the AI stays so. The move: a car of type 1 within 2 m of its garage place is always moved; otherwise only if `sub_469F00` says it is out of its place (car in the lane: never; car driving: always). The place (`sub_486A50`): the grid cell in a race at the phases 2 and 4 of a standing start (and according to the type of start), except the player's car when the screen shows the interface (`byte_AB8ADC`): its garage. In a race at the phases 3 and 4, the starter of each car is started at once (`sub_595480(1)`).

Consequence for the reconnaissance: the player's car that waits under the AI in its garage is put on its cell at the procedure, like a car of the AI, engine running, and waits there for the green (state 0).

Complement of 27 November 2026 (copy `p2_ai8`): the starter "started at once" is `sub_595480` with 1 on the object of a vehicle of the AI's type (and the remote's): its engine's speed (+0x3178) under its idle (+0x3188) becomes the idle, nothing else (neither the starter's timer +0x31E0 nor the fuel); for the player's own car (type 0) `sub_56BDD0` with 1 on the full model: its ignition on (+10126) and its engine under its idle at the idle. Every vehicle of the list gets it at the phase's placing, the cars not moved too (`sub_47FA60` calls it after the AI's reset whether the car was moved or not). The real game's race 043: the player's car handed to the AI on the grid walk with its engine stopped runs at its idle, 4,037.5 rpm, from the lights' launch (1.55 s), before its first blip (`spec_drapeaux` §3.6). Port (27 November 2026): `ai.c` `ai_engines_start` (`physics.c` `phys_ai_engine_now`), `race.c` `phase_engines` (the player's car, `phys_engine_start` immediate), at the lights' launch (`start_lights`) and at the formation's start (`procedure_go`); until then the port left that engine stopped through the lights, and its own starter ran it 1.2 s after the green.

### 13.5 The exit at red under the AI (`sub_560490`) [H]

The mark "in the pits" (+2032 of the pit object) is set by the placement in the garage (`sub_55E180`, pit state 4) and by the entry into the lane (`sub_560290`); it is that of the vehicle, whatever its type. At the crossing of `XPITOUT` under the red light, with `Flag Rules`, for a type 0 or 1: in a race `sub_467D60` (status 3; the message "Disqualified: … (-N credits)" and the debit only for type 0); outside a race `sub_467030`, which acts only for type 0. The player's car driven by the AI is therefore disqualified without a message in a race, and nothing outside a race.

### 13.6 Port (rfvita, 18 November 2026, branch `worktree-agent-a6ab1fa2fd0f702d7`)

- `ai.c` `phase_state` (`sub_427E40`, the phase pushed by `race.c` into `AiRace.phase`, the type of the start into `AiRace.form_type`); `pl_reset` (`sub_42D560(-1)`) takes the state from the phase; the state 0 of the player's car is `ST_GRID` wherever it is, with its physics (brake 1); at the green outside a race, a new reset (`g_pl_phase`, line `reloc: … why=green-reset`); in formation, a waiting car takes the mode of the formation; `pl_type_ai` (`sub_59F670` alone) for `AI Controls Driver`, the finish and the classification; `ai_player_to_slot` and `ai_form_teleport` put the car down like an AI at the procedure and at the lights; `ai_player_session` sets the state 0 back at each placement.
- `race.c`: the procedure keeps the AI on the car (taken up without a message, put on its cell); `AI Controls Driver` taken on getting into the car before the procedure; the exit at red under the AI in a race disqualifies without a message (`timing`); the line `aitoggle: bot` carries `phase=`, `exit=` (exit light) and `status=`.
- What remains approximated: the states 17 / 25 of phase 1 (reconnaissance with a rolling start or a formation, `Panoz.rfm`, `Jacksonville500`, `Orchard_Lake_Oval`): the port has no formation outside the formation; the car then drives from its garage in the state 6 of the lane (without a limit, without the straight-line way out), without the formation's law (`sub_423C40`). [M]
- Settled on 21 November 2026 (`spec_formation.md` §9): the states 17 and 25 of phase 1 read in the exe (the files of the race's loading, the file law on cars parked in their garages, the grid slot's one-point branch, the pit exit's line taking 24 and 25 to 6) and ported; the handover in phase 3 gives 17 or 25 at once.

## 14. The player's car under the AI at the end of a session outside a race (18 November 2026, copy `p2_3`; `spec_stands` §10)

- It follows the AI's tick (`sub_4316E0`): its crossing of the line after the end time finishes it (status 1) and, 2 s later, in phase 8, it requests the pits (`sub_4277C0`), like an AI of the field [H].
- Its stop outside a race has no flag 8 (no plan for the player's car: `sub_42B940` makes one only for a car of type 1 at the preparation; records at 0): `sub_560670` returns a normal duration, the service of the player's menu is done at the stall (fuel, tyres, repair, jacks), then the car is put in its garage (state 12 then 13, or 0 by `sub_480D90` when it has finished) and stays there [H].
- The player who takes the car back in the garage has it as the crew left it (the service is done before the putting in the garage) [H].
- Before the end, a stop outside a race of the player's car under the AI (fuel rule) has the same service at the stall, then the garage, where it waits (j > N, state 0) [H].

Port (commit f612706): `begin_stop` outside a race (service at the stall without the flag 8, then `serve_home`), `ai_player_give` (a service due in the garage applied when giving the car back). PC test (practice 1 of Brianza_JR, `cmd=Toggle_AI_Control@3560`): the AI takes the car at 3,557 s, leaves at the green, crosses the line after the end (3,634 s, out lap), requests the pits, enters the lane, is serviced at its stall (3,706 → 3,714 s) then goes back into the garage; before, it was put in the garage as soon as it arrived at the stall.

## 15. The starter at the switch (complement of 20 November 2026) [H]

- `sub_59F670`, when the car becomes of the AI's type, sets the object's +0x31E0 to the full model's +0x291C (`dbl_B1D84C`). Both are the **starter's timer**, not the launch rpm (§10.2 is corrected here): +0x291C is set by `sub_56BDD0` (StarterTiming[0] + StarterTiming[1] nu + StarterTiming[2]) and run down by `sub_577170`; +0x31E0 is set by `sub_595480` (the same sum, for a vehicle of the AI's type) and run down by `sub_597890` (an engine stopped, the car under 5 m/s: the sound past StarterTiming[2], the idle at 0).
- Effect: a car handed to the AI while the player's starter is cranking (the engine started on getting in, 3.7 s for the BMW F1 2007) gets its engine running under the AI when the time left runs out. Real game: `rfvita_telem_021.csv` (rTrainer, StarterTiming 1.5 s): handed over at 1.17 s with the engine off, engine at idle at 1.52 s.
- Port before: the object's timer at 0: a car handed to the AI before its engine had started stayed in its garage, engine off, for the whole session (Montreal, `cmd=Toggle_AI_Control@3`).
- Port (rfvita, 20 November 2026): `physics.c` `phys_player_to_ai`. The port still copies the full model's launch rpm to the object at the first switch (the reading of §10.2); not reviewed. *Corrected on 23 November 2026 (`spec_ai_physics` §36.3)*: the object's launch speed and clutch rate are those of every object, drawn when the vehicle is prepared (the player's first at a session's load); the port draws them for the player's vehicle at the session's load (`phys_player_launch`) and gives them to the object at the first switch.

## 16. The human player's car's place: the 40 Hz object's position (complement of 21 November 2026, copy `p2_3`) [H]

- `sub_593310` writes the object's position (+0x2898) at every step of the full model: the position of the full model's
  body (`dword_B1CD54` + 4, the body's CG) plus the body's orientation times the vector o of the full model (+0x1E30,
  `dbl_B1CD60` to `dbl_B1CD70`). `sub_578840` (the placement's preparation) writes o: the whole car's CG aimed at by the
  placement (built with `CGRight`, `CGRear`, `CGHeight`) less the body's CG (`spec_aero_joueur` §10.7, §14.7). The
  object's point of the player's car is therefore the whole car's CG fixed to the body, not the origin of the model
  (§10.1 called it the origin: corrected). Two other readings agree: the object's preparation takes o off its vector d
  (CG to the model's origin) for the vehicle that carries the full model (`sub_5A1630`, `spec_placement` §7), and the
  player's placement puts the body at the aimed point less R·o (`sub_56AF30`).
- An AI car's object position is its CG. The readers of a vehicle's place read +0x2898, whatever its type: the nearest
  waypoint (`sub_593F50`, its cache kept within 0.25 m), the raw, cut and order lap distances (`sub_595920`,
  `sub_595A30`, `sub_4840F0`; `spec_classement` §1), the reference time at the car's place (`sub_595B50`), the judge of
  the player (`sub_46B7D0`: the cut track's latitude at its nearest waypoint, the 100 m radius of the blue flag between
  the objects' positions, with their raw distances), Vehicle Removal (`sub_5A0DA0`), and the AI controller's readers of
  the other cars (`spec_peloton`, the others "by their CG"). The crossing time of a timing line (`sub_595580`)
  interpolates from two other points of the car (one of them R): not read further.
- Port (rfvita, 21 November 2026): `physics.c` `phys_place_offset`; `ai.c` `g_pl_x` (the human car's place, set at each
  tick), `bot_point`, `bot_lap_s`, `ent_point`, `ai_point`, `ai_player_timing` (the triggers by the origin, the lap
  distance at the place); `race.c` `place_of`, `player_place`, `player_score`. Before: the human car's origin in all
  these readers, and the AI cars' origins in the lap distances, the blue flag, the steward and the incidents.

## 17. The end of a stop of the player's car under the AI: its garage, or back to the player (21 November 2026, copy `p2_pit`; `spec_stands` §13) [H]

- At its arrival at the stall, `sub_4278F0` does nothing for the local player's car (`sub_47FC20`): no fuel of a relay
  (the service is the player's menu, §4.4), no 180 s wait, no state 4 of a race's final stop.
- Its plan is never made: `sub_42B940` plans only a car of the AI's type, and `sub_480D90` sets the player's car to the
  player's type (`sub_59F670(0, 0)`) before `sub_430000` calls the plan. Nothing else writes its number of planned stops
  N (+0x59A8), its relay index j (+0x5A00) or its five records; the vehicle is allocated by `operator new(0x5F48)` and
  its constructors (`sub_481AA0`, `sub_425AC0`, `sub_481720`) leave them alone. They hold what the memory held. §14's
  "records at 0" is true of fresh memory only.
- The end of its stop is every AI's (`spec_stands` §13): outside a race, the garage (state 12, then 13); there, with
  fresh memory, j = 1 > N = 0 after its first stop: state 0, waiting in its garage until the session ends. Real game,
  recording 032 (Jacksonville500, a stop for fuel during a session outside a race): the tank filled at the stall
  (2.36 → 51.1 L at 12 L/s), the car put in its garage at the row after the jacks came down, brake 1, still there 9 s
  later at the recording's end. With memory left by another vehicle, j and N could let it out again later (exit
  permission, `spec_stands` §12.2) or give it a stop of 0 s (a leftover flag 8): not seen [M].
- In a race its stop goes on like an AI's: the way out of the stall, back on the track. With its scoring status not 0
  (finished, disqualified), `sub_422C60` makes the stop last 0 s and event 6 calls `sub_480D90(car, 0, 1)`: the car is
  put in its garage and is the player's again (type 0), the AI's again only with the starting driver's bit of
  `AI Controls Driver` or while the interface is shown (`byte_AB8ADC`; then `sub_59F670(1, 0)`, without a reset: its
  state 0 taken as the race's 6 where it stands, §13.3). The same at the end of a stop outside a race with the status
  not 0 (a session over, a qualifying's laps done).
- Port (rfvita, branch `pitback`, 21 November 2026): `ai.c` `begin_stop` (a race's stop with the player's status not 0:
  no service, the garage), `serve_home`, `ai_player_home`, `AiRace.player_status`; `race.c` `toggle_ai` (the car given
  back to the player in its garage, without a message). Not ported: the return to the AI with `AI Controls Driver` (the
  AI keeps the car parked). Measures: `docs/PORTING.md`, "The player's car handed to the AI at the end of its stop: its
  garage, or back to the player (the game's rule)".

## 18. The stop of the player's car under the AI as the player's: its pit object (22 November 2026, copy `p2_show`; `spec_stands` §14) [H]

- The pit object (vehicle +0x1FB8) is the car's, not the driver's: `sub_563750` runs it for every vehicle whatever its
  type, so the player's car under the AI has its crew (shown from the AI's request, `sub_4277C0` → `sub_562F90`, and
  from the lane's entry; on the car from the service's start), its stop information ("Pit Timer", posted for the local
  player's stall, whatever the type) and its fuel's flow (`FuelTime[0]` L/s, `sub_563220`), as at the player's own
  stop. What stays the type 0's: "Crew Is Ready For Pitstop", the automatic pit menu, the lane's messages, the
  preparation's term of the service's duration.
- The lane worker appears only at the getting in (`sub_4BC3B0`) and goes at the first exit from the lane
  (`sub_560490`) or placement (`sub_47FA60`), whoever drives: never during a stop.
- §3.2 point 8 (given back during the service): the switch does not touch the pit object, whose service goes on (the
  rest of the flow, the information, its end at R).
- In a race the stop ends as every AI's (`spec_stands` §13): the state 12, the exit permission, the way out of the
  stall, back on the track.
- Port (rfvita, branch `pitshow`): `race.c` `pit_ai_object`, `pit_object_in`, `pit_object_out`, `crew_step`,
  `pit_timer_say`; `ai.c` the flow of every AI car's service, `ai_player_stop_view`. Measures: `docs/PORTING.md`, "The
  player's car under the AI at its stop: the crew, the stop's information and the fuel's flow (the game's rule)".
- After its stop, in its garage (22 November 2026, copy `p2_crew`, `spec_stands` §14.7): the pit object stays in the
  state 4 marked in the lane and the crew shown where the service left it; the return to the monitor and the Drive
  place the car (`sub_480D90` → `sub_47FA60` → `sub_55E180`) without moving the crew; only the lane's test of
  `sub_563750` would hide it, where the garage's nearest waypoint is not a lane point (at the installed layouts' garages
  it is one). Port: branch `crewstate`, `docs/PORTING.md`, "The crew once the player's car is placed again in its
  garage (the game's rule)".

## 19. The player's car handed to the AI during its stop (26 November 2026, copy `p2_pit`; `spec_stands` §13, §14) [H unless marked]

What the user saw in the port (26 November 2026): the car handed to the AI during its service drove off its stall
instead of being served there, and the animated crew left its work. The question: what does the game do, at each state
of the stop, when the player hands the car to the AI?

### 19.1 The command's reset at the stall (`sub_42D560(-1)`)

After the change of type (`sub_59F670`), in the lane (byte +10152) or on the pit branch, the reset first takes the state
from the phase (`sub_427E40`, §13.1), then:
- it compares, in 3D, the car's **point R** with its stall's position (PitPos, `sub_482E30`). R is what `sub_595520`
  gives: `sub_595200`'s local point (0 across, the mean height of the wheels, the car's front along its axis) in the 40
  Hz object's frame: the AIW point the port calls R, the one the game sets on PitPos at the stall's arrival. It is not
  the object's origin: the BMW F1 2007 set on its stall at Brianza_JR has R 0.12 m from PitPos and its origin 2.3 m;
- within 1.75 m, with the pit object's state (+10140) neither 0 nor 4 (asked, in the lane for the stall, serving), it
  sets the **state 2** and **ends there**: no bounds, no line lock (no `rand()` drawn), no speed ratio;
- otherwise the same point R against the garage's spot (`sub_482E80`), in 3D: under `GarageDepth`, 11 if the state is
  6; elsewhere in the lane, 9 if the state is 6.

### 19.2 The state 2: the car held at its stall (`sub_430FC0`)

The states 0 to 4 go through `sub_430FC0`: brake 1, throttle 0, steering 0 at each tick, the AI's physics running. In
the state 2, a pit object's state 0 or 4 gives the state 6 (racing). The AI does nothing else: it holds the car and
waits for the stop's end.

### 19.3 The service goes on to its end (`sub_563220`)

The car's pit object keeps its service as it began: `sub_560670` is not called again, and its end R, its jacks (the
start T, `TireTime[0]` and `[1]`, the jacks' end, the tyre lines applied) and its fuel's flow (the tank at the start,
the flow's start, the target, `FuelTime[0]`) are the pit object's; nothing there reads the type during the service. The
tyres, the setup lines and the repair were set at its start (`sub_560670`, `spec_stands` §8.10). "Pit Timer" is posted
for the local player's stall whatever the type (§18), and the crew stays on the car.

At the end (the clock past R): the fuel set to the target, the state 4 (`sub_562E30(4)`), then, **by the vehicle's type
at that moment**: type 1 → `sub_427AC0` then event 6 (`sub_4292C0(6, 0)`); type 0 → `sub_468320` (the stop's lap noted
in the vehicle's list of stops, ten at most). Then the jacks to 0 and the brake hold to 0.

So the car handed to the AI during its service at its stall is served to the end (its time, its fuel, its tyres and
repair, the crew, the information), then the stop ends as an AI's stop (§17, `spec_stands` §13):
- **in a race**: the state 12, the test of the state 13: the exit permission (`sub_55D530`: yes, unless a car comes
  down the lane 0 to 55 m behind above 2 m/s), then the way out of the stall (`sub_427C50`); the car races on;
- **outside a race** (practice, qualifying, warm-up, test day): the state 12, then 13 and the car put in its garage;
  its relay index j becomes 1 > N = 0 (no plan for the player's car, §17): the state 0, it waits in its garage until
  the session ends. The AI does not go back on the track after a stop outside a race: the game's rule, seen in
  recording 032 (§17). With its scoring status not 0 (the session over, a qualifying's laps done), event 6 gives the
  car back to the player in its garage.

### 19.4 The other states of the stop

- **The request** (the pit object's state 1, the car on the track): the reset gives the phase's state (6 in a race or at
  the green). The AI does not come in for the player's request: its decision to stop stays its own (§4.4: a
  team-mate, the fuel rule, the session over); the request stays, the pit object gives it up after `Preparation[0]`
  (`sub_563750`); an AI request (`sub_4277C0` → `sub_562F90`) takes it again (1 from 0 or 4).
- **The approach** (the state 2, the car in the lane, R more than 1.75 m from its stall): the lane's entry line
  (`sub_482890`) sends event 4 (`sub_4292C0(4, 0)`) to **every** vehicle (slots 0 to 103) whatever its type; outside
  the phase 3, with +0x57A4 at 0 (1 only after the AI's state 8 on the track), it sets the **approach flag +0x57A0**.
  The reset leaves it (its only writers: `sub_425AC0`, `sub_4292C0` events 4 and 5, `sub_429D50` at the stop,
  `sub_42B5B0`, `sub_42C020` cases 8 and 14, `sub_430000`, `sub_4304B0`; none in `sub_47F710` or `sub_59F670`). In the
  state 9 with that flag, the planner (`sub_429D50`, `spec_garage` §10.3) takes the car to its stall, stops it and sets
  it on PitPos in the state 2; the pit object, in its state 2, sees the car stopped at its stall (`sub_562FD0`) and
  starts the service (`sub_560670` for the type 1: without the preparation's term). The car is served, then the stop
  ends as in §19.3. [M: the chain is deduced, each piece is read]
- **The departure** (the pit object's state 4, the car still in the lane after its service): nothing has cleared the
  flag of a car the player drove before the exit line (the planner does not run for the type 0); the same rule would
  give the state 9 with the flag: the car would brake, be set back on its stall (state 2) and leave at once (state 2
  with the pit object's state 4: 6, `sub_430FC0`). The same could follow the way out of the stall after a service
  taken over (§19.3), the flag still set. [M: deduced, not seen in the game; a real-game test to confirm]
- **In the garage** (the car placed in its garage, the state 4 marked in the lane): §13.

### 19.5 The other way: the player takes the car back during the AI's stop (§3.2, §18)

- During the service: the type 0, the pit object goes on (the flow, the information, the end); the brake hold in mode
  2 for the rest of the service (§3.2 point 8); at the end, `sub_468320` (type 0), the jacks to 0; the player leaves
  when he wants.
- During the request or the approach: the player's car has no planner; the pit object stays asked or in its state 2
  and serves the car when the player stops it at its stall (`sub_562FD0`).
- At the departure: nothing changes for the pit object (state 4); the player drives on.

### 19.6 Port (openrfactor, branch `fix/crew-wheel-ai-stop`, 26 November 2026)

- `ai.c` `pl_reset`: the car's point R (not its origin), in 3D, against the stall and the garage's spot; at the stall
  with the stop under way, the state 2 without the rest of the reset (no line lock drawn); with the service under way,
  `pl_serve_on`: the AI's stop takes the player's service's times (start, end with the crew's minimum stop, tyre lines
  and jacks' time, the minimum stop's holds, fuel's flow), puts its tyres and repair on the AI's car, counts its relay
  as `sub_427AC0`; at its end the way out (race) or the garage (outside a race) as after an AI's stop.
  `ai_player_serving`, `svc_kept`, `svc_lines` (the service's tyre lines for the jacks' law).
- `race.c`: `ai_switch` gives the service under way (`pit_service_view`), its repair put on the full model, its jacks
  off it; the pit object keeps its state 3 and its times (`g_pit_kept`), `pit_ai_object` posts the information and ends
  the service at its end (`service_done` without touching the full model); the car's approach flag (`g_pl_approach`:
  the entry line outside the formation, cleared by the exit line, the placements and the AI's stop); the approach: the
  AI goes to its stall and is served there. The departure (§19.4) is not ported: the AI goes on through the lane.
- Measures: `docs/PORTING.md`, "The player's car handed to the AI during its stop: the service goes on (the game's
  rule)".

### 19.7 The real game's check of 27 November 2026, in a race

The user's check (a race, the car handed to the AI around its stop): handed over **before** the stop (on its approach in
the lane), it makes the stop; **during** the service, the stop goes on and the car leaves once it is over; **just
after** it, still in the lane, it goes on with its way out of the pits and its race. The first two are §19.4's approach
and §19.3; the third settles §19.4's departure: the car is not set back on its stall (the flag's deduction does not
happen in the game, or its state 2 with the pit object's state 4 gives the way on at once without a visible stop), and
the port's choice of 26 November (the AI goes on through the lane) is the game's behaviour.

One case the check does not cover: handed over with its point R more than 1.75 m short of its stall's mark but within
`GarageDepth` of its garage's spot, the reset (§19.1) takes the garage's branch before the lane's (the state 11 in a
race: straight out of the garage, then the lane), and the car leaves without its stop. At Brianza_JR the player's stall
is about 6 m from its garage's spot (`GarageDepth` 4 m): handed over 3.0 m short of the mark (3.9 m from the spot) the
port's car drives on, as the reading says; 20 m short it stops and is served. [H for the order of the tests; the real
game's behaviour that close to the stall is not seen]
