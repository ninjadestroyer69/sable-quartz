# Clean-room specification — Annexes of the physics (phase 4): engine life and failures, launch control, boost and ram, slipstream, 4WD, rain and weather, jacks, damage, head, remaining aids, collision pass of the AIs (rFactor 1.255)

12 November 2026. Spec of phase 4 of the plan of `spec_physique_inventaire.md` (§6.2), plus what remains of the phase 1 parts "driving aids" and "collisions" of the manual (`docs/PORTING.md`). Everything that remains of the physics **outside the multibody**.

**Sources.**
- `rFactor.exe` 1.255: private copy `p1_aero/rf.i64`. Queries `p1_aero/q.py` (command `bin` added: search for a 32-bit word in the whole binary), outputs `p1_aero/s1.txt` to `s25.txt`. At the end of the work, IDA refused to start ("error code 4"): a single point remains not read again (§11, point 6).
- Decompilations already extracted by the inventory, read for the behaviour: `physinv/dec/engine_slow.txt` (`sub_572E80`), `prep.txt` (`sub_581220`, `sub_57F6F0`, `sub_56C1B0`), `step.txt` (`sub_581500`), `inputs.txt` (`sub_57BE30`, `sub_577170`), `drive.txt` (`sub_573720`, `sub_56C800`), `eval.txt` (`sub_575890`), `damage.txt` (`sub_5A5250`), `eng_read.txt` (`sub_5AAD90`), `hdv_read.txt` (`sub_5AA540`), `tire_slow.txt` (`sub_571920`).
- Player's files, read without modification: engines of the AE86 (`AE86_N2_Engine304.ini`), NSC (`NSC06_engine.ini`, `NSC06_restricted_engine.ini`), Hammer, FBMW07 (`BMWP86-7_engine.ini`, `BMW_F1.07.hdv`, `BMW_Gears.ini`, `2007_F1_Bridgestone_Tires.tbc`), Form06; `Rayzor/RC.hdv` and the HDVs of the mod `RALLYWORLD4.0` (4WD); RFMs (`NSCRS06.rfm`, `AE86CLUB.rfm`, `OWChallenge06.rfm`); GDBs of Brianza_JR and of Orchard Lake; `terrain.tdf`; `UserData/xfg/xfg.PLR`.
- Port: `game/physics.c`, `race.c`, `ai.c`, `settings.c`, read without modification.

**Conventions.**
- The `sub_XXXXXX`, addresses and offsets are landmarks. No code of the exe is reproduced.
- "Car" = the player's physics object (`dbl_B1AF30`). Wheel i = car + 0x448 + 0x600·i; wheels 0 FL, 1 FR, 2 RL, 3 RR.
- "Vehicle" = the object of the list of the cars (`dword_756A78[i]`), which also carries the state at 40 Hz and the AI state.
- Frame: x to the left, y up, z to the rear (nose towards −z).
- dt = 1/360 s. The game's temperatures in kelvins (T + 273.16).
- Draws: `flt_B23C54` is a table of 256 uniform values in [0; 1[ ("u"), `flt_B24054` a table of 256 centred values, probably normal ("n"), read with a common rotating index (`dword_B23C50`). `sub_5BD340` gives a draw ≈ N(0; 1): (number of bits at 1 of a random 32-bit integer − 16 + ½ n)/√8. The port keeps its own sequences; only the laws count.

**Specs cited, not copied**: `spec_physique_inventaire.md` (§4.13.16, §4.14.9, §4.15.4–4.15.8, §4.16.4, §4.19–4.22), `spec_freins_moteur.md` (§2.3, §2.5, §2.9, §2.10, §3, appendix A), `spec_aero_joueur.md` (§1.6, §8, §9, §10), `spec_transmission_joueur.md` (§5.3, §5.4), `spec_pneu_joueur.md` (§3, §4), `spec_collisions_joueur.md` (§2–§10, §19.12), `spec_contact.md` (§1, §6–§11), `spec_aides.md` (§7.4, §9.4, uncertainties), `spec_degats_ia.md`, `spec_ai_physics.md`, `spec_reglages.md` (C §3, the head).

---

## 0. What to remember

1. **Default weather: the air and the track follow the time of day, not the GDB.** With the PLR option `Weather` = 0 ("Sunny", value of the PLR `xfg`), the game does not open the `Weather` block of the GDB. The air follows a daily cycle (20.5 ± 6.5 °C), the track follows the air plus the sun and the number of cars, with a time constant of 500 s. At Brianza_JR, start at 14:00: air **26.9 °C**, track **25.8 °C** at the start then **33.8 °C** (12 cars). The port takes 20 °C and 21.5 °C. It is the gap that changes the game the most in the dry: tyres, brakes, oil and water.
2. **`Failure Rate` 2 (default) in a race: engine life ÷ s and brake wear × s.** s comes from the length of the race: **5.0** for 5 laps at Brianza_JR (limit of 120 min), 2.95 for 10 laps. The engine's life is finite and consumed in 2^(revs) and 2^(oil). NSC at 9,000 rpm and 117 °C of oil: 75 min of mean life, **15 min** with s = 5. AE86 at 143.7 °C of oil: 59 min, **12 min**. Hammer: practically infinite life. The port has neither life nor factor s.
3. **Engine failure: not instantaneous.** A too strong hit or a torn-off driven wheel sets the life to the smallest positive value; the next step draws at random a **partial failure** (engine that coughs for 1 to 330 s, about one time in five) or an outright failure. An outright failure cancels the full-throttle part of the torque table: the engine only brakes any more.
4. **Three paths are dead in 1.255**: the random end-of-race failures (the flag car+0x2D is never set), the second holding of brake + clutch at the start (`dword_756800` is never written), and the rebuilding of the profile of Brake Help by `sub_470760` while driving (it takes place only in the session simulation, from the monitor). Nothing to port.
5. **Slipstream.** NSC at 180 km/h, 10 m behind another NSC: wake of **6.35 m/s**. Drag of the wings and of the body × 0.762 (−24 %), downforce of the body and of the diffuser × 1.27. The AI takes the mean of the two samples for its drag and its downforce. None of this exists in the port.
6. **4WD read again in the disassembly (0x573CDC–0x574187)**: factors −0.25, −4, 0.5, 0.125 and 0.25 confirmed, law of `spec_transmission_joueur` §5.4 right. More than 200 cars of the RallyWorld mod and the Rayzor RC are 4WD; the port gives them a quarter of the torque per wheel, without a differential.
7. **Launch control** (FBMW07, Form06): armed in neutral below 2 m/s by the command "Launch Control", revs held in `LaunchRPMLogic`, then clutch set so that the transmitted torque is `LaunchEfficiency` × the grip of the driven wheels. FBMW07: clutch at 0.766 (24 % of capacity).
8. **Collision pass of the AIs at 40 Hz**: same geometry as the player, impulse applied **directly** to the AI, track tested only if the AI has moved by 3 cm **and** a feeler comes within 10 cm of the collision widths of the AIW (or 3 wheels on a slippery surface). AI against AI at 20 Hz by default (`AI to AI Collision Rate`).

---

## 1. Place in the step and rate

| Law | Landmark | Rate | Section |
|---|---|---|---|
| Initial life, factor s, brake wear × s | `sub_57F6F0` | preparation | §2.2 |
| Wear of the life, failure draws, visual effects | end of `sub_572E80` | after each step, fixed dt | §2.4–§2.7 |
| Misfires of a partial failure | end of `sub_577170` | once per step, before the final factor | §2.6 |
| End-of-race failures | end of `sub_581500` | each step (inactive) | §2.11 |
| Failure timers of the AI | `sub_59E800` | slow update of the AI, 1 Hz | §2.12 |
| Launch control | `sub_57BE30` | once per step | §3 |
| Boost, ram | `sub_56C1B0` (preparation), `sub_56C800` (torque), `sub_572E80` | preparation, each stage, after the step | §3.5 |
| Wake of a leader and samples | `sub_45FA80` | **8 Hz** (step multiple of 45) | §4 |
| 4WD | `sub_573720` | each stage | §5 |
| Weather (rain, wetnesses, temperatures) | `sub_5C3C80` → `sub_5C3730` | **1 Hz** of session time | §6 |
| Wetness of each wheel | start of `sub_575890` | each evaluation | §6.5 |
| Jacks | `sub_596180` → `sub_56B0D0` (anchors), end of `sub_575890` (springs) | command of the service, each evaluation | §7.1 |
| Damage, buckle, torn-off wheel | `sub_5A5250`, `sub_5728A0`, `sub_57B3F0` | pass at 40 Hz, per record | §7 |
| Collision pass | `sub_5A7BD0`, filter `sub_594070` | 40 Hz (every 9 steps) | §9 |

---

## 2. Engine life, `Failure Rate`, failures

### 2.1 Reading and defaults (engine reader `sub_5AAD90`, constructor `sub_5AA540`)

| Key | Conversion at the reading | Default of the constructor |
|---|---|---|
| `LifetimeEngineRPM=(R₀, R₁)` | rpm → rad/s, both | (1,750; 50) **rad/s**, that is (16,711; 477) rpm |
| `LifetimeOilTemp=(H₀, H₁)` | H₀ + 273.16; H₁ as it is | (393.16 K; 4 K), that is (120 °C; 4) |
| `LifetimeAvg` | s | 10,000 |
| `LifetimeVar` | s | 3,600 |

All the installed engines write the four keys. PLR option: `<SESSION> Failure Rate` (`dword_752F88`, copy of the session): 0 none, 1 normal, 2 "timescaled", 3 ("season", disabled in the interface). Default 2.

### 2.2 Preparation (`sub_57F6F0`)

1. Initial life L = `LifetimeAvg` + `LifetimeVar`·n (n ≈ N(0; 1), `sub_5BD340`). If L ≤ 0: L = `LifetimeAvg`.
2. `Failure Rate` = 0: L = +∞ (largest double) and wear rate of the four discs = 0.
3. `Failure Rate` = 2 or 3:
   - in a race only (session type 7), L ← L / s;
   - in all the sessions, wear rate of each disc (wheel + 0x5F0) × s.
   - Outside a race, s is 1 (§2.3), so only the race case counts.
4. `Failure Rate` = 1: nothing.
5. Set back to 0: severity s_p (car + 0x29BC) and the three effect intensities P₁, P₂, P₃ (+0x29F4, +0x29FC, +0x2A04). Stored: R₀, 1/R₁, H₀, 1/H₁ and the warning light's threshold H₀ + 3·H₁ (+0x29EC).

### 2.3 The factor s (`flt_9D4B34`, written by `Steward::Restart`, `sub_489470`)

- At the start of each restart of a session: s = 1, and the weather scale (`flt_9D4B38`) = 1.
- In a race (case 7), with N the laps of the race (0 = no limit), M its minutes (0 = no limit), L_ref the key `RaceLaps` and T_ref the key `RaceTime` of the GDB (default 120):
  - by the laps, if N > 0 and L_ref known: s_t = (L_ref·120/T_ref + 1)/(N + 1);
  - by the time, if M > 0: s_m = 7,350/(60·M + 150);
  - s = mean of the defined terms, or the only one defined. None: s stays 1.
- The idea: the reference race lasts two hours. A shorter race wears the engine and the brakes all the faster.
- The weather scale is `RaceTimeScale` of the PLR if it is not −1, otherwise s (§6.4).

### 2.4 Wear of the life, after each step (`sub_572E80`, after the heat)

If L > 0:
- L ← L − dt·(1 + b·`BoostEffects[2]`)·(1 + v_r·`RamEffects[3]`)·[½(2^((|ω_m| − R₀)/R₁) + 2^((T_oil − H₀)/H₁)) + s_p].
- T_oil is the new temperature of the step, ω_m the revs, b the boost notch and v_r the intake speed (§3.5).
- The two exponents are **half-lives**: each R₁ of revs or H₁ of oil beyond the base doubles the wear. Below the bases, the wear falls towards 0.
- If L stays > 0, nothing else. Otherwise, L = 0 and §2.5 applies, in the same step.

### 2.5 When the life reaches 0

Notation: L_bef = the life at the start of this step; f_r and f_h the two terms 2^(…) of the step; "empty effects" = P₁ = P₂ = P₃ = 0.

1. Reason for retirement of the vehicle (vehicle + 0x3D28) = **1** (engine), if none is set.
2. **Possibility of a partial failure** π:
   - π = true in general;
   - if L_bef is exactly the smallest positive double (failure on a hit, §2.8), n is drawn; π = (n > 0.3). This is true about one time in three.
3. u is drawn.
4. **Empty effects and u < 0.5 and π: partial failure.**
   - u′ = u − 0.04 if f_r ≤ f_h (the oil dominates), u + 0.04 otherwise.
   - Depending on u′:

     | u′ | Effect set | New life L (s) |
     |---|---|---|
     | < 0 | P₁ = 0.4·n − 0.1 | 1 |
     | [0; 0.3[ | P₁ = 0.4·n − 0.1 | 1 + 1,100·u′ |
     | [0.3; 0.4[ | P₂ = 0.4·n − 0.1 | 1 + 550·(u′ − 0.3) |
     | [0.4; 0.5] | P₃ = 0.4·n − 0.1 | 1 + 250·(u′ − 0.4) |
     | > 0.5 | P₃ = 0.4·n − 0.1 | 26 |

   - Severity s_p = 0.1·n + 0.15 (one more n).
   - The engine goes on. End of the handling of this step.
5. **Otherwise, outright failure.**
   - If the effects were empty, u ≥ 0.5 and π: u″ is drawn; u″ < 0.4 → P₁ = 1; [0.4; 0.65[ → P₂ = 1; [0.65; 0.9[ → P₃ = 1; beyond, nothing.
   - Then the effects are converted into intensities, with new u:
     - P₁ ≠ 0: P₁ = 1 − 0.3u; then if u < 0.2, P₂ = u + 0.1;
     - otherwise P₂ ≠ 0: P₂ = 1 − 0.3u; then u < 0.2 → P₁ = u + 0.1, or u < 0.8 → P₃ = 1 − 0.3u′;
     - otherwise P₃ ≠ 0: P₃ = 1 − 0.3u, P₂ = 1 − 0.3u′.
   - s_p = 0.
   - **The full-throttle part of each entry of the torque table** (second double of each entry of 16 bytes, car + 0x283C) **becomes 0**. The closed-throttle part remains: the engine only brakes any more, whatever γ.

### 2.6 Partial failure: the misfires (end of `sub_577170`, before the final factor)

If s_p > 0:
- phase φ = 11.5·t·ω_m/ω_lim, with t the session time (`dbl_9D5C80`) and ω_lim the value of the limiter;
- m = linear interpolation of the uniform table between the entries ⌊φ⌋ and ⌊φ⌋ + 1 (modulo 256);
- γ ← γ·(1 − s_p·m²).

The engine hiccups at 11.5 Hz × ω_m/ω_lim, from 0 to about 25 % of cut. The severity is also added to the wear (§2.4): the remaining life of the partial failure runs out a little faster.

### 2.7 After the failure

- **Starter**: the condition C (`sub_56BD50`) requires L > 0. The engine no longer restarts.
- **Consumption and heat**: the game does not cut γ. The consumption q = `FuelConsumption`·γ·|ω_m|… goes on as long as the engine turns (wheels in gear) and heats the oil. The engine, without engine torque, stops quickly at idle.
- **Visual effects** (smoke, without physical effect): P₁, P₂, P₃ are copied to the vehicle (+0x3814 to +0x381C) by `sub_593310` when L ≤ 0, and a page of the HUD reads them (`sub_4B7170`, case 11).
- **Dying out of the effects**: as long as L ≤ 0 and the body goes at less than 5 m/s, L decreases by dt. When L goes below −26.4: P₁ and P₂ are divided by two, P₃ = 0. Below −36.4: the three are 0.
- (Below −36.4, a positive severity would grow by 0.002 per second up to 0.6. It is always 0 after an outright failure: without effect.)

### 2.8 Failure on a hit and torn-off driven wheel (`sub_59F9D0`)

Called by `sub_5A5250` when J_d > `Engine` (§7.4), or when a driven wheel is torn off (rear in rear-wheel drive, front in front-wheel drive, all in 4WD).
- Nothing if `Failure Rate` = 0. **The values 1, 2 and 3 break.**
- Player: if L > smallest positive double, L ← smallest positive double. The next step goes to §2.5 with π drawn (point 2).
- AI: its engine timer (§2.12) ← smallest positive float, if it is positive.

Probabilities after a hit that breaks: π true about one time in three, then u < 0.5 one time in two: **partial failure about 19 %** of the time, outright failure otherwise (with visual effects if π).

### 2.9 Brakes

- Wear × s in a race with `Failure Rate` 2 or 3 (§2.2); 0 with `Failure Rate` 0. The law is that of `spec_freins_moteur` §3.5.
- At the failure of a disc (e ≤ e_r), reason for retirement **5** if none is set (player).

### 2.10 Overheating warning light (for the record)

`sub_4B8CC0` lights a warning light of the HUD when T_oil > H₀ + 3·H₁, if `Failure Rate` ≠ 0. Thresholds: AE86 139.0 °C, NSC 117.5 °C, Hammer 115.5 °C, FBMW07 134.7 °C.

### 2.11 Random end-of-race failures (end of `sub_581500`): inactive

- Law read: at each step, an n < −0.915 then a second draw < −2.65; in the last 4 minutes (u > remaining/240 s) or the last 3 laps (u > remaining laps/3); beyond 25 m/s, without Steering Help or Brake Help, frame of less than 55 ms (`dbl_9D5C78`, frame duration), race of more than 6 km and of more than 299 s, less than 50 s spent in accelerated time (`dbl_9D5C54` > 1.5: car + 0x28 accumulates this time), only one per race (car + 0x2C). Case `rand() % 4`: engine life to a tiny positive value; FR disc to e_r × 1.0000001 with wear ≥ 1; wear of the RR tyre to a tiny positive value with rate ≥ 1 (puncture at the next step); `ForwardGears` − 1 (at least 3).
- **But the first condition requires the byte car + 0x2D ≠ 0.** It is set to 0 at the loading (`sub_581220`) and **no instruction of the binary writes it elsewhere** (search of all the "+2Dh" accesses as a write in 0x400000–0x670000: only objects of other types). The law therefore never acts.
- **Port: port nothing.** If it is kept for the record, behind an always false flag.

### 2.12 Failures of the AI (`sub_59F140` at the preparation, `sub_59E800` at 1 Hz)

**Preparation.** Only if `Failure Rate` is 1 or 2 (3: no AI failure). Four timers, k = 1; 1.5; 1.65; 1.8 for i = engine, brakes, gearbox, suspension:
- T_i = k·`LifetimeAvg` + n·k·`LifetimeVar`; in a race with `Failure Rate` 2, T_i ← T_i/s. Otherwise (no failure) T_i = +∞.

**At each slow update** (dt of the update), only if the session phase is ≥ 5 (green) and the vehicle is not in state 10:
- the engine timer loses in addition dt·(b·`BoostEffects[2]` + v_r·`RamEffects[3]`); reaching 0 through this term, it becomes 10⁻⁷;
- each positive timer loses dt; when one goes below 0:
  - **engine**: reason 1. If half of the AI field +0x3167·4 exceeds the field +0x3166·4 (probably insufficient throttle), the failure is put off (timer 0, or the smallest float if it came from a hit). Otherwise, the same scheme as the player: without an effect in progress and u < 0.5, partial failure (full-throttle part of the AI table × 0.9, effect P₁, P₂ or P₃ according to u < 0.3 / < 0.4 / otherwise, new timer u·1,000, (u − 0.3)·450 or (u − 0.4)·50 s, at most 60 s with `Failure Rate` 3); otherwise failure: effects converted as in §2.5, full-throttle part of the AI table = 0, **mechanical state 2** (out of use, `spec_degats_ia` §1); Corrected on 22 November 2026: the cap of 60 s with `Failure Rate` 3 does not contradict the preparation above: with 3 the four timers are endless, but a hit past `Engine` breaks the engine with `Failure Rate` 1, 2 or 3 (§2.8) by putting the engine timer to the smallest positive value, so the engine's failure, partial ones included, can come with 3 too (`physics.c` `phys_ai_failures`, `engine_hit`);
  - **brakes**: reason 5; below 10 m/s or if a field (+0x2639·4) is zero, put off; otherwise, the brake torque of an axle is divided by 32 (AI field +0x3226·4 if n ≤ 0.6, otherwise +0x3231·4; which axle is which is not identified); state 2;
  - **gearbox**: reason 2; put off like the engine; a byte of stuck gearbox is set; state 1 if the state was 0;
  - **suspension**: reason 4; below 10 m/s, put off; otherwise a wheel at random (`rand() % 4`) gets +0.05 in an AI wheel field (+0x2665·4, probably a ride height gap); state 2.

**Addition of 15 November 2026** (read again on the copy `p1_susp`, `sub_59E800`, `sub_59CC90`, `sub_597890`, `sub_5A1630` at the preparation; high certainty unless stated):
- **Status 10.** The entry condition is indeed double: phase ≥ 5 **and** status of the car ≠ 10. A car in the yellow queue wears none of its four timers, nor the engine's boost and ram term. They resume at the restart.
- **What "put off" means.** A timer that goes below 0 is examined; if the state of the car puts off the failure, the timer is set back to **0** (to the smallest positive float for an engine broken by a hit). At the next update, 0 − dt goes below 0 again: the failure is examined again **every second** until it happens. A failure that has happened leaves its timer negative: it no longer comes back. A timer drawn negative at the preparation (very negative n) never breaks.
- **The reason for retirement** (vehicle +0x3D28) is set as soon as the time is up, before the test of the putting off, if none is set yet.
- **The two fields of the putting off of the engine and of the gearbox**: +0x3166·4 is the **revs of the AI's engine** (written by `sub_59CC90` with the command of each call, bounded to the torque table, raised at idle by `sub_597890`, read by the torque table `sub_597450`); +0x3167·4 is the **limiter of the setting** (base + notch × setting, set at the preparation next to the limiter ± half range and the idle). The engine and the gearbox therefore give out only above **half of the limiter**; a car at idle or very slow keeps its failure in reserve.
- **The field of the putting off of the brakes**: +0x2639·4 is the AI's **brake pedal** (written by `sub_59CC90` with the command of each call; `sub_597890` sets it to 1 at rest). The brakes give out only **when braking**, above 10 m/s.
- **Scaling of a short race** (reminder of §2.3, with the installed figures): at Jacksonville500 (`RaceLaps` 500, `RaceTime` 240), a race of 4 laps without a time limit gives s = (500·120/240 + 1)/5 = 50.2. An NSC engine (`LifetimeAvg` 22,015 s, `LifetimeVar` 6,980 s) then has a timer of 438 s on average (standard deviation 139 s), the gearbox 723 s, the brakes 658 s, the suspension 789 s. At Orchard_Lake_Oval (`RaceLaps` 400), 4 laps give s = 40.2. The many retirements of the very short test races on these ovals are the game's rule: `Failure Rate` 2 brings the wear of a two-hour race into the race played.

### 2.13 The port today

- `physics.c`: no engine life. `engine_dead` comes only from the hits (`impact_damage`), with `failures` = (`Failure Rate` = 1 or 2): the value 3 does not break there. A dead engine sets the final factor φ to 0 (γ = 0): the torque is the same as in the game, the consumption and the heat are not.
- `g_brake_wear_k` is 0 or 1: the factor s is missing ("taken at 1", PORTING).
- Reason 5 not ported. AI: neither timers nor failures (PORTING, "Dedicated AI physics").

### 2.14 Changes

1. Read `LifetimeEngineRPM`, `LifetimeOilTemp`, `LifetimeAvg`, `LifetimeVar` with the conversions and defaults of §2.1 (engine reader, with the operators).
2. Compute s in `race.c` (laps and minutes of `race_length`, `RaceLaps` and `RaceTime` of the GDB) and give it to the physics (new entry, for example `phys_set_failure_scale`).
3. Preparation: initial life (separate sequence of draws, like the delay of the starter), `Failure Rate` 0 → +∞ and brake wear 0; 2 or 3 → L/s in a race, wear × s.
4. `after_pass`: wear of the life after `engine_heat_after` (§2.4), then §2.5 in the same step.
5. Replace `engine_dead` by the life: condition C of the starter on L > 0; failure = full-throttle part of the table at 0 (`eng_d` of the `VehDef` is shared: keep a copy per car, or a flag "zero full throttle" read by `engine_parts`); φ is no longer forced to 0.
6. Misfires (§2.6) in `throttle_chain`, before the final factor.
7. `impact_damage`: failure through the life (L ← smallest positive) instead of `engine_dead = 1`, and `failures` = (`Failure Rate` ≠ 0). The same for a torn-off driven wheel.
8. Reason for retirement 1 (engine) and 5 (brake) towards `race.c` (`phys_take_message` or a new accessor). The port retires today on a dead engine (port choice, `spec_tick`): keep this choice, but on L ≤ 0 after an outright failure.
9. AI: timers of §2.12 in `integrate_ai` (slow update at 1 Hz), with the mechanical state already ported.
10. Visual effects P₁ to P₃: optional (no smoke rendering in the port).

**Non-regression**: `sim.exe wall` (Hammer, `Failure Rate` 2 outside a race, s = 1) must not move: the Hammer's life is practically infinite and the hit does not break. `aicap` does not move.

### 2.15 Check values (rate = life consumed per second)

| Engine | State | f_r | f_h | Rate | Mean life | ÷ 5 |
|---|---|---|---|---|---|---|
| AE86 `Engine304` (9,250; 80) (115; 8), 21,600 ± 3,600 s | 9,000 rpm, oil 143.7 °C | 0.1146 | 12.02 | 6.068 | 3,560 s (59 min) | 712 s |
| | 8,500, 120 °C | 0.0015 | 1.542 | 0.772 | 27,984 s | 5,597 s |
| NSC `NSC06_engine` (8,800; 200) (110; 2.51), 22,015 ± 6,980 s | 9,000, 117.4 °C | 2.000 | 7.718 | 4.859 | 4,531 s (75.5 min) | 906 s |
| | 9,400, 115 °C | 8.000 | 3.978 | 5.989 | 3,676 s | 735 s |
| | 8,500, 110 °C | 0.354 | 1.000 | 0.677 | 32,529 s | 6,506 s |
| NSC restricted (6,900; 250) (107.9; 2.51) | 7,000, 110 °C | 1.320 | 1.786 | 1.553 | 14,178 s | 2,836 s |
| Hammer (11,770; 180) (108; 2.5), 15,000 ± 5,500 s | 5,500, 76.7 °C | 3·10⁻¹¹ | 1.7·10⁻⁴ | 8.5·10⁻⁵ | 1.8·10⁸ s | — |
| FBMW07 (17,725; 340) (126; 2.9), 8,105 ± 2,940 s | 18,000, 120 °C | 1.752 | 0.238 | 0.995 | 8,145 s | 1,629 s |
| | 19,000, 126 °C | 13.45 | 1.000 | 7.227 | 1,121 s | 224 s |

Factor s at Brianza_JR (`RaceLaps` 53, no `RaceTime` → 120): 5 laps and 120 min → **5.000** (9.0 and 1.0); 10 laps → 2.955; 53 laps → 1.000; 5 laps without a time limit → 9.0; 30 min without a lap limit → 3.769.

FBMW07, boost b: the life wears × (1 + 0.052·b), × 1.468 at notch 9. Ram at 300 km/h: × 1.0029.

---

## 3. Launch control, boost and ram effect

### 3.1 Reading and defaults

| Key (engine file) | Conversion | Default | Files |
|---|---|---|---|
| `LaunchEfficiency` | — | **0** (no launch control) | FBMW07 0.993; Form06 0.992; the others 0 or absent |
| `LaunchRPMLogic=(L₀, L₁)` | rpm → rad/s | (300; 400) **rad/s** | FBMW07, Form06 (7,800; 11,000) rpm; also read by the AI |
| `LaunchVariables` | integer | **7** | FBMW07, Form06: 3 |
| `EngineBoostRange` / `Setting` | setting | without a range: notch 0 | FBMW07, Form06 (0; 1; 10), notch 1 |
| `BoostEffects=(Δ revs, fuel, wear)` | 1st value rpm → rad/s | 0 | FBMW07, Form06 (15; 0.005; 0.052) |
| `BoostTorque` | — | 0 | −0.0043 |
| `BoostPower` | × 30/π (per rpm → per rad/s) | 0 | 0.00015 |
| `RamEffects=(torque, power, fuel, wear)` | 2nd value × 30/π | 0 | FBMW07 (2·10⁻⁵; 2·10⁻⁵; 2.5·10⁻⁵; 3.5·10⁻⁵), Panoz, Form06… |
| `RamCenter`, `RamDraftMult` | — | (0; 0.25; 1.5), 1.0 | the files write **`RamDraftEffect`**, which the exe does not read: 1.0 everywhere |

Car: `LaunchEfficiency` +0x2944, `LaunchVariables` +0x2940, L₀ and L₁ +0x294C and +0x2954; state of the control +0x293C; brake holding mode +0x284 (`spec_freins_moteur` §3.3).

### 3.2 State machine (`sub_57BE30`, just after the engine braking map)

The command "Launch Control" (list of the commands, `sub_4A6EF0`) is a held button.

- **State 0, rest.** If the button is held:
  - `LaunchEfficiency` = 0: message "Launch control is not available on this vehicle";
  - otherwise, if the gear **in mesh** is neutral, if the holding mode is not 2 and if the body goes at less than 2 m/s: state 1, brake holding in mode 1, arming sound.
- **State 1, armed** (button held). The player's sequential gear requests are cancelled at each step: the car stays in neutral. On the release of the button: state 2, start sound.
- **State 2, launched.** As soon as the throttle pedal (after ramps) goes below 0.8: state 0.

### 3.3 Effects during the states 1 and 2

1. **Aids forced for this step** (without touching the car's bytes): traction control = `LaunchVariables` & 3. If neutral is engaged, or if `LaunchVariables` & 4: automatic gearbox 0 → 1 (upshifts) or 2 → 3, and Auto Lift forced.
2. **Brake**: in holding mode 1, B = 1 as long as neutral is engaged **or** the state is 1. At the first step in gear in state 2, the mode goes back to 0 and the brake is released.
3. **Automatic gearbox**: no upshift as long as the state is 1. In state 2, in neutral, the automatic upshift is forced (point 1): the gearbox goes at once N → 1 (throttle ≥ 0.2 and revs > idle₁, `spec_transmission_joueur` §4.3). This is how 1st is engaged at the start.
4. **Clutch and throttle** (step 14 of `spec_aides` §12, instead of the automatic clutch):
   - **state 1**: c = 1 (disengaged); throttle window: if ω_m ≥ L₁, γ = 0; if L₀ < ω_m < L₁, γ ← min(γ; (L₁ − ω_m)/(L₁ − L₀));
   - **state 2**: c = 0, except in 1st with the input shaft slower than the engine (ω_s < ω_m):
     - S = Σ (r_i − d_i)·Fmax_i over the driven wheels (r_i base radius wheel + 0x244, d_i deflection wheel + 0x3AC, Fmax_i wheel + 0x154; rear, front or all four according to `WheelDrive`);
     - c = bound(1 − S·`LaunchEfficiency`/(ρ₁·`ClutchTorque`); 0; 1), ρ₁ the overall ratio of 1st;
     - same throttle window as state 1;
     - if ω_m < idle₀, c = 1.
   - The clutch capacity (1 − c)·`ClutchTorque` multiplied by ρ₁ is therefore `LaunchEfficiency` × the maximum grip torque of the driven wheels.

### 3.4 Boost (`sub_56C1B0`, `sub_56C800`, `sub_577170`, `sub_572E80`)

- b = notch of the setting `EngineBoost` (integer), 0 without a range by the rule of the settings. The preparation also provides for an index −1 ("no setting"): b then stays −1 and k_T, k_P are not prepared. This case is not met with the installed files (§11).
- Preparation: k_T = 1 + b·`BoostTorque`; k_P = 8·b·`BoostPower` (already converted).
- Torque (if T₀ + D > 0): D′ = (T₀ + D)·k_T·(1 + v_r·`RamEffects[0]`) − T₀; D″ = D′ + (ω/8)·(k_P + v_r·`RamEffects[1]`). That is ω·b·`BoostPower` + (ω/8)·v_r·`RamEffects[1]`, converted values.
- Limiter: ω_lim + b·`BoostEffects[0]`. Fuel × (1 + b·`BoostEffects[1]`). Life × (1 + b·`BoostEffects[2]`).
- The commands "Increment / Decrement / Temporary Boost" and the message "Engine Boost:" (`sub_56C1F0`) change b in the car. Not followed: the port can keep b at the garage's notch.

### 3.5 Ram

v_r = intake speed of the aero (`spec_aero_joueur` §8). Torque × (1 + v_r·`RamEffects[0]`), + (ω/8)·v_r·`RamEffects[1]`·30/π, fuel × (1 + v_r·`RamEffects[2]`), life × (1 + v_r·`RamEffects[3]`).

### 3.6 The port today

- `c->launch_lo/hi` serve only the AI. No launch control, no command "Launch Control".
- `boost_step` = 0 always; `BoostEffects`, `BoostTorque`, `BoostPower`, `RamEffects` read **without conversion**; v_r is already computed by the aero and applied in `engine_parts`.
- **Gap active today**: the ram term `w·0,125·ram_speed·ram_effects[1]` does not have the factor 30/π. It is 9.55 times too weak (FBMW07 at 300 km/h and 18,000 rpm: 0.39 N·m instead of 3.75).

### 3.7 Changes

1. Reading: conversions of §3.1 (`BoostEffects[0]` in rad/s or keep the rpm consistently; `BoostPower` and `RamEffects[1]` × 30/π); defaults `LaunchRPMLogic` (300; 400) rad/s and `LaunchVariables` 7 for the player.
2. `boost_step` = notch of the setting `EngineBoost` (0 without a range); k_T and k_P in `phys_apply_settings`.
3. Launch control: state machine, forced aids, holding, throttle window and computed clutch (§3.2, §3.3), in `trans_controls`. A command "Launch Control" is needed in `controls.c` (no default key on the Vita: to be decided with the user, like the starter).
4. Wear of the life by the boost and the ram: with §2.

### 3.8 Check values

- FBMW07: ρ₁ = 2.875 × 5.545 = **15.943** (`Gear1Setting` 3, `FinalDriveSetting` 2), `ClutchTorque` 700, rear wheels at rest, (r − d) taken at 0.321 m, compound "Medium Hard" at the rear (`DryLatLong` long. 2.4176, `LoadSensLong` (−3.86·10⁻⁶; 0.427; 23,800)), dry ground, Φ = 1:

  | Fuel | Fz per wheel | μ_L | Fmax | S | c | Capacity | Torque at the wheels |
  |---|---|---|---|---|---|---|---|
  | 30 L | 1,717 N | 2.3832 | 4,093 N | 2,628 N·m | **0.7662** | 163.7 N·m | 2,609 N·m |
  | 60 L | 1,778 N | 2.3814 | 4,235 N | 2,719 N·m | 0.7581 | 169.3 N·m | 2,700 N·m |

- Throttle window FBMW07: 7,800 rpm and below → 1; 9,400 → 0.500; 10,500 → 0.156; 11,000 → 0.
- Boost FBMW07: `BoostPower` converted 1.4324·10⁻³ N·m/(rad/s). Notch 1: torque × 0.9957, +2.70 N·m at 18,000 rpm, limiter +15 rpm, fuel × 1.005, life × 1.052. Notch 9: × 0.9613, +24.3 N·m, +135 rpm, × 1.045, × 1.468.
- Ram FBMW07 at 300 km/h: torque × 1.00167 and +3.75 N·m at 18,000 rpm; fuel × 1.0021; life × 1.0029.

---

## 4. Slipstream (wake)

`spec_aero_joueur` §10 describes the table, the samples and the use by the player; it is confirmed. What follows completes it.

### 4.1 Who makes a wake, who receives it (`sub_45FA80`)

- 8 Hz, after the general pass of the step that is a multiple of 45 (aero §10.1).
- **Leaders**: all the vehicles of the list. A vehicle whose byte +0x5F08 is zero is sent to 10¹⁸ m: no wake. This byte is set to 1 at the creation (`sub_481720`) and changed by `sub_47FB90` (which also sets the vehicle's display state, `sub_58D060`): it is probably "present on the track" (uncertainty 2 of the aero, partly resolved).
- A stopped leader (zero horizontal speed) has a zero reach: no sample sees it, no wake.
- **Followers**: all the vehicles; each one **skips its own wake**.
- One table per set of parameters, built on entering the session (`sub_462E50`, called by `sub_480B90` and `sub_5A71A0`); pointer in the vehicle (+0x3CE8).

### 4.2 Parameters (reminder of the aero §10.3, with the files)

Key of the HDV `[BODYAERO]`, otherwise block `Drafting{}` of the RFM, otherwise coded default.

| Car | b | e_L | e_F | w | σ_s | e_SL | e_SF | Source |
|---|---|---|---|---|---|---|---|---|
| NSC | 0.180 | 1.95 | 1.8 | 1.8 | 0.35 | 2 | 5 | `NSCRS06.rfm` |
| AE86 | 0.185 | 2 | 2 | 1.9 | 0.35 | 2 | 5 | `AE86CLUB.rfm` |
| FBMW07 | 0.140 | 80 | 1.75 | 2.10 | 0.35 | 2.0 | 3.5 | HDV |
| with nothing | 0.195 | 2 | 2 | 1.9 | 0.35 | 2 | 5 | defaults of the exe |

Multipliers of the aero (`FW/RW/Body/Diffuser/FenderDraftLiftMult`, `DraftBalanceMult`): default 1. AE86: `DraftBalanceMult` 0.9. FBMW07: front 4.95, rear 1.25, body 2.0, diffuser 1.40, balance 0.75. NSC: none (1).

### 4.3 Player

Aero §1.6 and §10.5, as they are: A and B turned into local axes at each evaluation, W(z) = A′ + (B′ − A′)·½·[1 + k(z − z₀)]. Wings, fenders and intake: s = v_z − m·min(W_z; 0). Body and diffuser: s = v_z + m·min(W_z; 0).

### 4.4 AI (`sub_593820`, called by the AI physics `sub_5A1290`)

The AI takes the **mean** W̄ of the two samples (vehicle + 0x3308 to +0x3310), in local axes: u = Rᵀv − W̄.
- **Intake**: v_r = m_R·W̄_z − v_z (without the min(…; 0) of the player), m_R = `RamDraftMult`.
- **Lateral and vertical drag**: −sign(v)·k·u² on x and y, with the AI drag coefficients of each axis.
- **Going forwards** (v_z < 0): forward drag = (C_D0 + C_DH·½(h_F + h_R) + C_DD·|h_F − h_R|)·u_z² and downforce = C_L·u_z², with their arms for the pitch torque (AI model of `spec_ai_physics`). **u_z replaces the speed**: behind a car, the AI loses drag **and** downforce.
- **In reverse**: drag k_rev·u_z², no downforce.
- The AI's driving terms (`sub_593C60`, `sub_593CF0`, "A_asp" of `spec_peloton`) also read W̄. These are driving rules, outside this spec.

### 4.5 The port today

`aero_wake` expects two samples (`wake`, `wake_on`) and gives W = 0. The wake keys and `Drafting{}` are not read. The AI (`step_ai`) has no wake. The multipliers of the player's aero are read.

### 4.6 Changes

1. Reading of the seven parameters (HDV, then `Drafting{}` of the RFM, then defaults) per vehicle definition (`VehDef`); table 137 × 16 per set of parameters, at the loading (2,192 floats, once per HDV).
2. In `race.c`, every 45 steps of 1/360 s of the session (the counter of the collision pass, `Car.coll_steps`, serves as a base): for each vehicle present on the track (player, AI, safety car), centre of the turn and angle (aero §10.2); then for each vehicle, A and B (aero §10.4), without itself. Give them to the physics: `phys_set_wake(A, B)` for the player, a field per AI.
3. Player: `aero_wake` turns them at each pass (already written).
4. AI: `step_ai` takes u = Rᵀv − W̄ for its drag, its downforce and v_r.
5. Cost: for 13 cars, 13 × 2 × 12 bilinear interpolations 8 times per second: negligible.

### 4.7 Check values (leader in a straight line, follower on the axis, wake in m/s)

| Distance behind the leader | 2 m | 5 m | 10 m | 20 m | 40 m | 60 m |
|---|---|---|---|---|---|---|
| NSC, 30 m/s | 4.84 | 4.06 | 2.89 | 1.10 | 0 | 0 |
| NSC, 50 m/s | 8.44 | 7.62 | 6.35 | 4.12 | 1.01 | 0 |
| NSC, 80 m/s | 13.83 | 13.01 | 11.68 | 9.21 | 5.07 | 2.07 |
| Defaults, 50 m/s | 9.08 | 8.11 | 6.62 | 4.09 | 0.85 | 0 |
| AE86, 30 m/s | 4.92 | 4.04 | 2.77 | 0.95 | 0 | 0 |
| AE86, 50 m/s | 8.61 | 7.69 | 6.28 | 3.88 | 0.81 | 0 |
| FBMW07, 50 m/s | 6.57 | 5.96 | 4.99 | 3.28 | 0.83 | 0 |

- NSC, 50 m/s, 10 m behind, offset by 0 / 0.5 / 1 / 1.5 / 2 / 3 m: 6.35 / 4.42 / 2.49 / 0.56 / −0.07 / −0.15 m/s (the negative side band gives a little more air).
- **Leader** (NSC, 50 m/s) pushed by a follower at 3 / 5 / 8 m: 5.32 / 3.39 / 1.29 m/s. FBMW07 (e_L = 80): nothing.
- **NSC follower at 50 m/s**, wake taken as uniform (values without load of the aero §13.1):

  | | Without wake | 5 m (W 7.63) | 10 m (W 6.35) | 20 m (W 4.12) |
  |---|---|---|---|---|
  | Factors (V − W)²/V², (V + W)²/V² | 1, 1 | 0.718; 1.328 | 0.762; 1.270 | 0.842; 1.172 |
  | Front wing, downforce / drag (N) | −629.5 / 62.5 | −452.1 / 44.9 | −479.7 / 47.6 | −529.9 / 52.6 |
  | Rear wing | −300.0 / 172.5 | −215.5 / 123.9 | −228.6 / 131.4 | −252.6 / 145.2 |
  | Body | −498.7 / 749.3 | −662.4 / 538.1 | −633.5 / 571.0 | −584.4 / 630.8 |
  | Diffuser | −219.4 | −291.4 | −278.7 | −257.1 |
  | Drag of wings + body | 984.3 | 706.9 | 750.0 | 828.6 |

---

## 5. Four-wheel drive (read again in the disassembly)

### 5.1 Reading

| Key | Default | Storage |
|---|---|---|
| `WheelDrive=FOUR` | none (text REAR / FOUR / FRONT → 0 / 1 / 2) | car + 0x2A24 |
| `DiffPump`, `DiffPower`, `DiffCoast`, `DiffPreload` (`Range`/`Setting`) | settings | P = value × `DiffPumpTorque` (default 200); +0x2A28 … +0x2A40 |
| `RearSplitRange` / `Setting` | setting (without a range: 0) | s_R, +0x2A48 |
| `Pump4WDEffect` | (1; 1; 1) | +0x2A50 + 8k |
| `Power4WDEffect`, `Coast4WDEffect`, `Preload4WDEffect` | (0; 0; 0) | +0x2A68, +0x2A80, +0x2A98 + 8k |
| `[CONTROLS] Handbrake4WDRelease` | 2.0, floor 0.001 | R, +0x1D7C |

k = 0 centre, 1 front, 2 rear. Beware: by the general rule of the settings (`spec_freins_moteur` §3.1, a setting without `…Range` is 0), without `RearSplit…` s_R = 0, not the 50:50 that the comment of the HDVs promises. 249 of the 252 installed 4WD HDVs write the range. The three others (RallyWorld `GT/AudiTT`, `GT/Gallardo`, `GT/TTRS2010`) would therefore have all the torque at the front, with one stage of delay: to be checked in the game before porting it (§11).

### 5.2 Law, at each stage (`sub_573720`, 0x573C93–0x574187)

Convention of the port (wheel positive going forwards). a = duration of the stage, τ_i = tyre torques, I_i the apparent inertias, A = ρ·T_g of the last segment of the previous stage (A > 0 under traction).

1. **Share of the shaft**: each wheel receives q·T_g with q = ρ/4. Read again: factor −0.25 (`dbl_6741F8`) on the overall ratio in the game's sign, at 0x573CDC. The gearbox lock compares ω_s with q·(ω₀ + ω₃ + ω₂ + ω₁) (order of the code, uncertainty 2 of the transmission).
2. **A** = −4 × (car + 0x2AB0) in the game's sign (`dbl_6EFC80`): the same quantity ρ·T_g as in 2WD.
3. **Split correction** (0.5 = `dbl_682808`): each front wheel τ ← τ − (s_R − ½)·A/2, each rear one τ ← τ + (s_R − ½)·A/2.
4. **Three lockings, in the order centre, front, rear.** Each reads the τ updated by the previous one.
   - Predicted Δ: centre ½(ω̃₀ + ω̃₁) − ½(ω̃₂ + ω̃₃); front ω̃₀ − ω̃₁; rear ω̃₂ − ω̃₃, with ω̃_i = ω_i + (a/2)·τ_i/I_i.
   - Torque of the axle A_k: centre A; front (1 − s_R)·A; rear s_R·A.
   - L = E_P[k]·P·Δ + sign(Δ)·(c·|A_k| + E_pre[k]·`DiffPreload`), with c = E_pow[k]·`DiffPower` if A_k > 0, E_coast[k]·`DiffCoast` otherwise. Δ = 0 → L = 0.
   - **Centre**: if the raw handbrake command hb ≠ 0 and R < 2: L ← L·bound((R − hb)/(R/2); 0; 1). No inversion: Δ′ = Δ − (a/2)·(L/8)·Σ 1/I_i (0.125 = `dbl_68E338`); if Δ′ and Δ have opposite signs, L ← L·Δ/(Δ − Δ′). Then each front wheel τ ← τ − L/4, each rear one τ ← τ + L/4 (0.25 = `dbl_6741F0`).
   - **Front, rear**: half L/2; Δ′ = Δ − (a/2)·(L/2)·(1/I_a + 1/I_b); same cut; left wheel − L/2, right one + L/2.
5. These τ stay fixed for all the segments of the stage. The resolution of the locks is that of the 2WD with δ_i = 1 for the four wheels.

The handbrake (hb, car + 0x1D74) is the player's raw command, before `HandbrakePress`.

### 5.3 Elsewhere, the 4WD also changes

- Speed limiter: mean radius of the **four** wheels (`spec_freins_moteur` §2.5).
- Launch control: S over the four wheels (§3.3).
- Torn-off wheel: any wheel breaks the engine (§2.8).
- AI: the port's `ai_driveline`; the AI game has its own model (`spec_ai_physics` §2.6, "4WD at 25 % per wheel" in PORTING).

### 5.4 The port today

`trans_pass` applies the differential only to the cars with two driven wheels; in 4WD, each wheel receives q·T_g = ρ·T_g/4, without correction or locking. `WheelDrive`: any text other than FRONT gives rear-wheel drive, FRONT or FOUR front-wheel drive. `RearSplit…`, the 4WD effects and `Handbrake4WDRelease` are not read.

### 5.5 Changes

1. Read the keys of §5.1 into `Trans` (`trans_setup`).
2. `trans_pass`: in 4WD, correction then three calls of the law of §5.2 (a variant of `diff_half` with the effects and the handbrake at the centre), before the loop of the segments.
3. Keep the raw handbrake command for the pass (it exists in `PhysInput`).
4. Harness: `trans` on the Rayzor RC and a RallyWorld car (§5.6).

### 5.6 Check values

- **Rayzor RC**: P = 0.20 × 250 = **50 N·m/(rad/s)** for the three lockings; power, coast and preload effects zero; s_R = 0.50 (no correction); R = 2 (no release). Δ_centre = 2 rad/s → L = 100 N·m, 25 N·m per wheel.
- **Impreza WRC07** (RallyWorld): P = 0.3 × 200 = 60; `DiffPower` 0.3; `DiffCoast` 0.3; preload 40; s_R = 0.55 + 5 × 0.01 = **0.60**; effects all at 1; R = 2.
  - A = 1,000 N·m: correction 50 N·m per wheel, from the front to the rear.
  - Δ = 0.5 rad/s: L centre 370 (92.5 per wheel), front 190 (95 per wheel), rear 250 (125).
  - Δ = 2: 460 (115), 280 (140), 340 (170).
  - No inversion, Δ_centre = 0.05, I = 1 kg·m² everywhere, a = 1/360 s: L = 343 gives Δ′ = −0.188, so L × 0.210 = **72.0 N·m**.
- **Release** R = 0.5 (119 RallyWorld cars): handbrake 0.2 → centre × 1; 0.3 → × 0.8; 0.375 → × 0.5; 0.45 → × 0.2; 0.5 → centre free.

---

## 6. Rain, wetness and weather

### 6.1 The weather object (`unk_B24528`, `weather.cpp`)

| Field | Global | Content |
|---|---|---|
| +4 | — | time scale of the weather |
| +44 | — | clouds (0 to 1) |
| +48 | `flt_B24558` | **rain** h (0 to 1) |
| +52 | `flt_B2455C` | **wetness on the racing line** w_on |
| +56 | `flt_B24560` | **wetness off the line** w_off |
| +60 | `flt_B24564` | **air** (°C) |
| +64 | `flt_B24568` | **track** (°C) |
| +68, +72 | — | list of the steps (time, air, conditions) |
| +100 | — | time of day (s) |
| +124 … +184 | — | lateral table of the wetness (16 values) |

### 6.2 Option `Weather` and initialisation (`sub_5C6860`, at each restart of a session)

- PLR option `<SESSION> Weather` (`dword_7538CC`), labels of the interface: 0 "Sunny", 1 "Overcast", 2 "Raining", 3 "Monsoon"; 4 random through the file `<track>weather.txt`; 5 "season": block `Weather` of the event's GDB. `xfg`: 0.
- Only if bit 0 of `dword_9C8148` is set (session loaded, probably) and if `dword_7508EC` ≠ 2 (not a network client, probably). Otherwise no weather: nothing evolves.
- **Modes 4 and 5**: the block `Weather` (§6.7). In case of failure, the modes 0 to 3 are fallen back on.
- **Modes 0 to 3**: a single step at time 0, air 20 °C, conditions c₀ = 0.30 / 0.65 / 0.82 / 0.94. Clouds and rain by c₀ (§6.3), w_on = w_off = h, **air = track = 20 °C**.
- Then, for all the modes: 30 updates of 10 s of §6.3, from the start time − 300 s to the start time − 10 s, with a number of cars counted as 1. The track has therefore already gone 45 % of the way towards its target at the start.
- Lateral table built (§6.5). A simulation of 2 h of rain (`sub_5C5880`, 720 steps of 10 s) serves only visual events: without physical effect.

### 6.3 Update at 1 Hz (`sub_5C3C80` → `sub_5C3730`)

At each frame, a countdown loses the duration of the frame. Below 0: update with dt_m = scale × (elapsed time, ≈ 1 s), N = number of vehicles of the session, t = session time × scale, time of day H = (start time + t) modulo 86,400 s. Then the countdown restarts at 1 s. With Ω = 2π/86,400:

1. **Air and conditions.**
   - Modes 0 to 3: air = a + b·[−cos(Ω(H − 4,500))], with (a; b) = (20.5; 6.5), (17.5; 5.5), (15; 5), (13.5; 4.5); c = 0.30, 0.65, 0.82, 0.94. The hottest around 13:15.
   - Modes 4 and 5: linear interpolation in t between the steps; after the last one, its values.
2. **Clouds and rain** by c (`sub_5C2020`): c ≤ 0.6 → 0 and 0; ]0.6; 0.65] → clouds 20(c − 0.6), rain 0; ]0.65; 0.7] → 1 and 0; beyond, clouds 1, h = min(1; (c − 0.7)/0.3).
3. **On the racing line**: if h > w_on, w_on = h. Otherwise, if w_on > 0: w_on ← w_on − dt_m·(1 + N + 0.1·max(T_track; 0))/86,400, without going below h.
4. **Off the line**: the same thing with dt_m·(1 + 0.1·max(T_track; 0))/86,400: the cars dry only the racing line.
5. Lateral table remade (§6.5).
6. **Track**: target T* = air + 1.5 − 3·½(w_on + w_off) + 6·(1 − c)·σ(H) + 0.1·N, σ(H) = ½[1 − cos(Ω(H − 8,100))] (sun, maximum around 14:15). If dt_m < 500 s: T_track ← T_track + 0.002·dt_m·(T* − T_track); otherwise T_track = T*.
7. Outside the physics: flag "wet track" if w_off > 0; sky, lights.

### 6.4 Start time and scale

- **Start time** (`flt_9D4B68`, field +0xF8 of the session): session key of the GDB in the format h:m[:s] (`RaceStart`, `QualifyStart`, `Practice1Start`…), default 9:00 (`sub_489470`). The PLR option `…StartingTime` (`xfg`: race at 840 min = 14:00; −1 = default) probably replaces it; this path is not followed (§11).
- **Scale** (+4): `TimeScaledWeather` = 1 → `flt_9D4B38` (`RaceTimeScale` of the PLR, otherwise s of §2.3); 0 → 1. Bounded to [0; 60], rounded to the quarter. `xfg`: `RaceTimeScale` 5, so the time of day and the weather go **5 times faster** in a race.

### 6.5 Wetness seen by each wheel (start of `sub_575890`)

- If w_on = w_off: w_i = w_on for the four wheels.
- Otherwise, at the waypoint nearest to the vehicle (cache of `sub_593F50`, remade beyond 0.25 m): d_i = |perp·(P_i − wp_pos) − λ₀|, P_i the position of the wheel body, λ₀ the field +0x3C of the waypoint (probably the latitude of the dry line, `wp_path[0]` of the AIW; §11). Then w_i = table(d_i).
- **Table** (`sub_5C1E80`), d from 0 to 3.75 m by steps of 0.25 m, interpolated, constant beyond: w = w_on + f·(w_off − w_on) with f = 0.05; 0.03; 0.01; 0; 0.01; 0.06; 0.14; 0.25; 0.37; 0.50; 0.63; 0.75; 0.86; 0.94; 0.99; 1.00. The driest band is at 0.75 m from the reference line.
- Stored at wheel + 0x2E0. The tyre reads it (`spec_pneu_joueur` §3): μ_T = p·(Dry − w·(Dry − Wet)), μ_s = `DRY` − w·(`DRY` − `WET`) of the material.

### 6.6 Other physical effects of the rain

- **Thermal model of the tyres**: φ = 1 + h + w in the conduction and the convection (`spec_pneu_joueur` §4.4).
- **Brake Help**: w̄ = ½(w_on + w_off); if w̄ > 0, k = 1 + w̄·(ρ − 1) with ρ the wet / dry ratio set when the tyres are fitted (car + 0x260); if k > 0, V_ref ← V_ref·½(k + √k).
- **AI** (`sub_59E800`): grip of the AI's ground interpolated by w_on between `AIDryGrip` and `AIWetGrip` of the GDB, and AI tyre grip between its dry and wet values. The AI does not see the lateral table.
- Outside the physics: choice of the rain tyres, wet line of the AI, AI speeds (`sub_41F0F0` and neighbours), fog, sprays.

### 6.7 The block `Weather` (modes 4 and 5, `sub_5C26A0`)

- Sub-block of the session (session name, with a fallback), chosen among the homonyms by their value (percentage of length) against 100/scale.
- Starting values: clouds, rain, wetnesses 0; air 20; track 21.5. `Conditions` (`Best` 0.03, `Nice` 0.30, `Clear` 0.60, `Overcast` 0.65, `Drizzle` 0.73, `Rain` 0.85, `Monsoon` 0.97, or a percentage); `TrackWetness` (both wetnesses), `OnPathWetness`, `OffPathWetness` (`Dry` 0, `Damp` 0.25, `Wet` 0.5, `Soaked` 0.75, `Monsoon` 1, or a percentage); if w_on > w_off, w_off = w_on; `AmbientTemp` (track = air + 1.5 by default); `TrackTemp`.
- Steps `Minute = m` (time 60·m) or `Lap = n` (time n × estimate of the lap, 92 s by default), each with `Conditions` and `AmbientTemp`.
- Only Orchard Lake has a block `Weather`. No `weather.txt` is installed.

### 6.8 The port today

- `race.c` gives `AmbientTemp` (first occurrence in the GDB, default 20) and `phys_set_track` reads the first `TrackTemp` (otherwise air + 1.5). These values are fixed for the session.
- `WETNESS` = 0 and `RAIN` = 0 are constants; the wet laws of the tyre are written. `WetLatLong` is read. The AI has `g_ai_wet_grip`, multiplied by a `wet` = 0.
- `settings.c` already has `Weather`, `TimeScaledWeather`, `RaceStartingTime` and `RaceTimeScale` in the menu.

### 6.9 Changes

1. A weather module (in `race.c` or a new `weather.c`): state of §6.1, initialisation of §6.2, update of §6.3 at each second of session time.
2. The physics reads, at each call of 1/60 s: air, track, rain, w_on, w_off and the lateral table (`phys_set_weather`). `g_ambient_air` and `g_track_temp_off` become these values.
3. `WETNESS` and `RAIN` become values per wheel and per car: w_i (§6.5, with the `PhysLine` already given for the aids) and h.
4. Brake Help: wet factor (§6.6), with the ratio ρ computed at the fitting (uncertainty 2 of `spec_aides`).
5. AI: `wet` = w_on in `ai_gf` (already written).
6. Mode 5: read the block `Weather` of the event's GDB (Orchard Lake); mode 4: ignore (no file).
7. **Harness**: `sim.exe wall` and the tyre tests set air 20 °C and track 21.5 °C. Give them an explicit frozen weather to keep the reference, and add a "weather" test (§6.10).

### 6.10 Check values

- **Mode 0, 14:00** (Brianza_JR, `RaceStart` 14:00 and PLR 840 min): air **26.88 °C**; σ = 0.9989; track target 32.57 + 0.1·N, that is **33.77 °C** with 12 cars. Track at the start **25.76 °C** (20 °C then 30 steps of 10 s).
  - Scale 1: track 27.47 / 28.81 / 30.69 / 31.34 °C at 2 / 4 / 8 / 10 min; air 26.81 °C at 10 min.
  - Scale 5 (`xfg`): 31.35 °C at 2 min, 33.46 °C at 8 min, 33.40 °C at 10 min; air 26.45 °C at 10 min (14:50).
  - Air in mode 0 at 9:00: 23.37 °C; at 11:00: 25.90 °C.
- **Modes 1 to 3 at 14:00**: conditions 0.65 (clouds 1, rain 0), 0.82 (**rain 0.40**), 0.94 (**rain 0.80**). With constant rain, w_on = w_off = h all the time (the drying stops at h).
- **Drying** (the rain stopped, modes 4 or 5): 12 cars and track at 30 °C: −0.667 per hour on the racing line, −0.167 off the line. 1 car, 20 °C: −0.167 and −0.125.
- **Grip in the wet**, road of `terrain.tdf` (`DRY` 1.00, `WET` 0.80) and a tyre `DryLatLong` 1.37 / `WetLatLong` 1.05:

  | w | μ_s | μ of the tyre | Product |
  |---|---|---|---|
  | 0.25 | 0.950 | 1.290 (× 0.942) | × 0.895 |
  | 0.40 | 0.920 | 1.242 (× 0.907) | × 0.834 |
  | 0.50 | 0.900 | 1.210 (× 0.883) | × 0.795 |
  | 0.80 | 0.840 | 1.114 (× 0.813) | × 0.683 |

- Lateral table with w_on = 0.2 and w_off = 0.6: 0.22 on the line, 0.20 at 0.75 m, 0.30 at 1.75 m, 0.40 at 2.25 m, 0.60 beyond 3.75 m.

---

## 7. Jacks, torn-off wheel, loss of brake, physical damage, buckle, head

### 7.1 Pit jacks (`sub_596180`, `sub_56B0D0`, end of `sub_575890`)

- The pit service (`sub_563220`) calls `sub_596180` with four lifts ℓ₀ … ℓ₃; for the player's car, `sub_56B0D0` sets the anchors. According to the inventory, the lift goes from 0 to 0.096 m in 0.6 s, one side then the other (the decompilation of `sub_563220` has unreadable constants: not read again).
- The four lifts zero: jacks off (car + 0x2110 = 0). Otherwise, for j = 0 … 3 (body points 0 to 3 of the aero, `FLUndertray`… or `Undertray00`…; aero §2.2):
  - anchor in x and z = current world position of the point;
  - anchor in y = ground under the point (y of the point − its height above the ground, aero §2.3) + ℓ_j + an offset of the jack's own (car + 0x2114 + 8j) + m·g/(4 × 160,000), m = car + 0x1E28 (probably the total mass).
- At each evaluation, if the jacks are active: **3D** spring from each point towards its anchor, F = 160,000·(anchor − P) − 6,500·v_P (N, N·s/m), applied at the point with its torque.
- The term m·g/(4k) makes the body rest at the wanted lift under its weight.
- **Port**: nothing. **Change** (low priority): four springs in `step` when `race.c` gives the lifts during the service; the port today keeps the stopped car on its wheels.
- Values: m·g/(4k) = 0.0251 m (NSC, 1,635 kg), 0.0250 m (Hammer), 0.0131 m (AE86).

### 7.2 Torn-off wheel (`sub_57B3F0`)

- "Detached" byte of the wheel (wheel + 0x1EC) = 1.
- Wheel on an upright: byte "corner disabled" (wheel + 0x228) = 1, and the wheel–upright joint is disabled (bit 0 of the joint's flags).
- Wheel on a solid axle: the joints between the wheel and the axle are disabled.
- Effects in the physics: no tyre (no contact force), no brake on the axle (§7.3), corner without a strut (multibody). The wheel body becomes debris: free object of the collision, launched from the wheel with draws of position (0.2·n m), of speed (2·n m/s) and of rotation (including +5 on one axis). Visual effect for the port.
- The `DEBRIS` parts attached by name to this wheel fall too. If one is the player's radiator cover: radiator at the last notch (§7.4).
- Driven wheel: §2.8 (engine failure if `Failure Rate` ≠ 0).
- AI: mechanical state 2, reason "Accident" (6).
- Putting back (repair): the wheel is set back at its attachment point, the joints enabled again, the buckle reset (§7.5).

### 7.3 Loss of brake

- Detached wheel: the **two** commands of the axle are 0 (`spec_freins_moteur` §3.3 point 6).
- Disc worn down to e_r: useful torque 0, reason 5 (§2.9).
- AI: torque of an axle ÷ 32 at the brake failure (§2.12).

### 7.4 Physical damage (`sub_5A5250`, additions to `spec_contact` §11)

- **Spared**: the player with `Invulnerability`; the player in a network case; AI in phases 1 and 3.
- **Wheel**: torn off if x > `WheelBend` **and** x > `WheelDetach` **and** u < `WheelRandom` (the wheel must be present); otherwise buckled if x > `WheelBend`, `WheelDetach` > `WheelBend` and **player**; otherwise nothing. Puncture (player): threshold `TireCutSharp` for a record of type 4 or 5 (wing, part), `TireCutDull` otherwise.
- **Engine**: J_d > `Engine` → `sub_59F9D0` (§2.8).
- **Radiator cover** (`RadiatorCoverInstance`) lost: radiator at the **last notch** of `RadiatorRange` (`sub_5722A0`(30, value)), which redoes the lift, the body drag and the cooling of the water (`spec_aero_joueur` §9.2). NSC: 75 → 0.
- **Wings**: torn off only if they have a damage part (aero §9.1).

### 7.5 Geometric buckle (`sub_5728A0`)

- Input x = min(1; (load − `WheelBend`)/(`WheelDetach` − `WheelBend`)); θ = x·5° (0.0872665 rad).
- Byte "geometry changed" (wheel + 0x1ED) = 1. φ = u·π.
- Toe of the wheel (wheel + 0x1F8) += σ·sin φ·θ, σ = +1 for the wheels 0 and 3, −1 for 1 and 2; bounded to ±10°.
- Camber (wheel + 0x200) += cos φ·θ, bounded to ±10°. **No second random sign**: cos φ already changes sign over [0; π[.
- Accumulation (wheel + 0x208) += θ; beyond 0.015 rad, reason for retirement **4** (suspension) if none is set, and a damage message.
- Then the wheels are set back on their carrier and the axis of the wheel–carrier hinge is redone in the carrier's frame: the buckle changes the geometry, so also the dynamic camber (multibody).
- **Repair** (x < 0): toe and camber take back their original values, accumulation 0; reason 4 is cleared if it was the one.
- Values: x = 0.2 / 0.5 / 1 → θ = 1° / 2.5° / 5°.
- **The turn of the bend** (read again on 23 November 2026: `sub_5728A0`, `sub_56BA40`, `sub_569640`, `sub_6349D0`,
  `sub_633E90`) **H**: the wheel's three angles (+0x1F0, +0x1F8 toe, +0x200 camber; the first is not touched by the bend)
  make a **rotation vector**; when the wheel is set back on its carrier it takes R_carrier · Rot(vector) · Rx(φ): the
  rotation of angle |v| about v, **in the carrier's axes** (product on the right, `sub_633E90`), the same formula for the
  four wheels; the carriers' axes are not mirrored (each wheel's x axis points to the body's left, `spec_pneu_joueur`
  §12). With sin φ ≥ 0 over [0; π[ and σ, a bent front wheel **always toes in** (left and right), a bent rear wheel
  **always toes out**; the camber takes a random sign (cos φ). The car pulls away from a bent front wheel's side: the
  steering wheel must be held turned to go straight.
- **Who**: only an object of control type 0 (the player's physics, +0x1FB0); the AI (type 1), the player's car handed to
  the AI included, never has a bent wheel nor a puncture (`sub_5A5250`). Nothing else bends the steering: no rack, no
  centre of the steering wheel, no key of the HDV or of the suspension file; the thresholds are the damage file's
  (`WheelBend`, `WheelDetach`).

### 7.6 Head (`spec_reglages` C §3)

Separate body, without reaction on the car. The port has it (`head_step`, once per pass, set at rest at the loading). Remaining difference: the game integrates it at the midpoint at 1/360 s (phase 2). No effect on the driving.

### 7.7 The port today, and changes

| Point | Port | Change |
|---|---|---|
| Tearing off | `load > WheelDetach` and u < `WheelRandom` | add x > `WheelBend`; torn-off wheel: no tyre, no brake on the axle (to be checked in `step` and `brake`); visual debris already signalled (`phys_take_detached`) |
| Torn-off driven wheel | `engine_dead` if `Failure Rate` 1 or 2 (player) | §2.8: life at the smallest positive if `Failure Rate` ≠ 0 |
| Buckle | toe σ·sin φ·θ, camber with **one more random sign** | remove this sign; accumulation and reason 4; player only |
| Puncture | `TireCutDull` only | `TireCutSharp` for the types 4 and 5 (the port has no free objects: without effect today) |
| Radiator cover | without effect | radiator at the last notch (aero, cooling) |
| Repair | everything at the original | wings at the original, body and diffuser partial (aero §9.2, uncertainty 3) |

---

## 8. Driving aids that remained

### 8.1 Pit exit held at red

- Condition: state of the pit exit `dword_9D4C10` = 2. It is the state "Exiting Pits Under Red": `sub_560490` shows this message (fine outside a race) when a car leaves in this state. The object `dword_9D4C10` is one of the three session state objects sent over the network (`sub_469E00`); its writer is not followed.
- Reference points:
  - `dword_9D5934`: the track's instance `XPITOUT` (second of the five triggers, `spec_collisions_joueur` §3.1);
  - `dword_9D4C18`: the field +8 of the state object `dword_9D4C10`, another track object (exit light, probably).
- δ = (O − P)·dir, with O the position of the object, P the CG and dir the direction of the line at the nearest waypoint (cache car + 0x268), only if |O − P| < 100 m; with two objects, the smaller; 100 m otherwise.
- a = (δ + 10)/5 − |v| (3D speed of the body). a ≥ 5: nothing. **δ < 10 m (strict)** or a < −5: T = 0, B = 1. a < 0: T = 0, B ← max(B; −0.2a). Otherwise T = 0.2a.
- Traffic in the lane: without the +9 m/s when the exit is at red (`spec_aides` §7.6).
- **Port**: `race.c` already has an exit light (`pit_exit_open`, `push_signals`) and the instance `XPITOUT`. Change: with Autopit, when the exit is closed, the law above in `autopit_drive`, with O = position of `XPITOUT` given by `race.c` (`PhysAidCtx`). The game holds the car only if the exit is in state 2, which the port does not have as such: taking "exit closed" is an approximation to be declared.

### 8.2 Waiting for the crew near the garage (state 4)

- Only if the crew has an animated object (vehicle + 0x1FCC not null), and unless this object is in state 2 with an animation whose length (+120) + 0.1 is exceeded by its clock (+264): as long as the crew has not finished.
- Then, if the garage place (`sub_482E80`, `sub_595240`) is less than 1 m from the car's AIW point: T = 0, B = 1.
- **Port**: no animated crew; the object is null: the rule never applies. **Nothing to port** as long as there is no animation.

### 8.3 Second holding at the start (`dword_756800`): inactive

- The law read: if `dword_756800` ≠ 0, in a race with a start of type 0 or 1 (`dword_9D4B3C`), holding of brake + clutch (mode 3) during the phases 0, 2 and 4 and the 0.33 s that follow the green.
- **`dword_756800` is written nowhere**: the search for its address in the whole binary finds only three reads (`sub_48B200`, `sub_4BD950`, `sub_57BE30`). It is therefore 0. Uncertainty 6 of `spec_aides` resolved: **nothing to port**.

### 8.4 `sub_470760` and the profile of Brake Help

- `sub_470760` is called only by `sub_471630`, the **session simulation** (fast forward from the monitor: `sub_4C0F30` and its callers in the interface). It builds the race-mode profiles of the **other** vehicles (`sub_428730`) to estimate their times.
- `sub_428730` does nothing when its static flag (`byte_74E7D0`) is 1. It is set back to 0 when a vehicle enters the simulation (`sub_480B90`) and at the restart of the game (`sub_41FE10`).
- While the player drives, nothing calls `sub_428730`. The profile of Brake Help stays the one of the track entry (`sub_59D750`, `spec_freins_moteur` A.5), remade at each track entry.
- Uncertainty of A.5 resolved: **nothing to port**.

### 8.5 Wet factor of Brake Help

§6.6. To be ported with the rain.

---

## 9. Collision pass at 40 Hz of the AIs

### 9.1 Trigger (reminder of `spec_contact` §1 and `spec_collisions_joueur` §2)

- Every 9 steps of 1/360 s: all the objects advance up to the current instant (the AI makes its passes `AIMinPassesPerTick` per 1/40 s), then each car makes its pass, in the order: safety car, then slots, player included.
- Pass of a car (`sub_5A7BD0`): reset of the outputs; query of the cars and objects; **query of the track if the filter allows it**; S ← CG (before the responses); records; split of the multiple contacts; impulses, damage, sounds; position corrections.

### 9.2 The track filter (`sub_594070`)

True (the track is tested):
1. for the player (controller 0): always;
2. for an AI: false if it has moved by **less than 3 cm** since its last test (squared distance < 0.0009; offsets of the collision object, vehicle + 4: position of the last test +0x3360); otherwise the position is remembered and:
   - true if **at least 3 wheels** have a surface grip < 0.985 (AI wheel field +0x2980 + 488·i, same object);
   - otherwise, at the nearest waypoint (cache `sub_593F50`), d = (P − wp_pos)·perp, R_max = radius of the feelers (+0x3420, same object);
     - **left edge**: ℓ_L = min of the left collision widths (waypoint + 0x98) of the waypoint, of the previous one and of the next one. If d − R_max < −ℓ_L: true if d − R_max < −ℓ_L − 1.75; otherwise true if one of the 13 feelers (turned into the world), or the start S of the previous pass, has a coordinate along perp, relative to the CG, lower than −ℓ_L − d + 0.1;
     - **right edge**: the same thing with ℓ_R (waypoint + 0x9C), d + R_max > ℓ_R, margin ℓ_R + 1.75 and threshold ℓ_R − d − 0.1;
     - true if the car is beyond the next waypoint or the previous one (projection on the segment longer than it);
   - false otherwise.
- The widths + 0x98 / + 0x9C are probably `wp_dwidth[0..1]` of the AIW ("collision left, collision right"), distinct from the road widths + 0x58 / + 0x5C (§11).

Plainly: an AI that drives in the middle of the track does not test the walls. It tests them as soon as a feeler comes within 10 cm of the collision limit, when it leaves its segment, or when it has 3 wheels in the grass.

### 9.3 Cars

- **AI against AI**: only at the passes whose step number is a multiple of N = 9·round(40/R), bounded to [9; 360], R = `AI to AI Collision Rate` (PLR, default 20, from 1 to 40). R = 20 → N = 18 → **20 Hz**; 1 → 1 Hz; 5 → 5 Hz; 10 → 10 Hz; 12 to 15 → 13.3 Hz; 16 to 26 → 20 Hz; 27 to 40 → 40 Hz.
- **AI against player**: at each pass, in both directions (pass of the player and pass of the AI).
- Safety car: infinite mass, ignored if `Safety Car Collidable` = 0.

### 9.4 Response for an AI

- Records, plastic impulse, friction 0.25, split: like the player (`spec_collisions_joueur` §6–§8), with the mass and the inertia of the AI (fuel included).
- **Direct application**: Δv = J/m and Δω = I⁻¹(r × J) on the AI's state, at once (no force 40·J over 9 steps). The other car receives −J (the player: the force 40·J of `phys_apply_impulse`).
- **Correction**: against the track, whole δ along n; against a car, split according to the masses (the AI moves by δ·m_B/(m_A + m_B)).
- **AI damage** (§7.4): aero, wings, parts, torn-off wheels, engine (timer, §2.8); neither buckle nor puncture; nothing in phases 1 and 3.

### 9.5 What differs from the player

| | Player | AI |
|---|---|---|
| Test of the track | each pass | filter of §9.2 |
| Cars | each pass | AI–AI every N steps; AI–player each pass |
| Application | force 40·J over the next 9 steps | immediate Δv, Δω |
| Correction | translation of the body, tyre anchors followed | translation of the AI state |
| Damage | buckle, puncture, invulnerability | none in phases 1 and 3; no buckle or puncture |
| Engine failure | life at the smallest positive | timer at the smallest positive |

### 9.6 The port today

- `step_ai` calls `body_contacts` at **each AI pass** (1/40 s × `AIMinPassesPerTick`): wall spring of 1.5·10⁷ N/m with a budget at the effective mass, rule "feeler under the ground", two-sided walls (`track_collide`), feelers of the HDV without the reference offset (`spec_collisions_joueur` §4.1).
- Contacts between cars: already a plastic impulse (0.25, split), but at each pass, against all the cars, and the other's box of feelers instead of its hull.
- AI damage accumulated until the end of the contact (`end_of_call`, `apply_impact`).

### 9.7 Changes

1. AI feelers through `load_feelers` like the player (reference frame, `FeelersAtCGHeight`), R_max, S remembered and set back to the CG at each placement.
2. Take the contacts out of `step_ai`. One pass at 40 Hz per AI in `ai.c`, on the session's step counter, after the AI's step: `coll_pass` in an AI variant (direct application, correction of the AI state).
3. Filter of §9.2: it needs the surface grip of each AI wheel (the material under the wheel, already known), the cache of the nearest waypoint and `wp_dwidth` (read by `track.c`: to be kept in the waypoint).
4. AI–AI: only when (step number) mod N = 0; read `AI to AI Collision Rate` in `settings.c`.
5. Damage per record (`impact_damage` with the split J), no more `end_of_call` accumulation for the AI.
6. Remove for the AI: `BODY_COLL_SPRING`, `BODY_COLL_DAMPING`, the budget, the ground rule and `track_collide`.
7. Non-regression: `aicap`, `aibrake`, `aistatic`, `aispin` without contact must stay identical; `hit` changes (new reference); Vita3K: a race of 12 cars at Brianza_JR, column `co=` extended to the AIs (budget: at most 13 × 27 µs per pass in the worst case, much less with the filter).

---

## 10. Advised porting order

1. **Dry weather** (§6.2–§6.4, temperatures only): the largest effect in the dry, without rain. With a frozen weather for the harness.
2. **Engine life, factor s, failure on a hit, `Failure Rate`** (§2.1–§2.10, §2.13–§2.14) and **brake wear × s**.
3. **Slipstream** of the player then of the AI (§4): strong in a pack, on an oval above all.
4. **Pass at 40 Hz of the AIs** (§9): removes the last tuned constants of the physics.
5. **4WD** (§5): only if the user drives the Rayzor or RallyWorld.
6. **Rain** (§6.5–§6.6, §8.5): useful only with `Weather` 2 or 3, or in mode 5 at Orchard Lake.
7. **Launch control, boost, ram** (§3): FBMW07 and Form06; the correction of 30/π of the ram can go in at once (one line).
8. **Failures of the AI** (§2.12), **damage** (§7.7), **exit at red** (§8.1).
9. **Jacks** (§7.1): last.

Do not port: end-of-race failures (§2.11), second holding (§8.3), `sub_470760` (§8.4), waiting for the crew (§8.2) as long as there is no animation.

---

## 11. Uncertainties

1. **Byte car + 0x2D** (end-of-race failures): no write found in the binary, only the reset to 0. A write through a computed pointer or a block copy of the object would remain possible. Certainty: strong that the law is dead.
2. **`dword_756800`**: never written (search for the address in the whole binary). Strong certainty.
3. **Draw tables**: `flt_B23C54` uniform and `flt_B24054` normal, deduced from the uses; their filling is not followed.
4. **P₁, P₂, P₃**: intensities of visual effects (smoke, oil, fire?), read by the rendering and the HUD; the meaning of each is not identified. Without physical effect.
5. **AI fields of the engine and gearbox failure** (+0x3166·4, +0x3167·4): the putting-off condition is read, not its meaning. AI suspension field (+0x2665·4): probably a height gap.
6. **Reference of the lateral wetness** (waypoint + 0x3C): probably the latitude of the dry line. Not read again in the AIW reader (IDA unavailable at the end of the work). To read again: string `wp_path` and its reader.
7. **Option `Weather` in a quick race**: the mapping 0 to 5 comes from the labels and the branches; that `xfg` (0) does not use the block `Weather` of the GDB is certain in the code. To be checked in the game: at Brianza_JR, 14:00, the conditions screen should show about 27 °C of air and a track that goes from 26 to 34 °C.
8. **Start time**: GDB key `…Start` read by `sub_489470`; the replacement by `…StartingTime` of the PLR is not followed.
9. **Jacks**: lift schedule (0 to 0.096 m in 0.6 s, side by side) taken from the inventory; offset of each jack's own (+0x2114 + 8j) and mass (+0x1E28) not identified.
10. **Exit state 2** (`dword_9D4C10`) and object `dword_9D4C18`: writer not followed.
11. **Widths + 0x98 / + 0x9C** = `wp_dwidth` "collision": by the meaning of the AIW's comment and the use, not read again in the reader.
12. **Byte vehicle + 0x5F08**: "present on the track", probable.
13. **Wet / dry ratio ρ** of Brake Help (car + 0x260): setting formula not understood (`spec_aides` uncertainty 2).
14. **Boost notch without a setting**: 0 by the rule of the settings; the preparation also tests an index −1, whose origin is not followed. Without effect as long as the boost keys are 0.
15. **`RearSplit` absent**: s_R = 0 by the general rule of the settings, so all the torque at the front for three RallyWorld cars. Deduced, not observed.
16. **`RaceLaps` absent from the GDB**: the reading of the factor s would then take an invalid integer (case not met: all the installed GDBs write it).

---

## 12. Corrections to the existing notes

- **`spec_physique_inventaire.md`**
  - §4.21: the law exists, but it is **inactive** (byte + 0x2D never set). "Failure of the highest gear": `ForwardGears` − 1, at least 3.
  - §4.15.8: the failure first gives a possible **partial failure**; the outright failure cancels the full-throttle part of the table, not the throttle. `Failure Rate` 3 behaves like 2 for the player.
  - §4.13.16: w comes from a lateral table of 16 values around the reference line, and only if w_on ≠ w_off.
  - §4.16.4: 4WD confirmed in the disassembly.
  - §7.1 point 10: weather globals identified (§6.1); `dbl_9D5C54` = time acceleration factor (a "*" is shown when it is other than 1); `dbl_9D5C78` = frame duration; `flt_9D4B2C` = end of the session; `flt_9D4B30` = duration of the race (s); `dword_9D4B20` = laps of the race.
- **`spec_pneu_joueur.md` §4.1**: `AmbientTemp` and `TrackTemp` of the block `Weather` of the GDB serve only with the option `Weather` = 5 (or 4). With 0 (default), air and track follow the time of day (§6.3). The remark "Orchard Lake, in a race: 28 and 32 °C" holds only in mode 5.
- **`spec_freins_moteur.md`**
  - §2.9: "life ÷ s in a race" holds for `Failure Rate` 2 and 3; s is defined in §2.3; "0: infinite life and no brake wear" confirmed.
  - Uncertainty 7: remains open (b = 0 without a range; an index −1 exists in the code, origin not followed).
  - §2.6: the condition C requires the life > 0 (already written); the outright failure leaves it at 0 or below.
- **`spec_aides.md`**: uncertainty 3 (objects of the exit at red) partly resolved (`XPITOUT`); uncertainty 6 (`dword_756800`) resolved: never written. §7.4: δ < 10 m strict, and the speed compared is the 3D speed of the body.
- **`spec_transmission_joueur.md`** uncertainty 7: resolved (factors −0.25, −4, 0.5, 0.125, 0.25 read again).
- **`spec_aero_joueur.md`**: uncertainty 2 partly resolved (byte + 0x5F08 set at the creation, handled by `sub_47FB90`); a vehicle does not receive its own wake; the AI takes the mean of the two samples (§4.4). The files write `RamDraftEffect`, which the exe does not read.
- **`spec_freins_moteur.md` A.5**: the uncertainty on `sub_470760` is resolved (§8.4).
- **`docs/PORTING.md`**, "Phase 1: transmission" and "Dedicated AI physics": the port's ram term lacks the factor 30/π (§3.6); the "factor `flt_9D4B34` of `Failure Rate` 2 and 3" is the s of §2.3.


**Addition of 16 November 2026** (`spec_ia_suspension.md` §1): the boost and ram term of the AI's engine timer is removed whatever its sign; b is the index of the setting `EngineBoost` of the AI's setup, bounded to [0; number − 1], 0 without `EngineBoostRange` (constructor of the setting: the index −1 of §3.4 and of point 14 of §11 does not happen); `BoostEffects[2]` is read as it is. 68 of the 99 engines of RallyWorld have `BoostEffects[2]` = 1 with a notch from 1 to 9: their engine timer wears 2 to 10 times faster, hence the series of retirements of these AIs in a short race at `Failure Rate` 2 (the game's rule). `Game::Restart` sets s before preparing the cars. Jacks: the exact schedule of the service is in §6 of the same note (replaces "one side then the other" of §7.1).

### 7.1 bis Jacks: own offset (16 November 2026, `spec_stands` §8.8) [H]

The field car +0x2114 + 8j ("offset of the jack's own") is written by no instruction of the exe: only `sub_56B0D0` reads it, in the indexed form `+0x210C + 8(j + 1)`, and no absolute address of the player's object (`dbl_B1AF30` + 0x2114..0x212C) is aimed at. It is therefore 0.

The y anchor of a point is therefore: ground under the point + lift + m·g/(4 × 160,000). The schedule of the lifts is that of `spec_ia_suspension` §6, read again (`spec_stands` §8.8).

### 8.1 bis Exit at red: reference objects (16 November 2026, `spec_stands` §8.6) [H]

`dword_9D4C10` is the pit exit light: its state 2 is the red (PORTING "Pit objects"), its field +8 the instance `PitLightOut`. O is the origin of the instance (of `XPITOUT`, and of the light). The law of §8.1 holds as soon as this light is red, without approximation.

### 8.2 bis Waiting for the crew: the lane agent (16 November 2026, `spec_stands` §8.4, §8.5) [H]

The object of +0x1FCC is the lane agent, created for the player's car. Without animation, its length is 0. With Autopit (block of state 4 of `sub_57BE30`), the car that is less than 1 m from its garage place, in stop state 4, stays held until 0.1 s after the agent's signal (state 2). The agent gives this signal once per second, as soon as no car of the lane arrives within less than 5.5 s.


## 13. Additions of work item 10 (16 November 2026, evening, copies `p1_frmot` and `p1_pneu`) [H]

### 13.1 Jacks: the own offset is the ride height (replaces 7.1 bis)

The reading of 7.1 bis ("never written, is 0") was wrong. The search by displacement did not see the write, which goes through a moving pointer:
- in the preparation (`sub_57F6F0`), the loop that gives the 12 body points their first height advances a pointer from car + 0x2090 by 8 bytes per point, and writes the same value twice: at [ptr − 8] (the height of point j, car + 0x2090 + 8j) and at [ptr + 0x7C] (car + 0x2114 + 8j), instruction `fstp qword ptr [esi+7Ch]` at 0x5801C7;
- the value is that of entry j of the setting, read at setting + 0x130 + 0x300·j (notch × step + minimum). The setting has four wheel blocks of 0x300 bytes (12 entries of 64 bytes, `spec_garage_moniteur` §2.3), then the 57 general settings at + 0xCB0 + 64·n. For j = 0 to 3, it is the **ride height of wheel j** (entry k = 2 of the wheel's block); for j = 4 to 11, the reading falls outside the wheel blocks: general settings no. 2, 14, 26, 38, 50 (rear compound, left Panhard bar, a damper of the rear 3rd element, `COAST`, 5th gear), then three readings beyond the 57 settings.
- Nothing else writes + 0x2114..0x216C: the constructor (`sub_571E40`) sets to 0 the first 0x2BE4 bytes of the object; the object of + 0x2108 is the solver's workspace (two pointers, `sub_6204B0`, `sub_622760`); no absolute address of `dbl_B1AF30` is aimed at.

**Law**: anchor y = ground under the point + lift + ride height of wheel j + m·g/(4 × 160,000), **m = mass of the body** (car + 0x1E28, set by the placement `sub_578840`: `Mass` minus the other bodies, without the 0.5 kg of the tank; the note of 7.1 said "probably the total mass"). The points 4 to 11 have no jack. Certainty: strong (disassembly read).

Effect (harness `jacks`): the car is lifted by the travel of the jack above its ride height (Hammer: origin 0.168 → 0.262 m, wheels in the air; AE86 0.085 → 0.186 m; NSC 0.173 → 0.287 m, the rear staying loaded because its points 2 and 3 are the nose and a rear corner), instead of going down onto its jacks (AE86 0.085 → 0.044 m with a zero offset).

### 13.2 The draw tables (uncertainty 3 resolved)

`sub_5BD200`, called at the loading of a mod: seed `GetTickCount`, then 256 values u = rand × (1/32,767) (`flt_B23C54`) and 256 values ν = rand × (2/32,767) − 1 (`flt_B24054`). **ν is uniform in [−1; 1]**, not normal. A one-byte counter (`dword_B23C50`) walks the two tables; the effects, the sound and the physics advance it.
- The game's "normal" draw is `sub_5BD340`: (number of bits at 1 of a 32-bit word − 16 + ν/2) × 0.35355338. The word (`sub_5BD2A0`) mixes a time counter, `GetTickCount`, `rand()` and a u of the counter. Standard deviation 1, bounded to ±5.8.
- Readers in the physics: engine life and failure thickness of the discs (normal, `sub_57F6F0`), delay of the starter (ν, `sub_56BDD0`), failure at zero life (`sub_572E80`: ν for the hit and the effects, u for the choice and the intensities, ν for the severity), failure timers of the AI (normal, `sub_59F140`) and failures of the AI (`sub_59E800`, u and ν), launch of the AI (`sub_5A1630`: u for the start revs, ν for the clutch), damage (`sub_5A5250`, `sub_572760`, `sub_5728A0`: u for each tearing-off draw, the body/diffuser share, the buckle and the cut; ν × 9 at the launch of a part), misfires.
- **Misfires**: at the end of the tank (`sub_56BED0` → `sub_56BE70`): n(t) = u[i] + (u[i+1] − u[i])(x − i), x = 4 × the car's clock, i = x − 0.5 rounded to nearest; of a partial failure (`sub_577170`): the same interpolation at x = |fmod(t/ω_lim × ω × 11.5; 2³¹ − 1)|, i its integer part. These readings are made by index, without touching the counter.

### 13.3 Radiator cover (`sub_587FD0`, `sub_5A5250`)

`RadiatorCoverInstance` (string of the damage file, + 0x3C8) is compared, case-insensitively, with the name of the instances of the 12 `DEBRIS` (found by their name `DEBRIS%d`); the cover's pointer (vehicle + 0x1574, just after the 12 records of 68 bytes) aims at the "attached" byte of the record found, otherwise 0. After each torn-off `DEBRIS` (alone or with its wheel), if this pointer exists, the part is no longer attached and the car is the player's (controller 0): `sub_5722A0(30, car + 0x2264)`, the value of the **last notch** of `RadiatorRange` (min + step × (number − 1), set by `sub_56A250`); lift, body drag and cooling of the water take it up. All the installed files say `RadCover`, which is the name of no `DEBRIS`: the cover is never lost with the installation. Certainty: strong.

### 13.4 Repair at the pits (`sub_59B3C0`, called by `sub_491C60`)

The two wings are put back (`sub_58FF30` on their records), the AI's drag comes back halfway, then, with the repair of the suspension (and a controller 0 or 1), each detached wheel is put back (`sub_590120`, and `sub_57B3F0(wheel, 0)` for the player); finally, for the player alone, `sub_57B5F0` (partial aero, buckle reset to 0). **The lost `DEBRIS` are not put back.**

### 13.5 Damage part of reason 4

The "damage message" of 7.5 is `sub_55DF00(2)`: the DAMAGE line of the pit menu goes to the repair of the suspension (if the menu offers it, + 9980 ≥ 2), at each buckle, whatever the accumulation. No text is shown.

### 13.6 Other uncertainties of §11

- 4: P₁, P₂, P₃ are the white smoke, the black smoke and the flames (`spec_effets`, ported by `vfx.c`).
- 6: the reference of the lateral wetness (point + 0x3C) is the second value of `wp_path` (`sub_41CFE0`: `wp_path` → + 0x2C and + 0x3C).
- 8: `RaceStartingTime` and its like have been ported (`race.c`, start time of the sessions).
- 11: `wp_dwidth` is read at + 0x98, + 0x9C, + 0xA0, + 0xA4 (`sub_41CFE0`), `wp_width` at + 0x58 to + 0x64: resolved.
- 12: the byte + 0x5F08 of the vehicle is 1 at the creation (`sub_481720`); `sub_47FB90` sets or clears it when putting the car into the graphic world (`sub_58D060` 0/3): it is "present in the world". Certainty: medium on the meaning, strong on the writers.
- 7 remains a check in the game (§17 of the inventory); 5 and 13 are without effect as long as it does not rain (13) or ported according to their reading (5).
