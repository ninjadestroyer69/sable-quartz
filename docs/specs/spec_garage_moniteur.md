# Clean-room specification — Vehicle settings and the monitor's garage page (rFactor 1.255)

12 November 2026. Behaviour note for rfvita. It describes what the game does, in words, and compares with the port.

**Sources.**
- `rFactor.exe` 1.255, private copy `p1_trans/rf.i64`, read for the behaviour only. The `sub_XXXXXX` and the offsets are **landmarks**. No listing is reproduced.
- Interface: `UIData/UI.OSC` (layers "ADVANCED GARAGE LAYER" and "BASIC GARAGE LAYER", dialog pages), read without modification.
- Player files: `UserData/xfg/xfg.PLR`, `UserData/xfg/tempGarage.svm` (written by the real game on 12 November, NSC, metric, in French), `UserData/xfg/Settings/*/*.svm`, `UserData/*.svm` (ISI setups of 2006, imperial).
- Vehicles: `NSC06_Centennial.hdv` (+ `NSC06_Upgrades.ini`, level 0), `NSC06_engine.ini`, `NSC06_Gears.ini`, `NSC06_tires.tbc`; `AE86_N2.hdv`, `AE86_N2_Engine304.ini`, `AE86_N2_Gears.ini`, `AE86_N2_Tire.tbc`.
- Port (read only): `game/garage.c`, `apps.c`, `settings.c`, `race.c`, `physics.c` (`PhysSetting`, `collect_settings`, `garage_rules`, `phys_apply_settings`, `phys_estimate`).

**Related specs, not copied.**
- `spec_physique_inventaire.md`: §2.6 (loading), §3.1 (line reader, `Range`/`Setting`), §3.3 (upgrades), §4.4 to §4.9 (physical effect of the suspension settings), §4.14 (effect of the wings, radiator, ducts), §5 (keys).
- `spec_suspension_coins.md`: physical effect of the springs, dampers, bump stops, bars, `Wedge`, `SpringRubber`.
- `spec_hud.md` §8: pit page of the MFD (lines, values, navigation, stop request).
- `spec_reglages.md`: options of the menu (units, relative fuel…), parts B and D.
- `menu_audit.md`: table of the menu's options; the garage is out of its scope.
- `spec_garage.md` deals with something else (the AI's exit from the garage).

**Language.** The game passes every text of the garage through its language dictionary (`Config.ini`: `LanguagesFile=FRENCH.DIC` on this installation). This is why `tempGarage.svm` contains "degrés", "tours", "Détaché", "Sec". This spec gives the original English texts (those of the "English-USA" `.dic`, empty). The translation is a separate subject.

---

## 0. What to remember

1. **One garage object per car, separate from the physics.** It holds 105 settings: 57 general ones and 12 per wheel. Each has a minimum, a step, a number of notches, the current notch, the factory notch, a "present" flag and a "locked" flag, and its displayed text. A range missing from the HDV leaves a setting with a single notch, value 0, **present**: the game displays it ("0.0 cm", "Detached", "1"), it does not write "N/A".
2. **"N/A" appears in four cases only**: stop n beyond the number of stops, rev limiter with `RevLimitAvailable=0`, gear beyond `ForwardGears`, and a zero lap estimate ("(N/A)" after the fuel).
3. **Exact formats** (§2): gears `%4.1f:%4.1f`; toe 2 decimals; camber, caster, steering lock 1 decimal; anti-roll bar in cm with 2 decimals (diameter) or N/mm; dampers as a **notch number** by default (`Damper Units=0`); rev limiter without unit, with a thousands separator ("9,600"); fuel "83L (34laps)" joined; imperial units for everything except the speed.
4. **Garage rules** (§3), applied after each change and at loading: left/right copy (`Symmetric`, fenders, casters and Panhard bars included), strictly increasing gears, `ApplySlowToFastDampers`, `LimitFastDampers`, linked compounds (`CompoundRestrictions`), stock car rules (`Rules=1`: FR height = FL − RL + RR, minimums of the GDB), return to the factory value of any locked or missing setting.
5. **Arrows**: a setting can be adjusted only if a neighbouring notch survives the rules, and if the context allows it (fixed setup or parc fermé: only the `FreeSettings`).
6. **Basic sliders** (§4): four stored values 0..1 (0.5 = factory), which recompute wings, fenders, bars, springs, dampers, brake bias, 4×4 split, gears and final drive **from the factory notches**.
7. **`.svm` files** (§6): folder `UserData/<player>/Settings/<SettingsFolder of the GDB>/`. A loading first rereads the factory HDV, then the `.svm` on top of it. A commented line `//Key=n//text` is a setting left at the factory value.
8. **Physics** (§7): the player's car rereads the HDV then the setup when it is prepared to drive. Value = min + step × notch, in double, angles in radians, without rounding. The displayed text is the only place where one rounds.
9. **The port** (Corrected on 22 November 2026: the port of 12 November 2026, before the porting of the garage on 13 November 2026, manual "Garage and vehicle settings", `garage.c`; kept as history) (§9) displayed "N/A" for missing ranges, the dampers in N/m/s, the bar in mm, the rev limiter in "rpm", the fuel without laps, and has neither `.svm` files, nor stock car rules, nor `LimitFastDampers`, nor gear order, nor copy of the general left/right pairs, nor the game's sliders.

---

## 1. Data model

### 1.1 One setting (landmark: block of 64 bytes, `this+3248+64·i` for the general ones, `this+176+64·(12·wheel+k)` for the wheels)

| Field | Meaning | Default at creation (`sub_5B34C0`) |
|---|---|---|
| min | value of notch 0 | 0 |
| step | difference between two notches (may be negative or zero) | 0 |
| notches | number of notches, at least 1 | 1 |
| notch | current notch | 0 |
| factory | factory notch (copy of the notch after reading the HDV, `sub_5B3730`) | 0 |
| present | the setting exists for this car | **yes** |
| locked | the player cannot change it | no |
| text | displayed text (33 characters) | empty |

**Value** = min + step × notch.

**Reading a range** (`sub_5B5140`, same rules for the HDV, the engine and the `.svm`):
- `XxxRange=(min, step, n)`: the numbers go through the common reader (operators `+=`… included, `spec_physique_inventaire.md` §3.1), then min and step are multiplied by a factor: π/180 for the angles (toes, casters, cambers, steering lock), 1 otherwise. The engine converts the rev limiter to rad/s in the same way.
- n is **rounded to the nearest**; if it is less than 1, it is 1.
- `XxxSetting=k`: k is rounded to the nearest, then bounded to [0; n − 1]. The notch stays the previous one if the `Setting` line is missing.
- A range without a `Setting` line keeps the current notch (0 at the start).

### 1.2 Flags of the garage object

| Flag | Origin | Default (`sub_5B52B0`) |
|---|---|---|
| units | `Measurement Units` of the PLR (0 metric, 1 imperial), reread at each setup loading and when the option changes | 0 |
| symmetric | `Symmetric` of the HDV, then of the `.svm` | **1** |
| custom ("Custom") | 1 as soon as an advanced setting changes by hand; 0 as soon as a basic slider moves | 1 |
| modified | 1 as soon as a setting changes; reset to 0 at loading and at saving | 0 |
| `RevLimitAvailable` | engine | 1 |
| `ApplySlowToFastDampers` | HDV `[SUSPENSION]` | 0 |
| `LimitFastDampers` | HDV `[SUSPENSION]` | **1** |
| `SpringBasedAntiSway` | HDV `[SUSPENSION]` | 0 |
| `AllowNoAntiSway` | HDV `[SUSPENSION]` | **0** for the display (the physics has its own default, see `spec_suspension_coins.md` §4) |
| `GarageDisplayFlags` | HDV `[GENERAL]` | 0 |
| `Rules` | HDV `[GENERAL]` (0 none, 1 stock car) | 0 |
| `WedgePushrod` | HDV `[GENERAL]` | 0 |
| laps per litre | computed when reading the engine (§2.3) | 0 |
| four basic sliders | `[BASIC]` of the `.svm` | 0.5 each |
| 4×4 split (min) | without `RearSplitRange` | **0.5** |

### 1.3 Keys that create the settings

Order of the general indices, with the key read and the section. The wheels have their 12 settings in `[FRONTLEFT]`, `[FRONTRIGHT]`, `[REARLEFT]`, `[REARRIGHT]` (`sub_5A9470`).

| No. | Key (`…Range` / `…Setting`) | Section |
|---|---|---|
| 0 | `Fuel` | `[GENERAL]` |
| 1, 2 | `FrontTireCompoundSetting`, `RearTireCompoundSetting` (no range: notches = number of compounds of the TBC of `TireBrand`) | `[GENERAL]` |
| 3, 4, 5 | `CGRight`, `CGRear`, `Wedge` | `[GENERAL]` |
| 6, 7 | `FrontAntiSway`, `RearAntiSway` | `[SUSPENSION]` |
| 8, 9 | `FrontToeIn`, `RearToeIn` (degrees → radians) | `[SUSPENSION]` |
| 10, 11 | `LeftFenderFlare`, `RightFenderFlare` in `[SUSPENSION]`, **and** `FenderFlare` in `[LEFTFENDER]` / `[RIGHTFENDER]`: both write the same setting, the last line read wins | |
| 12, 13 | `LeftCaster`, `RightCaster` (degrees → radians) | `[SUSPENSION]` |
| 14, 15 | `LeftTrackBar`, `RightTrackBar` | `[SUSPENSION]` |
| 16…21 | `Front3rdPacker`, `Front3rdSpring`, `Front3rdSlowBump`, `Front3rdFastBump`, `Front3rdSlowRebound`, `Front3rdFastRebound` | `[SUSPENSION]` |
| 22…27 | the same as `Rear3rd…` | `[SUSPENSION]` |
| 28 | `FW` | `[FRONTWING]` |
| 29 | `RW` | `[REARWING]` |
| 30, 31 | `Radiator`, `BrakeDuct` | `[BODYAERO]` |
| 32, 33, 34 | `RearBrake`, `BrakePressure`, `HandbrakePress` | `[CONTROLS]` |
| 35 | `SteerLock` (degrees → radians) | `[CONTROLS]` |
| 36…40 | `DiffPump`, `DiffPower`, `DiffCoast`, `DiffPreload`, `RearSplit` | `[DRIVELINE]` |
| 41, 42, 43 | `RevLimit`, `EngineBoost`, `EngineBrakingMap` | engine file |
| 44 | `FinalDriveSetting` (no range: list `[FINAL_DRIVE]` of the gearbox file) | `[DRIVELINE]` |
| 45 | `ReverseSetting` (list `[GEAR_RATIOS]`) | `[DRIVELINE]` |
| 46…52 | `Gear1Setting` … `Gear7Setting` (list `[GEAR_RATIOS]`) | `[DRIVELINE]` |
| 53 | `NumPitstops` | `[GENERAL]` |
| 54, 55, 56 | `Pitstop1`, `Pitstop2`, `Pitstop3` | `[GENERAL]` |

| k (wheel) | Key | Remark |
|---|---|---|
| 0 | `Camber` | degrees → radians |
| 1 | `Pressure` | kPa |
| 2 | `RideHeight` | m |
| 3 | `Packer` | m |
| 4 | `Spring` | N/m |
| 5 | `SpringRubber` | N/m; no widget in this theme (line `RUBBER` of the pit menu) |
| 6…9 | `SlowBump`, `FastBump`, `SlowRebound`, `FastRebound` | N·s/m |
| 10 | `BrakeDisc` | m |
| 11 | `BrakePad` | no widget in this theme |

**Special cases of reading.**
- **Gears** (`[DRIVELINE]`, `sub_5AB930`): `ForwardGears` makes gears 1 to `ForwardGears` (at most 7: more marks the settings after the seventh gear present, `spec_transmission_joueur.md` §2.5) present and the others missing. `AllowGearingChanges=0` locks the reverse and the 7 gears; `AllowFinalDriveChanges=0` locks the final drive. If the HDV gives more than one `GearNSetting` line and their number differs from `ForwardGears` (and `ForwardGears` > 1), the notches read are **spread** over `ForwardGears` gears by linear interpolation (rounded to the nearest), each notch kept only if it is in the list.
- **`Relative Fuel Strategy`** (PLR): after `[GENERAL]`, each of the ranges `Pitstop1..3` is extended downwards to 0: notches += round(min / max(step; 0.001)), min = 0. The notch read is not shifted.
- **`.svm`**: read in "setting" mode, it reads only the lines `…Setting=`, `Notes`, `Symmetric` and `[BASIC]` (§6.3).

---

## 2. Displayed text of each setting (`sub_5B6F70` general ones, `sub_5B6E00` wheels)

### 2.1 Units (`sub_5B3960`)

| | Metric | Imperial |
|---|---|---|
| pressure | `kPa` | `psi` (× 0.1450377377) |
| length | `cm` (m × 100) | `in` (cm × 0.3937007874) |
| angle | `deg` | `deg` |
| spring | `N/mm` (N/m × 0.001) | `lbs/in` (N/mm × 5.710147155) |
| damper | `N/m/s` | `lbs/in/s` (N·s/m × 0.005710147155) |
| fuel | `L` | `gal` (L × 0.2641720373) |

Each word goes through the language dictionary. `Measurement Units` is reread at each setup loading and when the option changes (`sub_4DBD80`); the speed has its own option (`Speed Units`).

### 2.2 Roundings

- **"%d"**: the value goes through an x87 conversion to the nearest (half to even). Example: pressure 275.79 kPa → "276 kPa" (the real game writes it, `tempGarage.svm`), spring 126,967 N/m → "127 N/mm".
- **"%.Nf"**: printf of the Microsoft CRT linked to the game. A number **exactly** halfway rounds up: 5.125 → "5.13", 6.125 → "6.13". The printf of newlib (Vita) gives "5.12": the port must round by itself (half away from zero on the exact double value).
- **Laps of fuel**: integer part (truncation).
- **"%4.1f"**: width 4, padded with spaces on the left ("0.0" becomes " 0.0").

### 2.3 Table (v = value, i = notch, F = `GarageDisplayFlags`)

| No. | Line (page) | Metric text | Imperial text | Notes |
|---|---|---|---|---|
| 0 | STARTING FUEL (SETUPS) | `%d` + `L` + space + `(laps)` | `%4.1f` + `gal` + space + `(laps)` | see "fuel" below |
| 1 | TIRE COMPOUND (SETUPS) | name of the compound (`Name=` of the TBC), translated | same | "Unknown" if the TBC or the compound is missing |
| 2 | REAR TIRE COMPOUND (SETUPS) | same | same | |
| 3 | LATERAL (L:R) (GENERAL) | `%4.1f:%4.1f` of (100 − 100v) and 100v | same | v = share on the right: NSC "55.0:45.0" |
| 4 | DISTRIBUTION (F:R) (GENERAL) | same, v = share at the rear | same | |
| 5 | WEDGE (GENERAL) | `%.2f turns` | same | |
| 6, 7 | ANTI-ROLL BAR (SUSPENSION, front at the top, rear at the bottom) | see "bars" | | |
| 8, 9 | FRONT TOE IN / REAR TOE IN (ADVANCED) | `%.2f deg` | same | total toe |
| 10, 11 | FENDER FLARE / FLIP UPS (ADVANCED, left / right) | F & 128: `%d` = i + 1; otherwise `%.1f cm` | otherwise `%.2f in` | label "FLIP UPS" if F & 128 |
| 12, 13 | CASTER (ADVANCED) | `%.1f deg` | same | |
| 14, 15 | TRACK BAR (ADVANCED) | `%.1f cm` | `%.3f in` | |
| 16, 22 | PACKERS (ADVANCED, 3rd element) | `%.1f cm` | `%.3f in` | |
| 17, 23 | SPRING (ADVANCED, 3rd element) | "Detached" if v·0.001 = 0; otherwise `%d N/mm` | `%d lbs/in` | |
| 18…21, 24…27 | SLOW/FAST BUMP/REBOUND (3rd element) | see "dampers" | | |
| 28 | FRONT DOWNFORCE (GENERAL) | `%d` = i + 1, always | same | label according to F & 24: 0 FRONT DOWNFORCE, 8 FRONT WING, 16 FRONT SPLITTER, 24 FRONT AIR DAM |
| 29 | REAR DOWNFORCE (GENERAL) | F & 1: i + 1; otherwise `%d deg` of v (value of the file, without conversion) | same | label according to F & 96: 0 or 96 REAR DOWNFORCE, 32 REAR WING, 64 REAR SPOILER |
| 30 | GRILLE TAPE (GENERAL) | F & 2: i + 1; otherwise `%d%%` of (100 − v) | same | label RADIATOR SIZE if F & 2 |
| 31 | BRAKE DUCT SIZE (GENERAL) | i + 1 | same | |
| 32 | BRAKE BIAS (F:R) (GENERAL) | `%4.1f:%4.1f` of (100 − 100v) and 100v | same | |
| 33, 34 | BRAKE PRESSURE, HANDBRAKE PRESSURE (GENERAL) | `%d%%` of 100v | same | |
| 35 | STEERING LOCK (GENERAL) | `%.1f deg` | same | |
| 36, 37, 38 | PUMP, POWER, COAST (GENERAL) | `%d%%` of 100v | same | |
| 39 | PRELOAD (GENERAL) | i + 1 | same | |
| 40 | TORQUE SPLIT (F:R) (ADVANCED) | 4×4: `%4.1f:%4.1f` of (100 − 100v) and 100v; rear-wheel drive: " 0.0:100.0"; front-wheel drive: "100.0: 0.0" | same | according to `WheelDrive`; without a range, v = 0.5 |
| 41 | REV LIMIT (GENERAL) | "N/A" if `RevLimitAvailable=0`; otherwise rpm rounded to the nearest, separator "," every three digits, **without unit** ("9,600") | same | |
| 42 | BOOST MAPPING (GENERAL) | i + 1 | same | |
| 43 | ENGINE BRAKE MAP (GENERAL) | i (without + 1) | same | |
| 44 | FINAL (GENERAL) | see "gears" | | |
| 45…52 | REVERSE, 1st…7th GEAR (GENERAL) | see "gears" | | |
| 53 | NUMBER OF STOPS (SETUPS) | i (without + 1) | same | |
| 54…56 | STOP 1, 2, 3 (SETUPS) | "N/A" if the notch of `NumPitstops` < n; otherwise like the fuel | | "+" in front with relative fuel |

| k | Line (wheel) | Metric text | Imperial text | Notes |
|---|---|---|---|---|
| 0 | CAMBER (SUSPENSION) | `%.1f deg` | same | |
| 1 | TIRE PRESSURE (SUSPENSION) | `%d kPa` | `%.1f psi` | |
| 2 | RIDE HEIGHT (SUSPENSION) | `%.1f cm` | `%.3f in` | FR: v − ½·W·P; RL: v + ½·W·P (W = value of `Wedge` in turns, P = `WedgePushrod`); others: v |
| 3 | PACKERS (SUSPENSION) | `%.1f cm` | `%.3f in` | |
| 4 | SPRING RATE (SUSPENSION) | "Detached" if v·0.001 = 0; otherwise `%d N/mm` | `%d lbs/in` | |
| 5 | (no widget) | "Detached" if i = 0 or v = 0; otherwise `%d N/mm` | `%d lbs/in` | |
| 6…9 | SLOW BUMP, FAST BUMP, SLOW REBOUND, FAST REBOUND (SUSPENSION) | see "dampers" | | |
| 10 | BRAKE DISC (ADVANCED) | `%.1f cm` | `%.3f in` | |
| 11 | (no widget) | i + 1 | same | |

**Anti-roll bars** (No. 6 and 7).
- `SpringBasedAntiSway=1`: "Detached" if (`AllowNoAntiSway` and i = 0) or if v·0.001 = 0; otherwise `%d N/mm` of v·0.001 (imperial: `%d lbs/in`).
- Otherwise (diameter): "Detached" if (`AllowNoAntiSway` and i = 0) or if 100v = 0; otherwise `%.2f cm` of 100v (imperial: `%.3f in`). The NSC displays "3.97 cm".

**Dampers** (wheels 6 to 9, 3rd element 18 to 21 and 24 to 27).
- `Damper Units=0` (default of the PLR): the notch number, i + 1 ("5").
- `Damper Units=1`: `%d N/m/s` of v (imperial: `%.1f lbs/in/s`).

**Gears** (No. 45 to 52). For a present gear: driving teeth a and driven teeth b of the notch in the sorted list, overall ratio R = (driven bevel × b × driven final drive) / (driving bevel × driving final drive × a), with the **current** final drive notch.
- F & 4, or a = 0: `%2d/%2d (%.3f)` of a, b, R.
- Otherwise: `%.2f (%.2f)` of b/a and R.
- Missing gear (beyond `ForwardGears`): "N/A". The reverse is displayed as positive.

**Final drive** (No. 44): teeth a, b of the notch; if F & 4 = 0, a ≠ 0 and driving bevel ≠ 0: `%.2f:1` of (b × driven bevel) / (a × driving bevel). Otherwise `%2d/%2d (bevel %2d/%2d)`. The word "bevel" is translated.

**Fuel** (No. 0, 54 to 56).
- Laps = integer part of (litres × laps per litre). Text between brackets: "(1lap)" if 1; otherwise the number followed by the word "laps" translated, **joined** ("(34laps)"; in French "(34tours )", the dictionary adding the space); "(N/A)" if laps per litre = 0.
- Litres: `%d` + `L` joined ("83L"). Gallons: `%4.1f` + `gal` joined.
- Relative fuel (`Relative Fuel Strategy=1`): the stops (not the start) have a "+" in front.
- **Laps per litre**: computed when reading the engine, 1 / (C × E × L × M × K), with C and E two parameters of the engine (`FuelConsumption` and `FuelEstimate`, the ISI comment of `FuelEstimate` says "used for lap estimates"), L the length of the lap, M the consumption multiplier and K a global factor; 0 if the product is zero. The roles of L, M and K are **uncertain** (§12). Check: NSC, 83.28 L → 34 laps on the track of the player's `tempGarage.svm`.

**Landmarks**: `sub_5B6F70`, `sub_5B6E00`, `sub_5B3C10` (springs, bars), `sub_5B3CA0` (lengths), `sub_5B6D70` (dampers), `sub_5BD6C0` (thousands), `sub_5B2F40` (overall ratio), `sub_5B3960` (units).

---

## 3. Garage rules

### 3.1 Changing a setting (`sub_5B62A0` general ones, `sub_5B61E0` wheels)

1. The requested notch is bounded to [0; notches − 1].
2. If **symmetric** is on: the rules are applied (§3.3 to §3.7), then a copy is made (only if the two settings have the same number of notches):
   - **wheel**: the setting of the changed wheel goes to the wheel on the other side of the same axle (FL ↔ FR, RL ↔ RR), whatever the setting (camber, pressure, spring, height, dampers, disc, pads, rubber);
   - **general**: for each of the three pairs fenders (10, 11), casters (12, 13) and Panhard bars (14, 15), the left side is copied to the right if it is the one just changed, otherwise the right side is copied to the left. These copies take place after **any** change of a general setting.
3. The rules are applied again.
4. If the final notch differs from the old one: "modified" goes to 1; "custom" goes to 1, except for the fuel, the two compounds and the four stop lines.

A copy by the symmetry or by `ApplySlowToFastDampers` that changes something also sets "modified" and "custom" to 1.

### 3.2 SYMMETRICAL button

It toggles the symmetric flag. The starting state comes from the HDV (`Symmetric`, default 1), then from the loaded `.svm`. It is written in the `.svm` (§6.2). Toggling copies nothing. The button's text is not produced by the settings' formatter; Yes/No is assumed (§12).

### 3.3 Gears in order (`sub_5B53C0`, No. 46 to 52)

The lists are sorted from the largest ratio to the smallest (`PORTING.md` §11). The notch of a gear must be **strictly greater** than that of the previous gear and strictly less than that of the next present gear:
- if the notch of gear n reaches that of the next present gear, it is brought back to that notch − 1 (at least 0);
- if the notch of gear n (n > 1) is at most that of the previous one, it goes to the previous one + 1 (at most notches − 1).

After a change, only the changed gear is corrected. At loading, gears 1 to 7 are corrected in order. So a gear cannot be moved beyond a neighbour.

### 3.4 Slow and fast dampers

- **`ApplySlowToFastDampers=1`**: after any change and at loading, the **fast** notch takes the **slow** notch if the two ranges have as many notches. Pairs: bump and rebound of each wheel, and of the front and rear 3rd element. `LimitFastDampers` is then not applied.
- Otherwise, **`LimitFastDampers=1`** (default): as long as the fast value exceeds 1.0001 × the slow value, one notch at a time is corrected. If the **slow** one was just changed, the fast one is lowered (as long as it is above notch 0). Otherwise (change of the fast one, or loading), the slow one is raised (as long as it is not at the last notch). For a wheel, if a correction took place and symmetric is on, the slow and fast pair is copied to the other wheel of the axle.
- With `ApplySlowToFastDampers` and ranges of the same size, the fast one no longer has an active arrow (§3.9): it follows the slow one.

### 3.5 Linked compounds (`[PITMENU] CompoundRestrictions`, bit 2)

With the value 2 or 3: after a change of the rear compound, the front takes the same one; after any other change of compound (and at loading), the rear takes the front's. The value 1 (a single dry compound from qualifying on) concerns the pits.

### 3.6 Stock car rules (`[GENERAL] Rules=1`, the NSC)

The track's GDB may give limits (only Jacksonville has some):

| GDB key | Effect |
|---|---|
| `MinRearSpoilerAngle`, `MaxRearSpoilerAngle` | the notch of the rear wing goes up (down) until it exceeds (goes below) the limit |
| `MinRearSpring` | RL and RR springs: the notch goes up as long as the value ≤ limit |
| `Min` or `Max` + `Front` or `Rear` + `SlowBump`, `FastBump`, `SlowRebound`, `FastRebound` | the same for each damper of the front or rear wheels |
| `MaxRearWeight` | `CGRear` goes down as long as the value ≥ limit |
| `MaxFuelCapacity` | the **number of notches** of the fuel goes down as long as the last value ≥ limit; the notch is bounded again |
| `FinalDriveRatio` | the final drive takes the notch whose ratio is the nearest |

Still with `Rules=1`:
- **front right height**: after any change of a ride height and at loading, the FR height takes the notch nearest to **FL − RL + RR**. The FR line stays displayed, without an active arrow (§3.9). Factory NSC: 12.7 − 20.3 + 22.9 = 15.3 → notch 14, **15.2 cm** (the HDV says 24, that is 21.6 cm).
- **minimum height of 6 inches (0.1523746 m) and compounds**: a flag of the track (landmark `byte_9D4B56`, also read by the flags and the safety car; probable meaning "road course", §12) chooses:
  - flag at 0: the RR height goes up to 0.1523746 m at least, and the two compounds are forced to notch 0;
  - flag at 1: if RL and RR are both below 6 inches, the one just changed (or the higher one) goes up to 6 inches; compounds free.
- These rules run at each change concerned (rear wing, springs and dampers, `CGRear`, fuel, final drive, heights, compounds) and all of them at loading.

### 3.7 Locked or missing settings

After a change, if the changed setting is locked or missing, it goes back to its factory notch. At the loading of a setup, **all** the locked or missing settings go back to the factory value. So a `.svm` cannot change a locked gear (`AllowGearingChanges=0`), a locked final drive, nor a gear beyond `ForwardGears`.

### 3.8 Context: free setup, fixed setup or parc fermé (landmark: mask `this+6920`)

- **Free** (normal case in the garage): everything is allowed.
- **Fixed setup** (`Fixed Setups`) or **parc fermé** (`ParcFerme` of the PLR, of the RFM or of the GDB): the mask is `FreeSettings` (PLR, otherwise RFM, season or GDB; default of the RFM comment: 1 + 2 + 8 = 11). Only these can be adjusted:

| Bit | Settings |
|---|---|
| 1 | STEERING LOCK (35) |
| 2 | BRAKE PRESSURE, HANDBRAKE PRESSURE (33, 34) |
| 4 | STARTING FUEL (0) |
| 8 | NUMBER OF STOPS, STOP 1 to 3 (53 to 56) |
| 16 | the two compounds (1, 2) |
| 32 | BRAKE BIAS (32) |
| 64 | FRONT DOWNFORCE (28) |
| 128 | REV LIMIT, BOOST MAPPING, ENGINE BRAKE MAP (41 to 43) |

No wheel setting is free. The basic sliders and the Defaults button do nothing. The line "Current:" displays "<Fixed Setup>" or "<Parc Ferme>" (§5.6).

Read again on 1 December 2026 (H, private copy `mp_9`; `sub_5BC880`, `sub_5BAB50`, `spec_multijoueur` §6.3): the fixed setup's hold (`dword_B237B8`) is set only on the network: on a server with `Fixed Setups` and on a client that holds the server's fixed setup. Off line, `Fixed Setups` holds nothing; parc fermé is unchanged.

### 3.9 Active arrows (`sub_4C0330` and `sub_5B63C0`)

A line has active arrows if both tests pass:
1. the context allows this setting (§3.8);
2. **a neighbouring notch survives the rules**: the game tries notch − 1 and notch + 1 (for the compounds, all the notches), applies the full change (§3.1) on the object, looks whether the setting's notch did change, then restores everything (notches, "custom", "modified").

Otherwise the line is greyed (picture 5 of the spinner) but keeps its text. This test covers all the cases: a single notch, locked, missing, gear stuck between its neighbours, fast copied from slow, FR with `Rules=1`, forced compounds.

The labels "FRONT DOWNFORCE", "REAR DOWNFORCE", "GRILLE TAPE" and "FENDER FLARE" are replaced at each refresh according to `GarageDisplayFlags` (§2.3).

---

## 4. Basic settings (BASIC page, `sub_5B6580`, `sub_5B8C10`)

**Storage.** Four values in [0; 1]: Downforce D, Balance B, Ride R, Gearing G. Default 0.5. They are written in `[BASIC]` of the `.svm`, with `Custom`. The slider's position is this value, not an average of the settings.

**Moving a slider** (only if the setup is free): "custom" goes to 0, "modified" to 1, the value is stored, then **all** the settings below are recomputed from their **factory notch**, whatever the slider moved. The estimates (§5.5) are recomputed at the release. This computation does not call the rules of §3 again (§12).

**Function of a slider f(t)** (u = factory notch, n = notches): if t < 0.5, notch = round(u × 2t); otherwise notch = u + round((n − u − 1) × (2t − 1)). Then bounded. f(0.5) = factory, f(0) = notch 0, f(1) = last notch.

| Settings | Value passed to f |
|---|---|
| front wing (28), left and right fenders (10, 11) | D + (B − 0.5)/2 |
| rear wing (29) | D − (B − 0.5)/2 |
| front bar (6) | (1 − B + R)/2 |
| rear bar (7) | (B + R)/2 |
| each wheel: spring, slow and fast bump, slow and fast rebound | R |

**Brake bias (32) and 4×4 split (40)**: the notch whose value is nearest to (factory value + 0.14 × (B − 0.5)); on a tie, the smallest notch.

**Gearing G** (final drive and present gears):
1. The gears and the final drive start again from the factory values. R₁ and Rₙ are the factory overall ratios of the 1st and of the last present gear.
2. Factor s: if G < 0.5, s = 2G + (1 − 2G) × R₁max / R₁, where R₁max is the 1st gear at notch 0 with the final drive at notch 0 (the shortest possible); otherwise s = 1 − (2G − 1) + (2G − 1) × Rₙmin / Rₙ, where Rₙmin is the last gear at the last notch with the final drive at the last notch. Targets: each factory overall ratio × s.
3. The intermediate gears take the average of their target and of a regular spacing in speed, 1 / lerp(1/target₁; 1/targetₙ; (k − 1)/(n − 1)).
4. Final drive: the notch kept is the one that makes the worse of two defects the smallest, "even at notch 0, the 1st gear stays below its target" and "even at the last notch, the last gear stays above its target"; on a tie, the nearest to the factory final drive.
5. Gears, from the 1st to the last: the notch whose overall ratio is nearest to (target + carry-over), carry-over = 0.2 × (difference obtained at the previous gear). Each gear stays strictly above the previous one.

Labels of the page: DOWNFORCE (SPEED on the left, GRIP on the right), GEARING BIAS (ACCELERATION, SPEED), BALANCE (UNDERSTEER, OVERSTEER), RIDE (SOFT, STIFF). No number is planned next to the sliders in the theme.

**Keyboard**: the left and right arrows (codes 203 and 205) move the slider by one internal unit, then the value is applied. The resolution comes from the widget `slider_Med_3CISI`; not measured (§12).

**The widget** (22 November 2026, `spec_pages_osc` §1.5): each slider holds its own value, the garage's while it is not held; its thumb stands on a whole unit of its track, which its own `Offset` keys give (DOWNFORCE x 331 to 439, GEARING 330 to 438, BALANCE 330 to 438, RIDE 331 to 438: 108 units, 107 for RIDE), so the value moves by 1/108 (the "internal unit" above: one unit of the track). The press gives the widget's value to the garage (the computation above, `sub_5B8C10`), the drag moves only the widget's value, the release gives it to the garage and computes the estimates (`sub_5B85F0`); an arrow moves one unit and gives the value at once. No text beside them (`sub_4BFF80`). M: their vertical place and the drag's look are to be checked against the real game's BASIC page.

---

## 5. The monitor's garage page (`UI.OSC`)

Coordinates in pixels of the 800 × 600 interface. "Small" = spinner `spinner garage small` (226 × 18, value frame from x 128 to 206); "large" = `spinner_garage_large` (554 × 18, value frame from x 456 to 533). Both are placed at the same point: the small one carries the left (or front) value, the large one the right value. The rendering of these spinners is already ported (`PORTING.md` §11, "Settings offered in the garage").

### 5.1 Access and navigation

- Layer "ADVANCED GARAGE LAYER": top tab bar MONITOR (380, 33, back to "BASIC PAGE"), RACE SETTINGS, **GARAGE**, SETTINGS, NEW CIRCUIT; bottom right button `APP_BUTTON_TOREALTIME` (645, 574) "RACE" (or "DRIVE" on the basic layer); "LEAVE TRACK" at the top right; name of the track at the top left.
- The monitor's GARAGE tab opens the **SETUPS** page ("BASIC GARAGE SETUPS").
- Five tabs at y = 65: BASIC (280), SETUPS (380), GENERAL (480), SUSPENSION (580), ADVANCED (680). The tab of the current page is a black text in place of the button.

### 5.2 SETUPS page (`BASIC GARAGE SETUPS`)

| y | Left (small, x 225) | Right | Setting |
|---|---|---|---|
| 133 | STARTING FUEL | | 0 |
| 171 | NUMBER OF STOPS | | 53 |
| 190 | STOP 1 | | 54 |
| 209 | STOP 2 | | 55 |
| 228 | STOP 3 | | 56 |
| 267 | headers FRONT (374) and REAR (705) | | |
| 285 | TIRE COMPOUND | REAR TIRE COMPOUND (large) | 1, 2 |

Bottom of the page:
- FOLDERS (223, 355, 273 × 139): list of the folders of `UserData/<player>/Settings/`; at the start, the track's one (`SettingsFolder` of the GDB).
- SETUPS (505, 355, 273 × 139): the `.svm` of the chosen folder (§6.5).
- Toggle button (600, 334) "All" / "Vehicle": `Relevant Setups Only` of the PLR (1 = only the setups of the current car).
- Buttons: Load (505, 500), Assign (593, 500), Save (505, 522), Delete (593, 522), Defaults (679, 511).
- Texts (223, 507) "Current: <name>" and (223, 525) "Default: <name>" (§5.6).

### 5.3 GENERAL page (`ADVANCEDGARAGEPAGE5`)

Left column (small, x 225):

| y | Line | No. |
|---|---|---|
| 115 | header GEARS | |
| 133 … 247 | 1st GEAR … 7th GEAR (step of 19) | 46 … 52 |
| 266 | FINAL | 44 |
| 285 | REVERSE | 45 |
| 324 | header ENGINE | |
| 342 | REV LIMIT | 41 |
| 361 | GRILLE TAPE / RADIATOR SIZE | 30 |
| 380 | BOOST MAPPING | 42 |
| 398 | ENGINE BRAKE MAP | 43 |
| 416 | header AERODYNAMICS | |
| 434 | FRONT DOWNFORCE (and variants) | 28 |
| 453 | REAR DOWNFORCE (and variants) | 29 |
| 474 | header WEIGHT | |
| 492 | DISTRIBUTION (F:R) | 4 |
| 511 | LATERAL (L:R) | 3 |
| 530 | WEDGE | 5 |

Right column (small, x 554): gear chart (529, 132, 198 × 131, §5.7); header STEERING (691, 324); STEERING LOCK (342); header BRAKES (697, 360); BRAKE BIAS (F:R) (378); BRAKE DUCT SIZE (397); BRAKE PRESSURE (416); HANDBRAKE PRESSURE (435); header DIFFERENTIAL LOCK (670, 455); PUMP (473); POWER (492); COAST (511); PRELOAD (530).

### 5.4 SUSPENSION page (`ADVANCED PAGE 6 (DAMPERS)`)

- SYMMETRICAL (445, 94); FRONT ANTI-ROLL BAR (445, 123, setting 6); REAR ANTI-ROLL BAR (445, 528, setting 7). Both bars carry the same caption "ANTI-ROLL BAR".
- Headers FRONT LEFT (361, 133), FRONT RIGHT (685, 133), REAR LEFT (366, 335), REAR RIGHT (691, 335).
- Lines, left in small and right in large, x 225:

| y front | y rear | Line | k |
|---|---|---|---|
| 151 | 352 | TIRE PRESSURE | 1 |
| 171 | 371 | SPRING RATE | 4 |
| 190 | 390 | SLOW BUMP | 6 |
| 209 | 409 | SLOW REBOUND | 8 |
| 228 | 428 | FAST BUMP | 7 |
| 247 | 447 | FAST REBOUND | 9 |
| 266 | 467 (466 for RL) | PACKERS | 3 |
| 285 | 485 | RIDE HEIGHT | 2 |
| 304 | 504 | CAMBER | 0 |

- In the middle, between the two columns: tyre temperatures (FL (457, 228), FR (559, 228), RL (457, 392), RR (559, 392)) and recorded pressures (y 244 and 408), see §5.8.

### 5.5 BASIC page (`ADVANCED PAGE 7 GARAGE`) and estimates

- Sliders (x 225): DOWNFORCE (y 120), GEARING BIAS (145), BALANCE (170), RIDE (195) (§4).
- Three estimates, label aligned on the right and value on the left:
  - "EST. TOP SPEED:" (422, 240), value (513, 243): `%d mph` or `%d kph` according to `Speed Units`;
  - "EST. CORNERING:" (421, 259), value (513, 259): `%.2f g`;
  - "EST. ACCEL. (0-100 mph):" (380, 277), value (513, 277): `%.2f s`. In `kph`, the label becomes "EST. ACCEL. (0-150 kph):" and the target 150 km/h (41.67 m/s) instead of 100 mph (44.704 m/s). The three labels are rewritten by the game (translated, colon translated).
- **Model of the estimates** (`sub_5B85F0`, `sub_5B4910`, `sub_5B45D0`): a simplified model, of the garage's own, on the current settings (not the physics):
  - net driving force at the speed v: for each present gear, engine torque at the revs imposed by the wheel (radius × 0.98), if these revs do not exceed the rev limiter; in 1st, the clutch may slip, and the best torque between these revs and the idle + 10 % of the range is taken, × overall ratio, capped by the grip of the driven wheels (static load with the fuel at 0.74 kg/L, downforce of the wings, fenders and radiator at the current notches, load sensitivity of the TBC), minus the aerodynamic drag and the rolling resistance (according to the tyre pressure); the best gear is kept;
  - top speed: the smallest speed, by steps of 0.135 m/s from 0, where this force is no longer positive; rounded to the nearest in km/h (× 3.6) or mph (× 2.236936);
  - acceleration: integration with a step of 0.04 s, slope taken at the middle of the step, up to the target speed, last step interpolated; (final gear − 1) × a shift time is added;
  - cornering: starts from the maximum lateral force of the four tyres at zero speed (`sub_5B45D0`: static loads with the fuel, lateral load transfer, curves and load sensitivity of the TBC), related to the weight; the step from this number to the text `%.2f g` (a squared formula, then ÷ 9.81) was not understood (§12).
  - The details (split coefficients 0.98, 0.82 and 1.18, polynomials of the TBC) are read but their exact meaning was not checked in the game (§12).
- Moments of computation (read again on 27 November 2026, the four calls of `sub_5B85F0`): loading of a setup
  (`sub_5BAC30`), release of a basic slider (`sub_4C00D0`), the basic slider's page display only while the setup is not
  custom (`sub_4E22C0`: with "Custom" shown, the page keeps the texts of the last computation), and a widget class's
  method that computes them then calls its base's (`sub_4C9280`, in the table at 0x6CA5DC; M: the estimates' own text
  widgets at the page's display). No direct call after a spinner (§12). The texts are kept in the garage object
  (+7250, +7378, +7506, +7634, +7762) and drawn as they are.
- **The procedure** (read again on 27 November 2026, H, the constants of the code): the texts start at "N/A"; the
  acceleration integrates by the midpoint from v = 0: the net acceleration of `sub_5B4910` at v, then at v + 0.02 a,
  dv = 0.04 times the second, t += 0.04 a step while v + dv stays under the target; the last step is interpolated,
  t + (target − v) / dv × 0.04, and (the gear the last call kept − 1) × a time of the garage's vehicle data (+0x2354 of
  `dword_B1E7C0`'s object: a shift time, M) is added; "%.2f s". The top speed walks v from 0 by 0.135 m/s while
  `sub_5B4910` (v) is above 0, and writes v × 3.6 (× 2.236936292054402 in mph) rounded to the nearest (`sub_481B70`, an
  x87 FISTP: the unit's rounding mode, to the nearest), "%d kph". The cornering walks v from 0 by 0.135 m/s, below the top
  speed found less 0.0001: R(v) = v² / a(v), a the lateral acceleration of `sub_5B45D0` at v, while a is above 0 and R
  below 100 m; the speed v₁₀₀ at which R reaches 100 m is interpolated between the last two steps, and the text is
  v₁₀₀² × 0.01 × 0.1019367991845056, the lateral acceleration in g on a 100 m radius ("%.2f g"): the "squared formula,
  then ÷ 9.81" of uncertainty 10 of §12.

### 5.6 Texts "Current:" and "Default:"

- **Current** (`sub_5BAB50`): "Current:" + the name of the last setup loaded or saved (name of the file, without folder or extension), or "<Factory Defaults>" if there is none (after Defaults, at the first loading). A "*" is added when "modified" is 1. With a fixed setup or parc fermé: "<Fixed Setup>" or "<Parc Ferme>" in place of the name.
- **Default** (`sub_4C91F0`): "Default:" + the name of the setup assigned (Assign) for this track and this car class, or "<Factory Defaults>".
- Both words are translated.

### 5.7 Gear chart (`APP_PICTURE_GEARRATIOS`, `sub_4DE920`)

Read again on 22 November 2026 (copy `p2_gearch`) against a capture of the real game (rFactor Academy Racer at Brianza_JR, five gears, final 3.00, rev limit 6,750; the chart ends at about 2/3 of the frame's width).

- **What a gear's point is** (`sub_5B4F00`): the speed at the **auto upshift**, not at the rev limit. Radius of the driven tyre × engine speed at the upshift ÷ overall ratio (`sub_5B38B0`, the gear's teeth with the final's and the bevel's), then × 3.6 (km/h) or × 2.236936 (mph, a float) by `Speed Units`.
  - Radius: the TBC's `Radius` of the compounds set in the garage (settings 1 and 2), taken from the compound's front-right block for the front and rear-right block for the rear (the four blocks are FL, FR, RL, RR; `FRONT:` fills both front ones). `WheelDrive` REAR (0): rear × 0.98 × 0.98; FOUR (1): (rear + front) × 0.5 × 0.98; FRONT (2): front × 0.98. No tyre brand found, or a radius ≤ 0: speed 0.
  - Engine speed: the HDV's `UpshiftAlgorithm` (the garage's vehicle object +0x23F4 and +0x23FC; constructor defaults 0.975 and 0; the second value is read in rpm and turned into rad/s). With a second value ≤ 0: the first value × the rev limit set in the garage (setting 41, rad/s). With a second value > 0: that speed + (the rev limit set − the range's first value). This is the "global engine term" this section left unidentified until 22 November 2026; the physics' automatic upshift takes the same two values (`trans_setup`).
- **The axes**: the widget's first two `Offset_Pair`s (`sub_4FD1A0`: the widget's own pairs, else its attribute's; added to the widget's position; with fewer than two, only the frame is drawn): pair 0 is the origin (speed 0, revs 0), pair 1 the point of **100 units of speed** at the **upshift's revs** ("static gears": (43, 102) and (91, 23), so 48 menu units per 100 km/h; the picture's grid runs to 300 units). Each point goes to the screen as x × screen width × 1/800 + left, y × height × 1/600 + top, truncated; everything after works in whole pixels.
- **The scale**: 1, or 0.5 when the last gear's speed passes 300 units. A static value (start 1) moves towards it by half the frame's time each frame, held between 0.0001 and 0.1; while it moves, a grey line (0x808080) is drawn upright at 3 × scale × 100 units, from the origin's height to the top's. Every speed is multiplied by the scale.
- **The lines**: 2D lines one pixel thick, red (0xFF0000), over the frame (`sub_4C5790`, `sub_510480`). The number of gears counts the settings 46.. present from the first, up to the first absent one (`sub_5B4ED0`). First gear: from the origin to (x of its speed, top), never cut. Each next gear: x of its speed (truncated); the revs it takes over at are its own line from the origin to (x, top) read at the previous gear's x (`sub_4C57D0`; at x equal to the origin's, the top); an upright line from the previous top down to that point; then, if x passes the right edge of the frame (the widget's left + its picture's width, `sub_506E90`), the line from that point to the right edge, at the height interpolated there, and the chart stops; else the line up to (x, top).
- Real game, 21 November 2026 (capture of the GENERAL page at 3440 × 1440, scaled to 2000 × 837): the five shift points at 78.5, 112.5, 147, 182.5 and 213 pixels from the origin; the rule above gives 80, 113, 148, 184, 216 (the port's capture, same car and window, shows them within a pixel; its origin sits 1 to 2 pixels left of the real capture's, as the page's other widgets do); the drops' heights agree within a pixel.
- The port (22 November 2026, `garage.c` `garage_draw_gears`, `ui_line_px`, `ui_menu_to_px`): the rule above. **M**: the frame's time is the time since the chart was last drawn (the same while the page is shown); the widget's own `Offset_Pair`s are not kept (none in `UI.OSC`).

### 5.8 Recorded temperatures and pressures (`sub_4D6770`, `sub_5B6C80`, `sub_5B50E0`)

- Values stored in the garage object, written by the physics of the player's car (`sub_56ACB0`, moment not traced); at the start: tyres 86.7 °C (359.86 K) on the three zones, brakes, oil and water 20 °C, pressures 155 kPa, brake wear 0.
- **Temperatures** with `Horizontal Tire Temps=1` (default of the PLR): one line `%3d %3d %3d` + unit ("C." or "F.", translated), the three zones in the stored order. With 0: a list of lines `%3d`, one per zone, from zone 2 to zone 0, preceded by a unit header on the FR wheel.
- **Pressure**: `%d kPa` rounded, or `%.1f psi`.
- The oil, water, temperature and brake wear gizmos exist in the exe but not in this theme.
- The port displays the ambient temperature on the three zones, separated by "/", and the pressure of the setting.

### 5.9 Dialogs

- Save: page "SAVE VEHICLE SETUP" / "Enter Name", text field, Accept and Cancel. If the file exists: "Overwrite File?", Accept and Cancel.
- Delete: "Delete Vehicle Setup?", Accept and Cancel.
- "GARAGE_CONFIRM_LOSS CHANGES" ("VEHICLE SETUP", "Changes Will Be Lost!", "Do You Wish To Continue?"): present, trigger not traced.

---

## 6. Setup files `.svm`

### 6.1 Locations and names

- **The player's folders**: `UserData/<player>/Settings/<SettingsFolder>/`, where `SettingsFolder` comes from the track's GDB (Brianza_JR: `Brianza_JR`; Orchard Lake Oval: `Orchard Lake Oval`), put in title case (`sub_5B8C40`: "Brianza_Jr") then passed to the dictionary; without `SettingsFolder`, the name of the track in the list. **At each track loading** (`sub_4612F0` → `sub_5BC730` → `sub_5BBFF0`, **after** the loading of the cars), for **each track of the mod's list**: `_mkdir` of the folder; when it has just created it, it copies into it the `*.svm` of the GDB's folder (each name without `.svm` passed to the dictionary, `.svm` added; none installed).
- **Correction (16 November 2026, reread in `sub_5BBFF0`)**: the files `SettingsCopy = <name>.svm` of the GDB (taken in `UserData/`, name passed to the dictionary) are copied **only when the player's `Settings/` folder itself has just been created** (first launch of the player), for all the tracks, and for the current track with `Find Default Setup` (§6.7); not at the creation of a track folder. The real game: 34 folders created on 9 October at 03:13:15 (37 GDB, `Jiading` and `Toban Long` shared), the six NSCRS files copied in the same second, no `Grip.svm` (missing from `UserData/`).
- **Name of a setup**: the name typed in "Enter Name" (127 characters at most) + `.svm`, in the folder chosen in the FOLDERS list.
- **`tempGarage.svm`**: `UserData/<player>/tempGarage.svm` (path of the PLR, fixed name). The real game rewrote it on 12 November at 22:19. It is the current setup of the garage passed to the car that drives (§7); it does not appear in the lists.
- **`Received/`**: subfolder of the setups received on the network (`Keep Received Setups`): "Received" passed to the dictionary (`sub_5B9130`); each file the sender's name followed by the first free `NN` of 01 to 99; emptied when the session is left with 1, at the program's start with 2 (`spec_multijoueur` §6.3, read on 1 December 2026). The FOLDERS list shows it with " [n]" (its setup files) and the current track's folder with "*".
- **Setups of the AIs** (`sub_5B91C0`, out of scope): in the car's folder, `<name>.qual.svm` in qualifying or `<name>.race.svm`, otherwise `<name>.svm` (FormulaIS has `Orchard Lake Oval.svm`); otherwise the keys `SettingsAI` of the GDB, taken in `UserData/`. Detail and port: `spec_ai_physics.md` §6 (16 November 2026, evening).


### 6.2 Written format (`sub_5B77B0`)

In this order, an empty line after each section:

1. Header (if the car is known): `VehicleClassSetting="<class>"`, `UpgradeSetting=(a,b)` (upgrade levels encoded on 2 integers), `//VEH=<path of the .veh>`, `//UpgradeClass=<class>`, one line `//<type>=<level>` per upgrade type, then `//Note: settings commented out if using the default` and an empty line.
2. `[GENERAL]`: `Notes="…"` (one line per slice of 128 characters), `Symmetric=0|1`, then `CGRightSetting`, `CGRearSetting`, `WedgeSetting`, `FrontTireCompoundSetting`, `RearTireCompoundSetting`, `FuelSetting`, `NumPitstopsSetting`, `Pitstop1Setting`, `Pitstop2Setting`, `Pitstop3Setting`.
3. `[LEFTFENDER]` `FenderFlareSetting`; `[RIGHTFENDER]` `FenderFlareSetting`; `[FRONTWING]` `FWSetting`; `[REARWING]` `RWSetting`; `[BODYAERO]` `RadiatorSetting`, `BrakeDuctSetting`.
4. `[SUSPENSION]`: `FrontAntiSway`, `RearAntiSway`, `FrontToeIn`, `RearToeIn`, `LeftCaster`, `RightCaster`, `LeftTrackBar`, `RightTrackBar`, then `Front3rdPacker`, `Front3rdSpring`, `Front3rdSlowBump`, `Front3rdFastBump`, `Front3rdSlowRebound`, `Front3rdFastRebound`, then the six `Rear3rd…` in the same order (each name followed by `Setting`).
5. `[CONTROLS]`: `SteerLock`, `RearBrake`, `BrakePressure`, `HandbrakePress`.
6. `[ENGINE]`: `RevLimit`, `EngineBoost`, `EngineBrakingMap`.
7. `[DRIVELINE]`: `FinalDrive`, `Reverse`, the present gears, then `DiffPump`, `DiffPower`, `DiffCoast`, `DiffPreload`, `RearSplit`.
8. `[FRONTLEFT]`, `[FRONTRIGHT]`, `[REARLEFT]`, `[REARRIGHT]`: `Camber`, `Pressure`, `Packer`, `Spring`, `SpringRubber`, `RideHeight`, `SlowBump`, `FastBump`, `SlowRebound`, `FastRebound`, `BrakeDisc`, `BrakePad`.
9. `[BASIC]`: `Downforce=%f`, `Balance=%f`, `Ride=%f`, `Gearing=%f` (6 decimals), `Custom=0|1`.

**Line of a setting** (`sub_5B34F0`), only if the setting is present:
- `Key=n//text` if the notch n differs from the factory notch;
- `//Key=n//text` (commented line) if it is equal.

The text is the displayed text (§2), in the language and units of the moment. The game refreshes all the texts before writing.

**Gears**: `Gear<k>Setting=n//text`, **never commented**, only for the present gears. n is the maximum of the notches already written and of the gear's notch (the written sequence never goes down).

After the writing, "modified" goes back to 0. Failure to open: a journal message, nothing else.

### 6.3 Reading ("setting" mode of the HDV reader, `sub_5AB930` with mode 1)

1. **Check**: each line that contains a "=" (comments removed, upper case) must be, before its first "=", a name that ends with `SETTING`, or start with `NOTES=`, `DOWNFORCE=`, `BALANCE=`, `RIDE=`, `GEARING=`, `CUSTOM=`, `SYMMETRIC=`. Otherwise the whole file is refused (journal: "… is an illegal .SVM file") and nothing is loaded. `VehicleClassSetting` and `UpgradeSetting` pass this check.
2. Reading section by section, with the HDV's reader: only the lines `…Setting`, `Notes`, `Symmetric` and `[BASIC]` count. The notch is rounded to the nearest and bounded to the notches **of the car** (§1.1). A commented line changes nothing.
3. The rules of §3 all run, then the locked or missing settings go back to the factory value (§3.7).

### 6.4 Loading a setup (Load, `sub_5BAC30`)

1. `Measurement Units` is reread, the units redone.
2. The car's HDV (merged with its upgrades, `spec_physique_inventaire.md` §3.3) is **reread into the garage object**: all the ranges and all the notches start again from the factory values, factory notches copied again.
3. The `.svm` is read on top of it (§6.3).
4. If the reading succeeds: "modified" = 0, this file becomes "Current".
5. The estimates are recomputed.

Consequences: a setting missing from the `.svm` or commented stays at the factory value; a setup written for another version of the car keeps its notches bounded to the current ranges; a setup of another class can be loaded (nothing prevents it apart from the list).

### 6.5 List of the setups (`sub_4EB4B0`)

For each `.svm` of the folder, in the folder's order, the name without extension, then:
- the game reads the first line: `VehicleClassSetting="X"` (prefix "NO_AI" removed). The setup is "of the car" if X equals the class of the current car, ignoring case;
- it reads the second one: `UpgradeSetting=(a,b)`, decodes the levels and counts the upgrade types (those that change the physics) whose level differs from the current car;
- text of the line: name, tab, `[n]` if n > 0 (n from 1 to 9, "+" beyond);
- setup of another class: hidden if `Relevant Setups Only=1` ("Vehicle" button), otherwise displayed with a tab and "N/A".

### 6.6 Save, delete, Defaults

- **Save**: name dialog (§5.9); if the file exists, confirmation "Overwrite File?". The file is written (§6.2) in the chosen folder, and becomes "Current".
- **Delete**: confirmation "Delete Vehicle Setup?", then the selected file is erased.
- **Defaults** (only if the setup is free, `sub_4CF8B0`): all the notches go back to the factory value, the four sliders to 0.5, "modified" to 0, the current name becomes "<Factory Defaults>", message "Factory Defaults Loaded" in the monitor's message line. The symmetric flag is not touched.

### 6.7 Assign and default setup (`FavoriteAndFixedSetups.gal`)

Read on 16 November 2026 (private copy `p2_4`, behaviour only). **H** unless stated.

- **File** `UserData\<player>\FavoriteAndFixedSetups.gal` (folder of the PLR + the name, `sub_5B9010`). Game object `unk_B23C00`: +0x10 the current favourite (shown by "Default:"), +0x18 "read", +0x1C the list of the entries.
- **Writing** (`sub_5BA960`, gMa writer in text mode, `_chmod` 0600 before): the engine's header line (`//[[gMa1.002f (c)2007    ]] [[            ]]`), then for each entry (`sub_5B8F10`) the lines `AutoLoadEntry`, `{`, `  Track="<key>"`, `  Classes="<classes>"`, `  Session=<n> // not currently used`, `  File="<file>"`, `}` and an empty line. Written at each Assign and **at each writing of the PLR** (`sub_45C3B0` calls it): the real game's file (46 bytes, the header alone) comes from there.
- **Reading** (`sub_5BB8E0`, once, at the first need): each line `AutoLoadEntry` opens an entry (`sub_5B8D40`) whose lines up to `}` give `Track`, `Classes` (a final space removed), `Session` (`atol`) and `File`; the other keys are ignored.
- **Entry**: track key = `SettingsFolder` of the GDB **as written** (`sub_5B8C90`; without it, the name of the track); classes = `sub_4786C0(vehicle, 1)`: each element of the `Classes` of the VEH (separated by space, comma, tab, return) **that is not a class of the upgrades file**, followed by a space, then the class that the installed upgrades give (`sub_585940`), the last space removed; session type = `sub_5B9110(session)`: 7 for the test day, practices 1 and 2, the warm-up and the race, 5 for practices 3 and 4 and the qualifying; file = path relative to the game's folder, `UserData\<player>\Settings\<folder>\<name>.svm` (`sub_4CD0E0`).
- **Search** (`sub_5BBAD0`): among the entries of the track (`_stricmp` of the keys) whose classes are empty or equal to those of the vehicle, the **first**, replaced by a later one made in the current session type if the first one is not. File not found (`fopen`): all the entries of this file are forgotten (`sub_5BB590`, and the current favourite if it is that one; nothing is written before the next writing), no favourite.
- **Loading of a car** (`sub_5BC880`): **the player's car** (`sub_47FC20`): the favourite found is copied onto `tempGarage.svm` then read (failed copy: its entries forgotten) and becomes the current favourite; none: current favourite empty, factory setup. **Other cars**: with `Fixed Setups` and (car of another player, or `Fixed AI Setups`), the favourite of their class; otherwise the AI's setup (`sub_5B91C0`, §6.1).
- **Assign** (`sub_4D0180` → `sub_4D0140` → `sub_5BBCC0(file, current track, replace)`): the entry of the track and of the player's classes receives the file and the classes (its session type stays); without an entry, a new one with the current session type; the current favourite becomes this file; the `.gal` is written. Without "replace" (Find Default Setup), an existing entry stays and the function answers 1.
- **Delete** (`sub_4D00A0`, and the drop of a setup on the bin, `sub_4D0010`): the file erased, the list reread, its entries forgotten.
- **"Default:"** (`sub_4C91F0`, `sub_5BAA60`): "Default:" passed to the dictionary, a space, the name of the current favourite without folder or extension, or "<Factory Defaults>".
- **`Find Default Setup`** (`byte_7559E4`, `sub_5BBFF0`): for the current track (`dword_752758`), the **first** `SettingsCopy` of the GDB becomes the favourite of the track and of the player's classes **if there is none** (`sub_5BBCC0(…, 0)`) and is copied only in that case; the next ones only if `Settings/` has just been created. The cars being loaded before, this favourite serves the next loading ("Default:" shows it at once).
- `Fixed Setups=1` also imposes the fixed setup (§3.8), only on the network (read again on 1 December 2026, `spec_multijoueur` §6.3): the server's own car keeps its favourite and is held; a client's car is sent the server's favourite of its class (`sub_526AE0`, class 5 subtype 39), which the client keeps for the session (`sub_52C3D0` forgets it) and loads its car's setup from (`sub_5BC880` -> `sub_5BAC30`), held.

---

## 7. Link with the physics

### 7.1 When a garage setting acts

- The garage object is an interface object. The physics of the player's car has its own HDV and its own settings. It gets them at the **preparation of the car** (`sub_581220`, `spec_physique_inventaire.md` §2.6): reading of the merged HDV (mode 0), then **rereading of the setup** in "setting" mode (§6.3), then placement, then preparation (fitting of the tyres at the setting's pressure, aero, masses, brakes…).
- The setup reread is the garage's one, passed through a file (`tempGarage.svm`, §6.1). Exact order of the writing and the rereading: written when one leaves to drive, reread by the preparation (deduced from the path and the date of the file; §12).
- So a change in the garage acts **at the next preparation**: click on RACE / DRIVE, return to the garage (Esc), restart of the session. Never while the car drives, except through the pits and the onboard controls (§8).
- The basic sliders act only through the notches they set. `Notes`, texts and flags have no physical effect.

### 7.2 Values and roundings

- Physical value = min + step × notch, in **double**. The angles are already in radians (factor π/180 at the reading of the range), the rev limiter in rad/s. No value is rounded to the precision of the displayed text: "3.97 cm" is 0.0396875 m for the physics.
- The fuel is in litres (mass 0.74 kg/L, `spec_suspension_coins.md` §7); the pressure in kPa; springs and dampers in N/m and N·s/m, at the wheel before the leg factor.
- The notches reread go through the same bounds: a notch out of range in the file is brought back into the range.
- Effect of each value: `spec_physique_inventaire.md` §4 (and `spec_suspension_coins.md`, `spec_aero_joueur.md`, `spec_freins_moteur.md`, `spec_transmission_joueur.md`).

### 7.3 What the port does today

`garage_spin_step`, `garage_slider_set` and `garage_factory_defaults` modify `D->settings` then call `phys_apply_settings`: the car is recomputed at once, in the garage. It is equivalent as long as the car is stopped in the garage (the game would prepare it again at the start). `phys_apply_settings` also runs `garage_rules` again (slow → fast copy). To keep, with two conditions: accept a change of the garage only with the car in the garage (not while driving), and go through the rules of §3 before `phys_apply_settings`.

---

## 8. In the race and in the pits

### 8.1 What can be adjusted during a session

| Means | Settings | Condition |
|---|---|---|
| Garage (monitor, car in the garage) | everything (§3.8: only `FreeSettings` with a fixed setup or parc fermé) | |
| Pit menu (MFD, `spec_hud.md` §8), applied during the stop | fuel (0), compounds (1, 2) at the tyre change, pressures (k = 1) with the tyres or if `PressureOnTheFly=1`, left and right fenders (10, 11), front wing (28), rear wing (29), `Wedge` (5), radiator or grille (30), Panhard bar (`sub_56A030`), spring rubbers (k = 5), repairs, driver | line visible if its `[PITMENU]` key allows it |
| Onboard controls | brake bias ("Bias Forward" / "Bias Rearward", if `[CONTROLS] OnboardBrakeBias=1`, default 1); boost ("Increment Boost", "Decrement Boost", "Temporary Boost") | steps and bounds not traced (§12) |

Everything else changes only in the garage.

### 8.2 `[PITMENU]` keys of the HDV (reader `sub_5AB930`)

| Key | Values | Meaning |
|---|---|---|
| `StopGo` | 0/1 | line STOP/GO |
| `Fuel` | 0/1 | line FUEL |
| `AllTires`, `FrontRearTires` (2), `LeftRightTires` (2), `IndividualTires` (4) | 0/1 | tyre lines |
| `FenderFlare` (2) | 0/1 | left, right fenders |
| `FrontWing`, `RearWing` | 0/1 | wing setting (the repair is in `Damage`) |
| `Driver` | 0/1 | driver change |
| `Wedge`, `Radiator`, `TrackBar` | 0/1 | setting lines |
| `Pressure` (4), `SpringRubber` (4) | 0/1 | per wheel |
| `Damage` | 0, 1, 2 | no repair, bodywork, bodywork and suspension |
| `StopGoSimultaneous`, `PressureOnTheFly`, `DamagedTiresOnly` | 0/1 | see ISI comments |
| `CompoundRestrictions` | 0 to 3 | bit 1: a single dry compound from qualifying on; bit 2: front = rear (§3.5) |
| `Preparation` (4), `FuelTime` (5), `TireTime` (4), `FenderFlareTime`, `FrontWingTime` (2), `RearWingTime` (2), `DriverTime` (4), `WedgeTime`, `RadiatorTime`, `TrackBarTime`, `PressureTime`, `SpringRubberTime`, `DamageTime` (4) | s | service time |

The game's defaults for a missing key are set by `sub_55DCE0` (not read). The port takes those of the ISI comments (`race.c`, `pitmenu`).

---

## 9. Differences of the port, line by line

Corrected on 22 November 2026: this section is the port of 12 November 2026. The garage was ported on 13 November 2026 (manual "Garage and vehicle settings (13 November 2026, `spec_garage_moniteur.md` §1 to §8, §10, §11; `spec_stands.md` §3.1)", `garage.c`); only the Assign row of §9.5 was updated since. Kept as the history of the plan.

### 9.1 Model and reading (`physics.c`)

| Subject | Game | Port | Change |
|---|---|---|---|
| Setting without a range | present, 1 notch, value 0 (4×4 split: 0.5), displayed and written in the `.svm` (§1.1) | `collect_settings` (l. 958) creates a `PhysSetting` only for a `…Range` line; without it, `phys_setting_find` returns 0 and `garage_spin_text` (garage.c l. 290) writes "N/A" | create the game's 57 + 48 settings, always, with min 0, step 0, 1 notch, present; keep the fallbacks of `set_val` for the physics as long as the phase is not done |
| Number of notches | rounded to the nearest, at least 1 | `(int)k->v[2]` (truncation) | round |
| Notch read | rounded to the nearest | `(int)kv_value(...)` (truncation) | round |
| Gears | at most 7 (No. 46 to 52); present from 1 to `ForwardGears`; default of the notch 0, then strict order (§3.3); spreading of the `GearNSetting` if their number differs from `ForwardGears` | `phys_load` l. 3389: up to 9 gears, default of the notch = number of the gear, no order, no spreading | limit to 7; default 0 and order rule; spreading |
| Reverse, final drive, compounds | settings without a range, notches = size of the list | same (l. 3395–3398) | conforming |
| "Locked" and "present" flags | in each setting; a loaded setup cannot bypass them | in `garage.c` only (`adjustable`, l. 159) | carry them in `PhysSetting` (or next to it) for the reading of the `.svm` |
| Factory notch | after the rules at the end of the reading (NSC: FR = notch 14) | `D->factory` copied after `garage_rules` only (l. 3406) | apply all the rules (§3) before the copy |
| `Relative Fuel Strategy` | ranges `Pitstop1..3` extended down to 0 at the reading | `race.c` does it for the pit menu (`g_fuel_min`); the garage displays absolute litres | apply at the reading, for the garage and the `.svm` |
| Units | garage object, `Measurement Units` reread at the loading and at the change of option | `garage.c` always metric | add the imperial (§2.1) |

### 9.2 Texts (`garage.c`)

| Line(s) | Game | Port (function, line) | Change |
|---|---|---|---|
| Missing range | text of the value 0 ("0.0 cm", "Detached", "1", "0%"…) | "N/A" (`garage_spin_text`, l. 290) | "N/A" only in the 4 cases of §0 |
| Dampers (wheels and 3rd element) | `Damper Units=0`: i + 1; 1: `%d N/m/s` | `F_DAMP`: `%.0f N/m/s` (l. 231) | read `Damper Units`; notch + 1 by default |
| Anti-roll bar (diameter) | `%.2f cm` (NSC "3.97 cm") | `%.1f mm` (l. 242) | `%.2f cm` / `%.3f in` |
| Bar (spring) | `%d N/mm` x87 rounding | `%.0f N/mm` (l. 240) | rounding (§2.2); `lbs/in` |
| 3rd element spring | "Detached" if 0 | `F_NMM` without this case; "N/A" without a range | add "Detached" |
| Toes | `%.2f deg` | `F_DEG` `%.1f deg` (l. 41–42, 234) | 2 decimals |
| Steering lock | `%.1f deg` | `F_DEG0` `%.0f deg` (l. 71, 235) | 1 decimal |
| Ratios F:R and L:R | `%4.1f:%4.1f` | `%.1f:%.1f` (l. 247–249) | width 4 |
| 4×4 split | rear-wheel drive " 0.0:100.0", front-wheel drive "100.0: 0.0", 4×4 value | value, "N/A" without a range | according to `WheelDrive` |
| Rev limiter | "9,600" (without unit) | `%.0f rpm` (l. 251) | thousands separator, no unit |
| Fuel and stops | "83L (34laps)", "+" in relative, gallons | `%.0f L` (l. 250) | format, lap estimate, relative, gallons |
| Number of stops | the notch | `F_INT`: the value | the notch |
| FR and RL height | ± ½ × `Wedge` × `WedgePushrod` | no | add |
| Pressure | `%d kPa` x87 rounding; `%.1f psi` | `%.0f kPa` | rounding; psi |
| Compound | translated name, "Unknown" without a TBC | name, empty without a TBC | "Unknown" |
| Rounding `%.Nf` | half up (Microsoft CRT) | `snprintf` of newlib (half to even) | rounding function of the port: AE86 final drive "5.13:1", 3rd "1.20 (6.13)", 4th "1.00 (5.13)" |
| Rear wing, radiator, fenders, front wing, ducts, boost, preload, engine braking map, labels according to `GarageDisplayFlags` | §2.3 | `flagged_text` (l. 205), `garage_caption` (l. 382), `F_STEP`, `F_INDEX` | conforming |
| Gears and final drive | §2.3 | `format_gear` (l. 185), `format_final` (l. 197) | conforming, except the rounding `%.2f` |
| SYMMETRICAL | toggle button | "Yes" / "No" (l. 287) | to be checked in the game |

### 9.3 Rules (`garage.c`, `physics.c`)

| Rule | Game | Port | Change |
|---|---|---|---|
| Symmetry of the wheels | copy after the rules, if same number of notches | `garage_spin_step` l. 326–335: copies the bounded notch | conforming except for the copy (the game does not copy if the notches differ) |
| Symmetry of the general pairs | fenders, casters, Panhard bars: the changed side wins, otherwise right → left | missing | add |
| Order of the gears | strict (§3.3) | missing | add |
| `ApplySlowToFastDampers` | copy of the slow notch | `garage_rules` (physics.c l. 1876) | conforming; to be called before the symmetry and in the arrows' test |
| `LimitFastDampers` | §3.4 | missing ("not ported", l. 1874) | add, with the changed setting as argument |
| `CompoundRestrictions` & 2 | front = rear | missing | add |
| `Rules=1` | FR = FL − RL + RR; limits of the GDB; 6 inches and compounds according to the track | missing | add (NSC) |
| Locked or missing | return to the factory value after each change and at loading | refusal of the click only | add for the `.svm` |
| Active arrows | neighbouring notch that survives the rules + context | `adjustable` (l. 159): notches ≥ 2, locks, rev limiter | test of the neighbour: NSC FR and fast ones greyed, AE86 fast ones greyed |
| Fixed context / parc fermé | mask `FreeSettings` | missing | add when the fixed setups or the parc fermé are ported |
| "custom", "modified" | §1.2, "*" on "Current" | missing | add |

### 9.4 Basic sliders (`garage.c` l. 341–441, `apps.c` l. 2101–2184)

| Game | Port | Change |
|---|---|---|
| 4 stored values (0.5 at the start), written in `[BASIC]` | position deduced from the settings (`group_get`, average of the fractions) | store the 4 values |
| formulas of §4, from the **factory** notches | Downforce: FW and RW together; Ride: springs and **heights**; Gearing: final drive alone; Balance: bars alone; from the current notches | redo according to §4 |
| no number displayed | `%.0f%%` (`garage_slider_text`, l. 439) | remove |
| keyboard step: one unit of the widget | ± 0.05 (apps.c l. 2184) | to be measured (§12) |
| refused with a fixed setup or parc fermé | always allowed | context |

### 9.5 Page, files, estimates (`apps.c`, `garage.c`)

| Element | Game | Port | Change |
|---|---|---|---|
| Lists FOLDERS / SETUPS, toggle All/Vehicle | §5.2, §6.5 | not connected (`apps_owns` does not know them) | add |
| Load, Save, Delete, Assign | §6.4 to §6.7 | not connected | ~~add~~ done; `.gal` read on 16 November 2026 (§6.7), ported (`garage.c`) |
| Defaults | factory, sliders 0.5, "modified" 0, message; symmetry unchanged | `garage_factory_defaults` (l. 476): factory and symmetry of the HDV | align |
| "Current:", "Default:" | §5.6 | text of the theme ("<Factory Defaults>") | compute |
| `.svm` written, read, `tempGarage.svm` | §6 | missing: the garage starts again from the factory values at each `phys_load` | add (on the Vita: `ux0:data/rfvita/UserData/<player>/Settings/…`) |
| Estimates | model of §5.5; speed in km/h or mph according to `Speed Units`; label "(0-150 kph)"; time always as a number | `phys_estimate` (physics.c l. 9979): another model; `garage_text` (l. 443) always writes `mph`, "-" beyond 59 s; label of the theme | redo the model and the texts |
| Gear chart | red sawtooth, speed at the auto upshift, 100 units between the attribute's first two pairs, scale 1 or 1/2 (§5.7) | ~~orange bars~~ done 22 November 2026 (`garage_draw_gears`) | ~~redo~~ done |
| Tyre temperatures | recorded values, `%3d %3d %3d C.` (or vertical list) | ambient ×3, `%3.0f/%3.0f/%3.0f C` (l. 458–461) | recording from the physics, format |
| Recorded pressure | measured pressure, `%d kPa` | pressure of the setting (l. 463–470) | recording |
| Onboard controls (bias, boost) | §8.1 | missing from `controls.c` | add after reading the step |

---

## 10. Advised order of porting

1. **Full model and texts** (no effect on the driving): the 105 settings always present (§1.1), roundings of §2.2 (a `%.Nf` function "half away from zero" and a rounding to the nearest for the `%d`), table of §2.3, units (§2.1), `Damper Units`. Check: the NSC page of §11 must come out identical, and the player's `tempGarage.svm` line by line (in English).
2. **Rules** (§3) in a single function "apply a change (group, setting)": symmetry of the wheels and of the pairs, order of the gears, `ApplySlowToFastDampers`, `LimitFastDampers`, `CompoundRestrictions`, `Rules=1`, return to the factory value; then the arrows' test by neighbouring notch. The factory notches are taken **after** the rules at the end of the reading.
3. **`.svm` files** (§6): writing in the exact format, reading with a check, loading "factory then file", folders `Settings/<SettingsFolder>` with the `SettingsCopy` copy, lists and All/Vehicle button, Load / Save / Delete / Defaults, texts "Current" and "Default". Then `tempGarage.svm` at the start on the track, so that the setup survives the reloading of the car.
4. **Basic sliders** (§4) with their stored values and `[BASIC]`.
5. **Estimates, chart, recorded temperatures** (§5.5, §5.7, §5.8).
6. **Assign and `.gal`**: done on 16 November 2026 (§6.7, `garage.c`); fixed setups of the AI: with the AI's setup (`sub_5B91C0`), missing from the port; parc fermé (`FreeSettings`), onboard controls (bias, boost): after a new reading of the exe (§12).

Steps 1 and 2 do not touch `phys_apply_settings`; only the notch values change when a rule applies (NSC: FR 15.2 cm instead of 21.6 cm; this change modifies the driving of the NSC, to be measured with the `upg` harness).

---

## 11. Check values

Metric, `Damper Units=0`, English texts, factory setup ("Current: <Factory Defaults>"). "(grey)" = arrows inactive according to §3.9. The checks "✓ tempGarage" are the texts that the real game wrote in `UserData/xfg/tempGarage.svm` (translated into French in the file: "degrés", "tours", "Détaché", "Sec").

### 11.1 NSC (`NSC06_Centennial.hdv`, upgrade level 0 "Speedway", `Rules=1`, `GarageDisplayFlags=88`, `Symmetric=0`)

**SETUPS**

| Line | Text | |
|---|---|---|
| STARTING FUEL | `83L (34laps)` — 34 depends on the track (§2.3) | ✓ tempGarage "83L (34tours )" |
| NUMBER OF STOPS | `3` | ✓ |
| STOP 1, 2, 3 | `83L (34laps)` each | ✓ |
| TIRE COMPOUND / REAR TIRE COMPOUND | `Dry` / `Dry` (grey: a single compound) | ✓ "Sec" |

**GENERAL**

| Line | Text | |
|---|---|---|
| 1st GEAR | `2.85 (10.53)` | ✓ |
| 2nd GEAR | `1.67 (6.17)` | ✓ |
| 3rd GEAR | `1.18 (4.37)` | ✓ |
| 4th GEAR | `0.91 (3.38)` | ✓ |
| 5th, 6th, 7th GEAR | `N/A` (grey) | |
| FINAL | `3.70:1` | ✓ |
| REVERSE | `2.85 (10.53)` | ✓ |
| REV LIMIT | `9,600` | ✓ |
| GRILLE TAPE | `25%` | ✓ |
| BOOST MAPPING | `1` (grey, no range) | ✓ |
| ENGINE BRAKE MAP | `0` (grey) | ✓ |
| FRONT AIR DAM | `1` (grey, 1 notch) | ✓ |
| REAR SPOILER | `70 deg` | ✓ "70 degrés" |
| DISTRIBUTION (F:R) | `51.0:49.0` | ✓ |
| LATERAL (L:R) | `55.0:45.0` | ✓ |
| WEDGE | `0.00 turns` | ✓ |
| STEERING LOCK | `12.0 deg` | ✓ |
| BRAKE BIAS (F:R) | `73.0:27.0` | ✓ |
| BRAKE DUCT SIZE | `1` (grey) | ✓ |
| BRAKE PRESSURE | `100%` | ✓ |
| HANDBRAKE PRESSURE | `0%` (grey) | ✓ |
| PUMP / POWER / COAST | `0%` / `100%` / `0%` (grey) | ✓ |
| PRELOAD | `1` (grey) | ✓ |

**SUSPENSION** (SYMMETRICAL: no)

| Line | FL | FR | RL | RR |
|---|---|---|---|---|
| ANTI-ROLL BAR | front `3.97 cm` | | rear `Detached` | |
| TIRE PRESSURE | `172 kPa` | `276 kPa` | `172 kPa` | `276 kPa` |
| SPRING RATE | `127 N/mm` | `127 N/mm` | `57 N/mm` | `57 N/mm` |
| SLOW BUMP / SLOW REBOUND | `5` / `5` | `5` / `5` | `5` / `5` | `5` / `5` |
| FAST BUMP / FAST REBOUND | `5` / `5` (grey) | same | same | same |
| PACKERS | `0.0 cm` (grey) | same | same | same |
| RIDE HEIGHT | `12.7 cm` | `15.2 cm` (grey, stock car rule) | `20.3 cm` | `22.9 cm` |
| CAMBER | `6.0 deg` | `-2.0 deg` | `2.0 deg` | `-2.0 deg` |

All ✓ tempGarage (`RideHeightSetting=14//15.2 cm` on FR, commented because it is the factory notch after the rule).

**ADVANCED**

| Line | Text |
|---|---|
| FRONT THIRD SPRING: SPRING, SLOW BUMP, SLOW REBOUND, FAST BUMP, FAST REBOUND, PACKERS | `Detached`, `1`, `1`, `1`, `1`, `0.0 cm` (all grey) ✓ |
| FENDER FLARE left / right | `1.9 cm` / `1.9 cm` ✓ |
| CASTER left / right | `2.5 deg` / `3.5 deg` ✓ |
| BRAKE DISC front | `2.5 cm` / `2.5 cm` (grey) ✓ |
| TORQUE SPLIT (F:R) | ` 0.0:100.0` (grey) ✓ |
| TRACK BAR left / right | `24.1 cm` / `27.9 cm` ✓ |
| BRAKE DISC rear | `2.5 cm` / `2.5 cm` (grey) ✓ |
| REAR THIRD SPRING | like the front ✓ |
| FRONT TOE IN / REAR TOE IN | `-0.26 deg` / `0.00 deg` (grey) ✓ |

**In imperial** (`Measurement Units=1`), same notches: fuel `22.0gal (34laps)`, front bar `1.563 in`, Panhard `9.500 in` / `11.000 in`, fenders `0.75 in`, pressures `25.0 psi` / `40.0 psi`, springs `725 lbs/in` (front) and `325 lbs/in` (rear), heights `5.000 in`, `6.000 in`, `8.000 in`, `9.000 in`, discs `1.000 in`. Check with the ISI setups of 2006 (different notches): front spring notch 4 `500 lbs/in`, rear notch 28 `800 lbs/in`, pressure notch 28 `24.0 psi`, bar notch 21 `2.000 in`, front height notch 4 `6.000 in`: all found again by the formulas of §2. (These old files write "22.0 gal (34 laps)" with spaces: an older version of the game; the 1.255 joins the units.)

### 11.2 AE86 (`AE86_N2.hdv`, engine `AE86_N2_Engine304.ini`, `Rules=0`, `GarageDisplayFlags=3`, `Symmetric=1`)

**SETUPS**: STARTING FUEL `57L (Nlaps)` (notch 57 brought back to 56); NUMBER OF STOPS `3`; STOP 1 to 3 `31L (Nlaps)`; TIRE COMPOUND / REAR `Biasply` / `Biasply` (grey).

**GENERAL**

| Line | Text |
|---|---|
| 1st GEAR | `2.35 (12.03)` (grey: `AllowGearingChanges=0`) |
| 2nd GEAR | `1.61 (8.24)` (grey) |
| 3rd GEAR | `1.20 (6.13)` (grey; newlib would give 6.12) |
| 4th GEAR | `1.00 (5.13)` (grey; newlib 5.12) |
| 5th GEAR | `0.89 (4.54)` (grey) |
| 6th, 7th GEAR | `N/A` (grey) |
| FINAL | `5.13:1` (4 notches, active; newlib 5.12) |
| REVERSE | `3.47 (17.79)` (grey) |
| REV LIMIT | `N/A` (grey, `RevLimitAvailable=0`) |
| RADIATOR SIZE | `2` (4 notches) |
| BOOST MAPPING | `1` (grey, range commented in the engine) |
| ENGINE BRAKE MAP | `0` (grey) |
| FRONT DOWNFORCE / REAR DOWNFORCE | `1` / `1` (grey) |
| DISTRIBUTION (F:R) | `57.9:42.1` (grey) |
| LATERAL (L:R) | `50.0:50.0` (grey) |
| WEDGE | `0.00 turns` (grey) |
| STEERING LOCK | `33.0 deg` |
| BRAKE BIAS (F:R) | `55.0:45.0` |
| BRAKE DUCT SIZE | `1` (grey) |
| BRAKE PRESSURE | `80%` |
| HANDBRAKE PRESSURE | `100%` (notch 10 brought back to 9) |
| PUMP / POWER / COAST | `0%` (grey) / `65%` (grey) / `65%` (notch 2 brought back to 1; 2 notches) |
| PRELOAD | `3` (notch 3 brought back to 2) |

**SUSPENSION** (SYMMETRICAL: yes)

| Line | Front (L and R) | Rear (L and R) |
|---|---|---|
| ANTI-ROLL BAR | `40 N/mm` (notch 2 brought back to 1) | `5 N/mm` |
| TIRE PRESSURE | `165 kPa` | `155 kPa` |
| SPRING RATE | `45 N/mm` | `42 N/mm` |
| SLOW BUMP / SLOW REBOUND | `4` / `4` | `4` / `4` |
| FAST BUMP / FAST REBOUND | `4` / `4` (grey, copied from the slow one) | `4` / `4` (grey) |
| PACKERS | `0.0 cm` (grey) | `0.0 cm` (grey) |
| RIDE HEIGHT | `16.2 cm` | `16.7 cm` |
| CAMBER | `-1.5 deg` | `0.0 deg` (grey) |

With `Damper Units=1`: slow bump `4900 N/m/s` (front) and `4965` (rear), fast `1716` and `1738`, slow rebound `7840` and `7735`, fast `4135` and `4110`.

**ADVANCED**: front and rear 3rd element `Detached`, `1`, `1`, `1`, `1`, `0.0 cm` (grey); FENDER FLARE `0.0 cm` / `0.0 cm` (grey); CASTER `3.4 deg` / `3.4 deg`; BRAKE DISC front `2.2 cm` (grey), rear `1.0 cm` (grey); TORQUE SPLIT ` 0.0:100.0` (grey); TRACK BAR `17.3 cm` / `17.3 cm` (grey); FRONT TOE IN `0.11 deg`; REAR TOE IN `0.00 deg` (grey).

**What the port displays today for the AE86**, for comparison: dampers in `N/m/s` (`4900 N/m/s`…), bars `40 N/mm` / `5 N/mm` (conforming), toe `0.1 deg`, steering lock `33 deg`, rev limiter `N/A` (conforming), final drive `5.12:1`, fuel `57 L`, fenders, 3rd element and gears 6–7 as `N/A`, Panhard `17.3 cm`, fast ones with arrows.

### 11.3 Estimates

The three estimates of the BASIC page and the chart were not recorded in the game: to be measured on the screen (NSC and AE86, Brianza_JR, KPH) before validating the model of §5.5.

---

## 12. Uncertainties

1. **IDA unavailable during the end of the study** (`idat` refused to start, "error code 4"): points 2 to 9 could not be reread.
2. **Flow garage → physics**: `tempGarage.svm` written at the start on the track and reread by `sub_581220` is deduced (path `sub_5B9090`, date of the file, mode 1 of the reader); the exact caller was not traced.
3. **Setup loaded on arrival on a track**: assigned default (`.gal`), otherwise factory? (`Find Default Setup`, `AutoLoadEntry`). Format of the `.gal` not read. (Resolved: §6.7 reads it, 16 November 2026; note of 22 November 2026.)
4. **Laps per litre**: roles of L (length of the lap), M (fuel multiplier) and K (global factor) in 1 / (C × E × L × M × K); only the NSC result (34 laps for 83 L) is sure.
5. **Track flag of the stock car rules** (`byte_9D4B56`): "road course" is a hypothesis (it is also read by the flags, the safety car and the physical preparation).
6. **Recorded temperatures**: Kelvin → Celsius difference and Fahrenheit formula not reread; moment of the update (`sub_56ACB0`); order of the displayed zones.
7. **Onboard controls** (bias, boost): step, bounds and effect on the garage object not traced.
8. **SYMMETRICAL**: text of the button (Yes/No assumed).
9. **Sliders**: resolution of the widget and keyboard step (read on 22 November 2026: one unit of the widget's own track, §4 "The widget"); no reapplication of the rules after a slider (read, but unexpected: `ApplySlowToFastDampers` runs again only at the next change or loading).
10. **Estimates**: coefficients read (0.98; 0.82 / 1.18; 0.135 m/s; step of 0.04 s; idle + 10 %) without checking in the game. (The "global engine term" of the gear chart's speed is `UpshiftAlgorithm`, §5.7, 22 November 2026.)
11. **Page "GARAGE_CONFIRM_LOSS CHANGES"**: trigger not traced.
12. **`[PITMENU]` defaults** of the game (`sub_55DCE0`) not read.
