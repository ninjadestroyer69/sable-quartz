# Clean-room specification — Transmission of the player's car (rFactor 1.255)

12 November 2026. Spec of phase 1 (§6.2 and §7.2 of `spec_physique_inventaire.md`, record §4.16). It serves to port:
- the clutch and the input shaft;
- the gearbox, the shifts and the semi-automatic mode;
- the automatic gearbox (aid `Shift Mode`);
- the two-wheel-drive differential (the 4WD is summarised in §5.4, for phase 4);
- the link with the engine (`EngineInertia`, `ClutchInertia`, torque transmitted).

**Sources.**
- `rFactor.exe` 1.255, private copy `p1_trans/rf.i64`. Queries `p1_trans/cmd.txt`, raw outputs `p1_trans/o1.txt` to `o7.txt`.
- Decompilations already done by the inventory: `physinv/dec/drive.txt`, `inputs.txt`, `prep.txt`, `hdv_read.txt`, `gears.txt`.
- The delicate points were read again in the disassembly: constants, direction of the comparisons, order of the tests.
- Player's files, read without modification: HDV, engines and gearboxes of the AE86 N2, of the Hammer and of the FBMW07.
- Port: `game/physics.c`, read without modification. The functions are cited by their name.

These readings served to understand the behaviour. No output of the exe is reproduced. The `sub_XXXXXX`, addresses and offsets are **landmarks**.

**Notes cited, not redone here.**
- `spec_integrateur.md`: midpoint, stages, locks (§3.5).
- `spec_aides.md`:
  - §1.2: couplings of the aids (automatic gearbox → automatic clutch, lift / blip bits);
  - §8: Auto Reverse;
  - §9: Repeat Shifts, override time, `AllowManualOverride`, Hold Clutch On Start;
  - §12: order in `sub_57BE30`.
- `spec_ai_physics.md` §2.6: the differential "per gear" and the launch, which are the model of **the AI**.

---

## 0. What to remember

1. **Three rotations.** The player's transmission has three rotation speeds:
   - the engine ω_e, with the sole inertia `EngineInertia`;
   - the gearbox input shaft ω_s, on the gearbox side of the clutch, with the inertia `ClutchInertia`;
   - the wheels.

   Three couplings link them:
   - the **clutch** between the engine and the shaft: capacity `ClutchTorque`·(1 − c)·(1 − c_s);
   - the **gearbox** between the shaft and the driven wheels: rigid once synchronised; before, a synchro of ±`BaulkTorque`;
   - the **brake** of each wheel.

   All are stuck / slipping locks, solved together as a linear system, with a cut of the stage at the instants when two speeds meet (`sub_573720`).
2. **Losses.** There is no efficiency. A constant friction torque `ClutchFriction` acts on the input shaft: linear below 2 rad/s, ×0.35 in neutral. It also brakes when lifting off and when freewheeling.
3. **Shift** (`sub_56C330`, then `sub_577170` at each step).
   - On request: neutral at once, timer `Up/DownshiftDelay`.
   - At the end of the timer: the gear is engaged. The synchro ±`BaulkTorque` brings the shaft to the speed of the wheels, then the gearbox is rigid.
   - **Semi-automatic** (`SemiAutomatic`=1, default): automatic lift and blip according to r* (rpm that the new gear will give). Second clutch factor c_s = 1 − t/`ClutchTime` after the engagement.
   - **Classic gearbox with automatic clutch**: the same thing, on the clutch command c, and lift / blip only with the aids Auto Lift / Auto Blip.
4. **Automatic clutch** (aid). c = 1 in neutral or below idle₀. Between idle₀ and idle₁: c = max(pedal; rpm ramp; 1 − throttle). Above: the pedal. The progressive engagement `ClutchEngageRate` serves only at the start (1st from N, reverse), at a speed proportional to the rpm.
5. **Automatic gearbox.**
   - Upshift above U = `UpshiftAlgorithm[0]`·ω_lim, clutch stuck to within 1 rad/s.
   - Downshift below D_g = max(idle₁; U·(ρ_g/ρ_{g−1})·f_g). f_g is taken from `DownshiftAlgorithm`, averaged with the 3rd value on an **oval**.
   - Grip thresholds on all the driven wheels.
   - N → 1 with throttle ≥ 0.2 and rpm > idle₁; 1 → N with throttle < 0.2 and rpm < idle₁.
6. **Differential of the player.**
   - L = P·Δ + sign(Δ)·(c_A·|A| + Pre), shared ±L/2.
   - Δ: left–right gap predicted at mid-stage, with the tyre torques alone.
   - A: axle torque of the previous stage. c_A = `DiffPower` under power, `DiffCoast` on coast.
   - L is brought back so as not to invert Δ. It is **not** the "per gear" cap of the AI.
7. **Strongest differences of the port** (Corrected on 22 November 2026: the port before phase 1, ported the same day (manual "Phase 1: transmission (12 November 2026, `spec_transmission_joueur.md` §2–§5, §7.1–§7.4; inventory §4.16)"): today the player's drivetrain is the game's law of §5 at each stage (`physics.c` `trans_pass`, `trans_meshed`, the game's lock rule since 21 November 2026, `spec_multicorps.md` §21); kept as history):
   - clutch ramp of about 0.5 s after each upshift of the AE86, instead of a synchro of about 0.05 s;
   - efficiency 0.95 instead of `ClutchFriction`;
   - AI differential: ±336 N·m per wheel instead of ±705 N·m on the AE86 in 1st at full throttle;
   - no lift, blip only during the neutral;
   - automatic gearbox with its own thresholds;
   - shift logic at 60 Hz.
8. **Approach of phase 1.** Write an original transmission step that follows the law of `sub_573720` described in §5: it is a **lasting** law. The port calls it once per pass of 1/360 s, with the torques of the start of the pass (Euler). The port's implicit stiffness of the tyre is kept **provisionally**, as an apparent inertia of the wheels. Phase 2 will call the same function twice per step.

---

## 1. Landmarks and conventions

### 1.1 Fields of the player's car (`dbl_B1AF30`, landmarks)

| Offset | Content |
|---|---|
| +0x08 | effective throttle γ (read by the engine curve) |
| +0x18 | c_s, second clutch factor (semi-automatic), set back to 0 at each step |
| +0x20 | c, clutch command (1 = disengaged): pedal or automatic clutch |
| +0x8C | dt = 1/360 s |
| +0x95 | `AllowManualOverride` |
| +0x244 | lift / blip mode (bit 1 lift, bit 2 blip; `spec_aides` §1.2) |
| +0x2F4, +0x2FC | `AutoUpshiftGripThresh`, `AutoDownshiftGripThresh` |
| +0x2790 | ω_e, speed of the engine (rad/s) |
| +0x27A8 | 1/`EngineInertia` |
| +0x27B8, +0x27C0, +0x27C8 | idle₀, idle₁ (`IdleRPMLogic`), 1/(idle₁ − idle₀) |
| +0x27D0 | U, automatic upshift threshold |
| +0x27D8 + 8·g | D_g, downshift threshold of gear g |
| +0x2818, +0x2820, +0x2828 | ω_lim (setting of the limiter), ω_lim − L/2, ω_lim + L/2 (L = `RevLimitLogic`) |
| +0x2830 | 2 × rpm of the last point of `RPMTorque` (cap of the reading of the curve) |
| +0x2900 | aero intake term (engine curve) |
| +0x2A24 | driven wheels: 0 rear, 1 four, 2 front |
| +0x2A28 | P = value of the setting `DiffPump` × `DiffPumpTorque` |
| +0x2A30, +0x2A38, +0x2A40, +0x2A48 | values of the settings `DiffPower`, `DiffCoast`, `DiffPreload`, `RearSplit` |
| +0x2A50 … +0x2AA8 | 4WD effects (3 × 4 values) |
| +0x2AB0 | torque of the shaft brought back to one wheel, last segment of the previous stage (serves for A) |
| +0x2AB8 | ω_s, speed of the input shaft |
| +0x2AC8, +0x2AD0 | `ClutchInertia`, its inverse |
| +0x2AD8, +0x2AE0, +0x2AE8 | `ClutchTorque`, `ClutchWear` (read, unused), `ClutchFriction` |
| +0x2AF0 | `ClutchEngageRate` × dt |
| +0x2AF8 | `BaulkTorque` |
| +0x2B00 | `SemiAutomatic` |
| +0x2B04 | timer of the shift (positive: neutral remaining; negative: time since the engagement) |
| +0x2B0C, +0x2B14, +0x2B1C | `UpshiftDelay`, −`UpshiftClutchTime`, `UpshiftLiftThrottle` |
| +0x2B24, +0x2B2C, +0x2B34 | `DownshiftDelay`, −`DownshiftClutchTime`, `DownshiftBlipThrottle` |
| +0x2B3C | gearbox torque T_g of the last stage (telemetry) |
| +0x2B44, +0x2B4C | final drive ratio, its inverse |
| +0x2B54 | `ForwardGears` |
| +0x2B58 + 8·i | overall ratio of index i: i = 0 reverse (**negative**), i = 1 … n forward gears |
| +0x2B98 | gear engaged (0 neutral, −1 reverse) |
| +0x2B9C | aimed gear |
| +0x2BA0 | direction of the shift in progress: +1, −1 or 0 (none) |
| +0x2BA4 | copy of the direction, kept after the end of the shift |
| +0x1E24 | body |

**Wheel i** (car + 0x448 + 0x600·i):
- +0xC4: angle;
- +0xD4: speed ω_i;
- +0xEC: 1/I_i;
- +0xF4: available brake torque T_b,i, set by `sub_57BE30`: command × `BrakeTorque` × fading + `FrictionTorque`;
- +0x15C: grip g of the wheel, set back to 0 at the start of each computation of the tyre;
- +0x560: useful brake torque;
- +0x568: `FrictionTorque`.

### 1.2 Signs

- In the game, a wheel that moves forward has a **negative** speed. The shaft and the engine are positive going forward.
- **This spec writes everything in the port's convention: wheel positive going forward.** The formulas below are the game's, after the change of sign of the wheels. This change was checked on each equation.
- ρ_g: overall ratio of gear g (gearbox × final drive). It is negative for reverse.
- n: number of driven wheels. q = ρ_g/n.
- T_g: torque that the gearbox takes from the input shaft. Each driven wheel receives q·T_g.
- T_c: torque of the clutch received by the engine. The shaft receives −T_c.

---

## 2. Reading and preparation

### 2.1 Keys and defaults

HDV reader: `sub_5AB930`, sections `[DRIVELINE]` and `[CONTROLS]`. Engine reader: `sub_5AAD90`. Defaults: constructor `sub_5AA540`. Preparation: `sub_57F6F0`.

| Key | Default of the constructor | Preparation (`sub_57F6F0`) |
|---|---|---|
| `ClutchTorque` | **none** | copied |
| `ClutchInertia` | **none** | copied, and its inverse |
| `ClutchFriction` | **none** | copied |
| `BaulkTorque` | **none** | copied |
| `ClutchWear` | none | copied, unused |
| `ClutchEngageRate` | 0.5 /s | × dt (1/360) |
| `AllowManualOverride` | 1 | byte +0x95 |
| `SemiAutomatic` | 1 | |
| `UpshiftDelay`, `DownshiftDelay` | 0.1 s | |
| `UpshiftClutchTime`, `DownshiftClutchTime` | 0.2 s | stored with the minus sign |
| `UpshiftLiftThrottle` | 0 | bounded to [0; 1] |
| `DownshiftBlipThrottle` | 1.0 | bounded to [0; 1] |
| `WheelDrive` | **none** (text REAR / FOUR / FRONT → 0 / 1 / 2; other text ignored) | |
| `ForwardGears` | **none** | |
| `DiffPumpTorque` | 200 | × value of the setting `DiffPump` |
| `DiffPump/Power/Coast/Preload`, `RearSplit` (`Range`/`Setting`) | settings | value = min + step·notch |
| `Pump4WDEffect` | (1; 1; 1) | |
| `Power4WDEffect`, `Coast4WDEffect`, `Preload4WDEffect` | (0; 0; 0) | |
| `[CONTROLS]` `UpshiftAlgorithm` | (0.975; 0) | 2nd value × π/30 at the reading (rpm → rad/s) |
| `[CONTROLS]` `DownshiftAlgorithm` | (0.91; 0.8; 0.6) | |
| `[CONTROLS]` `AutoUpshiftGripThresh`, `AutoDownshiftGripThresh` | 0.63 | |
| `[CONTROLS]` `Handbrake4WDRelease` | 2.0 | floor 0.001 |
| engine `EngineInertia` | **none** | inverse |
| engine `IdleRPMLogic`, `RevLimitRange`, `RevLimitLogic` | see `sub_5AA540` | idle₀, idle₁, ω_lim, L |

**Without default.** The HDV object is a local variable of `sub_581220`, and the constructor does not write these seven fields. A missing key therefore gives an **undefined value** in the game.
- The 32 installed HDVs give the six gearbox keys.
- All the engine files give `EngineInertia`.
- The port must keep a fallback, but report it as "outside the game" (message or journal), without claiming that it is a default of the game.

**Settings** (`sub_5B5140`).
- The number of notches of a `Range` is brought to at least 1.
- The notch is bounded to [0; n − 1].
- Example: `DiffPowerRange=(0.25, 0.25, 0)` of the Hammer is therefore worth 0.25.

### 2.2 Gears

- **Gearbox file** (`sub_5B3040`).
  - `sub_5B3000` first empties the two lists: **there is no default gear**.
  - Lines `ratio=(driving, driven)` as integers, in `[GEAR_RATIOS]` and `[FINAL_DRIVE]`. `bevel` is read in `[FINAL_DRIVE]`, default (30; 42) (PORTING, "Gear and final drive ratios").
  - An empty line or a new header ends the section.
  - Each list is sorted by `sub_5B2E60`, from the largest driven/driving ratio to the smallest. The sort is not stable for ties.
- **Overall ratio** (`sub_5B2F40`) = (bevel_driven × gear_driven × final_driven) / (bevel_driving × final_driving × gear_driving), computed in integers then divided. It is 0 if:
  - an index is outside the list;
  - a driving tooth count is ≤ 0;
  - or bevel_driving ≤ 0.
- **Final drive alone** (`sub_5B2FB0`): same rule without the gearbox.
- **Table** (`sub_57F6F0`), for i = 0 … `ForwardGears`: overall ratio of the setting i + 45 (`sub_5B38B0`).
  - Setting 45 is `ReverseSetting`; its value is **changed in sign**.
  - Settings 46 … 52 are `Gear1Setting` … `Gear7Setting`.
  - The final drive (`sub_5B38E0`) and its inverse are stored separately. The inverse is 0 if the final drive is zero.
- **Resampling** (end of the section `[DRIVELINE]` of `sub_5AB930`, once per section).
  - Condition: `ForwardGears` > 1, at least 2 lines `GearNSetting` read in the section, and a number of lines different from `ForwardGears`.
  - Gear i (0 … N−1) takes the notch interpolated at the position i·(m−1)/(N−1) between the m notches read, rounded to the nearest.
  - The result is kept only if it is in the list.
  - It is a reading rule (phase 0); no installed vehicle triggers it in its base section.

### 2.3 Thresholds of the automatic gearbox (`sub_57F6F0`, once)

- **U** = `UpshiftAlgorithm[0]` × ω_lim, ω_lim being the value of the setting of the limiter, in rad/s.
- **If `UpshiftAlgorithm[1]` > 0**: U = `UpshiftAlgorithm[1]` (rad/s) + notch of the limiter × step of `RevLimitRange`. The absolute threshold therefore follows the notches of the limiter above the minimum. No installed HDV uses this form.
- **Downshift**, for g = 2 … n, with the overall ratios ρ:
  - φ_g = (ρ_{g−1} − ρ_1)/(ρ_{n−1} − ρ_1), or 1 if the denominator is zero;
  - f_g = `Down[1]` + φ_g·(`Down[0]` − `Down[1]`);
  - **on an oval**, f_g ← (f_g + `Down[2]`)/2;
  - D_g = max(idle₁; U·(ρ_g/ρ_{g−1})·f_g).
- D_0 and D_1 are idle₁; they do not serve.
- **Oval**: `byte_9D4B56` = 0. This flag is 1 by default. The track reader (`sub_48BD00`) sets it to 0 for a `TrackType` "superspeedway", "superspeedway oval", "speedway", "speedway oval", "short track" or "short track oval" (Corrected on 22 November 2026: "superspeedway" was missing, §11). Elsewhere, it chooses `PassingBeforeLineRoad` when it is 1. It is therefore indeed "road course". Uncertainty 8 of `spec_speed.md` is resolved: the averaging with the 3rd value is done **on an oval**.

### 2.4 Initial state (`sub_57F6F0`)

- Gear engaged, aimed gear, direction and copy of the direction: 0.
- ω_e = ω_s = 0. A = 0.
- Last shift: type 3, target −2, date 0.
- The pose of the car (`sub_5780E0`) then puts the engine at idle.

### 2.5 More than seven forward gears: what the game does (30 November 2026, copy `p2_gears`) [H]

Read for the engine's extension (`PORTING.md`, "More than seven forward gears (an extension of the engine)"). No
installed vehicle asks for more than seven gears (the user's `GameData`, the `rFactor SSTR` archive and RallyWorld:
`ForwardGears` 1 to 7); this section is a reading of the executable, not an observation.

**Where the seven is fixed.** Nowhere as a bound on `ForwardGears`: the reader (`sub_5AB930`) takes the integer as it is
(+0x2388 of the vehicle definition) and every user loops up to it. The seven is the size of the tables:
- the garage object (`spec_garage_moniteur` §1): the general settings 46 to 52 are `Gear1Setting` … `Gear7Setting`,
  read by those seven names only (`Gear8Setting` is never looked for), and setting 53 is `NumPitstops`;
- the player's physics (`sub_57F6F0`, §1.1): the overall ratios at +0x2B58 + 8·i hold reverse and seven gears, the
  next field being the gear engaged (+0x2B98); the downshift speeds D_g at +0x27D8 + 8·g hold g = 0 … 7, the next field
  being the rev limiter's speed ω_lim (+0x2818);
- the AI's object (`sub_5A1630`, `spec_ai_physics` §22, §25): the overall ratios as floats at +0x31F4 + 4·i (reverse
  and seven gears), followed by the final drive (+0x3214), the gear engaged (+0x3218), the aimed gear (+0x321C) and the
  number of gears itself (+0x3220); the downshift speeds at +0x3248 + 4·g for g = 0 … 7 (all set first to 1.03 × the
  idle); the differential's limits and lock speeds per gear for g = −1 … 7 only (+0x3114[g], +0x3138[g]);
- the GENERAL page's seven gear spinners and the chart's count (`sub_5B4ED0`: the present settings from 46, at most to
  52), the `.svm` writer's loop (`sub_5B77B0`: settings 46 to 52, `Gear%dSetting`), the direct gear commands (First …
  Seventh Gear, `spec_commandes` 4.3), the HUD's and the cockpit's gear ('0' + gear, one character: `sub_4B5FB0`,
  `sub_565340`), the replay's car state (class 0, subtype 8 + gear, the subtypes 7 to 15 being the states that the
  decimation keeps as such, `spec_replay` §3.2).

**What the game does with `ForwardGears` = n > 7** (each point read in the code above; none seen in the game):
1. **Garage.** The settings 46 to 45 + n are marked present, without a bound: from the eighth on, the number of pit
   stops and the stops' fuel (53 to 56, present anyway), and from n = 12 the bytes past the 57 general settings. With 2
   to 7 `GearNSetting` lines and n different from their number, the spreading of §2.2 writes the steps of the settings 46
   to 45 + n: the eighth and later gears' steps land on the number of pit stops and the stops' fuel (each kept only if
   below that setting's number of steps). The page shows seven gears, the chart at most seven, the `.svm` seven.
2. **Player's physics** (`sub_57F6F0`). The ratio of "gear 8" is computed from setting 53, the number of pit stops' step
   taken as an index into the gear list. It is written over the gear engaged and the aimed gear (+0x2B98), which the
   preparation then sets back to 0; the ninth over the direction and its copy (+0x2BA0), and so on. The downshift speed
   computed for the eighth gear, D_8 = max(idle₁; U·(ρ_8/ρ_7)·f_8), lands on ω_lim, the rev limiter's speed set a few
   lines before from the `RevLimit` setting: the step's limiter (`sub_577170`) then holds the engine to D_8 instead of
   the setting's value. D_9 and D_10 land on ω_lim ∓ L/2, D_11 on the cap of the torque curve's reading (+0x2830).
   Driving: Shift Up and the automatic gearbox go up to n (§4.1, §4.3: g < `ForwardGears`); in the eighth gear the
   table's entry is the two integers of the gear engaged and the aimed gear read as a double (about 10⁻³¹⁰): no
   ratio, the engine and the wheels are not coupled (neither drive nor engine braking).
3. **AI** (`sub_5A1630`). The eighth gear's ratio is overwritten at once by the final drive alone (+0x3214): the AI's
   eighth gear is the final drive with a gearbox ratio of 1. The ninth's is written over the gear engaged, which the
   preparation had already set to 0: the AI starts with the float's bits as its gear. From n = 11 the table's entry is
   the number of gears (+0x3220) that bounds the loop itself. The eighth gear's downshift speed (+0x3268) is overwritten
   by a value written later in the same preparation; the differential of the eighth gear reads past its table (the lock
   speed of reverse as its limit, the fuel +0x3158 as its lock speed). The AI's gearbox (`sub_421E40`) goes up while the
   gear is below +0x3220 (`spec_ai_physics` §19).
4. **HUD and cockpit.** '0' + gear: a tenth gear shows ':', an eleventh ';'.

So the game holds seven forward gears; an HDV that asks for more gets a broken eighth gear (and, for the player, a rev
limit moved), and from the ninth on corrupts its own state.

**The port's extension** (30 November 2026, the maintainer's decision: a permanent extension of the engine, not a port
choice): a car has the forward gears its HDV declares, up to `PHYS_GEARS_MAX` (40, the replay's bound: 8 + 40 is the
last subtype of the game's car states, 7 to 48, `spec_replay` §3.4), in every table, the player's and the AI's, the
garage (`Gear8Setting` and up), the `.svm`, the replays, the HUD and the cockpit. A car of seven gears or fewer reads,
computes and shows exactly what it did; the points 1 to 4 above are not reproduced. `PORTING.md`, "More than seven
forward gears (an extension of the engine)".

---

## 3. Place in the step and rate

| What | Function | Rate |
|---|---|---|
| Gear requests, automatic gearbox, automatic clutch, Hold Clutch | `sub_57BE30` | once per step of 1/360 s, before the stages |
| Shift in progress (timer, engagement, lift / blip, c_s), then limiter, idle, starter | `sub_577170`, called at the end of `sub_57BE30` | once per step |
| Transmission and locks | `sub_573720` | at each stage: stage 1 over h/2 from the state of the start; stage 2 over h from the state of the start restored, with the torques of the middle |
| Saving and restoring of ω_e, ω_s, ω_i and of the angles | `sub_575510`, `sub_56B5A0` | around the stages |

- A (+0x2AB0) **is not restored**. Stage 2 uses the value of stage 1; stage 1 of the next step, that of stage 2.
- The timer, c and c_s are set for the whole step.
- The engine torque is read at the rpm of the **start of the step**, in both stages (`spec_integrateur` §3.5).

---

## 4. Commands of the step

### 4.1 Gear request (`sub_56C330`)

Inputs: the requested gear r and the origin of the request:
- 0: sequential;
- 1: direct selection or neutral button;
- 4: automatic.

If r equals the current **aimed** gear, nothing happens. Otherwise:
1. **Direction of the shift**:
   - r = −1: +1 (reverse is handled as an upshift);
   - r = 0: 0;
   - otherwise: +1 if r is greater than the gear **engaged**, −1 otherwise.
   - Special case: direct selection (origin 1), neutral engaged and r > 0. If r* = (mean speed of the driven wheels) × ρ_r goes beyond ω_e, the direction becomes −1 (handled as a downshift, with blip).
2. Copy of the direction (+0x2BA4) ← direction. Aimed gear ← r. **Gear engaged ← 0 (neutral at once).**
3. Timer ← `UpshiftDelay` if the direction is +1, otherwise `DownshiftDelay`. Shift sound.
4. Memorisation of the type (2 manual downshift, 3 manual upshift, 5 automatic downshift, 6 automatic upshift, otherwise the origin), of the target and of the date. It is for the filters of `spec_aides` §9.

**Consequences.**
- The sequential requests start from the **aimed** gear (`sub_57BE30`). Quick presses follow one another; each one restarts the timer.
- During the neutral of a shift, the gear engaged is 0. A new request towards a gear > 0 is therefore always counted as an **upshift** (delay and lift of an upshift), even if it is a downshift. It is faithful to the game.
- The neutral (r = 0) is immediate. No shift is then "in progress".

### 4.2 Filters of the manual requests

`spec_aides` §9 gives Repeat Shifts and the override times. `AllowManualOverride` = 0:
- a manual upshift is refused if the upshifts are automatic (bit 1 of `Shift Mode`) and the gear engaged is ≥ 0;
- a manual downshift is refused if the downshifts are automatic (bit 2) and the gear engaged is ≥ 1.

### 4.3 Automatic gearbox (`sub_57BE30`)

**Entry conditions**, all required:
- effective `Shift Mode` ≠ 0;
- no sequential request at this step;
- the last shift was automatic (type > 3), or `Manual Shift Override Time` + date of the last shift < now.

**According to the gear engaged g.**
- **g = −1**: only Auto Reverse (`spec_aides` §8).
- **g ≥ 1 and no shift in progress** (+0x2BA0 = 0):
  - **If ω_e > U (strict)**, upshift towards g + 1 if:
    - g < `ForwardGears`;
    - the launch control is not armed (state ≠ 1);
    - |ω_e − ω_s| < 1 rad/s (clutch stuck);
    - `Shift Mode` ≠ 2;
    - g_i > `AutoUpshiftGripThresh` for **each** driven wheel (`sub_56BB30`, strict inequality).
  - **Otherwise (ω_e ≤ U)**, if `Shift Mode` ≠ 1:
    - g = 1: shift to **neutral** if the driver's throttle < 0.2 and ω_e < idle₁;
    - g ≥ 2: downshift towards g − 1 if ω_e < D_g and g_i > `AutoDownshiftGripThresh` for each driven wheel. There is no clutch condition.
- **g = 0 and no shift in progress**:
  - first Auto Reverse;
  - then **1st** if the driver's throttle ≥ 0.2, ω_e > idle₁ and `Shift Mode` ≠ 2.

**Details.**
- The "driver's throttle" is the raw input: after the swap of the pedals of Auto Reverse or of Autopit, before the aids.
- g_i is the grip of wheel + 0x15C (defined by `spec_pneu_joueur`). It is set back to 0 at the start of the computation of the tyre: a driven wheel in the air (g = 0) blocks the automatic shifts.
- Constants: 0.2 (`dbl_6827E0`), 1.0 (constant loaded at the start of the block).

Then come the manual requests (direct selection, sequential, neutral button), handled by `sub_56C330`.

### 4.4 Clutch command c (`sub_57BE30`)

1. c ← clutch input of the controller (pedal). The final value of the previous step, c_prev, is kept.
2. **Automatic clutch** (effective aid ≠ 0):
   - **neutral engaged** (gear 0, including during the delay of a shift): c = 1;
   - **ω_e < idle₀**: target = 1;
   - **idle₀ ≤ ω_e < idle₁**: target = max(c_pedal; (idle₁ − ω_e)/(idle₁ − idle₀); 1 − driver's throttle);
   - **ω_e ≥ idle₁**: target = c_pedal;
   - **progressive engagement**: if c_prev > target and ω_s < ω_e, and if the gear engaged is 1 with a copy of the direction = +1 (1st engaged from N or from reverse), or if it is reverse:
     c = max(target; c_prev − `ClutchEngageRate`·dt·(ω_e − idle₀)/(ω_lim + L/2 − idle₀)).
     Otherwise c = target.
   - The engagement is therefore all the faster as the engine turns fast. It is zero at idle₀ and is worth `ClutchEngageRate` per second at the top of the limiter.
   - It stops as soon as the shaft has joined the engine. The copy of the direction is not set back to zero: each re-engagement in 1st stays progressive as long as the 1st has stayed engaged since N.
3. **Hold Clutch On Start** (`spec_aides` §9.4): c = 1 during the lights.
4. The launch control (phase 4) also writes c.

Without automatic clutch, c is the pedal. The port has no pedal; it must keep the automatic clutch on by default, as today.

### 4.5 Shift in progress (`sub_577170`, once per step)

At the start, **c_s ← 0**. If a shift is in progress (direction ≠ 0):
1. r* = (mean speed of the driven wheels, sign of forward motion) × ρ of the **aimed** gear. For reverse, ρ is negative.
2. Timer −= dt. If timer ≤ 0: **gear engaged ← aimed gear**.
3. **If r* = ω_e exactly**: end of the shift (direction ← 0), gear engaged ← aimed gear, even during the delay.
   - Typical case: gearbox and clutch stuck, so ω_e = ω_s = r*.
   - Other case: wheels and engine stopped, engagement without delay.
4. **Semi-automatic gearbox** (`SemiAutomatic` ≠ 0), without regard to the aids:
   - upshift: if r* < ω_e, γ ← min(γ; `UpshiftLiftThrottle`);
   - downshift: if r* > ω_e, γ ← max(γ; `DownshiftBlipThrottle`);
   - after the engagement (timer < 0): as long as −timer < `ClutchTime`, **c_s = 1 − (−timer)/`ClutchTime`**;
   - then, the shift ends when **r* = ω_s exactly**, that is when the gearbox is synchronised;
   - with `ClutchTime` = 0 (upshifts of the AE86), c_s stays 0: the clutch is closed from the engagement.
5. **Classic gearbox with automatic clutch** (aid ≠ 0):
   - upshift: lift (same rule) only if bit 1 of the mode +0x244 is set;
   - downshift: blip only if bit 2 is set;
   - after the engagement, as long as −timer < `ClutchTime`: **c ← max(c; 1 − (−timer)/`ClutchTime`)**;
   - beyond: end of the shift.
6. **Classic gearbox without automatic clutch**: nothing. The shift ends only by rule 3. It is without practical effect, because the automatic gearbox imposes the automatic clutch.

**Then, in the same function** (`spec_freins_moteur`):
- limiter: if ω_e > ω_lim − L/2, γ ← min(γ; max(0; (ω_lim + L/2 − ω_e)/L));
- idle;
- stall and starter. The start requires neutral or c = 1. With the automatic downshift, the game first goes to neutral.

**The lift and the blip therefore come before the limiter and the idle**: a blip does not go beyond the limiter, and a lift at 0.066 can be raised by the idle.

**Engagement and number of steps.** The step of the request already counts the timer down. The neutral therefore lasts ⌈delay·360⌉ − 1 steps:
- delay < 1/360 s: no step in neutral;
- delay an exact multiple of 1/360 s: one step of uncertainty, because of the rounding of the repeated subtraction.

---

## 5. Transmission at each stage (`sub_573720`, stage duration a)

### 5.1 Inputs

- **Tyre torque** τ_i (`sub_5695E0`). It is the component, on the axis of the wheel, of the torque accumulated on the wheel body by the evaluation. It is removed from the body.
- **Friction of the shaft**:
  - F₀ = `ClutchFriction`, × 0.35 (`dbl_6989A8`) if the gear **engaged** is 0, including during the delay of a shift;
  - F = −F₀ if ω_s > 2; +F₀ if ω_s < −2; −F₀·ω_s/2 in between (constants 2.0 `dbl_673928`, −2.0 `dbl_6EF970`, −0.5 `dbl_6A7C98`).
- **Engine torque** T_e. With ω′ = min(ω_e; cap +0x2830), T(ω, γ) being the curve of `sub_56C800` and T₀(ω) = T(ω, 0):
  - ω′ > 2: T_e = T(ω′, γ);
  - 0 ≤ ω′ ≤ 2: T_e = [T(ω′, γ) − T₀(ω′)] + T₀(ω′)·ω′/2;
  - ω′ < 0 and ω_e ≥ −2: T_e = T₀(|ω′|)·ω′/2;
  - ω_e < −2: T_e = −T₀(|ω′|).
  - The closed-throttle part therefore vanishes linearly at 0. The throttle part stays whole.
- **Clutch capacity** C = `ClutchTorque`·(1 − c)·(1 − c_s).
- **Brakes**: T_b,i (+0xF4) = command × `BrakeTorque` × fading + `FrictionTorque`, set by `sub_57BE30`. The rolling resistance is part of the tyre torque, not of T_b.

### 5.2 Engine reaction on the body

- At the start of the stage, the body receives (T_e + F) about its longitudinal axis z (+z towards the rear). The columns 0x2C, 0x44, 0x5C of the orientation of the body give this axis.
- At each segment (§5.7), the body receives in addition −T_g·z × weight of the segment, plus the share of the propeller shaft (§5.8).
- **For a single body**: the total is z·(I_e·ω̇_e + I_s·ω̇_s), the reaction of the acceleration of the rotating parts. It is zero in steady state.
- The engine therefore turns about the axis pointing forward. A blip makes the body roll. The effect is small; see §7.

### 5.3 Two-wheel-drive differential

Driven wheels G and D (left, right; 2, 3 in rear-wheel drive; 0, 1 in front-wheel drive). L is computed **once** per stage, before the solving:

1. **Predicted Δ** = (ω_G + (a/2)·τ_G/I_G) − (ω_D + (a/2)·τ_D/I_D). Only the tyre torques enter: neither brake, nor transmission.
2. **A** = ρ·T_g of the last segment of the previous stage. It is (−2) × (+0x2AB0) in the game's sign. A > 0 under power.
3. **Locking torque**:
   - L = P·Δ + sign(Δ)·(c_A·|A| + Pre);
   - c_A = `DiffPower` if A > 0, `DiffCoast` if A ≤ 0; Pre = `DiffPreload`;
   - **if Δ = 0 exactly, L = 0**: the preload does not act.
4. **No inversion**: Δ′ = Δ − (a/2)·(L/2)·(1/I_G + 1/I_D). If Δ′ and Δ are of opposite signs, L/2 ← (L/2)·Δ/(Δ − Δ′). The predicted gap is then exactly cancelled.
5. τ_G −= L/2; τ_D += L/2. These torques stay fixed for all the segments of the stage.

The differential therefore acts as a lock whose capacity is c_A·|A| + Pre + P·|Δ|. Below this capacity, it equalises the two wheels in half a stage duration.

### 5.4 Four-wheel drive (for phase 4, summary)

1. Each wheel receives a quarter of the torque of the shaft (q = ρ/4).
2. **Correction of the split**, with the previous A (A = (−4) × (+0x2AB0)) and s = value of `RearSplit`: each front wheel receives (s − 1/2)·A/2 less, each rear one as much more. The rear total is s·A, but with a delay of one stage.
3. Three lockings, in order, each with the law of §5.3 where P, `DiffPower`, `DiffCoast` and `DiffPreload` are multiplied by the effect of the differential concerned (`Pump/Power/Coast/Preload4WDEffect`[0 centre, 1 front, 2 rear]):
   - **centre**: Δ = predicted front mean − predicted rear mean; A whole; L/4 per wheel, front against rear; non-inversion on (a/2)·(L/8)·Σ1/I;
   - **front**: wheels 0 and 1, A·(1 − s);
   - **rear**: wheels 2 and 3, A·s.
4. **Handbrake** (centre only): if the handbrake command hb ≠ 0 and R = `Handbrake4WDRelease` < 2, L_centre × bound((R − hb)/(R/2); 0; 1).

### 5.5 Equations

Unknowns: B_i (brake torque of wheel i), T_g, T_c. Ĩ_i = I_i in the game (§7.2 for the port).
- **Engine**: I_e·ω̇_e = T_e + T_c.
- **Shaft**: I_s·ω̇_s = F − T_c − T_g.
- **Wheel i**: Ĩ_i·ω̇_i = τ_i + B_i + δ_i·q·T_g, with δ_i = 1 for a driven wheel.

| Lock | Stuck | Free |
|---|---|---|
| Wheel i | ω_i = 0; B_i unknown | B_i = −sign(ω_i)·T_b,i |
| Gearbox (gear ≠ 0) | ω_s = ρ·mean(ω_driven), that is ω̇_s = q·Σ_driven ω̇_i; T_g unknown, **without a limit** | T_g = sign(ω_s − ρ·mean)·`BaulkTorque` (synchro) |
| Gearbox (neutral) | never | T_g = 0 |
| Clutch | ω_e = ω_s, that is ω̇_e = ω̇_s; T_c unknown | T_c = sign(ω_s − ω_e)·C |

**Starting state of each stage**, by exact equalities:
- wheel stuck if ω_i = 0;
- gearbox stuck if |ω_s − ρ·mean| < 10⁻⁹ (`sub_568BB0`);
- clutch stuck if ω_e = ω_s.

### 5.6 Solving

1. The game assembles a 6 × 6 system (4 brakes, T_g, T_c). It solves it by Gauss-Jordan elimination with a row swap on a zero pivot (`sub_60CD10`).
2. **Equivalent reduced form**, exact, useful to the port:
   - **stuck wheel**: B_i = −τ_i − δ_i·q·T_g;
   - **stuck gearbox**: T_g·(1/I_s + q²·S) + T_c/I_s = F/I_s − q·Σ_{free driven}(τ_i + B_i)/Ĩ_i, with S = Σ_{free driven} 1/Ĩ_i;
   - **stuck clutch**: T_g/I_s + T_c·(1/I_e + 1/I_s) = F/I_s − T_e/I_e;
   - the unknowns of the free locks are set by the table of §5.5;
   - at most two coupled unknowns remain (T_g, T_c).
3. **Switches.** After each solving:
   - a stuck wheel whose |B_i| > T_b,i becomes free, B_i = sign(B_i required)·T_b,i;
   - a stuck clutch whose |T_c| > C becomes slipping, T_c = sign(T_c required)·C;
   - the system is solved again until no limit is exceeded;
   - **the stuck gearbox never comes unstuck**;
   - no lock sticks again during these iterations.

### 5.7 Events and cutting of the stage

With the accelerations α found:
- **free wheel**: t_i = −ω_i/α_i, if it is > 0;
- **gearbox** (engaged, not stuck, `BaulkTorque` ≠ 0, denominator ≠ 0): t_s = (ρ·mean(ω) − ω_s)/(α_s − q·Σ_driven α_i), if it is > 0;
- **clutch** (slipping, C ≠ 0, denominator ≠ 0): t_e = (ω_e − ω_s)/(α_s − α_e), if it is > 0.

Segment s = min(t_i, t_s, t_e, remaining duration R). Then:
1. Wheel angle += ω_i·s (speed of the start of the segment).
2. **Wheels**: stuck or reached (t_i = s) → ω_i = 0 and stuck. Otherwise ω_i += α_i·s.
3. **Shaft**: stuck or reached → ω_s = ρ·mean of the **new** ω_driven, and stuck. Otherwise ω_s += α_s·s.
4. **Engine**: stuck or reached → ω_e = new ω_s, and stuck. Otherwise ω_e += α_e·s.
5. **Reactions** on the bodies, multiplied by s/R, R being the duration **remaining** before this segment (§5.8).
6. R −= s. If R > 0, new solving with the stuck states updated.

### 5.8 After the solving

- **Useful brake torque**: wheel + 0x560 = max(0; |B_i| − `FrictionTorque`). The brakes use it for the heat (`sub_569330`).
- **+0x2B3C** ← T_g (telemetry).
- **+0x2AB0** ← q·T_g of the **last** segment, in the game's sign. The factor s/R is 1 for the last segment.
- **Reactions on the bodies** (phase 3):
  - wheel body: +(τ_i + B_i + δ_i·q·T_g) on its axis;
  - carrier of the wheel (upright, or rigid axle `rear_axle` at the rear): −B_i on the axis of the wheel;
  - axle (or body if there is no axle): −Σ δ_i·q·T_g on the axes of the wheels;
  - **propeller shaft**: (ρ·T_g/final drive)·z is removed from the rigid axle in rear-wheel drive (or from the body otherwise) and added to the body. Under load, the axle turns about the longitudinal axis and loads the rear left wheel (convention of the game, cross-checked with the port's choice);
  - body: −T_g·z.
  - **Weights s/R**: with two equal segments, the weights are 1/2 then 1, not a mean. It is faithful to the game; only the multibody depends on it.

### 5.9 Bounds and special cases

- **Neutral**: q = 0, T_g = 0, no gearbox lock. The engine and the shaft stay linked by the clutch if C > 0.
- **Clutch open** (C = 0): T_c = 0, no sticking event.
- **All the driven wheels stuck, gearbox stuck**: the shaft is stopped (T_g + T_c = F). If the clutch holds, the engine stalls.
- **Zero inertias**: 1/`ClutchInertia` and 1/`EngineInertia` are computed without a guard.
- **Exact equalities**: the game counts on exact equalities (ω = 0, ω_e = ω_s). It makes them true by assigning the same value at the events.

---

## 6. What the port does today (`physics.c`)

(Corrected on 22 November 2026: "today" is the port before phase 1, ported the same day (manual "Phase 1: transmission (12 November 2026, `spec_transmission_joueur.md` §2–§5, §7.1–§7.4; inventory §4.16)"): today the player's drivetrain is the game's law of §5 at each stage (`physics.c` `trans_pass`, `trans_meshed`, the game's lock rule since 21 November 2026, `spec_multicorps.md` §21); the "Port" values of §8 are of the same time. Kept as history.)

| Point | Game | Port | Difference |
|---|---|---|---|
| Reading | defaults of §2.1; `ClutchFriction`, `BaulkTorque`, `SemiAutomatic`, `UpshiftLiftThrottle`, `AllowManualOverride`, `Up/DownshiftAlgorithm` read for the player | `load_files`: its own defaults (`ClutchEngageRate` 0.4, delays 0.2, clutch times 0.3, blip 0.5, grip thresholds 0.6, `DiffPumpTorque` 0); `ClutchFriction`, `BaulkTorque`, `SemiAutomatic`, lift, `AllowManualOverride` not read; `Up/DownshiftAlgorithm` read only by the AI (`ai_upshift_rpm`, `ai_downshift_rpm`) | different |
| Inertias | I_e alone on the engine side; I_s on the shaft (with the wheels when the gearbox is engaged and the clutch open) | `driveline`: I_s always added to the engine in gear | different when the clutch slips or is open |
| Clutch | stuck / slipping lock, capacity `ClutchTorque`·(1 − c)(1 − c_s), sticking event | `lock_torque` (Δω/h, capped) + "share" of the engine torque, cap `clutch_torque`·fraction | different, depends on h |
| Losses | `ClutchFriction` on the shaft, also on coast, ×0.35 in neutral | `DRIVELINE_EFFICIENCY` 0.95 under power only | added / different |
| Input shaft | own state ω_s, synchro `BaulkTorque` | missing; gear 0 during `shift_timer`, then direct coupling | missing |
| Automatic clutch | §4.4 (band idle₀–idle₁, 1 − throttle, pedal) | `driveline`: target 0/1 (wheel rpm > idle_hi or throttle > 0.05), speed `clutch_rate` × `CLUTCH_RATE_SCALE` 2.5 | different |
| After a shift | semi-auto: c_s over `ClutchTime`; classic: c ← max(c, 1 − t/T); immediate synchro | `integrate`: clutch at 0 then climb capped at `clutch_rate`·2.5 /s, bounded by `ease_timer` | **strong**: about 0.5 s per upshift on the AE86 |
| Lift / blip | §4.5, at each step, during the whole shift | `integrate`: blip only with the automatic clutch, during the delay, once per call of 1/60 s; no lift | different |
| Requests | `sub_56C330`: neutral at once, sequential from the aimed gear, timer restarted | `request_gear`, `gear_input`: sequential ignored during a shift, direct selection that changes the target without restarting | different |
| Automatic gearbox | U, D_g, strict thresholds, clutch stuck, N ↔ 1 | `gear_input`: upshift at ω_lim − L, downshift at 0.82 / 0.55 ω_lim, without N ↔ 1; grip ≥ threshold, wheels on the ground only | different |
| Differential | §5.3 | `diff_lock_cap` (AI model, cap per gear) and inertia/h × Δω | **strong** |
| 4WD | §5.4 | a quarter per wheel, without differential | missing (phase 4) |
| Brake and wheels | locks in the system, sticking event | `step`: implicit term of the tyre, stop if h·torque/I ≥ \|ω\| | approximated (phase 2 for the implicit one) |
| Rate | commands and shift once per step of 1/360 s | `gear_input`, blip: once per call of 1/60 s; `shift_timer` at each pass | different |
| Engine reaction | z·(T_e + F − T_g) on the body | none | missing (small) |
| Rigid axle | reaction of the propeller shaft on the axle (multibody) | `step`: load ± (T_c × gearbox ratio)/track | approximated, right direction |

**Not to be touched**: `request_gear` and `gear_input` also serve the AI. `diff_lock_cap`, `ai_driveline` and the use of `CLUTCH_RATE_SCALE` in `phys_ai_launch` are the model of the AI (`spec_ai_physics`).

---

## 7. Changes of phase 1

### 7.1 Lasting (stay true after phases 2 and 3)

1. **Reading** (§2.1).
   - Read `ClutchFriction`, `BaulkTorque`, `SemiAutomatic`, `UpshiftLiftThrottle` (bounded to [0; 1]), `AllowManualOverride`, `[CONTROLS]` `UpshiftAlgorithm` (2nd value in rpm) and `DownshiftAlgorithm` for the player.
   - Bound `DownshiftBlipThrottle` to [0; 1].
   - Take the defaults of the constructor: 0.5; 0.1; 0.2; 0; 1.0; 1; 1; 200; 0.63; (0.975; 0); (0.91; 0.8; 0.6).
   - For the seven keys without default, keep a reported fallback.
2. **Transmission state** in `Car`:
   - ω_s, c, c_s;
   - gear engaged, aimed gear, direction, copy of the direction;
   - signed timer;
   - A;
   - lock flags: 4 wheels, gearbox, clutch.

   They replace `shift_timer`, `ease_timer`, `ease_time` and `clutch` for the player.
3. **Gear request** of the player according to §4.1, in a function of the player's own.
4. **Automatic gearbox** of §4.3, with U and D_g precomputed (§2.3). The oval flag comes from the track (`TrackType` of the GDB). The thresholds already exist on the AI side (`ai_upshift_rpm`, `ai_downshift_rpm`): take their computation again, but with the player's floor idle₁, and without taking the decision code of the AI.
5. **Automatic clutch** of §4.4, and shift in progress of §4.5:
   - timer, engagement, lift / blip according to r*, c_s or c, end of the shift;
   - **at each pass of 1/360 s**, not at each call of 1/60 s. The delays of the FBMW07 (0.0025 s) are shorter than a pass.
   - The inputs stay those of the frame until phase 2.
   - Order in the pass: traction control → lift / blip → limiter → idle → engine torque.
6. **Transmission step**: an original function that follows §5.1 to §5.8:
   - friction of the shaft;
   - ramp of the engine torque near 0;
   - differential of §5.3;
   - locks and switches;
   - events;
   - memorisation of A and of the useful brake torque.

   The function takes the duration a as an argument. In phase 1, it is called once per pass with a = h.
7. **Order in `step`**: the rotation of the wheels must no longer be integrated in the loop of the tyres.
   - The loop computes τ_i (−Fx·rolling radius) and the implicit stiffness D_i, without touching ω_i.
   - The transmission step then integrates ω_i, ω_s and ω_e together.
   - A wheel in the air has τ_i = 0 and D_i = 0.
8. **Brake torque**: T_b,i = commanded brake + `FrictionTorque`. The rolling resistance that the port adds to `resist` belongs to the tyre torque (`spec_pneu_joueur`). In the meantime, it can stay in T_b.
9. **Heat of the brakes**: take the useful brake torque (§5.8) instead of the commanded torque (`spec_freins_moteur`).

### 7.2 Approximated without midpoint (phase 2), with Euler at 360 Hz

- **Input torques**: τ_i, T_e and F are taken at the start of the pass, only once.
  - In the game, stage 2 starts again from the start with the torques of the middle.
  - In Euler, a single call with a = h reproduces stage 1 of the game, extended to h.
- **Stiffness of the tyre, provisional.** The tyre torque is explicit in the game. The port makes it stable at low speeds with the term h·r·∂Fx/∂ω.
  - In phase 1, keep it as an **apparent inertia**: Ĩ_i = I_i + h·D_i, with D_i = r·∂Fx/∂ω ≥ 0 (the current `dfx` × radius).
  - Ĩ_i replaces I_i in all the wheel equations (§5.5, §5.6), in the locking of the differential (§5.3) and in the instants of the events.
  - For a stuck wheel, this changes nothing (α = 0).
  - Phase 2 sets D_i = 0 and adds the static anchor.
- **Differential**: Δ is predicted over h/2 with the torques of the start of the pass. In the game, stage 2 predicts it with those of the middle. A comes from the previous pass, as in the game.
- **Locks in floats.** The game relies on exact equalities in double precision. In single precision, hold persistent **flags**:
  - **stuck wheel**: set at the event; ω_i forced to 0; cleared if |B_i| > T_b,i;
  - **stuck gearbox**: set at the synchro event; lost at each request (neutral); at the engagement, set only if |ω_s − ρ·mean| ≤ 10⁻⁴ rad/s; ω_s recomputed from the wheels at each segment;
  - **stuck clutch**: set at the event; ω_e ← ω_s at each segment; cleared if |T_c| > C;
  - choose the segment by the **index** of the minimum event, not by equality of floats;
  - cap the number of segments per pass (for example 8) against a sequence of very short events; the rest of the pass is then integrated without a new event.
- **End of the shift**:
  - the rule "r* = ω_e" becomes "gearbox stuck and clutch stuck";
  - the semi-auto rule "r* = ω_s" becomes "gearbox stuck";
  - the case "wheels and engine stopped" is tested by ω_e = 0 and r* = 0.

### 7.3 Approximated without multibody (phase 3)

- **Reactions** (§5.8): in a single body, brakes and transmission are internal. The tyre, applied at the contact point by the port, already gives the essential. Only the reactions of rotational inertia are missing:
  - −Σ I_i·ω̇_i on the axes of the wheels;
  - z·(I_e·ω̇_e + I_s·ω̇_s) in roll.

  The second term is computed simply: z·(T_e + F − T_g), weighted by the segments. It is **optional** in phase 1 (small effect); if it is added, it is lasting.
- **Rigid axle**: keep the current approximation of the port (load ± torque / rear track), with the torque of the propeller shaft ρ_gearbox·T_g instead of T_c × gear. The game obtains this transfer through the reaction of the shaft on the body `rear_axle`; the direction of the port (rear left wheel loaded under power) is the right one.
- **Weights s/R** of the reactions: not applicable in a single body.

### 7.4 Tuned constants to remove

| Constant | Replacement |
|---|---|
| `DRIVELINE_EFFICIENCY` 0.95 | friction `ClutchFriction` on the shaft (§5.1), under power as on coast, ×0.35 in neutral |
| `CLUTCH_RATE_SCALE` 2.5 (player, in `driveline`) | automatic clutch of §4.4: `ClutchEngageRate` × (ω_e − idle₀)/(ω_lim + L/2 − idle₀), only at the start; after a shift, c_s or c ← max(c, 1 − t/`ClutchTime`); synchro `BaulkTorque` |
| `lock_torque` (player) | locks of §5.5 to §5.7 |
| `diff_lock_cap` (player) | law of §5.3. **Keep the function for the AI.** |
| thresholds 0.82 and 0.55 of `gear_input`, upshift at ω_lim − L | U and D_g (§2.3) |
| forced restart below 0.3 × idle in `driveline` | starter of `sub_577170` (`spec_freins_moteur`). With the automatic clutch, the engine no longer stalls in gear: c = 1 below idle₀. |

`CLUTCH_RATE_SCALE` stays used by `phys_ai_launch` (AI): do not remove it from the file as long as `spec_ai_physics` has not replaced it.

### 7.5 Checks to make after the porting

- `sim.exe wall`: the reference of the manual (0.066 m, engine dead 1, final x −377.44) depends on the transmission. A change is expected; have it validated by the user, as for phase 0.
- Harness "wheels held" (§8.4): compare with the values of §8 to within a pass.
- AE86 at Brianza_JR: upshift 1→2 at full throttle, no more loss of acceleration of about 0.25 s per shift.

---

## 8. Check values

(Note of 22 November 2026: the "Port" lines below are the port before phase 1, §6.)

Conditions:
- values of the default settings of the installed HDVs, upgrade level 0 (no transmission line for these three cars);
- engine curve interpolated linearly between the `RPMTorque` points (the game's table at 8 rad/s gives at most about 1 % of difference);
- `TorqueCurveShift` 1;
- "wheels held": speed of the wheels imposed and constant during the shift;
- dt = 1/360 s.

The times are counted from the step of the request.

### 8.1 AE86 N2 (semi-automatic)

**Data.**
- `ClutchTorque` 637.43; `ClutchInertia` 0.03567; `ClutchFriction` 12.5; `BaulkTorque` 612.43;
- `EngineInertia` 0.07079; `ClutchEngageRate` 0.8;
- delays 0.065 / 0.08 s; clutch times 0 / 0.09 s; lift 0.066; blip 0.62;
- limiter 11,000 rpm, L = 25 rpm; idle 1,500 / 1,700 rpm;
- inertia of a rear wheel 0.6201; rear radius 0.265 m.
- **Overall ratios** (final drive 41/8 = 5.125): 1st 12.0326; 2nd 8.2366; 3rd 6.1250; 4th 5.1250; 5th 4.5426; reverse −17.787.

**Clutch and losses.**
- Capacity: 637.43·(1 − c)(1 − c_s). The upshift has c_s = 0 (time 0). In a downshift, c_s = 1 − t/0.09 after the engagement.
- Friction of the shaft: 12.5 N·m in gear, 4.375 N·m in neutral.
- Brought back to the ground (radius 0.265 m): 568 N in 1st, 389 in 2nd, 289 in 3rd, 242 in 4th, 214 in 5th, under power as when lifting off.
- Port: 5 % of the torque transmitted under power only; 405 N in 1st at maximum torque, 0 when lifting off.
- **Inertia brought back to the axle**, everything stuck: 16.66 kg·m² in 1st (237 kg equivalent); 3.44 in 5th (49 kg).
- Clutch open in gear: the shaft alone brings 5.16 kg·m² in 1st on the wheel side. The engine alone, 0.0708 (the port puts 0.1065).

**Automatic clutch.**
- Band: 157.08 → 178.02 rad/s. At 1,600 rpm and throttle 0: c = max(0.5; 1) = 1. At 1,600 rpm and throttle 1: c = 0.5.
- Engagement at the start, dc/dt = −0.8 × factor:

  | Rpm | Factor | dc/dt (/s) | Per step |
  |---|---|---|---|
  | 3,000 rpm | 0.1577 | −0.126 | −0.000350 |
  | 5,000 rpm | 0.3679 | −0.294 | −0.000818 |
  | 7,000 rpm | 0.5782 | −0.463 | −0.001285 |
  | 9,000 rpm | 0.7884 | −0.631 | −0.001752 |

  The port engages today at 2.0 /s whatever the rpm.

**Automatic gearbox** (`UpshiftAlgorithm` and `DownshiftAlgorithm` missing from the HDV: defaults).
- U = 1,123.1 rad/s (10,725 rpm). The port upshifts at 10,975 rpm.

| Gear g | φ_g | f_g road | D_g road | f_g oval | D_g oval |
|---|---|---|---|---|---|
| 2 | 0 | 0.8000 | 615.0 rad/s (5,873 rpm) | 0.7000 | 538.2 (5,139) |
| 3 | 0.5495 | 0.8604 | 718.6 (6,862) | 0.7302 | 609.9 (5,824) |
| 4 | 0.8552 | 0.8941 | 840.2 (8,023) | 0.7470 | 702.0 (6,704) |
| 5 | 1 | 0.9100 | 905.9 (8,651) | 0.7550 | 751.6 (7,177) |

Grip thresholds: 0.60 (HDV).

**Shifts, wheels held.**

Upshift 1→2 at U, driver's throttle 1 (target r* = 768.79 rad/s = 7,341 rpm):

| | Automatic clutch | Without automatic clutch (pedal released) |
|---|---|---|
| Steps in neutral | 23 (0.0639 s) | 23 |
| During the neutral | engine free (c = 1), γ = 0.066, T_e ≈ −65.3 N·m | engine and shaft linked, −654 rad/s² |
| At the engagement | ω_e = 1,066.8; ω_s = 1,115.3 rad/s | ω_e = ω_s = 1,082.4 |
| Clutch stuck | 0.0667 s | (already stuck) |
| Synchro: engine + shaft slowed by 612 N·m through the clutch | −6,481 rad/s²; \|T_c\| ≈ 393 N·m < 637: the clutch holds | likewise |
| Gearbox stuck | 0.1139 s | 0.1138 s |
| End of the shift | step 43 (0.119 s) | step 42 |

- During the synchro, each driven wheel receives ρ₂·612/2 = 2,522 N·m. On the road, the wheels accelerate: the synchro is shorter and the thrust goes to the ground.
- **Port**: 24 passes in neutral, then the clutch climbs from 0 to 1 in 0.5 s.

Downshift 3→2 at 6,000 rpm, throttle 0 (blip 0.62, T_e ≈ 91.9 N·m; target 844.93 rad/s = 8,068 rpm):

| | Automatic clutch | Without automatic clutch |
|---|---|---|
| Steps in neutral | 28 (0.0778 s) | 28 |
| At the engagement | ω_e = 731.1; ω_s = 618.8 | ω_e = ω_s = 693.1 |
| Synchro | shaft alone, c_s ≈ 0.994 at the first step | likewise |
| Gearbox stuck | 0.0917 s | 0.0872 s |
| Clutch stuck | 0.0847 s | 0.122 s |
| End | step 43 | step 45 |

**Differential** (P = 0; `DiffPower` 0.652, notch bounded; `DiffCoast` 0.155 + 0.497 = 0.652; `DiffPreload` 68.6 + 2 × 19.6 = 107.8 N·m).
- 1st at full throttle, A ≈ 12.03 × (178.5 − 12.5) ≈ 1,997 N·m: L = 0.652 × 1,997 + 107.8 = **1,409.8 N·m**, that is ±704.9 N·m per wheel.
  - Δ = 5 rad/s: not brought back.
  - Δ = 2 rad/s: brought back to ±446.5 N·m (a = h); not brought back for a = h/2 (stage 1 of the game).
  - Δ = 0.5 rad/s: ±111.6 (a = h), ±223.2 (a = h/2).
  - Non-inversion limit per rad/s of gap: 223.2 N·m (a = h), 446.5 (a = h/2).
- Coast in 1st, A ≈ −642.6 N·m: L = 526.8 N·m, that is ±263.4.
- A = 0: L = 107.8 (preload alone), if Δ ≠ 0.
- **Port**: `diff_lock_cap` gives 336 N·m, applied ±336 per wheel, whatever the torque and the direction.

### 8.2 Hammer (classic gearbox, `SemiAutomatic`=0)

**Data.**
- `ClutchTorque` 400; `ClutchInertia` 0.018; `ClutchFriction` 20; `BaulkTorque` 1,300;
- `EngineInertia` 0.22; `ClutchEngageRate` 0.4;
- delays 0.25 s; clutch time 0.30 s; blip 0.70; no `UpshiftLiftThrottle` (default 0);
- limiter 6,200 rpm (`RevLimitRange=(6200, 100, 0)`: one notch), L = 150 rpm; idle 1,000 / 1,200 rpm; `IdleThrottle` 0.75;
- inertia of a rear wheel 1.5914; radius 0.3429 m.
- **Overall ratios** (final drive 66/16 = 4.125): 14.25; 8.0208; 6.1875; 4.8125; 3.7321; reverse −14.25.

**Losses.** 20 N·m on the shaft: 831 N at the ground in 1st, 468 in 2nd, 218 in 5th.

**Automatic gearbox.**
- U = 633.0 rad/s (6,045 rpm).
- D road: 285.0 (2,722 rpm); 426.1 (4,069); 440.2 (4,203); 446.7 (4,266).
- D oval: 249.4; 359.6; 367.8; 370.6 rad/s.

**Engagement at the start**: dc/dt = −0.4 × factor: 0.076 /s at 2,000 rpm; 0.228 at 4,000; 0.379 at 6,000.

**Shifts, wheels held, automatic clutch.**
- **Upshift 1→2 at U, throttle 1, without Auto Lift** (PLR default):
  - 90 steps in neutral (0.25 s; one step of uncertainty: 0.25 × 360 = 90 exactly);
  - the free engine climbs to the limiter (650.2 rad/s);
  - the shaft alone is synchronised at the first step in gear (0.2524 s);
  - c climbs over 0.30 s;
  - the engine at full throttle (230 to 330 N·m) is brought back only slowly by 400 N·m: the clutch slips for more than 1 s.
- **Same upshift with Auto Lift** (forced by `Shift Mode` upshifts):
  - ω_e = 479.9 rad/s at the engagement;
  - clutch stuck at 0.392 s;
  - end of the shift at step 143 (0.397 s).
- **Downshift 3→2 at 3,500 rpm, throttle 0, Auto Blip**:
  - 90 steps in neutral;
  - ω_e brought from 366.5 to 474.4 rad/s by the blip;
  - gearbox stuck at 0.2529 s, clutch at 0.2558 s;
  - end at step 121.
- **Port**: 90 passes in neutral, then climb of the clutch limited to 0.4 × 2.5 = 1 /s, that is 1 s instead of 0.30 s; no synchro.

**Differential** (P = 0; 0.25 / 0.25; Pre 50).
- 1st at full throttle, A ≈ 14.25 × (330 − 20) = 4,417.5 N·m: L = 1,154.4 N·m, that is ±577.2. For Δ = 1 rad/s: brought back to ±572.9 (a = h).
- **Port**: `diff_lock_cap` gives about 263 N·m, applied ±263 per wheel.

### 8.3 FBMW07 (formula, semi-automatic)

**Data.**
- `ClutchTorque` 700; `ClutchInertia` 0.0085; `ClutchFriction` 8.35; `BaulkTorque` 500;
- `EngineInertia` 0.0518;
- delays 0.0025 / 0.035 s; clutch times 0.005 / 0.034 s; lift 0; blip 0.98;
- limiter 17,865 + 15 × 50 = 18,615 rpm; `DownshiftAlgorithm` (0.91; 0.70; 0.60).
- **Overall ratios** (final drive 61/11): 15.943; 12.477; 10.664; 9.507; 8.596; 7.880; 7.177.

**Automatic gearbox.**
- U = 1,900.6 rad/s (18,150 rpm).
- D road: 9,943 / 12,259 / 13,550 / 14,238 / 14,832 / 15,041 rpm.

**Upshift 1→2 at U.**
- Delay < 1/360 s: in gear from the step of the request, without a step in neutral.
- c_s = 0.944, then 0.389, then 0.
- Clutch stuck at 0.0095 s, gearbox stuck at 0.0393 s, end at step 16.

**Downshift 3→2 at 12,000 rpm, throttle 0**: 12 steps in neutral; gearbox stuck at 0.0371 s; end at step 16.

**Differential** (P = 250 × 0.30 = 75 N·m per rad/s; `DiffPower` 0.15; `DiffCoast` 0.20; Pre 100; wheel inertia 1.1454).
- A = 3,000, Δ = 5: L = 375 + 450 + 100 = 925 N·m, that is ±462.5.
- A = 3,000, Δ = 1: L = 625, brought back to ±312.5.
- Coast A = −800, Δ = 3: L = 485.

### 8.4 Suggested harness

A "wheels held" mode of `sim.exe` must find again the numbers of §8.1 and §8.2:
- speed of the driven wheels imposed;
- shift requested at the first step;
- same throttle, same aid.

It is enough to check:
- the sequence of the shift;
- the locks;
- the events.

---

## 9. Uncertainties

1. **g of the wheel (+0x15C)**. Its definition belongs to `spec_pneu_joueur`: it is bounded to 1 at the end of `sub_56DD80`, around 0x5712AF. The port uses `grip_used` in its place. The threshold is strict in the game (> threshold), and a wheel in the air is worth 0.
2. **Exact equalities**:
   - `sub_577170` compares r* with ω_s or ω_e, computed elsewhere in another order of operations;
   - in 2WD, the multiplication by 0.5 is exact and the equality holds;
   - in 4WD, the sum of the four wheels is done in another order in `sub_573720` and `sub_577170`: the end of a semi-automatic shift by synchro may never be seen;
   - landmarks 0x57740C and the update of the shaft in `sub_573720`.
3. **Weights s/R of the reactions** (§5.8): read in the disassembly (0x574FA7 and 0x5754D7). It has an effect only in the multibody, with an event in the stage.
4. **Steps in neutral when the delay is a multiple of 1/360 s** (Hammer 0.25 s): 89 or 90 steps according to the rounding.
5. **Seven keys without default**: undefined value (local variable of `sub_581220`). No installed file is concerned.
6. **Origin of the clutch command during the launch control** and hold by `dword_756800`: `spec_aides` uncertainty 6, phase 4.
7. **4WD** (§5.4): read in the decompilation only, without reading the disassembly again. Order and factors (1/4, 1/8) to be checked again in phase 4 (`sub_573720`, branch type 1, around 0x573CDC).
8. **Engine table at 8 rad/s** (`sub_5A9E80`): the check values use the direct interpolation of the points; expected gap ≤ 1 % on T_e (`spec_freins_moteur`).

---

## 10. Corrections to the existing notes

- **`spec_physique_inventaire.md` §4.16.**
  - Automatic clutch: the target between idle₀ and idle₁ is max(pedal; ramp; 1 − throttle).
  - The progressive engagement is proportional to (ω_e − idle₀)/(ω_lim + L/2 − idle₀) and stops when the shaft joins the engine.
  - The seven defaults "not seen" do not exist (§2.1).
  - `ClutchWear` is read but unused.
- **`spec_aides.md` §9.3.**
  - In semi-automatic, the shift clutch is a **separate factor** c_s, multiplied with the pedal: capacity × (1 − c)(1 − c_s). It is not a max on C.
  - The semi-auto shift ends at the synchro of the gearbox; the classic shift with automatic clutch, at the end of `ClutchTime`.
  - With the automatic clutch, the engine is disengaged (c = 1) during the whole delay, because the gear engaged is 0.
- **`spec_integrateur.md` §3.5.**
  - The reactions of the segments are weighted by s/R (remaining duration), not by the mean.
  - A is the torque of the last segment of the previous stage.
  - The stuck gearbox has no torque limit; out of engagement, the limit is `BaulkTorque`, and 0 in neutral.
- **`spec_speed.md` uncertainty 8**: `byte_9D4B56` is 1 on a road course and 0 on an oval. The 3rd value of `DownshiftAlgorithm` is averaged on an oval.
- **PORTING.md** (section "Gear and final drive ratios", paragraphs on the differential and `ClutchInertia`).
  - The cap per gear is the model of the AI.
  - `ClutchInertia` is on the input shaft, gearbox side. The finding "it knocks on the wheels' side" came from the absence of synchro and lock.
  - The load transfer of the rigid axle does have an equivalent in the game: the reaction of the propeller shaft on `rear_axle`.

## 11. Additions of 16 November 2026, evening (work item 10) [H]

- **Oval** (§2.3): the list of `sub_48BD00` is "superspeedway", "superspeedway oval", "speedway", "speedway oval", "short track", "short track oval" (without case); `byte_9D4B56` = 0 for them. Jacksonville500 (`Superspeedway`) is therefore an oval for the player's downshifts, as for the AI.
- **Keys without default** (uncertainty 5): `spec_physique_inventaire` §9.3.

## 12. Additions of 16 November 2026, night (end of work item 10, copy `p1_frmot`) [H]

- **Steps in neutral (uncertainty 4)**: the timer (+0x2B04) is a double, counted down at the entry of `sub_577170` by the
  step stored as a double (+140, 1/360 s), under the 53-bit precision that the general pass sets (`spec_multicorps` §19).
  After 90 countdowns, 0.25 − 90 × (1/360) is +3.8·10⁻¹⁶: the engagement comes at the **91st countdown** (the step of the
  request counts for the first one), that is **90 steps in neutral** for the Hammer, one more than the exact formula of
  §4.5. For 0.1 s, the remainder after 36 countdowns is −2·10⁻¹⁷: engagement at the 36th. At 24 bits it would be the 90th and the
  37th: the countdown follows the precision. The delay is read as a double (`%lf`).
- **`AllowManualOverride` and the direct selection**: the field (+0x95) is read at only one place (0x57C0FC, in
  `sub_57BE30`), in the block of the sequential requests. The direct selection and the Neutral command do not read it:
  they always pass, whatever `Shift Mode`.
- **Gear displayed**: the 40 Hz state (`sub_593310`) publishes into the car object (+12824) the gear **engaged**
  (+0x2B98); `sub_5A6500` copies it (+6068), hence the HUD, the cockpit display, the reversing lights (gear −1) and the
  replay. The aimed gear (+0x2B9C) does not leave the physics. During the delay of a shift, the game therefore shows N.
- **Type of a direct selection in the history**: the origin, 1 (§4.1, "otherwise the origin"); the filters of
  `spec_aides` §9 do not confuse it with a manual request (2 / 3).
- **Driver's throttle**: the input after the swap of the pedals of Auto Reverse or of Autopit, before the aids (§4.3).
