# Clean-room specification — Pit strategy of the AI (rFactor 1)

Block analysed: plan of stops of a session, decision to come in, service at the pit seen from the AI side, garage exits in practice / qualifying.
Source: `rFactor.exe` (decompilation read for the behaviour only). The `sub_XXXXXX` addresses are **landmarks**, not things to reproduce.
Written so that another person codes the behaviour without reading the binary.

---

## 0. Common vocabulary

| Term | Meaning |
|---|---|
| Session `S` | 0 = test day, 1–4 = practice 1–4, 5 = qualifying, 6 = warm-up, 7 = race |
| Game phase | 5 = green flag, 6 = caution, 8 = session finished (chequered flag) |
| Yellow state `Y` | 0 none, 1 pending, 2 **pits closed**, 3 pits open to the cars of the leader's lap, 4 **pits open**, 5 last lap, 6 restart |
| Stop state (crew) | 0 nothing, 1 requested, 2 in the lane towards the stall (set when the request enters the lane; the arrival at the stall is the change 2 → 3, §1 point 5, §8.1, §11.1; Corrected on 22 November 2026: this said "2 arrival at the stall"), 3 service in progress, 4 finished |
| Pit group | cars that share **the same pit stall** (stall index, `PitGroupOrder` / `PitGroup`). I call them "pit team-mates". |
| Finish status | 0 racing, 1 has received the chequered flag, 2 retirement (DNF), 3 disqualified |
| Mechanical state of the AI | 0 sound, 1 damage "repairable / must come in", 2 terminal damage (broken engine, torn-off wheel…) |
| "Mechanical problem" indicator | flag set by the simulation of the AI failures at the same time as state 1 ("leak / overheating" case) |
| Engine failure counters | three values of the failure simulation; a single non-zero one = engine failure in progress |
| `n` | laps completed by the car in the session |
| `L` | lap limit of the session (race laps in a race; very large in a timed session) |
| `R = L − n` | laps remaining |

The main landmarks:
`sub_430000` (AI init at each session) → `sub_42B940` (plan of the session);
`sub_4316E0` (AI tick, timers) → `sub_4314E0` (decision at the line) and `sub_42B5B0` (checks every 5 s);
`sub_430E40` (decision under yellow); `sub_4277C0` (stop request);
`sub_4278F0` (quantity of fuel); `sub_560670` (service + duration, common to player/AI); `sub_563220` (end of the stop); `sub_427AC0` (after the stop);
`sub_42C020` (garage / exit states); `sub_55D530` (permission to leave the garage / the stall);
`sub_4292C0` (events: 1 finish line crossed, 4 pit lane entry, 5 exit, 6 stop finished, 7 change of phase);
`sub_42BFC0` / `sub_42BFF0` (fuel laps); `sub_422C60` ("this stop ends the car's session");
`sub_4225A0` (choice of compound); `sub_4304B0` (copy of the tyre thresholds).

---

## 1. Triggering

1. **Start of a session / reset of an AI car** (`sub_430000`, only if the car is driven by the AI): computation of the plan of stops of the session, starting fuel, choice of compound, copy of the tyre thresholds.
2. **Crossing of the finish line** (event 1): a timer is armed at `t + 2,0 s`. When it falls due (checked at each AI tick as long as the car is on the track):
   - if the game phase is 8 (session finished) → immediate stop request;
   - otherwise → **decision to come in** (§3.4) then, if `Y = 4`, **decision under yellow** (§3.5).
3. **Every 5.0 s** (session clock) as long as the car is driving, except for the player's car: checks of a stop on the track, mechanical failure, retirement (§3.6). The first check takes place at once.
4. **Change of the yellow state to 3 or 4** (management of the caution): the decision under yellow (§3.5) is evaluated **for all the cars** at the same instant.
5. **Arrival at the stall** (stop state 2 → 3): computation of the fuel to put in (§3.8) then service.
6. **End of the service**: accounting of the stint and continuation proper to the session (§3.9, §3.10).
7. **In the garage (practice, qualifying, test)**: exit test every 4 s when the garage delay has run out (§3.10).
8. **Addition of laps in a race** ("Adding %d lap(s) to avoid finishing under caution"): all the remaining planned stop laps are shifted by the same number.

---

## 2. Inputs

### 2.1 Files

| Key | File | Default | Role here |
|---|---|---|---|
| `FuelUse` | AIW `[Waypoint]` | 0 if missing (no default value set) | "engine work" of a lap; ~10⁴–10⁵ (e.g. 70,349 for 4,594 m) |
| `DelayPitCrewLoad` | AIW | 0 | read, **not used by this block** (see §7) |
| `FuelConsumption` | HDV `[ENGINE]` | — | base consumption |
| `FuelEstimate` | HDV `[ENGINE]` | — | "fudge factor … used for lap estimates and AI pit scheduling" (ISI comment); 0.52–0.98 in the files |
| `AIFuelMult` | HDV `[GENERAL]` | −1 | used only if it is **> 0**; otherwise PLR `AI Fuel Mult` |
| `Rules` | HDV `[GENERAL]` | 0 | 1 = stock car rules → full tank at the start (outside a test day) |
| `FuelRange` / `FuelSetting` | HDV | — | notches of the fuel menu (min, step, count); capacity `C = min + (count − 1) × step` |
| `[PITMENU] FuelTime` | HDV | (12.0; 2.0; 1.0; 0.5; 1.0) | rate L/s, maximum random delay, insertion, removal, concurrent share |
| `[PITMENU] TireTime` | HDV | (5.5; 5.5; 2.0; 1.0) | 2 tyres, 4 tyres, maximum random delay per tyre, concurrent share |
| `[PITMENU] DamageTime` | HDV | (8.5; 1.0; 90.0; 1.0) | aero, random, suspension, concurrent share |
| `[PITMENU] Damage` | HDV | 1 | 0 nothing, 1 bodywork, 2 bodywork + suspension |
| `[PITMENU] Preparation` | HDV | (150; 25; 0.5; 4.5) | abandonment of the request after 150 s; the rest concerns only the human |
| `FrontWingTime`, `RearWingTime`, `DriverTime`, … | HDV | — | other items of the service (not requested by default by the AI) |
| `AI Fuel Mult` | PLR | 0.99 | multiplier of the AI consumption |
| `AI Power Calibration` | PLR | 7 | bit 4: the AI consumption follows the AI strength (exponent 0.25) |
| `Relative Fuel Strategy` | PLR | 0 | 1: the fuel menu is a quantity **added** |
| `Smart Pitcrew` | PLR | 1 | the crew changes a punctured / torn-off tyre as a matter of course |
| `AIFuelMult`, `PlayerFuelMult` | GDB | 1.0 | AI consumption; `PlayerFuelMult` serves in the **estimate** of laps (§3.1) |
| `AITireWear` | GDB | 1.0 | multiplies `AIWear` |
| `AIPitThreshold` | TBC, per compound and per wheel | **0.85** | threshold of the grip tied to wear |
| `AIWear` | TBC | 1·10⁻⁸ (files: 0.084·10⁻⁶ – 0.14·10⁻⁶) | AI wear rate (wear model: other block) |
| Compound names | TBC `Name=` | — | "Dry" = dry, "Wet Compound" = rain (§3.3) |
| `SeasonRaces → <event> → PitWindow` | RFM (season) | missing | target stint length (laps) |
| `SeasonRaces → <event> → PitStopStrategies → <driver name>` | RFM (season) | missing | imposed plan of stops |

No original RFM or TBC contains `PitWindow`, `PitStopStrategies` or `AIPitThreshold`: by default, **no window, no imposed plan, threshold 0.85**.

### 2.2 Session settings

- `M_f`: consumption multiplier (option "Fuel usage", integer; 0 = no consumption; written `<FuelMult>` in the results).
- `M_t`: tyre wear multiplier (likewise, `<TireMult>`).
- `L`, start time `t_d` and end time `t_f` of the session, wetness of the track `h` (0…1), "AI Driver Strength" → strength scale `s` (WorstAdjust…MidAdjust…BestAdjust of the AIW, already in the port).
- "Track learning mode" indicator (test day).

### 2.3 State of the car read by the block

Fuel `F`, capacity `C`, laps completed `n`, lap of the last stop `n₀` (0 at the start), finish status, place, mechanical state, mechanical problem indicator, engine failure counters, number of wheels present, speed, wear grip of the 4 tyres `g₁…g₄` (1 = new; it is the `WearGrip` curve evaluated at the wear, not the raw wear), stop state of the pit team-mates, game phase, `Y`, reference lap time of the car (standings field, probably the best lap; for the garage scheduler).

---

## 3. Behaviour

### 3.1 Derived quantities (recomputed when needed)

**Real AI consumption (factor)**

  c = a · g_AI · FuelConsumption · M_f · κ

- `a` = HDV `AIFuelMult` if it is > 0, otherwise PLR `AI Fuel Mult`;
- `g_AI` = `AIFuelMult` of the GDB;
- `κ = s^0,25` if bit 4 of `AI Power Calibration` is set (`s` = strength scale, share of 1; applied **before** the computation of the plan), otherwise 1.

The real burn is then proportional to `c × rpm × throttle × dt` (AI physical model, other block). Running dry → DNF status, reason "fuel"; this reason is cleared if the crew puts fuel in again.

**Planned fuel per lap**

  q = max( 1.0; FuelUse · c · FuelEstimate; 1.2 · M_f )   (litres per lap)

(A line `q ← M_f · q · 1,05` exists just before; it is overwritten, so without effect.)

**Laps per litre ("player" estimate)** — it is this value, not `q`, that serves to count the remaining laps:

  k = 1 / ( PlayerFuelMult_GDB · FuelEstimate · FuelConsumption · FuelUse · M_f ), and k = 0 if the denominator ≤ 0.

It is the same value as the estimate "/x laps" shown to the player next to the fuel.

**Fuel laps**: `f = trunc(F · k − 0,2)`; **laps of a full tank**: `T = trunc(C · k − 0,2)`. If `M_f = 0`, both are 100.

### 3.2 Plan of the session (start of the session, AI car only)

The plan is a table of 5 stops. For stop `i`: a lap `s_i` (number of laps completed from which the car comes in), a quantity `e_i` (fuel planned to be loaded at this stop), an "end of outing" flag (value 8). Let `N` be the number of planned stops and `j` the index of the current stint (0 at the start). Initialisation: all the `s_i = L`, `e_i = 9999,9`, flags at 0, `j = 0`, `n₀ = 0`.

**Window (`W`)**: if the season event has a key `PitWindow = P`, then `W = P + δ` with `δ` drawn uniformly in {−1, 0, +1} (per car). The window is kept only if `M_f = 1` **and** `M_t = 1`; otherwise `W` is "none". It applies in all the sessions (in practice useful in a race: the practice outings are shorter).

**Race (S = 7)**
- Imposed plan: if the season has `PitStopStrategies` and an entry at the **driver's name**, the value is a string: its 1st character gives `N` ("1", "2", "3", any other → 4); characters 2 and 3 are ignored; the rest is the list of the `N` laps separated by commas (e.g. `"2, 20,45"`). The lap that follows the last one read is `L`.
  - Each lap read is divided by `M_f` and truncated: `s_i ← trunc(s_i / M_f)`.
  - The first stop such that `s_i > L − 5` cuts the plan: `N ← i`, and `s_i … s_4 ← L`.
  - For `i < N`: `e_i = (s_{i+1} − s_i) · q` (no margin here).
- Without an imposed plan, `N` is not rewritten (it keeps the previous value, without useful effect because all the `s_i = L`): the behaviour is "a single stint to the end", the stops come from the fuel / tyre / damage rules.
- If `M_f = 0` **and** `M_t = 0`: `N = 0`, `s₀ = L`.
- Flag 8 set on record `N` (without effect in a race).

**Test day (S = 0)**: in learning mode, `N = 0` and `s₀ = 999 999` (never comes in by plan). Otherwise, as practice 1/2.

**Practice 1, 2 and warm-up (S = 1, 2, 6)**: `N` = 3 or 4 (heads or tails). The outings last each an integer number drawn uniformly in 3…7 laps; `s_i` is the cumulative sum (`s₀ = r₀`, `s₁ = r₀ + r₁`, …). Each planned stop carries flag 8. `e_i = (s_{i+1} − s_i + 2) · q`.

**Practice 3 and 4 (S = 3, 4)**: `N = 4` with probability 24/25, otherwise 3. `s_i = 11 + 12 i` (11, 23, 35, 47). Flag 8 everywhere. `e_i = (s_{i+1} − s_i + 2) · q` (that is 14 laps for an outing of 12).

**Qualifying (S = 5)**: `N = 1`, `s₀ = 3`, flag 8, `e₀ = 5 q`. (`s₁ = L`.)

**Starting fuel (all sessions)**
- `s₀` is raised to 1 if it is smaller.
- `E₀ = (s₀ + 2) · q`, then `E₀ = 1,0` if `M_f = 0`, then `E₀ = min(E₀, C)`.
- If the HDV has `Rules = 1` and the session is not the test day: `E₀ = C`.
- The fuel is **set** to `E₀` (not the `FuelSetting` of the setup).

Consequence of the default values: in a race without a season, `E₀ = min(C, (L + 2) q)` → full tank as soon as the race goes beyond one tank; in qualifying, 5 laps; in practice, the first outing + 2 laps.

### 3.3 Compound at the start

Wanted category: "dry" (2); if the wetness of the track `h ≥ 0,25`, "rain" (6).
Classification of the compounds by **exact name, without case**: `Dry` → 2, `Intermediate Compound` → 5, `Wet Compound` → 6, `Monsoon Compound` → 7, any other name → 1.
The AI takes the **last** compound of the brand whose category is the wanted one; if there is none, the compound of index 0. The 4 wheels receive this compound **new** (wear set back to 1).
(In the original TBCs the names are mostly "Soft/Medium/Hard": most cars therefore start on compound 0.)

Wear threshold: for each wheel, `AIPitThreshold` of the compound fitted (front left, front right, rear left, rear right), 0.85 if there is no compound.

### 3.4 Decision to come in at the crossing of the line (at `t_line + 2 s`)

Nothing is evaluated if the car has already chosen the pit lane. Then, in this order:

**a) Queue of the pit group.** If a pit team-mate is in the stop state "requested" (1), the car **decides nothing at this crossing** (it will let its team-mate go first; new chance at the next lap). (Made precise on 23 November 2026, §17: the team-mates are every car of the list with the same pit index, the player's car included, whether the player or the AI drives it; only state 1 holds the decision, not a car in the lane, being served or standing at the stall.)

**b) Fuel rule (all the cars, including the player's car driven by the AI).**
Let `m` = number of pit team-mates whose fuel laps are **lower than or equal to** its own. (Each counted with its own laps per litre, whatever its state, in its garage included: §17.2.) The car comes in if

  f ≤ m + 2  and  f < R.

A car alone therefore decides as soon as `F·k < 3,2` estimated laps; as the decision falls just after the line, it arrives at the pit with about 2.2 laps of fuel (in the sense of `k`). In a group, the one that has the most fuel comes in first, and each car sees its threshold raised by as many notches as there are less loaded team-mates: the stops are shifted by one lap per team-mate.

The following rules do **not** apply to the player's car.

**c) Plan.** Let `s_j` be the lap of the current stint (in qualifying `s_j − 1` is taken). If `s_j ≤ n` → comes in.

**d) End of the car's race.** Finish status 1 (chequered flag received) or 3 (disqualified) → comes in.

**e) Tyres.** `worn` is true if **one** wheel has `g_r` < its `AIPitThreshold`.

**f) Damage and window.**
- Without a window: comes in if the mechanical state is 1, or if `worn`.
- With a window `W` (in laps since the last stop, `Δ = n − n₀`):
  - the mechanical state 1 counts only if `Δ < W − 5`;
  - comes in if (`f < R` **and** `Δ ≥ W − 1`), or if `worn`, or if the previous damage condition is true.

**g)** If `Y = 4` (pits open under yellow): decision under yellow (§3.5).

### 3.5 Decision under the yellow flag (pits open)

Evaluated at each crossing of the line as long as `Y = 4`, and for the whole grid at the moment when `Y` goes to 3 or to 4. Does not concern the player's car, nor a car that has already chosen the pit lane. Comes in if one of the following conditions is true:

1. finish status 1 or 3; mechanical state 1;
2. without a window: mean of the 4 `g_r` < **0.815**; with a window: `Δ ≥ ⌊W / 2⌋ − 1`;
3. in a race only, with `D = R − f` and `T` (laps of a full tank): `f < R` and ( `⌊(D + 1)/T⌋ > ⌊D/T⌋` or `f < 2` ) — in other words the next lap would make it cross a multiple of a full tank, or fewer than 2 laps of fuel remain;
4. `f < R` and `R < C · k − 0,2`: a full tank now is enough to finish ("splash" under yellow).

Remark: in `Y = 3` (pits reserved to the leader's lap) the request is not blocked on the AI side.

### 3.6 Checks every 5 s

- DNF status and speed < 1 m/s → the car passes to the state "in the garage" (end of the session for it).
- **Stop on the track**: if (mechanical state 2) or (fuel ≤ 0.001) or (fewer than 4 wheels) → the car stops and parks at the nearest edge. A timer is set at `t + 120 s`.
  - Outside a race, as soon as its speed is < 1 m/s: the fuel of the stint is recomputed as at a stop (§3.8), the fuel is set to `clamp(e_j, 1, C)`, the stop is accounted for (`n₀ ← n`, `j ← j + 1`), the car is **put back in its garage** and passes to the terminal parked state: it does not come out again in the session.
  - In a race: the car stays stopped (retirement).
- **Mechanical problem**: mechanical state 1 **and** mechanical problem indicator **and** `n + 2 < L` → stop request. (In a race this stop ends in a retirement, §3.8.)

(The same tick does other things outside the pits: §3.11.)

### 3.7 Stop request (common to all the rules)

The request is **ignored** if: the car is already heading for the pits or is in the lane; it is already driving on the branch of the pit lane; or `Y = 2` (pits closed).
Otherwise: the stop state passes to 1 (only from 0 or 4; each change of stop state is time-stamped), the car aims at the "pit lane" branch, and its driving state becomes "towards the pits" (or "towards the pits under caution" if it was already following the safety car; a particular driving state, not identified, keeps its state).
A request left at 1 for more than `Preparation[0]` seconds (150 s by default) falls back to 0.

### 3.8 At the stall: what is done

**Fuel to put in** (computation done at the arrival, at the current stint index `j`):
- non-final stint (`j + 1 ≤ N`): `τ = s_{j+1} − n + 1,5`;
- final stint in a race: `τ = L − n + 1,5`; if the finish status is 0, the stint index **will not** be incremented (it stays on the last stint);
- final stint outside a race: `τ = s_j − n`;
- `τ` is bounded to [3; 9000] laps; `e_j = τ · q`;
- the value is put into the **fuel menu** of the car: notch `= round((e_j − min) / step)` bounded to [0; count − 1]; the effective target is therefore `min + notch × step` (at most `C`).
  - With `Relative Fuel Strategy = 1` the target becomes `F + min + notch × step`, bounded to [1; C] (the AI then loads too much: it computes a total, the menu adds it).
  - If `F` ≥ target: nothing is removed in qualifying and in a race; in practice / test / warm-up the fuel is **brought back** to the target.

**Retirement at the pit (race)**: if, at the arrival, the mechanical problem indicator is set or an engine failure counter is non-zero → engine cut, the stop becomes final (the planned lap of the current stint is replaced by `n`). A car that arrives with a finish status ≠ 0 or `n ≥ L` is in the same case. A final stop lasts **0 s**, the car passes to the terminal parked state, the retirement event is recorded, and it does not come out again.

**Final stop outside a race**: if the current stint carries flag 8 (end of outing), the service lasts **0 s** and the car goes back to the garage (§3.10). Otherwise (last practice outing ended by lack of fuel), normal service then back to the garage.

**Normal service** (same mechanism as the player; the AI has no preparation delay) — what is done depends on the pit menu of the car, initialised from its setup:
- **fuel** as above;
- **tyres**: by default each group of tyres allowed by `[PITMENU]` is set to "change to the compound of the setup" → the 4 tyres are changed at each stop, new (wear 1, wear grip `WearGrip(1)`). With `Smart Pitcrew`, a punctured tyre (grip < 0.05) or a torn-off one is changed even if it was not requested;
- **damage**: according to the option `Damage` of the menu (bodywork, then suspension and torn-off wheels); the repair sets the mechanical state 1 back to 0 and attaches the wheels again;
- a pending stop/go penalty is served and its time is added (without service if `StopGoSimultaneous = 0`).

**Duration of the service** (u, v: pseudo-random draws, u ∈ [0,1), v presumed in [−1,1]):
- Fuel (if the target goes beyond `F`): `B_e = (target − F)/FuelTime[0] + FuelTime[2] + FuelTime[3] + u·FuelTime[1]`. Concurrent share `FuelTime[4] · B_e`, sequential share `(1 − FuelTime[4]) · B_e`. The flow starts at `t₀ + FuelTime[2] + u·FuelTime[1]` and the fuel climbs by `FuelTime[0]` L/s up to the target.
- Tyres: for each wheel changed, `d_r = TireTime[2] · w_r⁴` with `w_r = asin(v_r)/π + 0,5`; `B_p = max_r d_r + (TireTime[0] if ≤ 2 tyres, otherwise TireTime[1])`. Concurrent candidate `1,0 + TireTime[3] · B_p`, sequential share `(1 − TireTime[3]) · B_p`.
- Damage: `B_d` = aero time `DamageTime[0]`, raised to `FrontWingTime[1]` / `RearWingTime[1]` if a wing is torn off, and, in option 2, to `DamageTime[2] × severity` (severity 1 if a wheel is missing); plus `u·DamageTime[1]`. Concurrent `DamageTime[3] · B_d`, sequential the rest.
- Other items changed (wings, wedges, radiator, pressures, springs…): their fixed time, as concurrent.
- **Duration = max(concurrent candidates) + sum of the sequential shares.**

**End of the service**: fuel set exactly to the target; stop state 4; duration recorded; then the accounting:
- `n₀ ← n`;
- `j ← j + 1` except in the case "final stint of a race";
- in a race the garage delay is set to 0;
- continuation according to the session (§3.9 / §3.10).

### 3.9 After the stop in a race: leaving the stall

The car waits at the stall as long as another car is arriving **behind it in the pit lane**: distance along the lane in ]−55 m; 0[, speed > 2 m/s, and this car is not itself immobilised at the garage. As soon as the lane is free, it leaves (manoeuvre of exit from the stall), the speed target of the lane is the limiter, then at the exit of the lane it takes again the state "race" (or "follow the safety car" if `Y` ≥ 2). No other explicit queue at the stall: the sharing out in the group comes from §3.4 a) and b).

### 3.10 Outside a race: outings, returns, garage

**At the change to green** (phase 5) in practice / qualifying / warm-up / test (without learning): the car is "in the garage, waiting" with a zero delay.

**Return to the garage after a stop**: in practice, test and warm-up, each stop sends the car back **into its garage** (teleported to the garage place), and it cannot come out again before `t + 180 s` (set at the computation of the fuel). In qualifying, the car is also brought back to its garage place; if `L > n + 2` it waits (≥ 180 s) then may come out again, otherwise its session is finished (terminal parked state).

**End of the outings**: when the stint index goes beyond `N` (`j > N`), the car stays in the garage until the next session. A retirement (status 2) too.
Typical course in practice 1/2: 3 or 4 outings of 3 to 7 laps, then a last outing without a planned lap that lasts until the fuel rule makes it come in (full tank loaded), then final garage.
Qualifying: outing 1 = out lap + about 2 laps (comes in when `n ≥ 2`), garage ≥ 180 s, outing 2 until `n ≥ L − 1` if the qualifying is limited in laps.

**End of the session** (phase 8): at the next crossing of the line (+2 s), stop request.

**Permission to leave the garage** (tested when the delay has run out, then every 4 s):
1. refused if a car is arriving in the pit lane (same test 55 m / 2 m/s as in §3.9);
2. refused if `L ≤ n + 2`;
3. progress of the session `p = (t − t_d) / min(t_f − t_d, 3600 s)` (denominator ≥ 1);
4. if `p ≥ 0,75`: **immediate** exit if the last exit allowed (all cars together) dates from more than 18 s ago; the next one is then pushed back to `t + 18 s`. Otherwise it continues at point 5 with a factor 1;
5. otherwise the game computes a desire factor (table below) and a "track availability" `a = max(0,01 ; 1 − n_track / 11)` in practice 3, 4 and qualifying, `1 − n_track / 14` elsewhere (`n_track` = cars on the track, outside the pit lane); the exit is certain if `0,25 · min(t_f − t_d, 1300) / (18 · factor · a) < 1` and the spacing of 18 s is respected; otherwise it has **one chance in 40** at each test (that is on average ~160 s of waiting), and this draw does not look at the spacing of 18 s (it pushes it back when it succeeds).

| Progress | Condition | Factor |
|---|---|---|
| p < 0.25 | `n < 0,35 × final planned lap` | 0.25 if stall index < 4; 0.70 if 4–7; 0.85 if ≥ 8 |
| p < 0.25 | otherwise | 0.8 if a > 0.8; 0.1 if 0.4 < a ≤ 0.8; 0.01 otherwise |
| 0.25 ≤ p < 0.5 | `n < 0,7 × final planned lap` | 0.66 if index ≥ 4, otherwise 0.40 |
| 0.25 ≤ p < 0.5 | otherwise | 0.8 / 0.2 / 0.01 (same thresholds of `a`) |
| 0.5 ≤ p < 0.75 | `n < 0,5 × final planned lap` | 1.0 |
| 0.5 ≤ p < 0.75 | otherwise | `need / left` if `left ≥ need`, otherwise 1; `need = max(360 s, (final planned lap − n) × lap time)`, `left = min(t_f, t_d + 7200) − t` |

The "final planned lap" is `s_{N−1}` (or `s₀` if `N = 0`).
With a session of more than ~72 s the first inequality is never true: in practice, before 75 % of the session the exit is **a 1/40 draw every 4 s**, and in the last quarter the cars go out one after the other every 18 s.

At the exit: manoeuvre from the stall if the car is nearer to it than to the garage (or if `Y ≥ 2`), otherwise exit from the garage, then pit lane up to the track.

### 3.11 Other behaviours of the same block (outside the pits, for the record)

- Every 360 s (if a global integer setting, of meaning not established, is more than 1): the preferred line of the car is drawn again at random among {dry (r = 0), inside (r = 1), outside (r = 2), offset outside (r ≥ 3)}, `r` uniform in 0…number of options.
- Every 5 s: the "memory" of each opponent decreases: ×0.9 if ≥ 8, −0.2 if between 4 and 8, −0.1 otherwise.
- Every 5 s in a race: variation of performance (`sub_42D820`) — in the lead the performance goes down by 0.01 per tick down to base − 0.05; behind it goes up to min(1, base + 0.02); random "dips" of probability `((N_v − active dips)/N_v)² · ((N_v − place)/N_v)² × 50/1000` per tick. Belongs to the talent / pace block.

---

## 4. Outputs

- Starting fuel set, compound fitted (4 new tyres).
- Plan of the session `{N, s_i, e_i, flags}`, window `W`, `n₀`, `j`.
- Stop requests (stop state 1) and choice of the "pit lane" branch; driving state "towards the pits".
- Target of the fuel menu; duration of the service; final fuel; new tyres; repair.
- Garage delays (120 s, 180 s, 4 s, 18 s global), "in the garage" states, retirement recorded.
- Teleport to the garage (outside a race); exit from the garage / from the stall.

---

## 5. Comparison with `game/ai.c`

(Corrected on 22 November 2026: the port before the porting of this note, line numbers included, kept as history; the verdicts were not checked again one by one. Since, `ai.c` reads the plan and its keys (`PitStopStrategies`, `PitWindow`), the tyre threshold `AIPitThreshold`, the yellow's rule (0.815), the session's compound by the wetness (`phys_ai_session_tyres`), the practice outings, the exit's traffic test (55 m), and the fuel strategy is aligned with this note (manual "AI: ported blocks", **Pit strategy**; the checks every 5 s; the end of a session outside a race, §10.7).)

| Subject | rFactor | ai.c | Verdict |
|---|---|---|---|
| AI consumption | `a × g_AI × FuelConsumption × M_f × s^0,25` | l. 616–618: HDV `AIFuelMult` if **≥ 0**, otherwise PLR (default 1.0); applied to the loss of fuel l. 1842–1845 | **Different**: the PC requires `> 0`; missing `AIFuelMult` of the GDB, `M_f`, and `s^0,25` (bit 4 of `AI Power Calibration`) |
| Starting fuel | `(s₀ + 2) q`, bounded to `C`; full if `Rules=1`; 1 L if `M_f = 0` | l. 1048–1049: fuel of the setup (`phys_fuel()`) | **Missing** |
| Starting compound | "Dry" / "Wet Compound" if wetness ≥ 0.25, otherwise compound 0 | no choice | **Missing** |
| Fuel laps | `trunc(F·k − 0,2)`, `k` = player estimate (FuelUse, FuelEstimate, PlayerFuelMult) | last lap measured (`last_burn`), l. 1097–1099 | **Different** |
| Fuel threshold for coming in | `f ≤ 2 + m` and `f < R`, at `t_line + 2 s` | `F < consumption of the last lap` (margin 1 lap), at the line, l. 1099; safety net `F < 0,3` l. 1696 | **Different** (the PC keeps 2 laps, shifted per team-mate) |
| Queue of the pit group | decision skipped if a team-mate has a request in progress; shift `+m` | `claim_garage` l. 679–697 puts one car per pit when possible; no rule | **Missing** (rare in the port as long as there are enough pits) |
| Plan / `PitStopStrategies` / `PitWindow` | §3.2, §3.4 c) f) | — | **Missing** (without effect with the original content) |
| Tyre wear | one wheel `g_r < AIPitThreshold` (0.85) | — | **Missing** (also depends on the AI wear model) |
| Damage / failure | state 1 → comes in; mechanical problem → comes in and retires; state 2 / without fuel / wheel lost → stop on the track | — | **Missing** |
| Under yellow | §3.5 (0.815, window/2, multiple of a full tank, splash) | — | **Missing** |
| Pits closed | request refused if `Y = 2` | exit held if the exit is closed (l. 1143, 1675, 1753, 1836); no refusal of entry | **Partial** |
| Fuel put in | target of the stint (`τ` + 1.5 laps, ≥ 3 laps), at the notch of the menu, ≤ C | full tank `g_cap`, l. 1714–1718 | **Different** |
| Duration | §3.8: rate, random, insertion, removal, concurrent share; tyres; damage | l. 1104–1106: `(C − F)/FuelTime[0] + FuelTime[2] + FuelTime[3]`; default rate 8.0 l. 668/671 | **Partial** (PC default 12.0; missing `FuelTime[1]`, `FuelTime[4]`, tyres 5.5 s minimum, `TireTime[2]`, damage) |
| Tyres at the pit | 4 new ones at each stop | — | **Missing** |
| Exit from the stall | waits if a car is arriving less than 55 m behind (> 2 m/s) | leaves at `stop_until` if the exit is open, l. 1673–1694 | **Missing** (the traffic test) |
| Chequered flag / end of the session | comes in at the next crossing (phase 8 or status 1) | — | **Missing** |
| Practice: outings | 3–4 outings of 3–7 laps (or 11/12 in P3/P4), return to the garage, ≥ 180 s, 1/40 draw every 4 s, 18 s gap at the end of the session | a single outing, queue of 0.8 s at the opening, l. 1050, 1654–1671; no return to the garage | **Different** |
| Qualifying | 2 short outings (5 laps of fuel) | as the practice | **Missing** |
| Addition of laps in a race | shifts the remaining `s_i` | — | **Missing** (without a plan, without effect) |

Already right: entry through the branch `pit_to` (l. 1131–1137), stop at the stall (l. 1103–1119), limiter of the lane, wait at the exit light, rate `FuelTime[0]` and insertion / removal time.

---

## 6. Advised order of implementation

1. **Base quantities**: `q`, `k`, `f`, `T` (§3.1) with the AIW key `FuelUse`, HDV `FuelEstimate`/`FuelConsumption`/`AIFuelMult`/`Rules`, GDB `AIFuelMult`/`PlayerFuelMult`, `M_f`, and `s^0,25`. Correct the condition `> 0` on `AIFuelMult`.
2. **Starting fuel** and **fuel threshold** (2 laps, at `t_line + 2 s`); **fuel put in = τ × q** at the notch of the menu; pit exit with the traffic test of 55 m. It is the visible heart in a race.
3. Complete **duration of the service** (random, concurrent share, tyres) and **4 new tyres** at each stop.
4. **Pit group** (rule `m`, skip if a request is in progress) — only if the port shares pits.
5. **Outside a race**: plan of practice / qualifying, return to the garage + 180 s, exit scheduler (1/40 every 4 s; 18 s at the end of the session), coming in at phase 8.
6. **Tyres** (`AIPitThreshold` on the wear grip) — after the AI wear model (`AIWear × AITireWear × M_t`, other block).
7. **Cautions** (§3.5) — when the port handles `Y` 3/4.
8. **Damage / failures** (states 1/2, retirement at the pit, stop on the track, teleport in practice) — after the simulation of the failures.
9. **Season** (`PitWindow`, `PitStopStrategies`, rain compound) — last, no original content uses it.

---

## 7. Uncertainties

1. **`k` uses `PlayerFuelMult`**, not the AI multipliers: it is what the code shows (same field as the player estimate). The AI therefore counts its fuel laps with a consumption slightly different from its real consumption; to be reproduced as it is.
2. **`DelayPitCrewLoad`** (AIW, integer, default 0) is read but I found **no reader** in the strategy nor elsewhere by direct address. Probably the deferred loading of the pit crew models (graphics). Do nothing with it on the AI side.
3. **Rounding of the fuel notch** (`sub_481B70`) assumed "to the nearest".
4. **Random tables**: two tables of 256 draws walked through by a shared 8-bit index; one is used as [0,1), the other through `asin` so presumed in [−1,1]. The port may use its own generator.
5. **Option `Damage` of the AI's menu**: default value of the selection not found (the number of options comes from the HDV); `Smart Pitcrew` covers at least the tyres. Check in the game whether a damaged AI repairs the suspension.
6. **Compound at the pit**: the menu takes the compound of the **setup**, not the one chosen for the rain at the start; I did not see a new choice of "rain" at the stop.
7. **Penalties**: no AI stop request tied to a penalty was found; a pending stop/go is only served if the car stops. To be checked (risk of disqualification of the AIs, which then come in by the rule "status 3").
8. **`L` in a timed session**: value "very large" assumed (the code compares with 0x3FFFFFFF elsewhere). The rules `f < R`, `L ≤ n + 2`, `s_N = L` depend on it.
9. **`N` in a race without a plan**: not rewritten, inherited from the previous session; without an effect found on the fuel or the decisions, but to be set to 0 in the port.
10. **Exact order of the driving states** (towards the pits, lane, stall manoeuvre, garage): only skimmed; the port already has its own machine `ST_*`.
11. **"Severity" coefficient of the damage** on the AI side: 1 if a wheel is missing, otherwise depends on a physical field whose meaning is not established.
12. The desire factors of the table of §3.10 have an effect only for sessions of less than ~72 s: the rule is faithful to the code, but looks like an original defect; do not "correct" it.
13. The terminal parked state can be restarted by a change of phase towards the green (case of the restarts in a race): edge behaviour not checked.
14. The two constants "120 s" (car stopped on the track) and "4 s" (timer set after each stop) are delays of which I did not follow all the readers; only those described in §3.10 have an established effect on the pits.

---

## 8. Pit crew, lane agents, ground outline, jacks, menu and drivers (16 November 2026, copy `p2_3`)

Reading of the exe (module `pitcrew.cpp`, `sub_55BDB0` to `sub_563750`, and `onscreen.cpp`), clean-room: nothing is copied, the `sub_…` and offsets are only landmarks. Certainty: **H** high (read directly), **M** medium (deduced from several readings), **B** low.

### 8.1 Pit object of a car [H]

Each vehicle carries a pit object at +0x1FB8 (8120). In it are found:
- the vehicle and the index of its stall;
- the crew shown (pointer), the "normal" crew, the "10 s" crew and the lane agent;
- the 28 lines of the menu (records of 64 bytes from +44: choice, choice set on the car, availability, lock, text of the value, then the minimum and the step of the range);
- the `[PITMENU]` parameters of the HDV (at +1824: availabilities per line, `StopGoSimultaneous` +28, `PressureOnTheFly` +29, `DamagedTiresOnly` +30, `CompoundRestrictions` +32, then the times `Preparation`, `FuelTime`, `TireTime`, `FenderFlareTime`, `FrontWingTime`, `RearWingTime`, `DriverTime`, `WedgeTime`, `RadiatorTime`, `TrackBarTime`, `PressureTime`, `SpringRubberTime`, `DamageTime`);
- the stop state (+2020: 0 nothing, 1 requested, 2 in the lane towards the stall, 3 service, 4 finished) and its time (+2024);
- the timings of the service (start +2052, end +2056, start of the jacks +2200, end of the jacks +2204).

Defaults of the times when the HDV does not give them (`sub_55DCE0`):
- `Preparation` 150; 25; 0.5; 4.5.
- `FuelTime` 12; 2; 1; 0.5; 1.
- `TireTime` 5.5; 5.5; 2; 1.
- `FenderFlareTime` 3.5.
- `FrontWingTime` 8; 8. `RearWingTime` 8; 33.
- `DriverTime` 11; 1.5; 4; 1.
- `WedgeTime` 3.5. `RadiatorTime` 5. `TrackBarTime` 3.5. `PressureTime` 2.5. `SpringRubberTime` 3.
- `DamageTime` 8.5; 1; 90; 1.

### 8.2 Pit crew: what is loaded (`sub_5626D0`, `sub_55D390`, `sub_55D280`) [H]

**For whom.** The crew is created only for the local player's car, driven by the player or by the AI (control type neither −1 nor 2 = remote), outside a dedicated server. The branch "all the cars" asks for `Pitcrew Detail` ≥ 3, out of reach: the key is bounded to 0..2 (default 1, `dword_754A88`). The AIs therefore never have a crew.

**Files.** `PitsDir` (`GAMEDATA\SCRIPTS\`, without its final slash) becomes a search folder. The game then opens:
- `TEAM.MAS` and `PITS.MAS`;
- `CDB.MAS` and `CMAPS.MAS` of `VehiclesDir`;
- for each script, its folder and `PITANIMS.MAS`.
It closes them again after the creation.

On the installation, only `pits.mas` (`GameData\Scripts`) and `cmaps.mas` (`GameData\Vehicles`) exist. The archives of a track (among them `commonmaps.mas`, which also has a `STARTBOX.GMT` of 6.9 KB, a frame `fade.tga` with 4 pictures) are closed again at the end of the loading of the scene: `sub_5BEF80` opens and `sub_5BF1D0` closes, called together by `sub_4BAF80` and `sub_590A50`. It is therefore the `STARTBOX.GMT` of `pits.mas` that serves [M+].

**Two crews.** Two crew objects are made:
- the "10 s" crew: script `10SEC\PITCREW.SCR`, instance `PITCREW10SEC%02d`;
- the normal crew: script `LEFT\PITCREW.SCR` if the AIW has `LeftHandedPits`, otherwise `NORMAL\PITCREW.SCR`, instance `PITCREWNORMAL%02d`.
The number `%02d` is the index of the stall of the car (+23852).

**Content.** The content of the scripts is not read. The three installed `pitcrew.scr` describe besides only one actor "Pit box" (`Startbox.gmt`). Each crew is an instance of **`STARTBOX.GMT`**, refused with "Sorry, could not create pitcrew because we couldn't find mesh STARTBOX.GMT (used as a parent instance)" if the mesh is missing.

It is added to the scene only with **`Pitcrew Detail` ≥ 2** (`sub_55D280`, first mesh of the instance). The player's profile `xfg` has 2; the game's default is 1, and with it the crew is not drawn.

**The installed mesh.** It is encrypted in `pits.mas`, with 5 primitives and about 2,850 triangles:
- material `PIT_GUY` (`PIT_CREW.DDS`, `_S`, `_B`, 12 stages): two groups of standing mechanics, x −2.8 to −1.8 m and +1.4 to +2.5 m on either side of the axis, z −2.95 to −1.9 m;
- `IN` (a sign held on the left);
- `BLACK`;
- `CABLE_SUIT` (colour key);
- `SHADOW`: a shadow as a quad on the ground, at y −0.42.

**The rest does not exist on the installation.** No actor is created (the table of the actors stays empty). No animation is read: `sub_55BE70` opens no file, and no `.ANM` or `PITANIMS.MAS` is installed. The lists of tyres that `sub_55EDA0` builds from the GEN of the car (`LFTIRE`… with `LODIn` / `LODOut` chosen by `Pitcrew Detail`: distances 3 / 2 / 1 / 0) are read by nothing.

Consequences:
- the crew is **motionless**;
- `sub_55C260` returns 0 (no actor), so the sound started at the end of the service (`sub_449E00(1)`) and that of the start (`sub_58D060`) never play [H].

### 8.3 Crew: where and when (`sub_55C170`, `sub_562B80`, `sub_55E6E0`, `sub_55E700`) [H]

**Pose.** It is placed on the stall of the car (`sub_482E30`: position and angles of the stall, or `[AUX]` 1 for the safety car):
- origin = stall + R·(0; 0.4; 2.1), R being the rotation of the stall;
- same orientation as the stall.
The ground of the model (y −0.42) thus falls 2 cm under the frame, and the two groups frame the front of the stopped car.

**Visibility.** It changes at each change of the stop state (`sub_562E30` then `sub_562B80`):
- state 1 (requested) or 2 (entry into the lane): the crew is shown and placed again on the stall;
- state 0: it is hidden;
- states 3 and 4: nothing changes, it stays shown until the return to 0 (exit from the lane `sub_560490`, abandonment of the request after `Preparation[0]`, putting back in the garage `sub_47FA60` / `sub_55E1A0`).

**Normal or "10 s".** The menu chooses:
- `sub_55E700(1)` (stop/go penalty set by `sub_467600` / `sub_467980`): the "10 s" crew;
- `sub_55E700(0)` (at the filling of the menu): the normal crew.
The crew is not changed during the service (state 3 started) nor at state 4. The two models being the same file, the difference does not show [M on the "stop/go" meaning].

### 8.4 Lane agent (`sub_55E670`, `sub_55D050`, `sub_55C870`, `sub_55E270`, `sub_4BC3B0`) [H unless stated]

**Creation.** For the player's car only, at the same time as the crew: two instances,
- `PitDirLeft%03d` with `TRACKWORKERLEFT.GMT`,
- `PitDirRight%03d` with `TRACKWORKERRIGHT.GMT`,
the number being the index of the stall. They are added to the scene with `Pitcrew Detail` ≥ 1.

The animations `HOLDLEFT.ANM`, `WAVELEFT.ANM`, `HOLDRIGHT.ANM`, `WAVERIGHT.ANM` are declared but never read (§8.2): their lengths stay 0, and the agent is motionless.

**Pose** (`sub_55C870`):
1. Start from the player's garage place (`sub_482E80`: position and angles).
2. Take the nearest AIW point of the lane: the point of branch 0, otherwise the nearest one of the lane (`sub_41B170`), which must be a lane point (+440 = 1). Otherwise, no agent.
3. d = direction from the point to its next one; f = the front of the garage place (−z of its rotation).
4. If |d·f| > 0.8 (garage along the axis of the lane), no agent.
5. Otherwise, the left agent if (f × d)ᵧ ≤ 0, the right agent otherwise.
6. Place:
   - along the lane, that of the garage;
   - across, s = ¼ of the lateral gap from the garage to the line (lateral vector of the point, +64..+72), raised to ±2.25 m at least, on the side of the garage;
   - plus 0.05 × two draws of the game in x and in z.
7. If s < 0, d is turned round. The heading is atan2 of d, plus 0.05 × a draw.
8. The height is that of the ground under this point (cast downwards of 8 m).
The two other instances are hidden.

**States** (+260):
- 0: hidden;
- 1: "hold", shown, clock at 0;
- 2: "wave", shown, clock that advances by dt at each frame (`sub_55C740`).

**Transitions:**
- **Taking the wheel in the garage** (`sub_4BC3B0`, button of the monitor): if the car is in the lane (+10152), state 1; then pose. Before that `sub_480D90` → `sub_47FA60` has set the stop state to 4 (car in the garage) or to 0 (on the grid), and the agent to 0.
- **Once per second** (`dword_756C20 % 360`, steps of 1/360 s) when the stop state is 4 (`sub_563750` → `sub_55E270`):
  - each other car that is in the lane is looked at; with p the position along d, t = (p_me − p_it) / (its speed along d);
  - if 0 < t < 5.5 s, "car arriving";
  - without a car arriving and with the value +0x317C of the vehicle > 0 (its limit rpm, set by `sub_5A1630` [M]: always true), the state passes from 1 to 2;
  - with a car arriving, it passes from 2 to 1;
  - an agent in state 0 does not change.
- **Exit from the lane** (`sub_560490`): state 0.

The agent therefore appears only at the exit from the garage. After a stop at the stall, it stays hidden (the previous exit from the lane set it to 0).

### 8.5 The car held near the garage (`sub_57BE30`, addition to `spec_aides` §7.4 and `spec_annexes_physique` §8.2) [H]

Player in full physics, stop state 4, the agent existing. The car is **held** (throttle 0, brake 1) if the two following conditions are true:
- its garage place is less than 1 m from its AIW point;
- the agent is not in state 2 with a clock beyond its length + 0.1 s. Its length is 0 for want of an animation: the car leaves 0.1 s after the agent's signal.

In state 0 or 1, the car stays held. The rule is in the Autopit block of state 4 (`sub_57BE30`, 0x57CF5F, after the test of the speed Vp of the offset towards the stall): without Autopit, the agent holds nothing.

### 8.6 Exit held at red (addition to `spec_annexes_physique` §8.1) [H]

The state object `dword_9D4C10` is the pit exit light. Its state 2 is the red, the one the port already sets (PORTING "Pit objects"). Its field +8 is the instance of the light `PitLightOut`. `dword_9D5934` is the instance `XPITOUT`.

Autopit, in the lane, exit light red:
- δ = (O − P)·dir, with P the centre of gravity, dir the direction of the line at the nearest point, and O the position of the instance (its origin), taken only if |O − P| < 100 m;
- with two objects, the smaller δ; without an object, 100;
- a = (δ + 10)/5 − |v|:
  - a ≥ 5: nothing;
  - δ < 10 or a < −5: throttle 0, brake 1;
  - a < 0: throttle 0, brake ≥ −0.2a;
  - otherwise, throttle = 0.2a.
The traffic of the lane loses its +9 m/s at red.

### 8.7 Ground outline (`Box Outline`, `onscreen.cpp`, `sub_4BAE20`, `sub_4BA220`) [H]

**Key.** `Box Outline` (PLR, `dword_7547F4`), default 16711680 (0xFF0000), bounds −1..0xFFFFFF: "whether to draw box on ground around pitstall and grid location when necessary; -1=off, 0-16777215=RGB color".

**When.** At each frame of the interface while driving (outside a dedicated server), for the player's car driven by the player (type 0), the key ≥ 0:
- **Grid slot** (`sub_4BA220(0)`, `sub_482DF0`):
  - in a race in phase 1 (reconnaissance);
  - or in a race in phase 3 (formation) with a start of type 1 (formation then standing start), at least 30 s after the start of the phase (`flt_9D4B24`, set at the change to phase 3);
  - and only as long as the car is not aligned (`sub_469F00(0, 0)`: not in the lane, less than 1 m/s, less than 2 m from the cell, at most 1.375 m forward, heading within acos 0.85).
- **Stall** (`sub_4BA220(1)`, `sub_482E30`): stop state 1 or 2.

**Shape**: four segments (`sub_5D7710`, list of lines of the colour of the key), around the frame of the place, raised by 0.025 m along its y axis:
- half-width = (x_max − x_min)/2 + 0.25 of the box of the vehicle (+2836..+2856);
- length = (z_max − z_min) + 0.25, from the frame towards +z of the place;
- vertices: frame ± half-width·x, then the same + length·z.

### 8.8 Jacks (`sub_563220`, `sub_56B0D0`, addition to `spec_annexes_physique` §7.1) [H]

**Own offset of each jack** (car + 0x2114 + 8j): it is written nowhere. No write by offset is found (`0x2114`, `0x210C` indexed: only the reading of `sub_56B0D0`), nor by absolute address in the player's object (`dbl_B1AF30` + 0x2114..0x212C). It is therefore **0**.

The y anchor of a point is thus: ground under the point + lift + m·g/(4 × 160,000), with g/(4 × 160,000) = 1.5328125·10⁻⁵.

**Schedule of the lifts.** T = start of the service, A = `TireTime[0]`, B = `TireTime[1]`. A lift climbs from 0 to 0.096 m in 0.6 s, then stays at the top:
- the front pair (points 0 and 1): if `TIRES` or `F TIRES` were applied; climbs from T + 0.2 to T + 0.8; high until T + A;
- the rear pair (points 2 and 3): if `TIRES` or `R TIRES`; climbs from T + B + 1 − A to T + B + 1.6 − A; high until T + B;
- the left side (0 and 2): if `LF TIRES`, `FL TIRE` or `RL TIRE`; climbs from T + B + 0.6 − A to T + B + 1.2 − A; high until T + B;
- the right side (1 and 3): if `RT TIRES`, `FR TIRE` or `RR TIRE`; climbs from T + 0.6 to T + 1.2; high until T + A.
After the end of the jacks (T + preparation + the tyre part B_p), everything is at 0.

The flags of a line are set at the service when its compound is fitted. No jack without tyres changed.

### 8.9 Pit menu: values, locks, compounds (`sub_55EF40`, `sub_55F620`, `sub_55E030`, `sub_560670`, addition to `spec_hud` §8) [H]

**Filling from the setup** (`sub_55EF40`, at each preparation of the car):
- each line copies its range (minimum, step, count) and its notch from the setup; the "set" notch is worth the notch;
- the availability comes from `[PITMENU]`; an unavailable tyre line is set to 0;
- **locks** (the mask `dword_B237B8` of the free settings, that of `garage_adjust_mask`, 0x7FFFFFFF without a fixed setup or parc fermé):
  - the fuel is locked without bit 8;
  - the front wing without bit 0x40;
  - all the setting lines (fenders, rear wing, driver, wedge, radiator, Panhard bar, pressures, rubbers) as soon as the mask is not 0x7FFFFFFF.
  A locked line does not change with Inc / Dec.
- **Restriction of the compounds** (qualifying, warm-up, race, at the first filling): for each wheel without a held compound (vehicle +15796..+15808 = −1), the compound of the setup is held if it is not "rain" (`WetWeather`). It is the front compound for wheels 0-1 (and for all of them with bit 2 of `CompoundRestrictions`), the rear compound otherwise. The choice is noted in the stream of the results (event 0xB8xx).
- the tyre lines take the compound of the setup (front for `F TIRES`, rear for the others), otherwise option 1;
- the normal crew; stop/go and damage reset.

**Options of a tyre line** (`sub_55E030`):
- 0: "No Change".
- Restricted mode (`CompoundRestrictions` & 1, or bit 0x10 missing from the mask): the compounds of the TBC are walked in order.
  - A rain compound counts on a test day, warm-up and race, or once the track is wet.
  - A dry compound counts only if it is the held compound of the wheel of the line (`R TIRES` and `RL`: wheel 2; `FR`: 1; `RR`: 3; the others: 0), or if the wheel has none.
- Otherwise: option k is compound k − 1, all the compounds, without a rain filter.

**Values displayed** (`sub_55F620`):
- The differences are written "(−n)" / "(+n)" with the absolute value of the difference; a line at the set notch has no difference.
- Units: `Measurement Units` (`dword_755CCC`) gives metric or imperial.
- `STOP/GO`: "N/A" without a penalty, otherwise "Yes" / "No" and "(n Lap)" / "(n Laps)".
- `FUEL`:
  - value = notch·step + min;
  - imperial: × 0.264172, format `%4.1f`; metric: rounded;
  - "+" with `Relative Fuel Strategy`;
  - followed by "/n" laps when the estimate is known.
- tyres: the name of the compound (translated) or "No Change".
- fenders (`L` / `R FENDER`, `FLIP UP`):
  - with bit 0x80 of `GarageDisplayFlags`: the notch + 1;
  - otherwise the value × 100 (cm, `%.1f`) or × 39.37 (inches, `%.2f`), with the difference in value.
- front wing: the notch + 1, always.
- rear wing: the notch + 1 with bit 1 of `GarageDisplayFlags`, otherwise the rounded value. The difference is written "(%d)" without a forced sign for a decrease ("12 (-3)").
- `DRIVER`: the first 11 characters of the name of the chosen driver.
- `WEDGE`: "%.2f turns" ("turns" translated), without difference.
- radiator:
  - "N/A" with a single option;
  - the notch + 1 with bit 2 of `GarageDisplayFlags`;
  - otherwise 100 − value, rounded, "%d%%" and the difference in %.
- Panhard bar: value × 100 (cm, `%.1f`) or inches (`%.2f`).
- pressures: the rounded value (kPa) or × 0.145038 (psi, `%.1f`).
- rubbers: 0 at notch 0, otherwise value × 0.001; in imperial × 5.710147; rounded.
- `DAMAGE`: "N/A" with one option, otherwise "Do Not Repair", "Repair Body", "Repair All".

**Navigation** (`sub_55F570`, `sub_55F5D0`): a locked line does not move. The stop/go also changes the crew (`sub_55E6E0`).

### 8.10 Service: what changes on the car (`sub_560670`) [H]

The order of the shares stays that of `spec_stands` §3.8.

**Smart Pitcrew** (`byte_755960`): before the tyres, for each damaged wheel (`sub_596070`: wear grip < 0.05, or wheel detached for the player) that no line changes:
- the most precise available line that covers it is taken:
  - wheel 0: `FL`, then `F TIRES`, `LF TIRES`, `TIRES`;
  - wheel 1: `FR`, `F TIRES`, `RT TIRES`, `TIRES`;
  - wheel 2: `RL`, `R TIRES`, `LF TIRES`, `TIRES`;
  - wheel 3: `RR`, `R TIRES`, `RT TIRES`, `TIRES`;
- if this line is on "No Change", **the menu itself** passes to the option whose compound is that of the wheel (the choice stays in the menu).

With Smart Pitcrew, the stop/go dispenses from the service only when it is really served; without it, as soon as it is chosen (already ported).

**Tyres.** For each line 2..10 on a compound: the compound is looked for in the TBC, the jack flag of the line is set, then for each wheel of the line:
- with `DamagedTiresOnly`, only if the wheel is damaged;
- a new tyre **at the pressure of the pressure line of the wheel** (`sub_596010(w, 1, value)`);
- **the compound fitted on this wheel alone** (`sub_5A0870(w, compound)`).
A car can thus end with different compounds per wheel.

**Duration of the tyres.** The wheels drawn by `asin` (`spec_stands` §3.8) give B_p = max + `TireTime[0]` (≤ 2 wheels) or `TireTime[1]`:
- concurrent share: preparation + 1 + `TireTime[3]`·B_p;
- sequential share: (1 − `TireTime[3]`)·B_p;
- jacks from T to T + B_p + preparation.

**Settings.** For each setting line whose notch differs from the set notch:
- the value notch·step + min is written **on the car** (`sub_595FE0(index, value)`: fenders 10 and 11, front wing 28, rear 29, wedge 5, radiator 30, Panhard bar 15);
- the set notch ← the notch;
- concurrent share: the time of the item + preparation.
The pressures: only with `PressureOnTheFly` (`sub_596010(w, 1, v)`, `PressureTime`), otherwise with the tyre. The rubbers: `sub_596010(w, 5, v)`, 0 at notch 0, `SpringRubberTime`. The setup of the garage is not rewritten by these functions, which set the value on the car [M: `sub_5722A0` / `sub_569FE0` not read again in full].

**Driver** (line 15, if the choice differs from the set driver):
- duration = `DriverTime[0]` + draw·`DriverTime[1]` + x·`DriverTime[2]`, with x = `sub_5949E0` bounded to [0; 1] (a sum of positions of four points of the player's body, meaning not established [B]);
- concurrent share `DriverTime[3]`;
- then, outside multiplayer, `sub_47F770(new)` (§8.11), `sub_428B90` (talent of the driver);
- switch AI ↔ player according to the bit of the new driver in `AI Controls Driver`: bit set and player's car → AI; bit cleared and car under the AI → player.

**Repair**, as `spec_stands` §3.8; the event 0xA0xx is noted in the stream.

**Fuel of the next stop.** For the player's car, the fuel notch passes to the plan of the next stop (already ported).

**End of the service** (`sub_563220`):
- fuel set;
- "Pitted On Closed Pitlane";
- state 4, duration noted;
- jacks at 0.
**No message.** The only feedback is the sound of the crew, which never plays (§8.2).

"Go! Go! Go!" does not exist in the exe. The only string "GO!" (`sub_52D580`) is a change of driver on the network.

### 8.11 Drivers of a car (`sub_47D9D0`, `sub_47F770`, `sub_4DBF60`, `sub_48C600`) [H]

**Reading of the VEH.** The reader handles the file line by line. For each line that contains "Driver":
- the key `Driver` goes into the first of the 4 name boxes (64 characters each, vehicle +23304);
- then `Driver1` to `Driver4` go into boxes 0 to 3 (`Driver%d`).
`Driver1` therefore replaces `Driver`. The names follow in boxes 1 to 3.

**Number of drivers.** It is the number of non-empty names at the head.

**`DRIVER` line** of the menu: one choice per driver, which loops.

**Current driver** (+23564):
- at the start of the session, the player's car takes `Starting Driver` (PLR, 0..3 "Zero-based index", default 0);
- the switch to the AI according to `AI Controls Driver` is already ported.

**`sub_47F770(n)`**:
- if the name changes, in a session (`dword_9C8144` = 5), car not empty: line `DriverChange` in the stream of the results, `Slot=%d Vehicle="%s" Old="%s" New="%s"`, counter +1 (+23568, written `<NumDriverChanges>` in the results);
- then current driver ← n.

**Spinners** (`APP_SpinBox_AIControlsDriver`, gizmo 459, and `APP_SpinBox_StartingDriver`):
- `AI Controls Driver`: "None", "Driver 1"; with two drivers "Driver 2", "Drivers 1, 2"; with three, "Driver 3", "Drivers 1, 3", "Drivers 2, 3", "Drivers 1, 2, 3"; with four, the eight more up to "Drivers 1, 2, 3, 4" (the value is the bit field);
- `Starting Driver`: "Driver %d: <name>" per named driver.
No installed page of `UI.OSC` (nor that of RallyWorld) uses them: only a mod that named them would show them.

**Installed files.** 14 VEHs have `Driver1`; none has `Driver2`. A single driver everywhere: the `DRIVER` line has only one option and no change of driver is possible on the installation.

### 8.12 Season plan: effect [H]

`PitWindow` and `PitStopStrategies` (§3.2, §3.4 c, f, §3.5) act on the stop decisions of the AI and on the fuel of each stint (§3.8). There is nothing else (no display).

### 8.13 What remains uncertain

1. `sub_5949E0` (x of the driver change time): meaning [B]. Without effect on the installation (one driver per car).
2. The exact meaning of the "10 s" crew (stop/go) [M]: without visible effect (same model).
3. +0x317C = limit rpm [M]: always > 0, the condition of the agent holds.
4. The functions that set the values (`sub_5722A0`, `sub_569FE0`, `sub_5A0870`) are read again only for what they receive.
5. **View imposed at the service** (`sub_562CA0`). For the player without `No AI Control`, at the start of the service, the camera manager passes to mode 0x13 (stall on the left, `LeftHandedPits`) or to mode 0x12. The previous camera comes back 2 s before the end of the service (`sub_563220`), or outside state 3 (`sub_563750`), through `sub_439D70` (modes 16 to 19). Read again on 16 November 2026 (`spec_cameras.md` §7.1): the call to the manager is an empty function in 1.255, the view does not change; the cameras of the modes 0x12 and 0x13 (`LEFT_OF_PITS`, `RIGHT_OF_PITS`) are never seen.

## 9. Leaving the garage: the AI of the field and the player's car under the AI (18 November 2026, copy `p2_3`)

Completes §3.10 and `spec_garage` §1; the detail is in `spec_controle_ia` §13.

- **Before the green of a session outside a race** [H]: each placement (`sub_47FA60` → `sub_4304B0`) leaves all the cars in state 0; the handler of the states 0 to 4 (`sub_430FC0`) holds them (brake 1) and reads neither the exit light nor the exit permission. At the change of phase towards the green, an AI of the field passes to 13 (zero delay: first permission test of `sub_55D530` at once, then every 4 s, §3.10); the player's car under the AI does its reset again (`sub_42D560(-1)`: 6 hence 11 in its garage) and goes out. The exit light turns green at the same change of phase (`sub_488900`): no car goes out of the garage at red before the start of a session.
- **The garage rule of the reset** [H]: less than `GarageDepth` from the garage place, 11 only if the state of the phase is 6; in the lane, 9 only if the state is 6; otherwise the state of the phase stays (0: waiting on the spot).
- **The exit light** [H]: no function of the AI reads it (`spec_drapeaux_joueur` §3.13); the port makes its AIs of the field wait in the garage as long as the light is red (`ai.c`, `g_pit_open`): outside a race it is the same moment as the green of the session (same result before the start; checked, practice of Brianza_JR: the 9 AIs in the garage until 30 s, the first exits at 30.4 and 34.5 s). After the end of a session outside a race (phase 8, red light), an AI in 13 is held by nothing in the functions read (`sub_42C020` case 13, `sub_55D530`: exit every 18 s beyond 75 % of the session), whereas the port no longer lets it go out; what then happens in the game (the pit request of phase 8, `sub_4316E0` → `sub_4277C0`, does not aim at a car marked in the lane, +0x5988) was not followed to the end. [M]
- **Exit at red** (`sub_560490`) [H]: the mark "in the pits" is set by the placement in the garage (`sub_55E180`) and the entry into the lane (`sub_560290`); under the red, type 0 or 1, in a race status 3 (message and drive-through for type 0 only), outside a race the fine of type 0 only (`spec_penalites` §13).

Addition (same day, `g15.txt`, `g16.txt`): at the end time of a session outside a race, the machine of the phases (`sub_488900`) only passes to phase 8 (`sub_464AE0(8)`: no placement), sets the exit light to red (`sub_487B50(2)`) and calls `sub_483BC0(1)` (unrelated to the AI). An AI in 13 therefore keeps its test (`sub_42C020` case 13): without a remaining stint (`j > N`) it goes back to 0 in the garage; otherwise `sub_55D530` allows it (beyond 75 % of the session, one every 18 s), it goes out without looking at the light, and the pit request of phase 8 aims at it only after its first crossing of the line (`sub_4316E0`: infinite due time since the placement, set to 2 s after the line). Read so, AIs would still go out of the garage after the end of a practice session; the port no longer lets them go out (red light) and ends the session of an AI at its first stop after the end. To be confirmed in the real game before being ported (the user: a reading contradicted by the game is wrong). [M]

**Seen in the real game by the user (18 November 2026)**: after the end of a practice session, the AIs of the field **stay in the garage**. The reading above is therefore incomplete (another guard not found); the port, which holds them, does as the game does.

## 10. End of a session outside a race, last stint and service outside a race (18 November 2026, copy `p2_3`, outputs `e01.txt` to `e23.txt`)

**Seen in the real game by the user**: at the end of a practice session, the AIs still on the track finish their lap, take the pit lane and go back to their garage; those that were in the garage stay there. The port never had AIs on the track at the end (Brianza_JR, practice 1, 12 AIs: all in the garage from 3,120 s, the last one back at 3,370 s for an end at 3,630 s): the cause is the fuel of the last stint (§10.1), not the end of the session itself.

### 10.1 Fuel set at the arrival (`sub_4278F0`) [H]

- The plan (`sub_42B940`) first fills the **5 records**: lap = lap limit of the session, fuel 9,999.9, flags 0. Then practice 1, 2, warm-up and test day without learning: N = 3 or 4 records (cumulative sum of 3 to 7 laps), flag 8 on the records 0 to N − 1 only; practice 3 and 4: 11, 23, 35, 47, flag 8; qualifying: record 0 = 3 laps, flag 8; race: the strategy of the season, flag 8 on record N. **Record N keeps the lap limit and the flag 0.**
- At the arrival, with j the index of the stint: **j + 1 ≤ N** (non-final stint) → τ = lap(j + 1) − n + 1.5; otherwise (j = N) τ = L − n + 1.5 in a race (and, status 0, the index will not move), τ = lap(j) − n outside a race. τ bounded to [3; 9,000] laps, × q, set in the fuel menu (nearest notch, at most the tank).
- Without a lap limit, L is 0x7FFFFFFF (comparisons with 0x7FFFFFFF in `sub_53B020` and `sub_53B750`; `sub_55D530` refuses any exit when L ≤ n + 2: a small value would keep all the AIs in the garage during practice) [H].
- Consequences: the **last planned stop** of practice (j = N − 1) fills the tank (τ = L − n + 1.5 → 9,000 → the tank) for the **last outing**, which lasts until the fuel rule or the end of the session; the first stop of a qualifying puts τ = L − n + 1.5 laps (12 laps of qualifying: 11.5 laps) for the second outing. §3.8 ("non-final stint (j + 1 ≤ N)") and §3.10 ("full tank loaded") were right; the port read j + 1 < N: 3 laps of fuel for the last outing (back after one flying lap), 3 laps for the second qualifying outing.

### 10.2 The decision 2 s after **each** crossing of the line (`sub_482790`, `sub_4292C0` event 1, `sub_4316E0`, `sub_4314E0`, `sub_4277C0`) [H]

- The polygon of the line (`sub_482790`) first calls the timing (`sub_46C6F0`), then event 1 of the controller, **whatever the timing made of it** (out lap from the garage, first crossing of a race from a cell behind the line, finished car): due time = clock + 2 s.
- At the due time (`sub_4316E0`): **phase 8 → pit request** (`sub_4277C0`); otherwise the decision `sub_4314E0`: nothing if the car has already chosen the pit branch; a team-mate that has requested → nothing; fuel rule (also for the player's car under the AI); then, except for the player's car: **record j, whatever j** (lap − 1 in qualifying) ≤ n → request (record N is worth the limit: the second qualifying outing comes in at lap L − 1, the last practice outing never by this rule); **status 1 or 3 → request** (lap limit reached); tyres; window; caution (state 4).
- `sub_4277C0` refuses in state 8 or 9, on the pit branch (+0x5988 = 1, except the safety car) and under the yellow of state 2; otherwise crew at 1 (from 0 or 4), state 8 (14 from 21, 22, 14; 16 stays), aimed branch 1.

### 10.3 The stop outside a race: service then garage (`sub_560670`, `sub_422C60`, `sub_563220`, `sub_427AC0`, `sub_4292C0` event 6, `sub_42C020` cases 12 and 13, `sub_480D90`, `sub_47FA60`, `sub_486A50`) [H]

- `sub_560670` does the service of **each** arrival of an AI (changes at the start, draws of the delays; practice, warm-up, test day: the fuel is brought back to the target at the start; qualifying and race: nothing is removed) and returns its duration, **0 when `sub_422C60` is true**; outside a race, `sub_422C60` = flag 8 of record j. The planned outings (flag 8) therefore end with a stop of 0 s; the **last outing** of practice (record N), the second of qualifying, a test day in learning and the player's car under the AI (no plan: records at 0) have a **normal service at the stall** (fuel, tyres, repair, jacks).
- End (`sub_563220`): fuel set to the target, crew at 4, `sub_427AC0`: n₀ = n, j + 1 (except the last stint of a race), outside a race (sessions 0 to 4 and 6) **state 12**; qualifying: 13 if L > n + 2, otherwise 4, and `sub_59D8E0` sets it in its garage. Then event 6: status ≠ 0 → `sub_480D90(car, 0, 1)`: the AI remade for the session (`sub_430000`, new plan, starting fuel) and the car **set in its garage** (`sub_47FA60(1)` → `sub_486A50`: the garage outside a race, and in a race after the start), state 0; otherwise state 12 (except 4).
- State 12 (`sub_42C020`) outside a race: state 13 and the car **set in its garage** (`sub_482E80`, `sub_59C540`): from the stall to the garage in one go (6 to 7 m at Brianza_JR). State 13: j > N → state 0 (parked for the session); status 2 → 0; otherwise, once the wait of 180 s is over (set at the arrival by `sub_4278F0`), exit permission (§10.4) every 4 s.

### 10.4 Exit permission: the lane first (`sub_55D530`) [H]

Before all the rest of §3.10: for each car of the register of the lane that is on the pit branch (+0x5988 ≠ 0), d = abscissa along the lane of its point − that of the point of the car that wants to go out; −55 < d < 0 m, its state is neither 12 nor 13 (it is not going to its garage) and its speed goes beyond 2 m/s → refusal, **without a draw**. Then race → yes; L ≤ n + 2 → no; then the progress of the session (§3.10). The port had this test only for leaving the stall (§3.9).

### 10.5 An AI on the track at the end of a session outside a race (summary) [H; the holding in the garage of the others: the user's observation, §9]

1. It finishes its lap: the crossing at the end time or after it finishes it (status 1, `sub_46A350`), lap counted and timed; its following crossings are no longer handled (`sub_469EA0`), except in qualifying.
2. 2 s later, phase 8: pit request (state 8). It does the rest of its lap **at its own pace**: no reader of the finish status in the driving of the AI touches the speed; in state 8 only the floor of the traffic caps passes to 0.9 Vp (`sub_42C020`, `sub_422610`).
3. Entry of the lane (`XPITIN`, event 4): state 9, line speed Vp, register of the lane; approach to the stall (`spec_garage` §3.6).
4. Stop: 0 s if its stint has flag 8, otherwise the service; then its garage (state 12 then 13, or 0 for a finished car); it stays there.
5. Monitor: its last lap counts in the column of the laps (and its time if it is better); no message outside a race; no more laps afterwards.

### 10.6 Race [H]

- Phase 8 opens at the first chequered flag; each car that crosses afterwards is finished at this crossing (`spec_seances` §4.3). 2 s later, phase 8: pit request. The "cool-down lap" is the rest of the lap up to the pits, at its own pace (no rule slows down a finished car). At the arrival, `sub_4278F0`: race and `sub_422C60` (status ≠ 0) → state 4 and a record of the stream (`sub_467C70(1)`, without changing the status); service of 0 s; event 6 sets it in its **garage** (state 0). In a race too, the finished car therefore goes back to its garage through its stall.
- A car that crossed the line just before the leader's chequered flag has its due time in phase 8: it requests the pits without being finished; its stop is a normal service (status 0), then state 12, 13, exit; it finishes at its next crossing and then comes in.
- Under the yellow of state 2, the request is refused at the due time (only once).

### 10.7 Port (rfvita, branch `worktree-agent-a4e62dab14d7aa309`, commit f612706)

`ai.c`: `relay_fuel` (j + 1 ≤ N); `cross` arms the decision at each crossing of the line and no longer marks a finished car; `decide_pit` (phase 8, record j even the last, status 1 or 3); `begin_stop` outside a race (service of each stop, 0 s with flag 8, otherwise at the stall) and `serve_home` (end of the service: the garage); `garage_exit` (test of the lane); `ai_player_give` (a service done before the garage given back to the player). Checks: `docs/PORTING.md`, "AI: end of a session outside a race and last stint (the game's rule)".

### 10.8 Uncertainties

1. What holds in the garage, after the end of a practice session, an AI that still has stints (state 13): not found in `sub_42C020` nor `sub_55D530`; the user sees that they stay (§9); the port holds them by the exit light. [M] Read again on 21 November 2026: §12. Read again on 22 November 2026 (§12.5): nothing in the game holds such a car (it goes out once and is back for good after one lap); the port follows that reading since then; the real-game test of §12.3 point 1 is still to be done.
2. The finished car set in its garage does its plan and its starting fuel again (`sub_480D90` → `sub_430000`): without visible effect (it does not come out again), not ported. [H]
3. The port sets the served car in its garage at the tick of the finished service; the game goes through state 12 and sets it at the next tick (1/40 s later). [H, gap of 25 ms]

## 11. The moments of the service, hooks of an animated crew (19 November 2026, copy `p2_3`, outputs `pc01.txt` and `pc02.txt`)

Read again for the port's feature "animated pit crew" (a feature of the port, absent from the game: §8.2). The game has no actor and no animation; what follows are the moments that its service knows, on which the port sets its own clips without changing anything in the simulation. Certainty: **H** high (read directly), **M** medium.

### 11.1 The states and their instants [H]

- **Request** (state 1, `sub_562E30(1)`) and **entry into the lane** without a request (state 2 from a state other than 1): the time of the change is noted (+2028, hence "Crew Is Ready For Pitstop" after `Preparation[1]`), the automatic menu opens, then `sub_562B80` shows the crew and places it on the stall (`sub_482E30` then `sub_55C170` on the normal crew and the "10 s" crew). A request without an entry into the lane is abandoned silently after `Preparation[0]`.
- **Arrival at the stall** (`sub_562FD0`, every step in state 2): the reference point of the car (`sub_595520`, the point R that the port already tests, `slot_offset`) less than 5 m from the mark, at most 1.5 m before and 5 m after it along its axis, less than 1.5 m across, the heading within acos 0.85, stopped at 0.2 m/s before the mark or below 2 m/s after it. The state passes to 3.
- **Car stopped, start of the service** (`sub_562CA0`, tried again at each step of state 3 as long as it has not started): the speed squared below 0.04 (0.2 m/s); the car is held (`sub_596130(1)`: for the player a global flag, for an AI its speeds at zero); the time T is noted (+2052) and the end R = T + the duration of `sub_560670` (+2056). **The crew shown is placed again, on the car**: `sub_595520` gives the point R of the car and its angles, `sub_55C170` places the instance there at the same offset R·(0; 0.4; 2.1) as on the stall. It stays there until the next change of state that places it again (1 or 2) or hides it (0). The imposed view (modes 0x12 / 0x13) is an empty function in 1.255 (§8.13).
- **During the service** (`sub_563220`, each step as long as t < R): two seconds before R the previous camera would be given back (empty); the fuel climbs at `FuelTime[0]` L/s from the start time of the flow (T + preparation + `FuelTime[2]` + draw × `FuelTime[1]`) up to the target; the four jack lifts (§8.8) follow their windows as long as t is below the end of the jacks (T + preparation + B_p).
- **End of the service** (t ≥ R): "Pitted On Closed Pitlane" if needed, fuel set to the target, state 4, duration noted, jacks at 0 (`sub_596180(0, 0, 0, 0)`), car released (`sub_596130(0)`), and the sound of the crew (`sub_449E00(1)`) only if `sub_55C260` finds an actor and `Pitcrew Detail` > 0: never on the installation.
- **Exit from the lane** (`sub_560490`): state 0, the crew is hidden (`sub_55CFF0`), the lane agent too.

### 11.2 The lift on the jack [H]

The game "lifts" the car through four jack anchors (`sub_596180` → `sub_56B0D0` when the car has the full physics): each anchor is worth the ground under the point + the lift (0 to 0.096 m, ramp of 0.6 s) + the own offset of the jack (never written, so 0) + m·g/(4 × 160,000). The windows per pair and per side are those of §8.8 (front from T + 0.2 to T + `TireTime[0]`, rear from T + `TireTime[1]` + 1 − `TireTime[0]` to T + `TireTime[1]`, left and right sides shifted by 0.4 s), all at zero after the end of the jacks. A car whose body points are higher than the anchor is pulled down (§8.8): the lift does not always show.

### 11.3 Tyres and fuel: what is dated [H]

- The new tyres, the settings and the repairs are set **at the start** of the service (`sub_560670`), not at the end of a gesture: no time per wheel exists in the game outside the windows of the jacks. Seen in the real game (recordings 035, 037, 039: the wear at 1.0000 in the 1/40 s the car is set on its stall, whatever the stop's length); ported for every AI car on 23 November 2026 (`ai.c` `service_start`, `spec_garage` §10.4).
- The fuel has two times: start of the flow (above) and end, when the target is reached; the sequential share of `FuelTime[3]` is added afterwards to the duration.
- The stop/go served alone (without service) lasts its seconds of penalty; T and R exist likewise, without jacks or fuel.

### 11.4 What the port makes of it (feature of the port, not of the game)

The hooks of an animated crew are therefore, per car: the call (state 1 or 2), the approach (state 2, distance from the point R to the mark), T and R, the windows of the jacks of each wheel (with the tyre lines applied), the start and the end of the fuel flow, the stop/go alone, and state 0. The port (`crew.c`, `race.c` `crew_view_fill`) reads them without writing anything; it also places the game's instance `STARTBOX.GMT` on the car at the start of the service, as `sub_562CA0` does (before 19 November the port left it on the stall: difference corrected, visible only when the car stops beside its mark).

### 11.5 Uncertainties

1. `sub_595200` (the local point of the car that `sub_595520` carries into the world) is not read again here: it is the point tested against the mark of the stall by `sub_562FD0`, the port takes it for the point R that it already tests. [M]
2. The orientation given to `sub_55C170` at the start of the service is that of the car (its three angles); the port places `STARTBOX.GMT` with the full rotation of the car, and the animated crew on its heading alone (on the ground). [M for the animated crew, a feature of the port]

## 12. What holds the AIs in the garage after the end of a session: read again (21 November 2026, copy `p2_3`, outputs `pl14.txt` to `pl22.txt`)

Complements §9 and §10.8 point 1.

### 12.1 What the port does

- An AI of the field leaves its garage outside a race only while the pit exit's light is green (`ai.c`: the garage exit's test needs `g_pit_open`, the light that `race.c` gives the AI each step), then by the exit permission (`garage_exit`: the lane test, the lap limit, the session's progress, the 18 s spacing or the 1-in-40 draw). After the end of a session outside a race the light is red (phase 8, `sub_487B50(2)`): no AI leaves its garage any more. An AI on the track at the end finishes its lap, comes in and stays in its garage (§10.5).
- This gives what the user saw in the real game (§9: after the end of practice the AIs in the garage stay there). The light is the port's means; it is not the game's rule: no AI function reads the exit light (`spec_drapeaux_joueur` §3.13).

### 12.2 What the executable gives [H for each function read; the whole: no guard found]

- The AI step (`sub_4625A0` → `sub_4318C0`) runs for every car of the field at every AI tick, whatever the phase; `sub_4318C0` holds only states 0 to 4 (`sub_430FC0`) and returns early only for the human player's car while a global flag is up (`byte_AB8ADC`, not identified). Nothing there depends on the phase 8.
- State 13 (`sub_42C020`, cases 12 and 13): once the 180 s wait is over (or with the caution state 12), the car goes to state 0 when its stint index exceeds its number of planned stints (j > N, outside a race) or when its scoring status is 2; otherwise, while the state is still above 4, `sub_55D530` decides and `sub_427C50` starts the way out. No phase, no light, no end time.
- `sub_55D530`, read in full: the lane test (−55 to 0 m, above 2 m/s, not in states 12 and 13); a race → yes; the session's lap limit L ≤ n + 2 → no; then the progress p = (t − t_start) / min(t_end − t_start, 3600) with its factors; p ≥ 0.75 → yes if 18 s have passed since the last exit allowed (the next one pushed to t + 18 s). After the end p > 1: one AI every 18 s.
- `sub_427C50` (the way out of the garage) tests nothing.
- What could make one of these tests hold the car after the end, and does not: the lap limit (`dword_9D4B20`) is written only by the scoring when caution laps are added; j and N (+0x5A00, +0x59A8) are written only by the plan (`sub_42B940`) and the end of a stop (`sub_427AC0`); the status 2 (+0x38 of the scoring object, read at +0x3D24) is written only by `sub_467BF0`, the retirement message. The change of phase to 8 (`sub_464AE0(8)`) does nothing to the cars.
- Read so, after the end of a practice session an AI in state 13 with stints left would leave its garage, one every 18 s, and the phase 8's pit request (`sub_4316E0`) would bring it back after its first crossing of the line.

### 12.3 Where it stands

The reading and the user's observation disagree; the observation beats the reading, so the port keeps its hold (§12.1). Two explanations remain: (a) the AIs the user saw in their garages had no stint left (j > N) or were finished, and no AI with stints left was in its garage at the end; (b) a guard outside the functions read (the session's end handled by the scoring, the monitor, or the realtime loop). A test in the real game settles it:

1. **Short practice** (the shortest practice length, 12 AIs or more, any track): at the end most AIs have spent the session in their garages with all their stints left (the exit draw is 1 in 40 every 4 s before 25 % of the session). Stay on track or in the monitor 3 minutes past the end and watch whether any AI leaves its garage after the end. Reading (b) absent: one AI every 18 s.
2. **The player's car handed to the AI in its garage after the end** (key I, plugin recording on): the reset of the command gives the phase 8's state 6, and in its garage the state 6 gives the way out (`spec_controle_ia` §13): the car would leave its garage. The recording shows whether it moves.

### 12.4 Port

No change on 21 November 2026: the hold by the exit light stays (`docs/PORTING.md`, "Toggle AI Control in the garage: the car waits for the green (the game's rule)", **Still approximated**). Replaced on 22 November 2026: §12.6.

### 12.5 The session's end outside a race, read again with the user's observation (22 November 2026, copy `p2_send`, outputs `s01.txt` to `s12.txt`) [H for each function read]

**Seen in the real game by the user (22 November 2026)**: at the end of a practice, qualifying or warm-up the AI cars
finish their current lap, then come into the pits and drive into their garages, as after a race; once there, they stay.
No recording covers a session's end (the results files of `UserData\LOG\Results` all stop before the end; the
telemetry recordings hold the player's car only).

What the executable does at the end time, function by function:

- **The machine of the phases** (`sub_488900`), sessions 1 to 6: phase 0 → 5 at the start time, 5 → 8 at the end time,
  with the exit light red (`sub_487B50(2)`); the test day is not driven by it. `sub_464AE0(8)` places no car (only the
  phases 0, 2, 3 and 4 do). Nothing else is done to the cars.
- **The flag shown to the AI**: no AI function reads the chequered flag outside a race; what the AI reads is the phase
  (8) and the car's scoring status.
- **The timing at the line** (`sub_46A5C0`, sessions 1 to 6): a counted crossing at or after the end time, or at the
  lap limit, finishes the car (status 1, `sub_46A350`); the lap out of the garage is counted (its crossing raises the
  lap count). After that its crossings are no longer scored, except in qualifying (`sub_469EA0`). Other writers of the
  status: the menu's end of the session (`sub_4845E0`, `sub_46CC50`) and the simulated session (`sub_471630`, which
  alone gives status 2 outside a retirement message, `sub_467BF0`).
- **The decision 2 s after each crossing** (`sub_4316E0`): in phase 8 the pit request (`sub_4277C0`), refused while the
  car is on the pit branch (+0x5988); the due time is then spent until the next crossing.
- **The arrival and the end of the stop** (`sub_4278F0`, `sub_560670`, `sub_563220` → `sub_427AC0`, `sub_4292C0`
  event 6): the wait of 180 s set at the arrival; the service of 0 s with the flag 8 of record j (`sub_422C60` outside a
  race reads only that flag); then the status not 0 → `sub_480D90` (the car in its garage, its AI made again, state 0),
  the status 0 → state 12, then 13 in its garage.
- **State 0** (`sub_430FC0`, the states 0 to 4): a car waiting leaves state 0 for 13 (no delay) only at a change of the
  session's phase to 5, against the last phase it saw (+0x5814), which `sub_430000` (the AI made for the session, also
  by `sub_480D90`) sets to 0. In phase 8 a car in state 0 stays there for the rest of the session.
- **State 13** (`sub_42C020`): once the wait is over, j > N → state 0; status 2 → state 0; otherwise the exit permission
  every 4 s (`sub_55D530`), then the way out (`sub_427C50`), the lane (state 9), its end (state 7: no hold at the exit).
- **The exit permission** (`sub_55D530`, read in full again): the lane test; L ≤ n + 2 → no; the progress p, which goes
  beyond 1 after the end; for p ≥ 0.75 an exit 18 s after the last one allowed, and between those a 1 in 40 draw at each
  test (which pushes the next 18 s). No phase, no end time, no light.
- **What else could hold a car**: the lap limit is written only by the race's caution laps (`sub_46A5C0`); the start
  and end times (`flt_9D4B24`, `flt_9D4B2C`) are set with the session, pushed back while the phase is 7 (`sub_488900`)
  and copied from the server's message on a multiplayer client (`sub_469940`): nothing moves them at the phase 8; j and N only by the plan and the end of a stop; the wait
  (+0x5980) by the arrival (now + 180), the end of a race's stop (0), the 4 s retests, a car stuck in state 5
  (`sub_42B5B0`, now + 180) and `sub_430000` (0). The AI's step (`sub_4625A0` → `sub_4318C0`) runs for every car at
  every tick whatever the phase (a global pause flag `dword_7508EC` = 2 stops all of it).

**The rule** (the game's, general): the end of a session outside a race holds no car by itself; what keeps a car in its
garage is its state 0:

1. a car on the track at the end finishes its lap (its crossing gives status 1), asks for the pits 2 s later, does the
   rest of its lap at its pace, stops at its stall (0 s, or its service for the last relay), and the end of the stop,
   with its status 1, puts it in its garage in state 0 for good (`sub_480D90`): the user's observation;
2. a car whose relays are used (j > N), a qualifying's car whose laps are done (L ≤ n + 2) and a car that never saw the
   green stay in state 0 too;
3. a car in its garage at the end in state 13 with relays left (in its 180 s wait after a planned stop) keeps its way
   out: it leaves its garage after its wait (18 s after the last exit, or by the 1 in 40 draw), its out lap's crossing
   finishes it (status 1), its request comes at the next crossing (refused in the lane), and after one lap it is in its
   garage for good.

Consistency with the observations: in a practice of 60 minutes most AIs are on their last relay at the end (§10), so
point 3 concerns few cars or none (the port's practice 1 of 60 min at Brianza_JR with 12 AIs: every AI done before the
end, nothing leaves afterwards); in a short session point 3 shows (the port's practice of 10 minutes with 12 AIs: eight
AIs with relays left go out between 673 and 865 s, the end at 630 s, one lap each, then their garages for good). That
point is not covered by the user's observation nor by a recording: the test of §12.3 point 1 settles it (a short
practice, with the telemetry plugin's scoring stream `rfvita_scor_<n>.csv`: every car's lap distance and speed each
second, to see whether a car leaves its garage after the end).

**Qualifying's own rule**: a finished car is still scored (`sub_469EA0`), so each crossing after the end asks for the
pits; at the end of a stop the state is 13 only while L > n + 2, otherwise 4 and the garage; the second outing comes in
at lap L − 1 by its record.

**The player's car under the AI**: the same path (its status is the player's); at the end of its stop with the status
not 0, `sub_480D90` gives it back to the player in its garage (§13). Handed to the AI in its garage after the end, the
phase 8 gives it the racing state, so it leaves its garage (`spec_controle_ia` §13), finishes at its first crossing,
comes in after one lap and is given back to the player in its garage.

### 12.6 Port (22 November 2026)

`ai.c`: the field's cars outside a race leave their wait at their first tick of the phase 5 (`Bot.green_go`, reset with
the session's plan) instead of the exit light, which is now read in a race only; the end of a stop outside a race ends
the car's session by its scoring status (`bot_status`) instead of "the session is over"; `garage_exit` has the 1 in 40
draw between the 18 s exits of the last quarter. Checks: `docs/PORTING.md`, "AI: the end of a session outside a race
holds no car in its garage (the game's rule)".

### 12.7 A session's end outside a race like a race's end: the port's choice `~Session End Like A Race` (23 November 2026) [H for the game, the user's choice for the port]

**What the game does (value 0)**, §12.5: the end of a session outside a race (phase 8) holds no car by itself. A car on
the track finishes its lap (its crossing finishes it, status 1), asks for the pits 2 s later (`sub_4316E0` →
`sub_4277C0`), comes in, stops at its stall and parks for good (`sub_480D90`, state 0). But a car in its 180 s wait in
its garage with relays left (state 13) keeps its way out: the permission of `sub_55D530` reads neither the phase nor
the end time nor the light (past 75 % of the session, an exit 18 s after the last one, and a 1 in 40 draw between
them); it goes out, its out lap's crossing finishes it, its pit request comes at the next crossing (refused while it is
on the pit branch, +0x5988), a lap later, then it parks. A car that leaves its garage just before the end does the same
(its out lap, then one lap). The player's car handed to the AI in its garage after the end goes out too (the phase 8's
state 6), does a lap and is given back to the player.

**The user's decision** (23 November 2026): "at the end of a session we do as at the end of a race: the AIs finish
their last lap, then come into the pits and their garage".

**What the port does (value 1, `~Session End Like A Race`, PC and Vita)**: outside a race, once the session is over
(phase 8), for the field's cars:
- a car in its garage or in its wait no longer goes out (the exit permission refused, `ai.c` `garage_exit`);
- a car in the lane on its way out (out of its garage before the end) does not turn back (nothing read brings a car on
  its way out back to its stall through the lane, and the game refuses the pit request on the branch): it asks for the
  pits as soon as it joins the track (`advance`) and comes in at the first pit entry, at the end of the lap it began
  (its out lap), without the game's extra lap;
- a car on the track finishes its lap and comes in (the game's rule, unchanged); a car at its stall is served, then
  parks and stays.

The player's car handed to the AI keeps the game's rule (the player's command). Races do not change.

**Test** (PC, headless, Brianza_JR, OWChallenge06, 12 AIs, `sesmins=10`): practice: before, five cars leave their
garages after the end (679 to 824 s, the end at 630 s), do a lap and park, the last at rest at 943 s; after, none leaves,
the last parked at 719 s; qualifying: four exits after the end before, none after, the last car at rest at 959 s, then
726 s. `sesmins=8` (the end at 510 s): a car out of its garage at 496 s, in the lane at the end: before, two laps and
parked at 615 s; after, in at the end of its out lap, parked at 565 s. At 0 the AI journal is identical to the byte to
before.

**The test to ask of the real game** (unchanged, §12.3 point 1): a short practice, 12 AIs or more, the plugin's scoring
stream, 3 minutes past the end: does a car waiting in its garage with relays left go out again? If it does, the value
0 is confirmed.

### 12.8 The real game's answer (27 November 2026): a car not yet out of its garage stays (copy `p2_rg2`)

**The user's check** (§12.3 point 1, a practice as short as the rules allow, 12 AIs or more, 3 minutes past the end): a
car that has not left its garage when the session ends cancels its outing and does not move. So the value 0 of the
port's choice (§12.7), the reading of §12.5 point 3 (a car in its wait with relays left goes out once after the end),
is not what the game does: a guard exists outside the functions read, or one of them was misread.

**Read again** [H for each function; the whole: the guard not found]:
- `sub_55D530` (the exit permission), in full: the lane's test (−55 to 0 m behind, above 2 m/s, not in states 12 and
  13), a race → yes, the lap limit L ≤ n + 2 → no, the progress p from the start and end times (`flt_9D4B24`,
  `flt_9D4B2C`) and its factors, past 0.75 an exit when the clock is past the register's next time (`off_742500`
  + 0x1A4, set to the clock + 18 s; written only there and at the session's start, `sub_55D510`), else the 1 in 40 draw.
  No phase, no end time as a bound: as §12.5.
- `sub_42C020` cases 12 and 13 (its only caller of `sub_55D530`), `sub_427C50` (the way out: its tests are the stall's
  and the garage's distances and a vehicle's flag, +0x5F0C), `sub_4316E0` (the decision 2 s after a crossing, the 5 s
  checks), `sub_4277C0` (the pit request), `sub_42B5B0` (the 5 s checks): nothing reads the phase 8 for a car in its
  garage.
- `sub_4318C0` (the AI's tick, which the decompiler does not give: read in its disassembly): a car of the AI's type
  whose state is above 4 runs its controller (`sub_4316E0`, `sub_422B20`, `sub_42C020`...) only while its current
  waypoint (+0x5684) is set; states 0 to 4 go to `sub_430FC0`. This test was not in §12.2; what clears the waypoint
  of a car in its garage at the end, if anything, is not found (its writers: the waypoint step `sub_425CC0`, the
  state machine `sub_42C020`, the events `sub_4292C0`, `sub_422B80`, `sub_4242B0`, the reset `sub_42D560` and the
  AI's making `sub_430000`).
- The phase's other readers that test 8 (`sub_5636D0`, the pit object's lap count in a race; `sub_467F50`, the
  caution's messages; `sub_4B61A0`, the HUD) concern no garage.

**The port** (27 November 2026, `ai.c` `end_holds_garage`): the observation beats the reading. Outside a race, once
the session is over (phase 8), a field's car that has not left its garage no longer goes out (`garage_exit`,
`exit_push`), at either value of `~Session End Like A Race`; the choice keeps only the car already out in the lane on
its way out at the end (it comes in at its first pit entry; the game's value 0: it finishes at its out lap's crossing
and parks after one more lap, not contradicted by the check). The player's car under the AI keeps the game's rule
(handed over in its garage after the end, it goes out: the player's command, not covered by the check). Practice of 10
minutes, 12 AIs (`docs/PORTING.md`): at 0, before, five cars left their garages after the end (645 to 836 s, the end at
630 s), the last car moving at 954 s; after, none, the last at 727 s, the AI journal identical to the value 1's.

## 13. What decides, at the end of a stop, between the track and the garage (21 November 2026, copy `p2_pit`) [H]

- The end of the service (`sub_563220`), for a car of the AI's type (the player's car under the AI included):
  `sub_427AC0`, then event 6 of `sub_4292C0`.
- `sub_427AC0`: n₀ = n; j + 1 unless the flag of a race's last relay was set at the arrival (`sub_4278F0`, status 0);
  in a race the wait (+0x5980) set to 0; then by the session: practice, warm-up, test day (0 to 4, 6): state 12;
  qualifying (5): state 13 while the lap limit L > n + 2, otherwise 4, and the car put in its garage (`sub_59D8E0`);
  race (7): no state. Then a final stop (`sub_422C60`) of a car not on its last race relay closes the crew (state 0).
- Event 6: the scoring status (the vehicle's +0x3D24) not 0 → `sub_480D90(car, 0, 1)` (the car in its garage, its AI
  made again without a plan, state 0; the player's car given back to the player, `spec_controle_ia` §17); status 0 →
  state 12 unless 4.
- State 12 (`sub_42C020`): outside a race, state 13 and the car put in its garage in one go; in a race, the test of
  state 13 at once: the exit permission (`sub_55D530`, a race: yes unless a car is coming down the lane 0 to 55 m
  behind above 2 m/s), then the way out of the stall (`sub_427C50`), else asked again at the next tick.
- State 13 outside a race (§10.3, §12.2): once the wait set at the arrival is over (180 s; never set for the player's
  car), j > N → state 0 for the session; status 2 → state 0; otherwise the exit permission every 4 s.
- `sub_422C60` (read by the service `sub_560670`, a duration of 0 s when true): outside a race the flag 8 of record j;
  in a race the status not 0, the laps at the limit, the AI's mechanical problem (+0x3239) or `sub_420CD0`.
- What decides is therefore the session type, the scoring status and, outside a race, whether relays are left. The
  fuel left, the laps left (apart from a qualifying's limit and `sub_55D530`'s test of the limit) and a request flag do
  not enter. The player's car differs only by its missing plan (`spec_controle_ia` §17): no relay left after its first
  stop.
- Port: `ai.c` `begin_stop`, `serve_home`, `garage_exit`; the field's AIs already followed these rules (checked on
  21 November 2026, `docs/PORTING.md`, "The player's car handed to the AI at the end of its stop: its garage, or back to
  the player (the game's rule)").

## 14. The pit object of the player's car whoever drives it: crew, stop information, lane worker and the fuel's flow (22 November 2026, copy `p2_show`) [H unless stated]

Seen by the user in the real game (21 November 2026, a practice): when the AI drives the player's car (Toggle AI
Control) and makes its stop, everything is as at the player's own stop: the crew at work, the stop's information with
its duration counting, the fuel climbing; the lane worker of the garage's exit is not there. Recording 032 (the same
case at Jacksonville500): the tank from 2.36 to 51.1 L at 12 L/s (`FuelTime[0]`).

### 14.1 One pit object per car, run whatever the type

- `sub_563750` runs the pit object (vehicle +0x1FB8) of **every** vehicle at each of its steps (`sub_5A7520`), whatever
  its control type (+8116: 0 player, 1 AI). States 1 to 4 (§8.1): the request given up after `Preparation[0]` (every
  type); "Crew Is Ready For Pitstop" after `Preparation[1]` (type 0 only); in state 2 the arrival at the stall
  (`sub_562FD0`) gives state 3; in state 3 the service starts once the car stands (`sub_562CA0`) and then runs
  (`sub_563220`) at each step; in state 4, once a second, the lane worker's test (`sub_55E270`, §8.4). The only branch
  of the type 0: a human whose stop is refused (`sub_55E630`: finished or disqualified, or the pits closed to him) goes
  from the stall to state 4 without a service.
- **The request.** The player's key (`sub_562EE0`, with its messages) or the AI's request (`sub_4277C0` →
  `sub_562F90`: state 1 from 0 or 4, **without a message**); the AI's withdrawal (`sub_427840` → `sub_562FB0`: 1 → 0).
  Each change of state (`sub_562E30`) notes its time and opens the automatic pit menu (`sub_519570(1)`) for the type 0
  only, then `sub_562B80` shows the crew and places it on the stall at the states 1 and 2, hides it at 0 (§8.3).
- **The lane's lines** (`sub_482890`, the polygons of `XPITIN` and `XPITOUT`, for every vehicle): the entry gives the
  AI's event 4 and `sub_560290` (state 2; the closed lane's warning, the "Pit Speed Limit" message and the closed lane's
  test only for the type 0); the exit gives the event 5 and `sub_560490` (state 0, the crew hidden; the exit under red
  of §9 for the types 0 and 1; the lane worker hidden, `sub_55C6B0`, whatever the type). `sub_563750` also calls
  `sub_560490` when a car marked in the lane (+2032) has a waypoint that is not a lane point (+440 ≠ 1).

### 14.2 The service

- **Start** (`sub_562CA0`): the car under 0.2 m/s, held (`sub_596130(1)`); for the type 1 the arrival `sub_4278F0`
  (nothing for the local player's car, `spec_controle_ia` §17); T, then the end R = T + `sub_560670`; the crew placed
  again, on the car (§11.1).
- **`sub_560670`** serves every car from its menu. The preparation term ((request + `Preparation[1]` − now) ×
  `Preparation[2]`, at most `Preparation[3]`) exists for the type 0 only: none for a car driven by the AI, the player's
  included. **Fuel**: F the tank, E the menu's target (with `Relative Fuel Strategy`, F + the line, within [1; C]):
  - F > E: in a qualifying or a race nothing is taken out ("Fuel cannot be removed during qualifying or race" for the
    local player's car, `sub_47FC20`, whatever its type); in the other sessions the tank is set to E **at once**;
  - F < E, **in every session**: the flow's flag (+2092), its time B_e (§3.8) and the flow's start (+2080) = T +
    `FuelTime[2]` + u·`FuelTime[1]` + the preparation, u being the same draw as in B_e.
  The description (+2064) is built for every car; its closing part (the longest concurrent job, "N sec") is added for
  the local player's car (`sub_47FC20`), whatever its type. The duration is 0 for a car of the type 1 when
  `sub_422C60` is true (§13).
- **Each step while t < R** (`sub_563220`): with the flow's flag and t past its start, the tank = min(E, F +
  `FuelTime[0]` × (t − start)) (`sub_596040`); the jacks (§8.8). **At t ≥ R**: the tank set to E (with the flag),
  state 4, the duration noted; type 1: `sub_427AC0` and the event 6 (§13); type 0: `sub_468320`; the jacks down, the
  car released.
- **The stop's information** (`sub_563750`, state 3, the service started): posted at **each step** for the pit object
  whose stall is the local player's vehicle's (+23852), **not by type**: "<description>, Pit Timer: x.x" with
  `Pitstop Description`, otherwise "Pit Timer: x.x" (x = now − T), level 3.

### 14.3 The lane worker

Shown only by the getting in (`sub_4BC3B0`: state 1 if the car is in the lane, §8.4); hidden at each exit from the lane
(`sub_560490`) and at each placement (`sub_47FA60` → `sub_55E180` in the garage: the stop state 4, in the lane; or
`sub_55E1A0` on the grid: state 0), whatever the type. A car handed to the AI in its garage therefore loses its worker
when it first leaves the lane, and no stop shows him again. In a race the phase's placement on the grid
(`sub_464AE0` → `sub_47FA60`) hides him before the start.

### 14.4 Given back during the service

`sub_47F710` towards the player (`spec_controle_ia` §3.2) does not touch the pit object: its service goes on (the rest
of the flow, the information, the end at R), the brakes held (§3.2 point 8).

### 14.5 Uncertain

1. Settled by §14.7 (22 November 2026): the waypoint the car holds in its garage is the game's search at its place
   (the placement forgets the one kept), and at the player's garage of every installed layout tried it is a lane point:
   the crew stays shown.

### 14.6 Port (rfvita, branch `pitshow`)

`race.c`: one pit object for the player's car whoever drives it (`pit_object_in`, `pit_object_out`, `pit_ai_object`,
`pit_timer_say`, `crew_step` with `crew_show`, `pit_desc_ai`; the worker hidden at the grid's placement); `ai.c`: the
fuel's flow of every AI car's service (`service_time`, `begin_stop`, the step at the stall, `serve_home`,
`ai_player_stop_view`, `ai_player_give`); the player's own service: a target above the tank flows in every session.
Checks: `docs/PORTING.md`, "The player's car under the AI at its stop: the crew, the stop's information and the fuel's
flow (the game's rule)".

### 14.7 What moves the crew: the state's changes, the placements, the lane's test (22 November 2026, copy `p2_crew`) [H unless stated]

- **Only a change through `sub_562E30` moves the crew.** `sub_562E30` notes the new state and its time, then
  `sub_562B80` shows the crew and places it on the stall at the states 1 and 2, hides it at 0, and does nothing at 3
  and 4 (§8.3); the service's start places it on the car (`sub_562CA0`). The crew's visibility is the instance's own
  flag (`sub_55CF40` sets it, `sub_55CFF0` clears it), not a reading of the state.
- **The placements write the state directly.** `sub_47FA60` (the car placed: the session's start, the return to the
  monitor, the Drive, a race's phase change, the event 6) ends in `sub_55E180` in the garage (state 4, marked in the
  lane, the lane worker hidden) or `sub_55E1A0` on the grid (state 0, the mark cleared, the worker hidden): neither
  calls `sub_562E30`, so the crew stays as it was, shown or hidden, on the stall or on the car. The AI's own garage after
  its stop (`sub_42C020` state 12 outside a race: the garage's place `sub_482E80`, the placement `sub_59C540`) does not
  touch the pit object either. Every placement (`sub_59C540`) forgets the vehicle's waypoint (+13136 of the 40 Hz
  object).
- **Escape and Drive.** `sub_4BD440` gives the car back to the player's type (`sub_59F670(0, 0)`); the return to the
  monitor (`sub_4BC7C0`) places the car (`sub_595500`, `sub_480D90` → `sub_47FA60(1)`); its deferred load of each
  vehicle (`sub_481640`) does nothing in single player (the crew is made once with the vehicle, `sub_480B90` →
  `sub_47FF90` → `sub_5626D0`). The Drive (`sub_4BC3B0`) places it again (`sub_480D90`) and shows the lane worker in the
  lane (`sub_55C6E0`, `sub_55C870`). Nothing there moves the crew.
- **The lane's test** (end of `sub_563750`; every step in the states 1 to 3, at the whole seconds of the step counter in
  the states 0 and 4, where the function returns at once otherwise): a pit object marked in the lane (+2032) whose
  vehicle's waypoint (`sub_593F50`: `sub_41AEE0` from the waypoint kept, searched again once the 40 Hz object's position
  has moved 0.25 m, or without one) is not a lane point (+440, `wp_branchID`, not 1) searches again without a starting
  point; still not one, `sub_560490` with 0: the state 0 through `sub_562E30` (the crew hidden), the mark cleared,
  `lane_passes` + 1, the exit's red light judged (types 0 and 1), the status back to 5 in phase 5 without a yellow,
  the lane worker hidden; not the true exit's part (the pit menu, the drive-through, the queue).
- **Consequence.** After the stop of the player's car under the AI outside a race (and after a race's flag) the car is
  in its garage in the state 4, marked in the lane, the crew shown where the service left it; Escape and Drive leave
  it so. It goes when the car leaves the lane (`XPITOUT`, `sub_482890` → `sub_560490`), at a new request and its
  withdrawal or give-up, or by the lane's test where the garage's nearest waypoint is not a lane point. Measured with the
  port's copy of the game's search (`track_nearest_wp`): the player's garage at Brianza_JR (373.58, −5.25, −242.17)
  holds waypoint 540, branch 1, with and without a starting point; the player's garages of the 15 installed layouts
  tried are all on branch 1 at the session's start [M: the port's copy of the search, the game's own result not
  observed]. The game therefore keeps its still crew at the stall there, through Escape and Drive, until the car leaves
  the lane.
- **Port** (rfvita, branch `crewstate`): `race.c` `pit_lane_test` (the test, the mark `g_pit_mark`, the waypoint kept
  `g_pit_wp`), `exit_under_red` (the red light's check shared by the true exit and the test), `crew_step` (the crew moved
  only at a change of the state), `crew_placed` (the placements: `to_start`, the grid's placement, the hand-back in the
  garage). Checks: `docs/PORTING.md`, "The crew once the player's car is placed again in its garage (the game's
  rule)".

## 15. The crew and the lane worker at the monitor and in a replay (23 November 2026, copy `p2_crew`, outputs `v01.txt` to `v11.txt`) [H unless stated]

### 15.1 What shows and hides the instances

- The crew (two instances of `STARTBOX.GMT`: the normal one and the "10 s" one, §8.2) and the lane worker
  (`TRACKWORKERLEFT.GMT`, `TRACKWORKERRIGHT.GMT`, §8.4) are instances of the main scene (`dword_9D5C6C`). They are put
  in it when the pit object is made: the crew by `sub_55D280` (its first mesh added to the scene with `Pitcrew Detail` ≥
  2), the lane worker by `sub_55CEF0` (with `Pitcrew Detail` ≥ 1). All are born hidden: `sub_55D280` ends with
  `sub_55CFF0`, `sub_55D050` with `sub_55C6B0`.
- Their visibility is the instance's own flag (`sub_5D2FC0`, bits 0x20000 and 0x40000, `spec_modeles_voiture` §3.8.2).
  For the crew, `sub_55CF40` shows it (the instance alone, then its actors, and its shadow with `Pitcrew Detail` ≥ 2) and
  `sub_55CFF0` hides it. Only the pit object calls them: `sub_562B80` (a change of state, §8.3), `sub_55DE60` (the
  passage from one crew to the other: the new one takes the old one's shown or hidden state, except during a started
  service and in state 4), `sub_55EF40` (the menu's filling: both hidden, then `sub_55DE60`) and the creation. For the
  lane worker, `sub_55C6B0` hides him (with his children) and `sub_55C6E0` shows him; their callers are the getting in
  `sub_4BC3B0`, his pose `sub_55C870`, his test `sub_55E270`, the placements `sub_55E180` and `sub_55E1A0`, and the exit
  from the lane `sub_560490` (§8.4, §14.3).
- None of these functions reads the screen (in the car or at the monitor), the camera, or a replay's state.

### 15.2 The monitor

- The game loop `sub_463F90` makes at each frame the session's steps (`sub_4625A0`), the vehicles' poses, the camera
  (`sub_43C7B0`) and the effects (`sub_49FC90`). Then:
  - in the car: `sub_497160`, that is the scene's update (`sub_497010`) then its drawing (`sub_5EAF70` on
    `dword_9D5C6C`), then the ground outline (`sub_4BAE20`);
  - when the screen shows the interface (the monitor and a session's pages): the same update (`sub_497010`), then the
    interface (`sub_4BB960` → `sub_514710`).
- The monitor's 3D picture is a page element drawn through its table of methods (`sub_4C8510`). It takes the view
  `MAINVIEW` of the main scene (`dword_9D5C6C`), sets its window on the element, then draws all of the engine's scenes
  (`sub_5E91B0`: `sub_5EAF70` on each scene of the list `unk_B251B4`, the list the engine's end empties, `sub_5E54A0`,
  `sub_5CA8E0`). It then draws the page's on-screen objects (`sub_4BA630`).
- The monitor therefore draws the same scene, with its instances and their flags, through the same camera as the car. A
  shown crew is drawn there, within its LOD's range, as in the car.
- What is shown there: the crew keeps its state, because the return to the monitor places the car without going
  through `sub_562E30` (§14.7). It is seen at the monitor after a stop (state 4), and during a stop left with Escape.
  The lane worker is hidden by that placement (`sub_47FA60` → `sub_55E180`): he is never shown at the monitor.

### 15.3 A replay

- During a playback every car has the type 3 (`spec_replay` §6.4). The vehicle's step (`sub_5A7520`) does nothing for
  the type 3: the pit object (`sub_563750`) runs for the types 0 and 1 only.
- A change of the pit object's state is an event: `sub_562E30` posts it (class 5, subtype 2, the car's slot and the new
  state) before it calls `sub_562B80`. The replay records it, as the whole class 5 (`spec_replay` §3.4). At the
  playback, the distributor `sub_491C60` applies it (`sub_562B80`) only to a car of the type 2 (remote): for a replayed
  car (type 3), nothing.
- Nothing therefore moves the crew or the lane worker during a replay. The replay's picture draws them as they were when
  it began:
  - an instant replay (in the car or at the monitor, `sub_44AB70`; in single player the session is paused): the
    session's crew and lane worker, shown or hidden, at their places of the moment it began, whatever the time replayed;
    its end (`sub_44AD50`, `sub_44ACA0`) does not touch them;
  - a file played back: the crew, if it is made (the local player's car of a type neither −1 nor 2, `sub_5626D0`), is
    born hidden and nothing shows it; the lane worker too. Neither is drawn.

### 15.4 The ground outline

Unchanged (§8.7): only the loop in the car draws it (`sub_4BAE20`), for the car driven by the player.

### 15.5 Port (rfvita, branch `crewvis`)

`race.c` `capture_crew`: the crew and the lane worker drawn as soon as they are shown, in the car, at the monitor and in
an instant replay; never in a file played back. The port's animated crew (a port feature) follows the same rule: in an
instant replay it takes its last view again with the session's clock stopped (`crew.c` `crew_hold`), and its men stay as
they were; the AI cars' crews (`~AI Pit Crews`) too. Before, the port drew them only in the car and outside a replay.
Checks: `docs/PORTING.md`, "The pit crew and the lane worker at the monitor and in a replay, and the car's livery on
them (the game's rule)".

### 15.6 Uncertain

1. Nothing of the drawing: the calls are read (H). The one point not followed is the order of the scenes of the engine's
   list; the main scene is in it (the monitor's element asks it for its view by name).
2. Test to ask in the real game (confirmation): a practice at Brianza_JR, `Pitcrew Detail` 2, `Record Replays` 1. Ask
   for a stop (the crew comes out at the stall), stop, then Escape: at the monitor, with a television camera that sees
   the stall, the still crew (two groups of mechanics and the "IN" sign) should be there. Then, in the car with the crew
   shown, an instant replay: the crew should stay at the stall for the whole replay, even at the moments the replayed
   car is on the track. Last, play the session's file back from the replays' menu: no crew at the stall, even during the
   replayed stop.

## 16. The restart of a race: the pit object and the crew (23 November 2026, copy `p2_crew`) [H unless stated]

### 16.1 What the game does

- Restart Race (the command `sub_482F60`, the Escape menu's choice 2 `sub_4BD440`, the monitor's button `sub_4C21D0`)
  closes the session (`sub_463490`: the replay `sub_452860`, the results `sub_48C600`, the career `sub_474690`) and
  raises the flag `byte_AB8AE7`; `WinMain`'s loop then starts the session again through `Game::Restart` (`sub_463DD0`),
  as every session that begins.
- `Game::Restart` calls `Sound::Restart` (`sub_54A9D0`), `VidMan::Restart` (`sub_48EB50`: the pause lifted) and
  `DynMan::Restart` (`sub_461680`). The latter, for each vehicle: `sub_481640(0)`, `sub_480D90(1, 1)`, `sub_47F840`.
- `sub_481640` makes the pit object again (`sub_55E8D0`: state 0, times cleared, both crews and the lane worker
  destroyed, then `sub_47FF90`, which makes the car's scene and its crew again, hidden) only for a vehicle loaded in a
  multiplayer session (+24389, set by `sub_480B90` in its network branch). In single player it does nothing.
- `sub_480D90` resets the car (its model, its tyres) and puts it in its garage through `sub_47FA60` → `sub_55E180`: the
  stop's state written 4 directly (or `sub_55E1A0` on the grid: 0), marked in the lane, the lane worker hidden. Nothing
  else of the pit object is touched: the crew keeps its state (§14.7), shown or hidden, on the stall or on the car; its
  times stay those of the last stop. The AI makes its stall waypoint again (`sub_430000`) and clears its approach
  (`sub_4304B0`).
- A race restarted during a stop thus leaves the game's still crew shown at the stall; the next change of the state to
  1 or 2 (`sub_562E30` → `sub_562B80`) poses it on the stall again, to 0 hides it.

### 16.2 The port (a port feature: the animated crew)

- The game's crew follows the rule above (`race.c` `crew_placed`).
- The animated crew (a port feature) ends its stop at the start of every session, a restarted race's included
  (`crew_session_start`): its men gone, the wheels they held given back to the cars (which the placement repairs), its
  journal reset. It is called again at each change of the stop's state to 1 or 2 from another state (0, 3, 4: a new
  request, a new entry into the lane), even when the game's crew stayed shown: the moment the game poses its own on the
  stall again (`crew_show`); from 1 to 2 the same call. The AI cars' crews (`~AI Pit Crews`) too.
- Before: a crew left shown kept the call of the stop before the restart. At the race's start its men came out of the
  garage and went back ("crew 0 called with the car 50.0 m from the stall's mark … A MAN MOVED WITH THE CAR" in the
  user's log), then the next stop ran on that old clock: the new front wheels never put on, the car leaving without them.
- Test (PC, `race drive log track=Brianza_JR rfm=SRGrandPrix05.rfm veh=ble_01.veh opponents=9 steps=1 nopad
  fuelat=1,2.5 cmd=Toggle_AI_Control@3,Restart_Race@97,Toggle_AI_Control@104 redrive=4`): before, "A MAN MOVED WITH THE
  CAR" 20 s into the restarted race and at the stop, only the new rear wheels put on; after, the crew gone at the
  restart, called at 98.97 s, the four new wheels put on, "the men stayed at the stall".

### 16.3 Uncertain

- The reading is enough (H). Test to ask in the real game (confirmation): `Pitcrew Detail` 2, a race at Brianza_JR, ask
  for a stop, then Restart Race while the car drives to the pits: at the restarted race's start the still crew should be
  seen at the stall (a television camera), and stay there until the next stop.

## 17. Two cars of one stall (23 November 2026, copy `p2_jerks`, outputs `st01.txt` to `st10.txt`) [H unless stated]

Seen by the user in the port: his team-mate (same `PitGroup`, same stall) drove into his car during his stop. This
section reads what the game does when two cars of one pit go to their stall at the same time.

### 17.1 One stall per pit

- A car's stall pose (`sub_482E30`) reads only its pit index (+0x5D3C; `sub_41B840` on that index; `[AUX]` 1 for the
  safety car): every car of a pit (the same `PitGroup` of the `PitGroupOrder`, as many as its line declares, sorted by
  `sub_480190`, `spec_nombre_adversaires.md` §3.3) stops on the same `PitPos` / `PitOri`. A car without a pit (−1) takes
  stall 0 (the index bounded) and shares "pit −1" with the other cars without a pit.
- Readers of +0x5D3C in the executable: only `sub_480190` (the sorting) and `sub_4314E0` (the decision, §17.2) compare
  the pits of two cars. Neither the approach (`sub_429D50`), nor the arrival at the service (`sub_562FD0`), nor the
  exit permission (`sub_55D530`), nor the decision under the yellow (`sub_430E40`) looks at another car of the pit.

### 17.2 The decision 2 s after the line: the pit's queue (`sub_4314E0`, `sub_42BFC0`)

- `sub_4314E0` receives the car's object as the list of the cars holds it (`dword_756A78`, `Value` entries;
  `sub_4625A0` calls `sub_4318C0` with each entry). Its loop walks the whole list: the AI cars and the player's car,
  whether he drives it or it is handed to the AI. It leaves itself out (the list's entries compared).
- For each other car of the same pit index, in the list's order: `m` grows by 1 if its laps of fuel (`sub_42BFC0` on
  that car: its fuel × its own laps per litre − 0.2, truncated; 100 without fuel use) are at most those of the deciding
  car; then, if the stop state of its pit object (+0x279C) is 1 ("requested"), the decision ends there: nothing is
  asked at this crossing (neither fuel, nor plan, nor status, nor tyres, nor damage, nor window, nor yellow).
- `m` does not look at the other car's state: in its garage, in the lane or being served, it counts if its laps of fuel
  are at most the deciding car's.
- State 1 lasts from the request (`sub_4277C0` → `sub_562F90`, from 0 or 4) to the entry into the lane (the `XPITIN`
  line, `sub_560290`, which sets 2 at every entry, stop requested or not); it falls back to 0 after `Preparation[0]` s
  (150). A car of the pit in the lane (2), being served (3) or leaving (4) does not hold the decision.
- The human player: his state goes to 1 at his stop request and to 2 at the lane's entry (§8.3, §14); his AI team-mates
  read his request and his fuel as an AI car's.

### 17.3 Under the yellow (`sub_430E40`)

No queue: at the opening of the pits (yellow state 3 or 4, for every car at the same instant) and at each crossing of
the line, each car decides alone. Two cars of a pit can ask for their stop at the same step.

### 17.4 In the lane: nothing waits

- The approach (`sub_429D50`) walks no other car (neither the list nor the neighbours): distance to the stall, imposed
  latitude, braking, then the car is set exactly on `PitPos` / `PitOri` under 0.5 m/s.
- The pack (`sub_430A90`) ignores a car within √3 m of its garage spot or of its stall (`sub_4245B0`, `sub_424630`: the
  position of its 40 Hz object against its own stall). For two cars of a pit, the one at the common stall is therefore
  invisible to the one arriving: that one enters its stall and is set on the first.
- The served car waits only for the cars arriving behind it in the lane (55 m, more than 2 m/s, `sub_55D530`); a car
  standing still does not hold it. The arrival at the service (`sub_562FD0`: distance to the stall's point, speed) does
  not look whether the stall is taken either.

### 17.5 Summary

The game has a single rule: a car does not decide its stop while another car of its pit has asked for its own without
being in the lane yet, and each car of the pit carrying no more fuel than it raises its fuel threshold by one lap. It
delays no stop for a car already in the lane, being served or standing at the stall, and nothing waits in the lane. It
therefore lets the collision happen: a decision taken while the other car is in the lane, at the stall or staying there
(a long stop, a short lap, a human player who does not leave); two requests without a queue (the session's end, phase
8; the retirement on a mechanical problem of the 5 s check; the pits' opening under a yellow); a request of the human
player made after his team-mate's.

### 17.6 The port before (rfvita 2b168fd)

- The pit's queue over the AI's field alone: the player's car, human or handed to the AI, was never looked at by its AI
  team-mates. This is the collision the user saw: his team-mate decided its stop during his request or his stop.
- The queue also held for a car in the lane (states 1 and 2), `m` left out the cars in their garage, and each
  team-mate's laps of fuel were counted with the deciding car's laps per litre.

### 17.7 Port (rfvita, branch `stall`, 23 November 2026)

- **The game's rule**, for both values of the choice below (`ai.c` `decide_pit`, `stall_mate`): the pit's queue walks
  the field and the player's car (its stop state and fuel given by `race.c` in `AiRace` while he drives it, its AI
  object while the AI drives it); only state 1 holds the decision; `m` counts each car of the pit with its own laps per
  litre, whatever its state.
- **The port's choice `~Shared Stall Waits A Lap`** (`port.h`, 1 on the PC and the Vita; 0 the game's rule alone), the
  user's idea:
  - **One lap later** (`stall_wait_lap`): an AI car (the player's handed to the AI included) whose decision (the line,
    or the yellow) has just asked for its stop while another car of its pit (the player's included) has asked for its
    own, is in the lane for the stall, is served or waits there, stands on the stall (its place within its length of
    the mark) or is leaving it (the game's states 10 and 19), asks nothing and decides again at the next crossing, a lap
    later.
  - **Fuel**: only if it can do that extra lap, by the game's own estimate: f ≥ 2 (f the laps of fuel 2 s after the
    line; coming in now is about one lap to the stall, a lap later about two; f ≥ 2 is F k ≥ 2.2). Otherwise it comes
    in, and the wait in the lane protects it.
  - **Imposed stops**: no delay for the stop that ends the car's session (the flag taken in a race, the lap limit
    outside a race: it parks); the game's AI has no penalty stop (stop-and-go) to serve (§7 point 7; the port gives
    penalties to the player only); a stop for damage (mechanical state 1) is delayed a lap like the others; the
    retirement on a mechanical problem (the 5 s check) does not go through the decision: the wait in the lane protects
    it.
  - **The wait in the lane** (`hold_for_stall`): a car going to its stall while another car of the pit is served or
    waits there, stands on it, is leaving it, or goes to the stall nearer to it (the nearer one goes, the lower index at
    a tie) stops on the lane's line before its stall, where the approach starts moving toward the stall (1.34 K from the
    mark): its ceiling A the distance left to that point (the lane's file law, v_o + d' − 7, behind a car standing 7 m
    further), the brake 1 within 0.5 m; it goes on when the stall is free. A car following it in the lane's file (within
    1.5 m across) stops behind it by the same law, without the 5 m/s floor (which would take it into it), and the file
    waits in turn.
  - **The same step**: two decisions at the same step pass one after the other (the second sees the first's request:
    the game's queue); two cars entering the lane at the same step: the one nearer to the stall goes, the other waits.
- Tests: manual, "AI: two cars of one stall".

### 17.8 Uncertain

- What the real game shows when an AI car is set on a car already at the stall (the contact's push, a retirement?):
  not observed. Test to ask for: a race at Brianza_JR with the `OWChallenge06` series (two cars per pit), stop one's car
  at its stall and stay there while its team-mate comes in.
- The human player's place that the port compares with the stall's mark is his car's (the 40 Hz object, as for an AI
  car).
