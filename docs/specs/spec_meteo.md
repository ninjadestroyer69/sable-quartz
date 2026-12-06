# Clean-room specification: the weather outside the physics: time of day, sky, light, fog, visible rain, sprays, wet track, sounds, AI, player, random mode (rFactor 1.255)

13 November 2026. Completes `spec_annexes_physique.md` §1 and §6 (weather object `unk_B24528`, option `Weather` 0 to 5, update at 1 Hz, wetness per wheel, lateral table, block `Weather` of the GDB): everything the weather changes **outside** the physics of the car. The laws already written there are not redone; we start from their addresses.

**Sources.**
- `rFactor.exe` 1.255, copy `p1_pneu/rf.i64`. Outputs `p1_pneu/w1.txt` to `w39.txt` and `v1.txt`.
  - The copy became unreadable after `w11` ("Database is empty", error 4): it is kept as `rf_illisible_20261113.i64` and replaced by a new copy.
  - All the decompilations from `w1` to `w10` were redone on the new copy (`v1.txt`): identical. `w11` was wrong (data shifted by 0x30) and was redone (`w12` and following).
  - The following queries exit without saving the database. The constants of the key functions are read again in the disassembly (`consts`).
- The player's files, read without modification:
  - `UserData/xfg/xfg.PLR`;
  - GDB and AIW of Brianza_JR, of Orchard Lake and of Lienz; the 37 SCN, the 10 TDF and the AIW of `GameData\Locations`;
  - `commonmaps.mas` and the MAS of the tracks (directories read in memory, texture headers only);
  - the TBC, SFX, GEN and cockpit files of `GameData\Vehicles`; the RFM.
- Port, read only: `game/track.c`, `race.c`, `hud.c`, `sound.c`, `settings.c`, `ai.c`, `physics.c`, `garage.c`.

**Notes cited, not copied.** `spec_annexes_physique.md` (§6 whole), `spec_shaders.md` (§5.2, §5.5–5.9, §6.4), `spec_circuits.md` (§1.6, §2.2, §2.3, §3.5, §3.6), `spec_perf.md` (§3.6), `spec_stands.md` (§3.3), `spec_ia_pneus.md`, `spec_aides.md` (§7.4), `spec_hud.md` (§7.7), `spec_garage_moniteur.md` (§3.5), `spec_modeles_voiture.md` (§3.6), `spec_replay.md`.

**Conventions.**
- As `spec_annexes_physique.md`. The `sub_XXXXXX` and offsets are landmarks, no code of the exe is reproduced.
- Notations:
  - h: rain (`flt_B24558`, +48); w_on and w_off: wetness on and off the racing line (+52, +56); w̄ = ½(w_on + w_off);
  - c: conditions (0 to 1); n: clouds (+44); n̄: smoothed clouds (+12, `flt_B24534`);
  - t: session time (s); σ: time scale of the weather (+4); H: time of day in seconds since midnight (+100, `flt_B2458C`).
- "Frame" = frame shown (one iteration of the main loop `sub_463F90`). "u": uniform draw in [0 ; 1[; "ν": centred draw (table `flt_B24054`), as in the annexes.
- Frame of reference: y upwards. s = sine of the sun's height (y component of the unit sun vector).

---

## 0. What to remember

1. **In 1.255, the rain darkens neither the light nor the sky.**
   - The "cloudy" colours (second triplet of the GDB's `…RGB` keys) are read then **overwritten** by the clear colours.
   - The two tables of sky pictures (clear and rainy) are **identical**.
   - `RainyDarkness`, `RainyFogColor` and `IntermediateFogColor` of the AIW are stored but **never read**. The lightning is set then reset to 0 without a reader.
   - What the weather changes on the screen is limited to:
     - the **distances and the density of the fog**;
     - the **cloud layers** (no installed track has any);
     - the **drops** around the camera, the **sprays** and the **wet track band** (only if the TDF declares them);
     - the **rain light** of the cars that have one;
     - the **headlights** of the AIs.
2. **Fog.** An index x = 0.45·w̄ + 0.475·h + 0.075·n̄ takes the fog planes from the SCN's (dry) to the "intermediate" then "deluge" planes of the AIW.
   - Brianza_JR: end distance 4,000 m (Sunny), **2,005 m** (Overcast), **483 m** (Raining), **261 m** (Monsoon).
3. **Same clock for the time of day and the weather**: H = (start + σ·t) mod 86,400.
   - σ = `RaceTimeScale` (5 in `xfg`) if `TimeScaledWeather` = 1, otherwise 1; the start = the PLR option `…StartingTime` (minutes) if it is set, otherwise the GDB.
   - The game recomputes sun, colours and fog **at each frame**. `Sky Update Frames` (150) only paces the recomputation of the static shadows.
   - The port has neither σ nor the PLR option. Its sky pictures at dusk differ (§2.6). (Corrected on 22 November 2026: stale; since 13 November 2026 the port has the single clock with σ and the PLR's `…StartingTime` (`race.c` `weather_session_restart`, `session_start_time`; manual "Weather outside the physics (13 November 2026, `spec_meteo.md` §2 to §8, §9, §12; `spec_ia_pneus.md` §3.4; `spec_stands.md` §3.3)").)
4. **Visible rain: no effect on Brianza_JR.** In all the installed TDF, `Reaction=rain`, `spray`, `wetskid` and `wetgroove` are commented out, except **Lienz** (`rain` and `wetgroove` active, all the layouts).
   - Drops: up to **4,096 × √h** streaks at `Special FX` 4, born 8 m above the camera in a disc of 20 m, which fall at 24–27 m/s and live 0.396 s.
5. **Sprays** (`Reaction=spray`, no installed track): one particle per car and per frame, at the centre of the car, if the car drives at more than 1 m/s on a wet surface.
   - Mean life 0.26 s; size that grows with the speed; tyre smoke and dust cut on the wet.
6. **Sound**: beyond w_on > 0.03, all the "dry" rolling and skid sounds (17, 34) become "wet" (18, 35) on all the surfaces.
   - Thunder: events drawn for 2 h, sounds `ambient\thunder_1…3.wav`, **absent** from the installation. No rain noise (the key `VS_INSIDE_RAIN_NOISE` of the mods is not read by 1.255).
7. **AI.**
   - **Rain tyres** (category "Wet Compound") chosen **at the preparation of the session only**, if w_on ≥ 0.25; no pit stop for the weather.
   - **Racing line** blended towards the "wet" line of the AIW: λ = dry + w̄·(wet − dry). Recomputation by packets of 20 waypoints per frame as soon as w̄ moves by more than 0.05.
   - All the installed AIW have a wet line at 0: in the rain, the AI moves closer to the middle of the track.
   - **Headlights** on if w̄ exceeds a threshold of each AI's own.
8. **Player.**
   - The pit menu hides the compounds `WetWeather=1` in practice and in qualifying as long as the track has not been wet in the session.
   - `ParcFerme=2` is lifted as soon as the track gets wet, in qualifying or after.
   - The monitor shows air and track ("(Wet)" if w̄ > 0.05) and the current and projected weather.
   - The only rain compound recognised by the AI in the installed files: `SafetyCar_FiaGT.tbc` of RallyWorld. The "Wet" of the FBMW07 is not a rain compound for the game.
9. **Mode 4**: the game **writes itself** `UserData\Log\weather.txt` (the journal's folder `LogDir`, one file for all the tracks; Corrected on 22 November 2026: this said `<GDB path>weather.txt`, §12 uncertainty 10) at the loading of the track. The 6-day chronology comes from `Average Day Temp` and `Average Rain` of the track and from a random walk. It then reads it back as a `Weather` block.
10. **Correction to the annexes**: the reference of the lateral wetness table (waypoint + 0x3C) is the **wet** line `wp_path[1]`, not the dry line (§13).

---

## 1. Rate and order of the calls

| Moment | Landmark | What is done | Section |
|---|---|---|---|
| Loading of the track | `sub_463B40` → `sub_5C65A0` | reset; mode 4: generates and writes `weather.txt`; dry fog read in the scene; defaults of the rain fogs; clouds (`sub_5C2F80`) | §3.5, §3.4, §8 |
| Reading of the AIW | `sub_41CFE0` (0x41DE06–0x41DFD2) | `IntermediateFogLevel`, `…Planes`, `RainyFogPlanes`, `…Color`, `FogDensity`, `RainyDarkness`, `GrooveWidthWet`, `wp_path` | §3.5, §4.4, §6.2 |
| Loading: particles | `sub_49C5E0` per reaction | size of the pools × factor `Special FX`, tables of the drops | §4.1 |
| Start of a session | `sub_463DD0` → `sub_5C6860`, then `sub_41E420` | initial weather (annexes §6.2), storm events (`sub_5C5880`), sun, colours, domes; complete AI racing line | §2, §3, §5.2, §6.2 |
| Preparation of an AI | `sub_42B940` → `sub_4225A0` | choice of the compound | §6.1 |
| **Each frame** (`sub_463F90`) | `sub_41B9D0` | AI racing line by packets of 20 waypoints if w̄ has moved | §6.2 |
| | `sub_5C3C80` | 1 Hz of weather (annexes §6.3); smoothed clouds; storm events; sun, colours, sky, fog, wet band, surface sounds | §2, §3, §4.4, §5 |
| | `sub_49FC90` | emission and update of all the particles (drops included) | §4.1 |
| | `sub_4625A0` → `sub_59B9E0`, `sub_5976B0`, `sub_58D890` (per vehicle) | sprays, smokes, AI headlights, rain light | §4.3, §6.4, §4.5 |
| Drawing of the sky | `sub_5C32E0` | position of the sky and of the clouds, scrolling, alpha of the clouds | §3.4 |

---

## 2. The clock: time of day and scale

### 2.1 Law

- H = (H₀ + σ·t) mod 86,400, computed at each frame in `sub_5C3C80` and stored in +100. It is **the same** clock as the weather at 1 Hz (annexes §6.3): the time of day advances σ times faster than the session.
- σ (+4, `sub_5C6860`): `flt_9D4B38` if `TimeScaledWeather` (`byte_7539C8`) is 1, otherwise 1.
  - Bounded to [0 ; 60], then truncated to the quarter: σ = ⌊4σ⌋/4.
  - `flt_9D4B38` = `RaceTimeScale` in the race (annexes §6.4 for the case −1).
- H₀ (`flt_9D4B68`) is set by `Steward::Restart` (`sub_489470`).
  - Session value of the GDB `<Session>Start` (h:m[:s]), default 9:00 (annexes §6.4).
  - Replaced by a PLR option in minutes when it is something other than −1 (`dword_753BD8` towards the session field +0xC8, 0x489D03 and 0x48A0EF).
  - The generator of mode 4 (§8) also takes `dword_753ADC` (minutes) for the test day and the race. Most likely `RaceStartingTime` (`xfg`: 840 = 14:00).
- The HUD's clock `CLOCK:` (`spec_hud` §7.7) shows H (readers of +100: `sub_51C600`, `sub_567FA0`), so with σ.

### 2.2 The sun (`sub_5C1410` at the start of the session, `sub_5C16A0` at each frame)

- Fraction of the year f = (day of the month + offset of the month)/365.25, bounded to [0 ; 1], drawn from `RaceDate` ("Month day", first 3 letters, without case).
  - Offsets: 0.5; 31.5; 59.75; 89.75; 119.75; 150.75; 180.75; 211.75; 242.75; 272.75; 303.75; 333.75.
  - Without the key, the default string is "March 21" (f = 0.2211). An unreadable date gives f = 0.22.
- Declination δ = 0.41015238·cos(2π(f − 0.47)).
- World axis U (unit, y upwards), with φ = `Latitude` and ψ = `NorthDirection` in radians: U = (−sin ψ·cos φ ; sin φ ; −cos ψ·cos φ).
  - E = horizontal vector (−cos ψ ; 0 ; sin ψ); N = third axis of the frame (E, U), with N_y = −cos φ.
- Direction of the sun at the time H, ω = 2π/86,400: P(H) ∝ sin δ·U + cos δ·(E·sin ωH + N·cos ωH), then normalised.
  - So s = sin δ·sin φ − cos δ·cos φ·cos ωH: the usual solar formula, solar noon at 12:00, without time zone or longitude.
- The game also computes the times of sunrise and sunset by a sweep of 15 min (+12, +13 of the sun object), without a use found for the weather.

### 2.3 Colours according to the time (`sub_5C3C80`, at each frame)

Thresholds a < b ≤ c < d as sines of the height.
- Read by `SkyBlendRange` or `SkyBlendSunAngles` (degrees, converted to sines); default (−0.35 ; −0.05 ; 0.05 ; 0.35).
- A badly ordered value keeps the old one and writes a message.
- "Morning": H < 43,200; "evening": H > 43,200.

Weight of each state, each multiplying its three colours (ambient, directional, fog):

| State | Condition | Weight |
|---|---|---|
| Sunrise | morning and a < s < d | (s − a)/(b − a) if s ≤ b; 1 if b < s ≤ c; 1 − (s − c)/(d − c) if s > c |
| Day | s > c | (s − c)/(d − c), and 1 beyond d |
| Sunset | evening and a < s < d | like the sunrise |
| Night | s < b | 1 − (s − a)/(b − a) if s ≥ a; 1 under a |

- Colour = sum of the colours of the states × weights.
- Defaults without a key (0–255):
  - sunrise: ambient (76.5 ; 51 ; 51), sun (229.5 ; 204 ; 178.5);
  - day: 76.5 and 255;
  - sunset: (76.5 ; 51 ; 51) and (178.5 ; 178.5 ; 127.5);
  - night: 25.5 and 51;
  - black fogs.
- **"Cloudy" colours**: each `…RGB` key accepts six numbers, the second triplet stored apart (+784 to +924).
  - The code blends the clear triplet and the cloudy triplet (`sub_5C1300`), but just after the reading **the second set is copied from the first**, always.
  - The clouds and the rain therefore change no colour.
- Outputs:
  - ambient → `sub_5E8B20`; fog → `sub_5E8FF0`;
  - sun → colour (`sub_5EE4D0`) and direction (`sub_5EE5C0`) of the directional light: (P_x ; −|s| ; P_z), the light always comes from above;
  - "brightness" +16 = ‖directional‖/255 (√3 = 1.73 in full white), read by the headlights (§6.4, §7.3).
- Shadows:
  - if |s| < `ShadowMinSunAngle` (sine, default 0.325), intensity of the shadows = |s|/min, and the direction of the shadows is raised to this height;
  - otherwise intensity 1;
  - the flag of recomputation of the static shadows is kept only one frame in `Sky Update Frames` (+544).
- Night (s ≤ 0) and day (s > 0), at the crossing only:
  - night mode of the engine (`sub_5D5890`);
  - VisGroups 512 off and 1024 on (the reverse in the day);
  - white emissive on the materials `NIGHT_…` (black in the day).
- Lamps `NIGHTLIGHT…` (+ `NIGHTLIGHT…GLOW`):
  - on when the brightness goes under `NightLightThreshold` (default 0.825);
  - off when it goes back above;
  - the switching on is staggered according to tables of fixed delays (outside the weather, not detailed).

### 2.4 Sky pictures (`sub_5D1960`, `sub_5D05E0`)

If the scene has an instance `SKY` and a material `SKY`, the game chooses a **cell k of the animated sequence** of the material and a fade f between its two stages (f = weight of the stage T1, blend c4 of `spec_shaders` §5.9):

| Moment | Cell k | f |
|---|---|---|
| Night (s ≤ a) | 6 | 0 |
| Morning, a < s < b | 6 | (s − a)/(b − a) |
| Morning, b ≤ s ≤ c | 0 | 0 |
| Morning, c < s < d | 0 | (s − c)/(d − c) |
| Day (s ≥ d) | 3 | 0 |
| Evening, c < s < d | 3 | 1 − (s − c)/(d − c) |
| Evening, b ≤ s ≤ c | 5 | 0 |
| Evening, a < s < b | 5 | 1 − (s − a)/(b − a) |

- The cells are taken from a table of 4 entries {0 ; 3 ; 5 ; 6}. There are two of them, chosen by the weather class (`sub_5C21E0` = 1 → second table), but they are **identical**.
- Brianza (sequences T0 [0,0,1,1,2,3,4], T1 [1,2,2,3,3,4,0]) gives:
  - cell 0: `SKY00` → `SKY01`;
  - cell 3: `SKY01` → `SKY03`;
  - cell 5: `SKY03` → `SKY04`;
  - cell 6: `SKY04` → `SKY00`.
  - `SKY02` is never shown.
- Without `SKY`, it is the domes `SUNRISE`, `DAY`, `SUNSET`, `NIGHT` (instances and materials of the same name) that are shown or hidden.
  - The alpha of their material is 255 × the weight of their state.
  - The dome `DAY` turns by 0.005·dt rad per frame.
  - No installed track has any.
- The instance `CLOUDY` of the sky, if it exists, is hidden at the start of the session and never comes back.
- Day factor J (`sub_5C22A0`):
  - 0 before 4:00, linear ramp from 4:00 to 6:00, 1 from 6:00 to 18:00, ramp from 18:00 to 20:00, 0 after;
  - the material colour of the instances `SKYBOXI`, `CLOUDS`, `CLOUDSNY…` and `CLOUDRNY…` is set to the grey 255·J (alpha kept), only when the value changes.

### 2.5 The port today

- `track.c`:
  - `tod_update`: H = GDB start + session clock, **without σ or the PLR option**, once per second;
  - `track_set_time`: same states, same defaults and same interpolation of the colours. Usual declination formula (difference of 0.1° at Brianza), without `NorthDirection`;
  - the direction of the light stays that of the SCN; no shadows tied to the sun, no factor J;
  - in the evening, it shows `SKY02` (b ≤ s ≤ c and c < s < d) where the game shows `SKY03`.
- `race.c`, `daylight_update`: second computation of the sun for the VisGroups. Default date 172 (21 June) instead of the 21 March of `track.c` and of the game.
- `race.c`: `h->tod` of the HUD = start × 3,600 + clock, without σ.

### 2.6 Changes

1. A single clock H in the future weather module: H₀ (PLR option if set, otherwise GDB) and σ (`TimeScaledWeather`, `RaceTimeScale`, quarter, [0 ; 60]). `track.c`, the HUD and the VisGroups read it.
2. Sun of §2.2 (date, declination, `NorthDirection`); remove the second computation of `race.c`.
3. Sky pictures by the table of §2.4 (cell k of the sequence and fade f), rather than picture numbers.
4. Direction of the light, shadows (`ShadowMinSunAngle`), factor J: with the work on the time of day, outside the weather.
5. Recomputation at each frame (it costs a few hundred operations), or at least at each second of **weather time**.

---

## 3. Sky, light and fog according to the conditions

### 3.1 What does not change with the weather in 1.255

| Planned by the files or the code | Real fact in 1.255 | Landmark |
|---|---|---|
| Second "cloudy" triplet of the `…RGB` | read then replaced by the first | end of the reading, `sub_5C6860` |
| Two tables of sky pictures (clear, rainy) | identical {0 ; 3 ; 5 ; 6} | +608 and +624 |
| `RainyDarkness=(overcast, deluge)` of the AIW | stored (+276 = bound[0 ; 1](1 − a), +280 = max(+276 ; 1 − b)), never read | `sub_5C2C70` |
| `IntermediateFogColor`, `RainyFogColor` | stored (×1/255, +216, +228), never read; the colour of the fog stays that of the time | 0x41DEBB, 0x41DF14 |
| Lightning (visual storm event) | +28 set to intensity/255 by the event, reset to 0 at the next frame, no reader | `sub_491C60` class 1 type 6 |

Search: absolute accesses and by offset in the weather module (0x5C1000–0x5C8000). Strong certainty.

### 3.2 Smoothed clouds n̄ (+12)

- At each frame, if the countdown of the 1 Hz update (+8) is positive: n̄ ← r·n + (1 − r)·n̄, with r = |dt_frame|/(|dt_frame| + countdown). Otherwise n̄ = n.
- n̄ therefore joins n linearly from one update to the next. It serves the fog (§3.4), the clouds (§3.3) and the plug-ins (`mDarkCloud`).

### 3.3 Cloud layers (`sub_5C2F80`, `sub_5C32E0`, `sub_5C19F0`)

- Instances looked for under `SKYBOXI`: `CLOUDS`, `CLOUDSNY`, `CLOUDRNY`. Then all the instances of the scene whose name starts with `CLOUDSNY` (fair-weather clouds) or `CLOUDRNY` (rain clouds).
- Materials `CLOUDSNY` and `CLOUDRNY`: texture scrolling of (u ; v) × dt per frame, each speed drawn (½u + ½)·`Cloud Scroll` (PLR, default 0: still).
- Textures `WCCLOUDS` and `WCCLOUDR`: one texture `CLOUDS…` and one `CLOUDR…` drawn at random in a library, at the change of track (synchronised on the network, class 1 type 5).
- Altitude: the clouds follow the camera in y. `SKYBOXI` follows the camera in x and z, up to the factor `Skybox Positioning`.
- When n̄ changes:
  - `CLOUDSNY…`: alpha = 254·min(1 ; 2(1 − n̄)), hidden at 0. They disappear between n̄ = 0.5 and 1;
  - `CLOUDRNY…`: alpha = n̄, or with `Cloud Blend` = 1 a front that crosses the sky. The alpha per vertex is (2n̄ − 1) + (x − x_min)/(x_max − x_min), bounded to [0 ; 1], where x is the position of the vertex in the box of the instance.
- **None of the 37 installed SCN has these instances; no GMT references a texture `CLOUD…`** (only `Essington_Long_maps.mas` contains an unused `CLOUDR001.DDS`). On the installed content, nothing to draw.

### 3.4 Fog according to the rain (`sub_5C3C80`, end)

Three states of fog planes (start, end, density):

| State | Source | Default (`sub_5C65A0`) | Brianza_JR |
|---|---|---|---|
| Dry | `FogIn`, `FogOut`, `FogDensity` of the SCN, read at the loading | — | 100 ; 4,000 ; 0.2 |
| Intermediate | AIW `IntermediateFogPlanes`, density `FogDensity[0]` | 175 ; 675 ; dry density + (0.01 − dry density)·level | 175 ; 675 ; 0.17625 |
| Deluge | AIW `RainyFogPlanes`, density `FogDensity[1]` | 0 ; 150 ; 0.01 | 0 ; 150 ; 0.01 |
| Level L | AIW `IntermediateFogLevel`, bounded to [0.01 ; 0.99] | 0.125 | 0.125 |

- Index: x = bound[0 ; 1](0.45·w̄ + 0.475·h + 0.075·n̄).
- If x < L: linear blend dry → intermediate with τ = x/L. Otherwise intermediate → deluge with τ = (x − L)/(1 − L).
- Output at each frame: start (`sub_5E9020`), end (`sub_5E9050`), density (`sub_5E9080`). The mode (linear, EXP, EXP2) and the colour stay those of the scene and of the time.
- All the installed AIW have the same planes and level.
  - Their intermediate density is the computed default value: 0.17625 with a scene at 0.2, and 0.00125 with a scene at 0.
  - The order between `sub_5C65A0` and the AIW reader is therefore without effect on the installed content.

### 3.5 The port today

- Fixed fog of the SCN (`track.c`: `g_fog_in`, `g_fog_out`, `g_fog_density`, colour according to the time). No blending.
- No clouds, no `CLOUDY`, no domes.

### 3.6 Changes

1. Keep the SCN's dry fog as state 0. Read the four fog keys of the AIW (`IntermediateFogLevel`, `IntermediateFogPlanes`, `RainyFogPlanes`, `FogDensity`). The others are to be read for the check, without effect.
2. Each frame (or at least at each 1 Hz update and during the smoothing of n̄): x, τ, planes → `glFog` (or constants of the fog program).
3. Cloud layers (§3.3): to be ported only when a track has some (mods). The drawing reuses the sky's batch.
4. Darken nothing because of the rain: it is the exact behaviour.

### 3.7 Check values (Brianza_JR, time of day apart)

| `Weather` | c | n | h | w̄ | x | Start | End | Density |
|---|---|---|---|---|---|---|---|---|
| 0 Sunny | 0.30 | 0 | 0 | 0 | 0 | 100 | 4,000 | 0.200 |
| 1 Overcast | 0.65 | 1 | 0 | 0 | 0.075 | 145 | 2,005 | 0.186 |
| 2 Raining | 0.82 | 1 | 0.40 | 0.40 | 0.445 | 111.0 | 483.0 | 0.1155 |
| 3 Monsoon | 0.94 | 1 | 0.80 | 0.80 | 0.815 | 37.0 | 260.9 | 0.0451 |

- At the start of the session, n̄ starts from n (no smoothing).

---

## 4. Visible rain

### 4.1 Drops around the camera (`Reaction=rain`, type 14)

**Declaration.** A line `Reaction=rain` of the block `[LOOSE]` of the TDF (reader `sub_49BD00`, defaults `sub_4982F0`). Useful keys:
- `Tex` (without extension: `.BMP` added);
- `Max` (integer or `NumWaypoints`);
- `Scale` (default 1 ; 1 ; 1);
- `Particle` (`Plane`, `Box`, `Cross`, `GMTFile`, `Stamps`, `Billboards`, `Deformable`, `SingleSided`);
- `Shader`; `Pixel`; `Color`; `Chroma`; `SrcBlend` / `DestBlend`.

**Pool (`sub_49C5E0`, at the loading).**
- `Max` × factor `Special FX` (PLR, default 1): 0 → 0 (no particle), 1 → 0.216, 2 → 0.36, 3 → 0.6, 4 → 1. It is the factor F, stored in the reaction.
- A circular pool of `Max` particles: the oldest is overwritten.
- Each place receives a subtype drawn among 16 and a base alpha A = 214 + 40ν.
- Tables drawn once:
  - 128 horizontal offsets (Δx ; Δz) uniform in a disc of radius 20 m (draw, rejection outside the disc);
  - for each of the 16 subtypes, a random unit axis a and a falling speed v_f = −24 − 3u m/s.

**Emission (`sub_49FC90` → `sub_499040`, at each frame if h > 0 and `Max` > 0).**
- Reference point: current camera brought forward by 0.25 s of its speed, then shifted by (2ν ; 0 ; 2ν) in x and z.
- Number of emissions = round(dt_frame · `Max` · F · √h · 2.5263).
  - 2.5263 = 1/0.39583: in a steady state, about `Max`·F·√h living drops, at most `Max`.
- Each drop:
  - is born at t and dies at t + 0.39583 s;
  - position = reference + (Δx ; +8 m ; Δz), the offset taken in the table at an index that advances 1 by 1;
  - speed (0 ; v_f of its subtype ; 0);
  - white colour, alpha round(A·0.8·√h).

**Update (`sub_49D360`) and shape (`sub_498F30`, `sub_498E00`).**
- y ← y + v_f·dt. A drop falls about 10 m over its life (from +8 to −2 m around the reference point).
- For each subtype, once per frame:
  - trail T = (speed of the drop − speed of the camera)/32 (the path travelled in 1/32 s, seen from the camera);
  - width W = (T × a) normalised to ½·`Scale`[y]. If T × a is zero, W = (0 ; ½·`Scale`[y] ; 0).
- Quad: vertices P + W, P − W (feet) and P + W − T, P − W − T (head). The width follows a random axis per subtype, **not** the camera.
- `Raindrop Flow` (PLR, default 0): 1 deflects the drops around one's own car, 2 around the others (sphere `Vehicle Flow Radius` and `Offset`). Off by default.
- Network: only the clients replay; otherwise everything is local. With `Rearview Particles` = 1 (`xfg`), the particles are also drawn in the mirror.

**Installed files.** Lienz.tdf (all the layouts of Lienz): `Reaction=rain Tex=raindrop.tga Max=4096 Scale=(0.5,0.5,0.3) Particle=Plane+Deformable`, blending `SrcAlpha` / `InvSrcAlpha`. `RAINDROP.TGA` is in `commonmaps.mas`, 128 × 32 px, 32 bits. Everywhere else the line is commented out.

### 4.2 Drops on the screen, windscreen, wipers

- No effect of drops on the screen or on the windscreen in 1.255 (no string, no reader).
- The cockpit file accepts `WiperRates` and `WiperAngles` (`sub_5641F0`, 3 pairs each), and the car looks for the instances `WIPERLEFT`, `WIPERFIGHT` (sic), `WIPERREAR` (`spec_modeles_voiture` §3.6).
  - **No installed file declares them.** Their animation (rain or command) was not followed.
    (Followed on 3 December 2026, below.)
- **What drives them (read on 3 December 2026), H.** Only five strings of the exe name a wiper: `WiperAngles`
  (0x6B6C20) and `WiperRates` (0x6B6C2C), read by `sub_5641F0`; `WIPERLEFT` (0x6C1578), `WIPERFIGHT` (0x6C1584) and
  `WIPERREAR` (0x6C1590), looked for by `sub_590CB0`. So:
  - **no control**: no action of the controller file, no key, no menu, no plug-in field switches them on or off;
  - **no weather input**: neither h, nor w_on / w_off, nor the rain light's test reaches them; no wiper sound is
    started by the exe (the `Rain_Wipers` sounds some mods carry are never named by it);
  - **the animation** (`sub_58D890`, each frame, each car, also beyond its 400 m gate): the loop runs **twice**
    (its count of 2 set at 0x58E0FB), `WIPERLEFT` then `WIPERFIGHT`; `WIPERREAR` is found and read but keeps the orientation
    it was loaded with. For each: speed ω = the **second** value of its `WiperRates` pair (the first would need a
    state flag the exe only ever writes 0); θ bounces between the two `WiperAngles` (θ ≥ B: θ = B, going back; θ ≤ A:
    θ = A, going forward); θ ∓ ω·Δt with Δt the frame step; the instance's local orientation becomes (pitch 0,
    heading θ, roll 0) about its own origin (`sub_5D2E50`, which replaces the orientation, as for the steering wheel).
  - They therefore sweep without end, rain or not, from the moment the car is created, at every car.
  - Detail: `spec_retros_cockpit` §5, `spec_objets_etat` §9 (only two move).
- **Content (search of 3 December 2026, read only)**: neither the installed `GameData` (and `Rallyworld\GameData`) nor
  the user's mod archives (`Mods\RallyWorld.zip`, `Mods\rFactor SSTR.zip`) name these instances or keys. Many mod cars
  carry wiper meshes under their own names (`WIPERLF`, `WIPERRF`, `WIPERCR`, `WIPERLFINT`/`EXT`, `FWPR`, `RWPR`,
  `HLWIPERS`, `Wipers`, `DEBRIS10 // CpitWiper1`, plain `MeshFile=…wiper….gmt`): for the game they are ordinary
  instances, drawn still.
- Port: `spin_wipers_step` moves the same two, the same way (`spec_objets_etat` §9). The water on the glass and its
  wipers are a port feature, not the game's (port choices `~Rain Windscreen`, `~Rain Wipers`; manual, "Rain on the cars
  (the port's own, after a clean-room spec)"): a car that has these two instances hands their sweep to that water as
  they turn; a car without them (every installed one) takes a wiper made by the port from its windscreen, switched with
  the rain. With `~Rain Wipers` 0, the game's: the two turn and wipe nothing.

### 4.3 Sprays (`Reaction=spray`, type 6)

**Emission** (`sub_59B9E0` → `sub_49DB30` → `sub_498480`, each frame, each vehicle):
1. Wetness seen by the car: W = w_on if w_on = w_off. Otherwise, lateral table (annexes §6.5, `sub_5C1FC0`) at the distance between the centre of the car and the reference line of the nearest waypoint.
2. If W > 0 and at least one wheel touches the ground:
   - the surface under the centre of the car is looked for (sphere of 1.2 m, `sub_554130`);
   - if its TDF block has a reaction `spray`, **one** particle is emitted, only once per call.
   - The wheels never emit a spray.
3. Conditions of the particle: speed ‖v‖ ≥ 1 m/s and `Max` > 0.
   - Initial alpha α₀ = (190 + 64u)·W, multiplied by ‖v‖/`RampSpeed` (default 16, at least 1) if ‖v‖ < `RampSpeed`.
   - Time factor g, taken in a table of 32 values walked in a loop (0.6 ; 6.1 ; 5.0 ; 6.1 ; 3.9 ; … ; 1.7 …): life = (attack + sustain + decay)/g, envelope read at the time g·age.
   - Start: centre of the car + (0.25ν ; 0 ; 0.25ν) + `OffsetVel` metres in the direction of the speed, placed on the ground (radius 0.25 m). Without ground: 0.25 m lower.
   - Own speed = 0.1 × speed of the car; speed ‖v‖ kept for the growth.

**Evolution (`sub_49CCC0`).**
- Position = start + own speed × age, raised by ½ size in y.
- Size = `Scale` + (`Growth` + `GrowthVel`·‖v‖)·(age/`Duration`)^`Power`. `Duration` = sum of the ASD envelope, default `Power` 0.25.
- Alpha (ASD envelope, each duration × (1 + 0.2ν) and `Distrib` at the creation): linear rise, sustain, then linear decay, × α₀.
- `ASDEnvelope` of the sprays × 0.3 when the display is in fewer than 24 bits per pixel (`sub_498420`). Does not concern the Vita.
- `Rainspray Flow` (default 0): deflection around the cars, like the drops.

**Related effects.** On a car whose W > 0, the tyre smoke and the dust of each wheel are **forced to 0** (`sub_59B9E0`).

**Installed files.** Template line commented out in the 10 TDF: `Tex=rainspray.tga Max=1024 Scale=(0.3,0.05,0.6) Growth=(0.3,0.3,0.6) GrowthVel=(0.08,0.09,0.30) Power=0.41 RampSpeed=80.0 OffsetVel=0.10 ASDEnvelope=(0.05,0.07,0.90)`. `RAINSPRAY.TGA`: 128 × 128, 32 bits. **No spray on the installed content.**

### 4.4 Look of the wet track

- **No material nor rendering state of the track changes** with the wetness: no reader of w_on, w_off or h in the drawing outside the points below.
- **Wet band** (`Reaction=wetgroove`, type 11):
  - built with the dry rubber band (type 10) by `sub_41FBB0` / `sub_41F720`: one quad per waypoint, centred on the **wet line** (wp_pos + `wp_path[1]`·wp_perp), of width `GrooveWidthWet` (AIW default, Brianza_JR 4.0 m);
  - trimmed 0.25 m by 0.25 m as long as an edge rests on no surface;
  - common alpha = 254·bound[0 ; 1](4·(w_off − w_on)). Recomputed when this value moves by more than 0.003; the quads are created at the first non-zero alpha and removed at 0 (`sub_499D50`);
  - it is the racing line that dries faster than the rest;
  - Lienz.tdf: `Tex=wetline.tga Max=NumWaypoints`, `WETLINE.TGA` 128 × 128, 32 bits. Elsewhere commented out.
- **Wet marks** (`Reaction=wetskid`, type 9): marks whose two edges fade in `Duration` (default 10 s). The template line gives 0.40 s (`sub_499E00`). Emission not followed (§12). Commented out everywhere; `SKIDWET.TGA` 32 × 32.

### 4.5 Rain light (`RAINLIGHT`, `sub_58D890`, each frame and each vehicle)

- Per vehicle:
  - threshold θ = 0.01 + 0.14u, drawn at each repair (`sub_590210`);
  - period P = 0.67·(1 + ν/32) s, drawn at the loading of the car.
- On if (w̄ > θ or "forced" flag) and (t mod P) < 0.335 s: flashing at about 1.5 Hz, on half of the time. The "forced" flag (+0xCFD) is never set to 1 in the binary. (Corrected on 22 November 2026: wrong, `spec_phares.md` §5.4: the forced light, +0x17AD with its graphics byte +0xCFD, is written at each update of the vehicle: for the player, limiter available **and** engaged; for an AI, `spec_phares.md` §3.4.)
- On a change, picture 1 (on) or 0 of the instance `RAINLIGHT` is set (`sub_5D1960`).
- Files: 64 GEN (FBMW07 and RallyWorld cars) have `Instance=RAINLIGHT`.

### 4.6 The port today

- No particle system (neither drops, nor sprays, nor smokes, nor marks).
- No rubber band nor wet band, no `RAINLIGHT`.
- `Special FX` is in the menu (`settings.c`) without effect.

### 4.7 Changes

1. **A generic particle module** (`particles.c`), which will also serve the smokes and the marks:
   - reading of the `Reaction=` of `[LOOSE]` and of the blocks (already listed by `ter_commit`);
   - circular pool per reaction: `Max` × factor `Special FX`, and `NumWaypoints`;
   - quads in **a single vertex buffer** per reaction, drawn in one call, texture of the TDF.
2. **Drops**: tables of §4.1 drawn at the loading, emission by √h at each frame, update and quads of §4.1, drawing after the opaque objects, without depth writing, with the blending of the TDF. In the mirror if `Rearview Particles`.
3. **Wet band**: quads per waypoint on the wet line, alpha 4·(w_off − w_on), drawn with the decals of the track.
4. **Sprays**: emission per car of §4.3, after the update of the cars. Cut smoke and dust when W > 0 (when the smokes exist).
5. **Rain light**: θ and P per car, test at each frame, picture of the animated texture.
6. Wipers: as the game (§4.2): `spin.c` `spin_wipers_step`, the two front ones, endlessly, whatever the weather.

### 4.8 Check values

| Case | Value |
|---|---|
| Brianza_JR, `Weather` 2 or 3 | **no drop, no spray, no band** (TDF without a reaction); fog of §3.7 only |
| Lienz, `Special FX` 4, h = 0.40 / 0.80 / 1 | **2,590 / 3,664 / 4,096** living drops; mean alpha **108 / 153 / 171** out of 255 |
| Lienz, `Special FX` 1 | `Max` = 885; 191·√h living: 121 (h = 0.4), 171 (0.8) |
| Drop | fall 24–27 m/s, life 0.396 s, quad 0.5 m wide, trail ≈ 0.8 m (still camera) |
| Wet band after the rain (12 cars, track 30 °C, annexes §6.10) | w_off − w_on grows by 0.5 per hour of weather → full alpha after **30 min of weather**, that is 6 min of session at σ = 5 |
| Spray (template line), 50 m/s, end of life (age = `Duration`) | 4.6 × 4.9 × 16.2 m; mean life 0.26 s; 20 cars at 30 / 60 frames/s: ≈ 157 / 314 living sprays (≤ `Max` 1,024) |
| Rain light FBMW07 | flashes as soon as w̄ > 0.01–0.15; at `Weather` 2 (w̄ = 0.4) for all the cars |

---

## 5. Sound

### 5.1 Wet surfaces (`sub_5C3C80`)

- When w_on moves by more than 0.01:
  - if w_on > 0.03, all the loaded TDF blocks (`dword_AAE258`, step of 116 bytes) whose rolling is 17 (`ROADNOISE_DRY`) go to 18 (`ROADNOISE_WET`), and the skid 34 (`SKID_DRY`) goes to 35 (`SKID_WET`);
  - if w_on ≤ 0.03, back from 18 to 17 and from 35 to 34.
- This touches the road and, for the skid, the kerb (its skid is 34). For all the cars, player and AI (`spec_circuits` §3.5).
- The SFX: NSC (`NSC06_*.sfx`), rF3, FormulaIS give the same files in the dry and in the wet (no audible difference). The AE86 has distinct files (`AE86_N2\tire\roadroll_dry_*` in the dry, `TMTires\roadroll_*` in the wet).

### 5.2 Storm: lightning and thunder (`sub_5C5880` at the start of the session, `sub_5C3C80`, `sub_491C60`)

**Preparation** (only if there is a list of stages, that is always after the initialisation). The state of the weather is saved then restored.
1. Threshold θ = 0.375 + 0.125ν.
2. 720 updates of 10 s (2 h of session, weather time 10·σ per step); r_k = h_k − θ is kept. If no r_k > 0: no storm.
3. A cursor T walks [0 ; 7,200 s[ by steps of 2 + 2u s. At each T:
   - among the steps k where r_k > 0: d_k = |T − 10k|; ρ = max(min(r_k/d_k ; 0.005)), with 0.005 if d_k = 0; D = min(d_k);
   - if ρ > 0 and D < 300 s: X = D/300; with the probability 0.12 − 0.06X a storm takes place;
   - intensity I = min(1 ; 0.8 + 50ρ − 0.3X − 0.35u), kept if I > 0.
4. For each storm:
   - **lightning** at T if u < `Lightning Probability` − X/2 (PLR, default 1.0 in `xfg`);
   - **thunder** at T + u(X + 1) + 6X if u < `Thunder Probability` − X/2 (1.5 in `xfg`).
5. The events are sorted by time (+104); `sub_5C3C80` emits them when the session time passes them, as replay events:
   - lightning = class 1 type 6, byte I·255 → +28, without a visible effect (§3.1);
   - thunder = class 2 type 1: `ambient\thunder_1`, `_2` or `_3.wav` at random, volume I, through the player of interface sounds (`sub_54AA40`, sounds folder, table 0x7424A0, indices 5 to 7).
6. **These three files are absent from `GameData\Sounds\Ambient`**: nothing is heard on the player's installation.

### 5.3 No rain noise

- No rain sound in 1.255.
- The RallyWorld SFX carry `VS_INSIDE_RAIN_NOISE=…rain.wav` (key of more recent versions): the SFX reader of 1.255 does not know this key (no string). Ignored.

### 5.4 The port today

- `sound_surface` and `sound_surface_of` (`race.c`, `sound.c`) give the sound of the TDF without taking w_on into account. No thunder.

### 5.5 Changes

1. After each 1 Hz update: if |w_on − w_on,previous| > 0.01, apply the switch 17 ↔ 18, 34 ↔ 35 of §5.1 to all the terrains (or a global "wet" flag read by `sound_surface_of`).
2. Storms: list of events of §5.2 at the start of the session. Thunder played only if the file exists (mods). Lightning: nothing.

### 5.6 Check values

- `Weather` 1: w_on = 0 → dry sounds. `Weather` 2 and 3: wet sounds from the start.
- `Weather` 3 (h = 0.8, θ ≈ 0.375): r_k > 0 all the time → D ≤ 5 s, ρ = 0.005, X ≈ 0. A storm every 25 s on average (probability 0.12 per step of 3 s), I between 0.7 and 1, thunder 0 to 1 s after the lightning.
- `Weather` 2 (h = 0.4): storms only if θ < 0.4 (θ depends on a draw).

---

## 6. AI in the rain

### 6.1 Tyres (`sub_4225A0`, called only by `sub_42B940`, the preparation of the session strategy)

- Wanted category: 6 ("Wet Compound") if **w_on ≥ 0.25**, otherwise the car's own category (+0x59AC, "dry" by default, `spec_stands` §3.3).
- The game takes the **last** compound of the brand whose name gives this category (`sub_55DC40`). Otherwise compound 0.
  - Recognised names: `Dry` 2, `Intermediate Compound` 5, `Wet Compound` 6, `Monsoon Compound` 7, other 1.
- **No other decision**: the pit strategy (`sub_4314E0`) does not read the weather. An AI never comes in to put on or take off rain tyres. In the pit, it fits again the compound already fitted (`spec_stands` uncertainty 6, confirmed). (The port's choice `~AI Weather Tyre Stops` does: §16.3.)
- Installed files: only `RALLYWORLD4.0\Samur\SafetyCar_FiaGT.tbc` has compounds of category 5, 6 and 7. For all the other series, in the rain, the AI keeps compound 0:
  - NSC: `Dry`, `WetLatLong` (1.0 ; 1.0);
  - AE86: `Biasply`, no `WetLatLong`;
  - FormulaIS: `Super Soft`, `WetLatLong` (0.92 ; 0.932);
  - rF3: `Dry`, `WetLatLong` (1.16 ; 1.162);
  - FBMW07: `Hard`, because its `Wet` has the category 1.

### 6.2 Wet racing line (`sub_41E420`, `sub_41F0F0`, `sub_41B9D0`, `sub_431F50`, `sub_4327A0`, `sub_432BC0`)

- Reading: `wp_path=(dry, wet)` → waypoint + 0x2C (dry) and + 0x3C (wet), in metres along wp_perp from wp_pos.
- Weight k = 1 − w̄ (in [0 ; 1]). Latitude of the racing line of each waypoint: λ = k·dry + (1 − k)·wet = dry + w̄·(wet − dry). Point of the racing line = wp_pos + λ·wp_perp.
- At each recomputed λ (`sub_4327A0`):
  - direction of the racing line, distance to the next one, heading;
  - angles towards the next waypoints (minimum 0.02411 rad), used by the AI's speeds;
  - **lateral margins** = road widths and extreme widths of `wp_width` − 1.5 m, counted from λ.
- Rate:
  - start of the session: the whole layout with the current k;
  - then, at each frame (`sub_41B9D0`), if |k − k_stored| > 0.05 or if a recomputation is in progress: three passes (latitudes, geometry, third pass `sub_432BC0` not detailed), **20 waypoints per frame** each;
  - k therefore changes by notches of 0.05 in w̄.
- **All the installed AIW have `wp_path[1]` = 0.0000**: in the rain, the racing line slides towards wp_pos, by the factor (1 − w̄) of the dry latitude.

### 6.3 Speeds

- The AI's grip follows w_on (annexes §6.6 and `spec_ia_pneus`: `AIDryGrip` / `AIWetGrip`, `DryLatLong` / `WetLatLong`).
- The geometry of the racing line of §6.2 changes the radii and therefore the cornering speeds.
- No other weather term was found in the AI's speed: readers of w_on and w_off listed exhaustively (§12, point 5).

### 6.4 Headlights of the AI (`sub_5976B0`, each frame, each AI)

- Own threshold r (vehicle + 0x1754, origin not found); L = 0.94 − 0.9r.
- Rule:
  - **on** if (brightness < L and `HeadlightsRequired` of the track) or if w̄ > r;
  - **off** if brightness > L + 0.03 and w̄ = 0 (rain alone: they stay on as long as w̄ > 0);
  - then forced off if the **engine rpm** of the 40 Hz object (+0x3178, engine stopped) is 0 and (+0x1796 = 0 or the car is less than 2 m from its pit or grid place, `sub_595840`). Correction of 16 November 2026: +0x3178 is the rpm (copied from the complete model at each step by `sub_593310`, given to the engine sound by `sub_449DA0`, `spec_controle_ia.md` §10.1, `spec_phares.md`), not a headlight field.
- Brightness (§2.3): Brianza in full day 1.73; dusk ≈ 1.60; night 0.20.

### 6.5 The port today

- `ai.c`: no choice of compound according to the weather.
- `track.c` reads `wp_path[1]` (`g_wp_wet`, field `wet` of the racing line point) without using it.
- `physics.c`: `ai_gf` with a `wet` = 0. No automatic AI headlights.

### 6.6 Changes

1. At the session preparation of each AI: compound by the rule of §6.1 (w_on ≥ 0.25), all the tyres new. Nothing in the pit.
2. Racing line: λ = dry + w̄·(wet − dry) everywhere the port takes `wp_path[0]` (racing line, margins, locked lines relative to the line).
   - At the start of the session: the whole layout. Then by packets of 20 waypoints per frame when |Δk| > 0.05 (same cost as the game).
3. `wet` = w_on in `ai_gf` (annexes §6.9 point 5).
4. AI headlights (§6.4) connected to `g_headlights` of the AIs, when the port draws their lights.

### 6.7 Check values

- Brianza_JR, `Weather` 2: w̄ = 0.4 → k = 0.6. Waypoint 0: dry −3.9945 → λ = −2.397 m. The AI races 1.6 m closer to the centre.
- `Weather` 3: k = 0.2 → λ = −0.799 m.
- NSCRS in the rain: compound `Dry` (index 0), w_on = 0.4 ≥ 0.25 but no category 6 in the TBC.

---

## 7. Player: tyres, rules, display

### 7.1 Tyres

- **Pit menu** (enumerator `sub_55E030`, called by the MFD module 0x55E740–0x560670):
  - a compound `WetWeather=1` is listed only if the session is the test day, the warm-up or the race, or if the "wet track" flag (+20, `byte_B2453C`) is set;
  - this flag is set as soon as w_off > 0 at the start of or during the session, and does not drop before the next session;
  - the dry compounds are listed according to the compound restrictions of the vehicle (`spec_garage_moniteur` §3.5).
- **Garage**: all the compounds of the TBC, without a filter (`spec_garage_moniteur` §2).
- `WetLatLong` acts only through the physics (annexes §6.5).
- Installed series: none has a compound `WetWeather=1` except `SafetyCar_FiaGT.tbc`. The `Wet` of the FBMW07 has `//WetWeather=1` commented out: it is always listed, like a dry compound.

### 7.2 Parc fermé

- `sub_5C1F80`, called at each update where w_off > 0 if the session is the qualifying or later (+21 set).
- The first time, if `ParcFerme` = 2 ("same unless rain") and outside the network case: all the setting restrictions are lifted (`dword_B237B8` = everything allowed).

### 7.3 Display

- **Monitor** (widgets of the interface, table of names 0x73D088–0x73D09C):
  - `WeatherAmbientTemp` (`sub_4E03B0`): air, "%d C." rounded to nearest; in imperial (`dword_755CCC`), (T + 40)·1.8 − 40 "F.";
  - `WeatherTrackTemp` (`sub_4E0450`): track, same format, followed by "(Wet)" (translated text) if w̄ > 0.05;
  - `WeatherCurrent` / `WeatherProjected` (`sub_4C9080`): one of the 4 entries of the widget's list, by conditions class (`sub_5C2150`): c < 0.6165 → 0, < 0.70 → 1, < 0.88 → 2, otherwise 3;
    - current: c interpolated between the current stage and the next one at the session time;
    - projected: (min + max)/2 of the c of the stages of the 90 min (race) or 50 min (other sessions) to come, + ε, bounded to [0 ; 1], ε = 0.05ν drawn once per session (+284);
  - headers `WeatherAmbientHeader`, `WeatherTrackHeader`.
- **Options**: the "weather" list of the quick race offers `Sunny`, `Overcast`, `Raining`, `Monsoon` (`sub_4E6DF0`). The network settings page also shows `Changing weather` (4) and `Selected Season` (5). The modes 4 and 5 are obtained in single player only through the PLR.
- **HUD**: `CLOCK:` = H (§2.1). The "wet track" flag is shown nowhere; it serves only the pit menu.
- **Headlights of the player**: if brightness < 0.5, track `HeadlightsRequired` and headlights off, warning "Driving In Dark Without Headlights" / "Turn On Headlights:" (`sub_46B7D0`). This test depends on the time only.
- **Plug-ins** (`sub_460460`): n̄ (`mDarkCloud`), h, air, track, w_on, w_off.
- **Replay and network**: weather state recorded (class 1 type 4) at each update if the value changes or 2.5 s after the previous one. Content: 4 values × 1/65,535; air and track × 1/128; rain flag and start by quarter hours; σ by quarters. Playback `sub_5C2470`.

### 7.4 The port today

- Garage: all the compounds (conforming). Pit menu: no `WetWeather` filter.
- `garage.c`: `ParcFerme` 2 held without an exception for the rain ("no rain in the port").
- No weather pages of the monitor. HUD `CLOCK` without σ.

### 7.5 Changes

1. Pit menu: filter `WetWeather` of §7.1 (read `WetWeather` in `load_tyres`) and "wet track" flag of the session.
2. `ParcFerme` 2 lifted at the first w_off > 0 in qualifying or later.
3. Monitor: air, track, "(Wet)", current and projected weather by the rule of §7.3.
4. HUD `CLOCK` on H.

### 7.6 Check values

- Brianza_JR, `Weather` 0, 14:00 (annexes §6.10): monitor "27 C." air, track "26 C." at the start then "34 C.". Current weather class 0.
- `Weather` 2: "(Wet)" shown, class 2. With the FBMW07 in qualifying, the pit menu also shows `Wet` (not marked rain).

---

## 8. Mode 4: `<track>weather.txt`

### 8.1 Generation (`sub_5C65A0` → `sub_5C5F70`, at the loading of the track)

- Track keys (GDB, head block, `sub_476CD0`):
  - `Average Day Temp` (default 25 °C, bounded to [0 ; 50]) → T_m;
  - `Average Rain` (default 0.30, bounded to [0 ; 1]) → c_m.
  - No installed GDB has them.
- Chronology from 0 to 518,400 s (6 days from midnight of day 0), by stages. Two damped random walks:
  - conditions:
    - speed v_c = bound[±0.1](0.4·ν₀·0.005625) at the start, then v_c ← 0.85·(0.013ν + v_c − 0.005625·e_c), bounded to ±0.1;
    - deviation e_c ← e_c + v_c, bounded to ±1, initial e_c = bound[±1](0.4ν₀);
  - temperature:
    - v_T ← 0.9·(0.19ν + v_T − 0.0025·e_T), bounded to ±2;
    - e_T ← e_T + v_T, bounded to ±12.5, initial e_T = bound[±12.5](5ν₀).
- Each stage (time t_e, time of day H_e = t_e mod 86,400):
  - conditions c = bound[0 ; 1](e_c + c_m); a value in ]0.6 ; 0.65[ is brought back to 0.60 (under 0.625) or 0.65;
  - air = (T_m − 10) + 10·sin(π·H_e/86,400) − 5·(c_prev − 0.5) + e_T (maximum at noon);
  - duration until the next stage: 400 + B s from 8:00 to 16:00, 1,200 + B s otherwise;
  - B = bound[±900](360ν₀) at the start, then bounded to ±280 at the day stages, ±900 at night. The draw meant to make B vary is overwritten by 0 before use: B varies only through these bounds.

### 8.2 The file (`sub_5C39C0`)

- Name: `<path of the track (dword_AAD720)>weather.txt`, most likely the GDB without extension (`…\Brianza_JR\Brianza_JRweather.txt`). Rewritten at each loading of a track in mode 4.
- Content, text, one line per element:
  - `Weather`, `{`;
  - for each of the 8 sessions (`TestDay`, `Practice1` … `Practice4`, `Qualify`, `Warmup`, `Race`): its name, `{`, then
    - `Conditions=` (percentage, 2 decimals);
    - `OnPathWetness=`, `OffPathWetness=` (percentages);
    - `AmbientTemp=`, `TrackTemp=` (°C);
    - then sub-blocks `Minute=m` `{ Conditions=…  AmbientTemp=… }` for each following stage, up to 1,500 min (test day, race) or 180 min (others);
    - `}`;
  - `}`.
- Starting state of each session: simulation from 10 s to 10 s (annexes §6.3, one car) from 0 to its start time in the chronology.
  - This time = day × 86,400 + hour × 3,600 (`sub_5C2DA0`).
  - Day by `<Session>Day`: `Thursday` 1, `Friday` 2, `Saturday` 3, `Sunday` 4, otherwise 0. Hour by `<Session>Start` (h:m[:s], default 12:00). Both are looked for in the GDB then the block `DefaultScoring` of the RFM; NSCRS06: `RaceDay = Sunday`, `RaceStart = 12:00`.
  - Test day and race: the PLR option in minutes if ≥ 0.
- Reading (`sub_5C6860` → `sub_5C2B60` → `sub_5C26A0`): like a `Weather` block of the GDB (annexes §6.7). Failure → modes 0 to 3.

### 8.3 Port and changes

- Port: nothing; `settings.c` offers only 0 to 3 (like the game's interface).
- To be ported only if the user sets `Weather="4"` by hand.
  - Generate the chronology at the loading of the track, write the file (the game writes it too), read it back with the reader of the `Weather` block of mode 5.
  - A pseudo-random sequence of the port is enough (laws only).

---

## 9. Cost on the Vita (Cortex-A9 at 444 MHz, SGX543MP4+, 960 × 544)

| Element | When | CPU cost | GPU cost | Remark |
|---|---|---|---|---|
| Update 1 Hz (annexes) + lateral table | 1 time per second | < 5 µs | — | — |
| Sun, colours, fog, n̄ | each frame | ≈ 2 µs | — | a few hundred operations |
| Wet band | alpha only when Δ > 0.003 | ~0 | 1 blended pass on the line: < 0.5 ms | Lienz only; 1,648 quads (Lienz GP) |
| AI racing line | 20 waypoints per frame during a recomputation (|Δk| > 0.05) | < 0.05 ms | — | 3 passes; ~100 frames for Brianza_JR |
| AI headlights, rain light | each frame and each car | < 1 µs per car | depends on the drawing of the headlights | the AI headlights come on in the rain (w̄ > r) |
| **Drops** (Lienz, FX 4, h = 1) | each frame | 4,096 × (1 addition + 4 vertices) ≈ 0.3–0.5 ms; 393 kB of vertices per frame | 8,192 triangles, ≈ 1.3 screens of blended pixels: **1–2 ms** | ×0.36 at FX 3, ×0.047 at FX 1; + mirror if `Rearview Particles` |
| **Sprays** (mod with `spray`) | 1 emission per car and per frame | one power per particle and per frame: 300 × ~300 cycles ≈ 0.2 ms; one ray towards the ground per emission | quads of several metres near the camera: **3–15 ms** behind a pack | the riskiest item; no installed content |
| Wet sounds | on a change of w_on | ~0 | — | — |

**Total of the visible rain.**
- Brianza_JR in the rain: **≈ 0** (only the fog changes).
- Lienz, `Special FX` 4, heavy rain: **≈ 0.5 ms CPU + 1.5 ms GPU** per frame; ≈ 0.2 + 0.5 ms at FX 3.
- A mod with sprays: up to 15 ms GPU in a pack.

**To stay fast with many bots, without changing the rendering.**
- Follow exactly `Special FX` of the PLR (pool and emission factor). Offer FX 3 by default on the Vita in the menu, telling the user.
- One vertex buffer per reaction, filled by NEON, drawn in one call, without sorting (the game does not sort the particles).
- The sprays cost only in the wet and only if the TDF declares them. Their emission stays per frame, like the game; the pool `Max` bounds the total whatever the number of cars.
- The recomputation of the AI's racing line stays at 20 waypoints per frame, like the game.
- Measure with `prof:` lines (particles, drops, sprays, racing line).

---

## 10. Advised porting order

1. **Single clock** H with σ and the PLR option (§2.1). It fixes the time of day, the HUD and the VisGroups; base of all the rest.
2. **Weather module** of the annexes (§6.9), with its outputs h, w_on, w_off, n, n̄ and the "wet track" flag.
3. **Fog** according to x (§3.4): the only visible effect of the rain at Brianza_JR, very cheap.
4. **Wet sounds** (§5.1).
5. **AI**: compound at the preparation (§6.1), blended racing line (§6.2), `wet` in `ai_gf`.
6. **Player**: filter `WetWeather` of the pit menu, `ParcFerme` 2, monitor, HUD (§7).
7. **Sky**: sequence cells and fade (§2.4), direction of the sun (§2.2). Outside the weather, to be done with the time of day.
8. Generic **particles**, then drops (Lienz), wet band, sprays (§4).
9. **Rain light**, AI headlights (§4.5, §6.4).
10. **Storms** (§5.2) and **mode 4** (§8): last, without effect on the installed content (no thunder files, no mode 4 in the interface).

Do not port: "cloudy" colours, `RainyDarkness`, rain fog colours, lightning (all dead in 1.255); the "forced" flag of the rain light is not dead (Corrected on 22 November 2026, §4.5 and `spec_phares.md` §5.4).

---

## 11. Check values (summary)

**Brianza_JR**
- GDB: `RaceStart = 14:00`; `Latitude` 47.65; `NorthDirection` 340; `RaceDate = September 10`; `SkyBlendSunAngles=(-20.5, -1.0, 11.5, 25.5)` → sines (−0.3502 ; −0.0175 ; 0.1994 ; 0.4305); `ShadowMinSunAngle` 15°; `HeadlightsRequired = true`.
- Sun (§2.2): f = 0.6920, δ = 4.11°.

  | H | 9:00 | 11:00 | 14:00 | 16:00 | 17:00 | 18:00 | 19:00 | 20:30 |
  |---|---|---|---|---|---|---|---|---|
  | Height | 31.9° | 44.6° | **39.4°** | 22.9° | 13.1° | 3.0° | −6.9° | −20.9° |

  - At 14:00: s = 0.635 > d: full day, cell 3, colours `Day` (ambient (80 ; 89 ; 126), sun 255, fog (203 ; 214 ; 236)), brightness 1.73.
- σ = 5, start 14:00 (session time): dusk at 20.7 min (15:43, s = d); full `Sunset` colours at 38.0 min (17:09, s = c); sun set at 51.6 min (18:18); start of the night at 52.8 min (18:24, s = b); full night at 77.5 min (20:27, s = a).
  - A race of 5 laps (≈ 5 min) ends around 14:25: full day.
- Headlight warning of the player (brightness < 0.5): around s ≈ −0.28, that is about 19:58 (linear approximation of the norm).
- Fog according to `Weather`: §3.7. Drops, sprays, wet band: none.
- AI at `Weather` 2: compound index 0, latitude × 0.6 (§6.7). NSC sounds: identical.

**Orchard Lake Oval**: block `Weather` (mode 5): race `Conditions = Nice` (0.30: clouds 0, rain 0), `TrackWetness = Dry`, 28 / 32 °C. Dry fog, dry sounds, no rain tyres. `SkyBlendSunAngles` identical to Brianza; `Latitude` 42; `RaceDate = October 6`.

**Lienz**: `Reaction=rain` (`Max` 4,096) and `wetgroove` active; GP: `RaceStart = 09:30`, `Latitude` 46.5, `RaceDate = August 12`. Drops: §4.8.

**Common textures** (`commonmaps.mas`):

| File | Size | Role |
|---|---|---|
| `RAINDROP.TGA` | 128 × 32, 32 bits | drops |
| `RAINSPRAY.TGA` | 128 × 128, 32 bits | sprays |
| `WETLINE.TGA` | 128 × 128, 32 bits | wet band |
| `SKIDWET.TGA` | 32 × 32, 32 bits | wet marks |
| `SKY00`, `SKY02`–`SKY04.DDS` | 1,024², uncompressed | sky |
| `SKY01.DDS` | 2,048², DXT1 | day sky |

**PLR `xfg`**: `Weather` 0, `TimeScaledWeather` 1, `RaceTimeScale` 5, `RaceStartingTime` 840, `Special FX` 4, `Lightning Probability` 1.0, `Thunder Probability` 1.5, `Cloud Scroll` 0, `Cloud Blend` 0, `Sky Update Frames` 150, `Raindrop Flow` 0, `Rainspray Flow` 0, `Rearview Particles` 1, `ParcFerme` 3.

---

## 12. Uncertainties

1. ~~Starting point of the drops~~: read again on 16 November 2026 (copy `p2_4`): `sub_49FC90` takes 0.25·v − p of the camera object, which stores its position negated (−p, `sub_43D170`) and its speed as it is: the point is **p + 0.25 v**, in front of a camera that moves forward (**H**).
2. **Threshold r of the AI headlights** (vehicle + 0x1754): no writer in the whole exe (read again on 16 November 2026: the neighbouring block +0x1740 to +0x1750 is reset to 0 every 10 s by `sub_5A7520`, never +0x1754; the array of the vehicles is a global reset to zero): r = 0 (**H**). Field +0x1796 of the last test: meaning not established; +0x3178 is the engine rpm (corrected on 16 November 2026, §6.4 above; Corrected on 22 November 2026: this cited §4.5, the rain light).
3. **`byte_9D4B57`** = `HeadlightsRequired`: likely (read by `Steward::Init` with this key, and by the two headlight tests), writing not followed.
4. **PLR options `…StartingTime`**: the exact mapping session → option (`dword_753BD8` in `Steward::Restart`, `dword_753ADC` in the generator) and the values −2 and −3 (random) are not followed.
   - The same `dword_753BD8` serves as a test in the rate of the static shadows (0 → no more recomputation): without effect on the weather.
5. **List of the readers of w_on / w_off** (basis of "nothing else changes"), by absolute references:
   - AI: racing line, compound, grip, headlights;
   - aids (`sub_57BE30`) and physics (`sub_575890`);
   - rendering (`sub_58D890` rain light, `sub_59B9E0` sprays);
   - monitor, plug-ins, `sub_582F90` (state recording).
   - An access through the weather object (`this` + 0x34 / 0x38) outside the weather module would remain possible; strong certainty.
6. **Emission of the wet marks (type 9)**: not followed (no installed TDF activates it). To be read again if a mod uses it.
7. ~~**Animation of the wipers**: keys read, behaviour not followed, no content.~~ Followed on 3 December 2026 (§4.2):
   no control, no weather input, the two front ones sweep endlessly; still no content.
8. **List of the weather widget** (4 entries): texts taken from the interface file, not read again. Most likely sunny, overcast, rain, monsoon.
9. **Order reading of the AIW / reset of the fog** (§3.4): without effect on the installed content.
10. ~~Exact name of `weather.txt`~~: `dword_AAD720` is the journal's folder (`LogDir`, also for `trace.txt`, `results.xml`, `_vcr*.tmp`): the file is `UserData\Log\weather.txt`, a single one for all the tracks (**H**, 16 November 2026). Correction of §8.2.
11. **Base colour of the sprays and of the drops**: default `Color` of the reactions' reader and effect of `Shader` (`NoShade`, `GouraudShade`, `GlobalShadow`) on particles under the fog: not followed (`spec_shaders` for the blending).
12. **Wet band at the first pass**: `sub_41FBB0` creates the quads "groove" and "wetgroove" together according to the PLR option `Groove` (`dword_754E6C` = options object 0x7525EC + 0x2880, where `sub_456720` stores `Groove`; `Spotter Detail` is at + 0x32A8 = `dword_755894`) (**H**, 16 November 2026).

---

## 13. Corrections to the existing notes

- **`spec_annexes_physique.md`**
  - §6.5 and uncertainty 6: the reference of the lateral table (waypoint + 0x3C) is **`wp_path[1]`, the wet line**. The reader stores `wp_path` at + 0x2C (dry) and + 0x3C (wet), 0x41E063–0x41E07B. The sprays (§4.3) use the same reference.
    - All the installed AIW having 0: the driest band is at 0.75 m from wp_pos.
  - §6.3 point 7: "sky, lights": the weather changes only the fog and the clouds (§3.1).
  - §6.4: the replacement of `…Start` by the PLR option is confirmed when it is something other than −1 (§2.1).
  - §6.6: `sub_41F0F0` is not a speed law; it is the recomputation of the blended racing line (§6.2).
- **`spec_shaders.md`**
  - §5.6: `Sky Update Frames` paces only the static shadows; sun and colours are recomputed at each frame.
  - §5.6: the second triplet is indeed overwritten, which cancels any colour tied to the clouds.
  - §5.9: mapping time → sequence cell in §2.4 (cells 0, 3, 5, 6; `SKY02` never shown at Brianza).
  - Uncertainty 2 resolved.
- **`spec_circuits.md`**
  - §2.2: fog in three states by x = 0.45·w̄ + 0.475·h + 0.075·n̄ (§3.4); dry state = SCN, confirmed.
  - §2.2: `RainyFogColor` and `RainyDarkness` without effect.
  - §5.3 point 10: to be done according to `spec_meteo.md` §2.
  - Uncertainty 1 resolved.
- **`spec_stands.md`**
  - §3.3: the threshold is on w_on (≥ 0.25), only at the preparation of the strategy (`sub_42B940`).
  - Uncertainty 6 confirmed: no rain choice in the pit, no coming in for the weather.
- **`spec_modeles_voiture.md`** §3.6: `RAINLIGHT` has a law (§4.5); the wipers have no installed content.
- **Port** (`race.c`, `daylight_update`): default date 172 (21 June) instead of the game's 21 March and of `track.c`.

## 14. Additions of 16 November 2026 (work item 11, copy `p2_4`)

- **Block `Weather`** (`sub_5C26A0`) **H**: names tried: that of the session, then Qualify (practice 1, race), Practice1 and Qualify (practice 2), Qualify and Practice1 (practice 3 and 4), Practice1 (qualifying), Race and Qualify (warm-up), finally Race (all; the test day: its own then Race). The first name found gives the first block; among the following blocks of the same name, the one whose value (atol, ≤ 0 → 100) is at least (int)(100/s + 0.5) and smaller than the one kept (at the start that of the first), s = `flt_9D4B38` bounded to at least 1. Start: clouds, rain, wetness 0, air 20, track 21.5, conditions of stage 0: 0.30; `Conditions`, `TrackWetness` (both), `OnPathWetness`, `OffPathWetness`, w_off raised to w_on, `AmbientTemp` (track = air + 1.5), `TrackTemp`, each key the first of its name. Stages: the chain starts from the first `Minute` (otherwise from the first `Lap`) and follows the siblings as long as they are called `Minute` or `Lap`; each stage takes again the air and the conditions of the previous one, then its own `Conditions` / `AmbientTemp`; `Lap = n` is n × `flt_74B658` (the reference time of the lap, the one removed from the reference times of the points at the line, `sub_595B50`) if it is between 16 and 1,024 s, otherwise 92 s.
- **Modes 4 and 5 without a block** (`sub_5C6860`, `sub_5C3730`) **H**: the choice of the modes gives 0.30 by default, but the mode stays 4 or 5: the update follows the list of the stages, a single one (air 20, 0.30): air constant at 20 °C, conditions 0.30. Correction of the port's "Sunny" difference.
- **Start time** (`sub_483AC0`) **H**: −3 "Random" = (`rand()` % 96) × 900 s; −2 "Random Daytime" = (`rand()` % 32 + 32) × 900 s; 0 to 1,439: minutes × 60; −1: that of the GDB. Resolves uncertainty 4 (already ported).
- **Draws of the storms**: the tables `flt_B23C54` (uniform) and `flt_B24054` (normal) have a common index (`dword_B23C50`) that the AI, the effects, the sound and the weather advance: reproducing the same sequence would require redoing each draw of the game in its order. The port keeps the law and its own sequence.
- **Keys without effect**: confirmed with the work item of the sky (`spec_ciel`): nothing of `IntermediateFogColor`, `RainyFogColor`, `RainyDarkness` nor of the second triplet reaches the drawing.

## 15. The weather's selector and the value of the player file (24 November 2026, copy `p2_tracks`)

Read for the port's own weathers (manual, "Dynamic sky, clouds, weathers and storms (the port's own)"): what the game
offers, how it keeps the choice, and what it does with a value it does not know.

- **The option** **H**: one `Weather` per mode (registered by `sub_4540C0` in a loop at 0x454FD5, as a landmark), each
  named with its mode's prefix by `sub_453AB0` (`CURNT`, `PRACT`, `QUICK`, `GPRIX`, `CHAMP`, `MULTI`, `RPLAY`), 0x24
  bytes apart from +0x12E0 of the options object; default 0, registered bounds 0 and 1; only the `QUICK` and `MULTI`
  ones are written to the player file, `QUICK Weather` with the comment "Random/season/sunny/etc.". The session reads the
  current mode's copy, `CURNT Weather` (`dword_7538CC`). The copy from the mode's value into it was not followed (**M**).
- **The registered bounds are not the values used** (**M**): the quick race's spinner (`sub_4E6DF0`) offers Sunny,
  Overcast, Raining and Monsoon (0 to 3), and the weather reads 0 to 5 (§1, §8, `spec_annexes_physique` §6.2); how the
  player file's reader treats an integer past a registered maximum was not followed, the menu's 2 and 3 work.
- **The names** **H**: the network settings' page (`sub_4E0DB0`, its case 759) shows 0 to 5 as `Sunny`, `Overcast`,
  `Raining`, `Monsoon`, `Changing weather` (4: the generated file of §8) and `Selected Season` (5: the GDB's block);
  any other value as "...".
- **A value past 5** **H**: at the session's start (`sub_5C6860`) the choice of the conditions falls to its default,
  0.30, with one step (Sunny's); but the update (`sub_5C3730`) has no case for it and leaves its air and its conditions
  as its own arguments were: the weather time in seconds read as the air in degrees, the hour in seconds as the
  conditions (far above 1: clouds and rain 1). A player file with such a value gives the real game a monsoon at an
  absurd temperature.
- **For the port**: a weather of its own is never saved as a new number. Its "Variable" (`~Variable Weather`) is saved
  as the game's 4, "Changing weather", which the real game reads as its own changing weather (§8).

## 16. The rain end to end, read again; the AI's stops for the rain (a port choice) (24 November 2026, copy `p2_mech`, outputs `wp01.txt`, `wp02.txt`)

The user's request: check the game's whole rule in the rain from the executable, then have the AI come in to change
its tyres when the track gets wet or dries (a port choice), look at aquaplaning, the replay, and say which test to make
in the real game.

### 16.1 What the game does in the rain (read again) [H]

- **The 1 Hz update** (`sub_5C3730`, read again whole): air and conditions by the mode (0 to 3: the daily law; 4 and 5:
  the steps, whose cursor only moves forward); clouds and rain h by `sub_5C2020`; **w_on** jumps to h, otherwise dries
  by dt·(1 + N + 0.1·max(T_track; 0))/86,400 without going under h; **w_off** the same without N: the cars dry the
  racing line first; the track temperature read for the drying is the one before the update; lateral table; track
  toward its target at 0.002·dt a second if dt < 499.99997 s (the float just under 500), otherwise equal to the
  target. As annexes §6.3 and the port (which compares with 500: without effect, no update has such a step).
- **Readers** of h (`flt_B24558`), w_on (`flt_B2455C`) and w_off (`flt_B24560`), by their absolute references:
  - h: plug-ins (`sub_460460`), drops (`sub_49FC90`), the player's tyre's exchanges (`sub_571920`), recording
    (`sub_582F90`);
  - w_on: the AI's wet line (`sub_41B9D0`, `sub_41E420`, `sub_41F0F0`, on w̄), the choice of the compound (`sub_4225A0`,
    w_on ≥ 0.25), plug-ins, monitor (`sub_4E0450`, w̄), the player's wheels' wetness (`sub_575890`), aids
    (`sub_57BE30`, w̄), recording, rain light (`sub_58D890`, w̄), the AI's headlights (`sub_5976B0`, w̄), sprays
    (`sub_59B9E0`), the AI's 1 Hz update (`sub_59E800`, **w_on alone**);
  - w_off: the same, but the choice of the compound and the AI at 1 Hz;
  - the weather object by its address (`unk_B24528`): the AIW's reading, the loading, the session's start, the frame,
    the thunder, the monitor, two session pages (`sub_53B020`, `sub_53B750`: class of conditions, air, track, time of
    day: display), the wheels' wetness, the sprays, the replay.

  The list of §12 point 5 is confirmed: nothing else reads the rain.
- **Grip**: the player's tyre μ = p·(Dry − w·(Dry − Wet)) per axis, the ground `DRY` − w·(`DRY` − `WET`) (annexes
  §6.5); the AI: at 0x59E983 the update reads w_on, `AIDryGrip` and `AIWetGrip`: G = … × (D + (H − D)·w) × … ×
  (`AIDryGrip` + (`AIWetGrip` − `AIDryGrip`)·w), `spec_ia_pneus` §3.4.
- **Heating and wear**: the player: φ = 1 + h + w in the conduction and the convection; the wear follows σ·Fz·μ_s², the
  wet μ_s lower. The AI: its wear reads no weather but the grip fraction (more sliding in the rain, f larger); Θ reads
  no weather.
- **The AI's speeds**: through G, in the tables rebuilt every 5.5 + 2r s, and through the wet line's geometry. Nothing
  else.
- **Compound** (`sub_4225A0`, read again): category 6 if w_on ≥ 0.25, otherwise the car's own category (+0x59AC); the
  last compound of that category, otherwise 0. Only the preparation of the strategy calls it.
- **Visibility, flags, puddles**: no rule. The executable's strings holding "wet", "rain", "visib", "water", "puddle",
  "aquapl" name only the AIW's fog, the TDF's reactions, the compounds, the `Weather` block, two options of the drops'
  flow (`Raindrop Flow`, `Rainspray Flow`) and the engine's water. The visibility changes only through the fog (§3.4),
  which the AI does not read; no flag, no safety car, no aquaplaning.

Conclusion: the port had all these rules; nothing is corrected.

### 16.2 Measurements (PC, port, the game's rule)

Words: `race drive log fine simlog steps=1 nopad track=Brianza_JR rfm=OWChallenge06.rfm weather=6 timescale=3
cmd=Toggle_AI_Control@5` (the player's car handed to the AI at 5 s).

- Seed 301, 9 rF3 AIs, 30 laps, base 8e87737: laps of 51.0 s in the damp, 52.4 s at w_on 0.15–0.30, 53.4 s at
  0.30–0.45, 54.6 s beyond (+7 %); the least speeds of the four slowest corners 22.1 / 29.9 / 26.1 / 36.8 m/s in the
  damp, 19.0 / 25.6 / 22.0 / 31.8 beyond 0.45 (−14 %: the rF3 keeps 0.70 of its grip in full rain, and the wet line
  moves toward the middle); tread wear 0.00289 a lap in the damp, 0.00338 beyond 0.45 (+17 %).
- Drying (seed 893, 22 cars, track 26 to 33 °C): on the racing line 0.446 → 0.013 in 500 s (scale 3: 26/86,400 a second
  of weather time, 1 + 22 + 3), off it 0.571 → 0.495 in 560 s (3.9/86,400, 1 + 2.9): the game's laws.

### 16.3 The AI's stops for the rain: the port's choice `~AI Weather Tyre Stops`

The game changes no compound at the pit stop (§6.1). The port, by a named choice (1 on the PC and the Vita; 0 = the
game), has an AI car (the player's handed to the AI too) change at a stop between its dry compound and the rain
compound the preparation would take (the game's names: `Intermediate Compound`, `Wet Compound`, `Monsoon Compound`),
by three rules taken from the files:

1. **The tyre that grips more**: the other compound is wanted only while its AI grip at the racing line's wetness is the
   larger (`AIGripMult` × (D + (H − D)·w), D and H the means of `DryLatLong` and `WetLatLong`, `spec_ia_pneus` §3.4;
   the track's `AIDryGrip`/`AIWetGrip` factor is common). The only installed rain tyre (RallyWorld's safety car,
   `SafetyCar_FiaGT.tbc`) crosses its `Soft Compound` at w = 0.27 (the game's preparation takes it from 0.25). A TBC
   without the game's rain names never changes: every installed series.
2. **The stop pays**: with R laps left at the decision, (R − 1)·T·(1 − √(G_now/G_new)) must exceed the stop's cost; T
   the car's last lap; G_now the fitted set's grip at its wear and warm-up (the game's AI tyre: WG × (Θ₀ + (1 − Θ₀)·Θ)),
   G_new the new set's, cold (Θ₀ of its TBC, as the fitting leaves it; it warms in a few laps: the gain is counted low);
   the cost: the pit branch at the limit against the same length at the lap's mean speed, plus `TireTime[1]`. Near the
   crossing, in the last laps, or for a rain tyre that gains little, nobody comes in; a stop made for another reason
   fits the better tyre.
3. **The driver**: its `Aggression` (a, its share of 0 to 1, read by the game for the AI) asks the gain to cover the cost
   (1 + a) times before rain tyres and (2 − a) times before dry ones: the bold stay longer on slicks when the rain comes
   and go back to them sooner as it dries.

The decision is the game's, 2 s after the line, after its own rules and in its pit's queue; the choice `~Shared Stall
Waits A Lap` applies to it. The crew changes the four tyres (`[PITMENU]` lines for every wheel, not `DamagedTiresOnly`);
the player's car handed to the AI through its crew's compound of each wheel (kept when the player takes it back), and
back to the dry compound it had.

**Test word `raintyre`** (a port tool, never in play): every TBC without a `Wet Compound` gets one, its compound 0 made
a rain tyre by the ratios of the installed rain tyre (FiaGT's `Wet Compound` against its `Soft Compound`, front:
`DryLatLong` × 0.857, `WetLatLong` 0.966 × compound 0's `DryLatLong`).

**Measurements** (`raintyre`, 21 AIs, `weather=6 timescale=3`):
- seed 893 (rain from lap 3, w_on up to 0.57, the racing line dry again from lap 26), 40 laps or the session's time,
  the player's car handed to the AI at 5 s:
  - **NSCRS06** (stock cars, one a pit; their `Dry` keeps 0.63 of its AI grip in full rain): the 21 cars ask at lap 3
    (w_on 0.34 to 0.36: 1.0 to 1.3 s a lap at most against 24 to 36 s with their margins) and are served at lap 3; back
    on `Dry` at laps 16 and 17 (w_on 0.30 to 0.25: 2.6 to 3.8 s a lap against 29 to 39 s). Laps of the
    four followed cars above w_on 0.45: 59.2 s on rain tyres against 61.9 s on `Dry` without the choice (−4.3 %), 58.6
    against 60.2 s at 0.30 to 0.45, 58.2 against 57.6 s at 0.15 to 0.30 (the changes back); the least speeds of the four
    slowest corners +3 to +9 % above 0.45. Over 38 laps the four cars end 22 s ahead to 69 s behind their race on
    slicks: two stops of about 30 s against about 30 s won in the rain. The rule changes tyres where the TBC's numbers
    say; it does not promise a faster race;
  - **OWChallenge06** (rF3, two cars a pit; its `Dry` keeps 0.70 of its grip in full rain, the fixture's tyre gains 2 to
    4 % at w_on 0.4 to 0.6 and starts cold): nobody comes in for it (303 `stays out` lines: 0.1 to 0.9 s a lap against
    20 to 32 s); two cars take it at stops made for another reason. The player's car, a Formula IS (`form06_01.veh`, its
    slick keeps 0.40 of its grip in full rain), asks at lap 4 (w_on 0.345: 2.3 s a lap against 38.6 s), runs its laps at
    w_on 0.43 to 0.57 3.4 s faster (42.1 against 45.5 s on its slick) and is back on its `Medium` at its stop of lap 31:
    39 laps in 1672.9 s against 1691.0 s without the choice. A first form of the rule (the game's 0.25 with a band of
    0.05, the sets weighed new and warm) sent the whole rF3 field in at lap 4 and back at laps 19 to 22 and cost it a
    lap at the flag (34 → 33): the rule now weighs the sets as the game's AI tyre does;
- seed 1736 (OWChallenge06, the rain at laps 9 to 15 then a downpour at the flag): the Formula IS in at lap 9, back at
  lap 22 after `waits a lap`: its stall-mate ai14 was in the lane for its own change (`stall: ... player waits a lap:
  ai14 of its pit (0) has its stop (state 2)`), then ai14 `decides nothing` while the player's car has asked: the
  pit's queue and `~Shared Stall Waits A Lap` hold the weather's stops as the others;
- 0 and 2 workers: the `sim` lines identical byte for byte (153,956 lines in each case), and the `wxtyre` and `stall`
  lines.

### 16.4 Aquaplaning, puddles and roofs: the port's choices (24 November 2026)

The game has none of them: its wetness is a grip blend of 0 to 1 without a depth of water (16.1), its rain falls
everywhere (the drops about the eye, §4.1; one wetness for the whole track and one for the path, §12), and no string
of the executable names a puddle, aquaplaning or a shelter from the rain. The port adds four named choices, each at 0
the game's (manual, "Standing water, puddles and aquaplaning (port choices)"); the laws are published ones and their
values the sources', not the game's (there is nothing of the game to check them against):

- `~Standing Water` (PC 0.5, Vita 0): a map of the water the track's relief holds and gathers, made once per track
  from the game's ground (the HAT) over the AIW's corridor, a cell of the value in metres, cached: its depressions
  filled to their spill (a priority flood, Barnes, Lehman and Mulla 2014), each deeper than the road's texture (a
  dense asphalt's MTD, 0.457 mm, FDOT BE570 table 15) a pond with its own catchment; the runoff of a kinematic sheet
  flow (PAVDRN, Anderson et al. 1998) drawn only. Only the materials the TDF sounds as a road or a kerb hold water. In
  the session the rain (h as I = 50 h^2.381 mm/h) fills each pond from its catchment, the ponds dry as the wetness off
  the path w_off falls (none at 0) and the wheels throw their water out; serial, between the steps; the replay records
  the ponds' fill.
- `~Aquaplaning` (PC 1, Vita 0): the water within the texture wets the wheel up to the game's full wetness (its own wet
  laws then apply); above it the load the tyre keeps on the ground is 1 - (v / v_p)^2 (Horne and Dreher 1963), v_p
  PAVDRN's critical speed (Gallaway 1979's model at 30 psi) times the tyre's pressure and tread by Gallaway's
  exponents (a `WetWeather=1` compound has a new tread of 10/32 inch times its tread left, any other is a slick), none
  past v_p; the displaced water drags the tyre, 1/2 rho v^2 0.75 b WFT (AMJ 25X1591). The AI's body takes the same law.
- `~Rain Shelter` (PC 1, Vita 0): the roofs, found in the scene's drawn opaque meshes 2 to 60 m over the map's cells
  (garages, bridges, tunnels, grandstands; not the alpha-tested or blended ones: trees, nets, fences, glass): no rain
  in those cells and no rain drawn under them (streaks, splashes, puddles, spray, the wet look, new drops on the
  screen). The game's wetness is unchanged there.
- `~Puddles` (PC 1, Vita 0): the map's water drawn where it stands.

Measured (PC, the manual): Brianza_JR 139 ponds, 112.5 m², 32.7 mm at most, the map built in 150 to 190 ms and 4.3
MiB; Montreal_GP 8 shallow ones (3.7 mm); RallyWorld's CrimsonRoad, a mountain road, one. The critical speed of the
reference tyre in 5 mm of water 75 km/h, of an rTrainer 70 km/h; a FiaGT keeps 0.30 of its grip at 40 km/h on its dry
compound, 0.66 on its wet one. The AI's laps in the rain at Brianza: unchanged (Raining) to 1.6 % slower (Monsoon).

### 16.5 The replay

A file played back (`replaytest replayscan`, ×4; seed 1366, 12 laps, five cars on rain tyres from lap 4): at each
second of the session and of the file, the weather and the cars in the pits: the weather within 0.006 (the update's
second against the file's 1/65,535 steps), the in-pit intervals of the six cars that stopped the same within a second
(the file's 40 Hz samples). The replay plays back the same weather and the same stops.

### 16.6 The test to ask for in the real game

The real game never changes tyres at a stop, and no installed series has a rain tyre its AI recognises: the test
compares the grip, the laps, the wear and the compound chosen at the preparation (compound 0 for the whole grid), under
a fixed rain.

- Quick race, track **Brianza_JR**, series **OWChallenge06** (two cars a pit), 9 opponents, 10 laps, weather
  **Raining** (rain 0.40, w_on = w_off = 0.40 the whole race), start 14:00, `RaceTimeScale` 1, the recording plug-in on
  (telemetry and standings), **Toggle AI Control** as soon as in the car (the player's car handed to the AI, as the
  recordings 035 to 039).
- The same race in **Sunny** (unless a dry recording of these settings exists), for the rain / dry ratio.
- The port makes the same race with `race drive log fine track=Brianza_JR rfm=OWChallenge06.rfm opponents=9 weather=2
  laps=10 starttime=840 cmd=Toggle_AI_Control@5` (and `weather=0`).
- To compare: each AI's lap times (the standings file: `et`, laps) and their rain / dry ratio; the speed in the slow
  corners (the standings' positions); the telemetry of the player's car under the AI (load, `grip`, wear a lap); no stop
  for the weather in either.
