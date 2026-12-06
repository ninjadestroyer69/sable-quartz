# Clean-room specification — Damage of the AI, stop and repair, season plan (rFactor 1)

Source: `rFactor.exe` 1.255, decompilation already extracted (`pits/all_dec.txt`), read for the behaviour only. The `sub_XXXXXX` and the offsets are landmarks. Written on 12 November 2026.
Related notes: `spec_stands.md` (§3.4 to §3.8, mechanical state 0 / 1 / 2), `spec_ia_pneus.md`, `spec_contact.md`.

## 1. Mechanical state of an AI car

Each AI physics object carries a **mechanical state** (`+0x3830`): 0 sound, 1 "must come in" (repairable), 2 out of use. It is written in three places only.

**Aerodynamic hit (`sub_59B4F0`, called by `sub_59B5B0` / `sub_59B5F0` / `sub_59B630` from the handling of an AI impact `sub_5A5250`).**
- The impact gives a magnitude a = min(1; `AeroDiv` × damage multiplier (%) × |J| × 0.01), only if |J| exceeds `AeroMin` (both from the vehicle's damage file). It is the same magnitude as the player's aerodynamic damage.
- The AI drag (drag coefficient of the car, base set at the preparation) increases by 0.225 × a, without exceeding the base + 0.45.
- Beyond the base + 0.15, the state goes from 0 to 1, and the AI downforce goes down halfway towards the "damaged" downforce (a fallback downforce set at the preparation). Beyond the base + 0.30, the downforce takes the damaged value.
- The performance tables are rebuilt.
- The place of the impact (front, middle, rear, z coordinate ±1 m) changes only the share that goes to the player's model; for the AI, the accumulated drag is the same.
- (22 November 2026, `sub_5A5250`, `sub_59B4F0` to `sub_59B630` read again) Every object takes this hit, the player's own too; the share of the player's model (`sub_572730`, `sub_572760`, `sub_5727B0`: the full model's body, wing and diffuser terms) is given only when the object's control type (+0x1FB0) is 0, the player's physics. A car under the AI's physics (type 1), the player's car handed to the AI included, never takes the model's damage.

**What the damage changes in the AI's physics** (`sub_593820`, 22 November 2026). Going forward, the longitudinal drag is the preparation's base without the body's ride height terms (+0x32E4) plus those terms at the heights of the pass: it never takes damage. Going backward (or stopped), the drag is +0x331C, the damaged one. The downforce is +0x3324, the damaged one. So a hit's drag changes only the tables (the drag k_tr of the walk's deceleration, the acceleration estimate, the hold throttle) and the drag going backward; the car's cornering changes only with the downforce, past the base + 0.15 or with a wing lost.

**The references** (`sub_5A1630`, at the end of the last of the aero preparation's three rounds, 0x5A3BA6 to 0x5A3BC2): the drag's base +0x332C = the prepared drag; the downforce's base +0x3330 = the prepared downforce; the damaged downforce +0x3334 = minus the lift of the body (with its radiator and brake duct settings, at the round's ride heights) and of the diffuser (at the same heights) only, without the two wings and the two fenders.

**Seen in the real game** (recording 024, Montreal, the player's BMW under the AI): the car rolled over at the last chicane on its laps 1 and 3 (the body tilted 174 and 135 degrees, then back on its wheels about 70 m further on) and lapped on at the same speed: 287.0 km/h at s 1,910 on lap 1, 287.1, 287.2, 287.4 on laps 2 to 4, the fuel's burn alone raising it after.

**Loss of a part (`sub_59B670`).**
- Wheel (parts 0 to 3): state 2, reason for retirement "Accident" (6) if none is set yet.
- Front or rear wing (parts 4, 5): state 0 → 1, the downforce takes the damaged value (+0x3324 = +0x3334), tables rebuilt.
- Debris (6 to 17): nothing on the state.
- (22 November 2026, `sub_5A5250` read again) the wings' detachment of an AI car uses the same thresholds as the player's car: the impulse × the Damage Multiplier (%) × 0.01, within the damage radius (the wing measured across the car's side profile y, z), above `FrontWingDetach` / `RearWingDetach`, a draw under its `Random`; it applies to an AI car in every phase but 1 and 3. A front hit of the pit wall at the way out of a garage therefore takes the front wing off (rF3: 1,900 N s at 50 %): what happened to every AI car out of its garage at Brianza_JR while the port's launch raised the engine (PORTING "AI: the launch holds the engine's speed (the game's rule)").

**Prolonged immobility** (addition of 15 November 2026, `spec_replacements.md` §3): `Vehicle Removal` (`sub_5A0DA0`) also sets the state to 2 when a car in a race stays still 30 s near the track after the green; in a race, it is then put in its garage. This is a fourth place that writes the state.

**Random failures** (`sub_59E800`, update at 1 Hz, option `Failure Rate`): engine, brakes (torque of an axle / 32), gearbox and suspension, which set the state to 1 or 2. Complete rule: `spec_annexes_physique.md` §2.12 and its addition of 15 November 2026 (timers stopped in the yellow queue, put off below half the rev limiter, off the brake or under 10 m/s, examined again every second). Ported.

## 2. Decision and service

- **At the line + 2 s** (`spec_stands.md` §3.4 f): without `PitWindow`, the car comes in if the state is 1, or if a wheel has a wear grip below its `AIPitThreshold`. With a window W: state 1 counts only if Δ < W − 5 (Δ laps since the last stop), and the window brings the car in at Δ ≥ W − 1 when the fuel does not last to the end.
- **Under yellow, pits open** (§3.5): state 1 brings the car in.
- **Request refused** in state 2 of the caution cycle (`sub_4277C0`), whatever the `ClosePits` rule.
- **Repair at the pit** (`sub_59B3C0`, repair message, option "bodywork" or "all" according to the `Damage` line of the car's pit menu):
  - state 1 goes back to 0;
  - the excess drag is **halved** (drag ← (drag + base) / 2): a stop repairs only half of the surplus;
  - the wings are put back, the downforce goes back to its base if the rear wing is in place (the damaged value while the car's rear wing is still off);
  - with the option "all", the torn-off wheels are put back;
  - tables rebuilt.
- **Duration**: `DamageTime[0]` (aero), raised to the replacement time of a wing if one is missing, with the suspension `DamageTime[2]` × the severity (1 if a wheel is missing), plus `DamageTime[1]` × a draw; concurrent share `DamageTime[3]` (`spec_stands.md` §3.8).
- **Tyres at the service**: each group of tyres offered by `[PITMENU]` (`AllTires`, `FrontRearTires`, `LeftRightTires`, `IndividualTires`) is set to "change": its wheels receive new tyres (wear 1, cold). `DamagedTiresOnly` = 1 keeps only the damaged wheels (W < 0.05, `sub_596070`); `Smart Pitcrew` changes a damaged or torn-off wheel even without a request.

## 3. Season plan (`PitWindow`, `PitStopStrategies`)

When a track is loaded, the game stores the content of the event's GDB in the `SeasonRaces` node under the event's name (`setup.cpp`, `sub_60DB70`); the strategy then reads `SeasonRaces → <event> → PitWindow` and `→ PitStopStrategies → <driver's name>` (`sub_476C70`, `sub_42B940`). These are therefore **keys of the track's GDB**, in the event's block:
- `PitWindow = P`: window W = P + a draw in {−1, 0, +1} per car, kept only with the fuel and wear multipliers at 1.
- `PitStopStrategies { <driver> = "N - lap,lap..." }`: the first character gives the number of stops (1, 2, 3, otherwise 4), the next two are skipped, then the list of the laps. Each lap is divided by the fuel multiplier; the first stop beyond L − 5 cuts the plan.
- Installed content: only Orchard Lake (oval and road, stock cars) has `PitStopStrategies`; no GDB has `PitWindow`.

## 4. Uncertainties

1. ~~The "damaged" AI downforce is a sum of lift terms of the preparation whose parts have not been identified; the port keeps the aerodynamic model of the player's damage for the physical effect.~~ Resolved on 22 November 2026 (§1, "The references"): the body's and the diffuser's lift; the port follows the game (`physics.c` `ai_aero_hit`), the player's model's damage no longer acting on a car under the AI's physics.
2. The default value of the `Damage` line of the AI's pit menu has not been found: the port takes the repair the car needs (bodywork 1, suspension or wheel 2), at most the options of `[PITMENU] Damage`, like the player's menu.
3. The event's name (`dword_752758`) comes from the loaded scene; a GDB with several event blocks has not been seen.
